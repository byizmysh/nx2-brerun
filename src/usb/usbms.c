/* SPDX-License-Identifier: GPL-2.0-or-later
 * usbms: SCSI over Bulk-Only Transport, the
 * partition and FatFs. Writes require an explicit writable mount. See usbms.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "usbms.h"
#include "usbms_hs.h"
#include "fatfs/ff.h"
#include "fatfs/diskio.h"

#define CBW_SIGNATURE 0x43425355u
#define CSW_SIGNATURE 0x53425355u

static Mutex g_lock;
static UsbmsInfo g_info;
static char g_error[160];
static u32 g_bound_data;    /* the IN data bytes bound at attach */
static u32 g_tag = 1;
static bool g_ready, g_writable;
static u32 g_volume_blocks;
// FatFs can submit one write per small cluster even for a contiguous file.
// Combine those calls without reordering writes or exposing stale reads.
static u8 *g_write_buffer;
static u32 g_write_start, g_write_count;
static bool g_writes_since_sync;
// Read ahead only on an explicit preparation mount, after consecutive
// physical reads. A nonsequential miss still reads only what FatFs asked for.
static u8 *g_read_buffer;
static u32 g_read_start, g_read_count, g_read_next = UINT32_MAX;
static FATFS g_fs;
static bool (*g_cancel)(void*);
static void* g_cancel_user;
static bool g_cancel_seen;

bool usbms_cancel_observed(void) { return g_cancel_seen; }

static bool operation_cancelled(void) {
    if (g_cancel && g_cancel(g_cancel_user)) g_cancel_seen = true;
    return g_cancel_seen;
}

static void fail(const char* text) {
    snprintf(g_error, sizeof(g_error), "%s", text);
    hs_logf("usbms: %s", text);
}

static void wr32be(u8* p, u32 v) { p[0] = v >> 24, p[1] = v >> 16, p[2] = v >> 8, p[3] = v; }
static u32 rd32be(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 rd32le(const u8* p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 rd64le(const u8* p) { return rd32le(p) | (u64)rd32le(p + 4) << 32; }

/* One command: CBW, data in (urbs x urb_size, or a single URB of len for
 * small replies), CSW. out gets take bytes of the len read, from skip on
 * (what a command reads beyond them stays in the endpoint's buffer).
 * Returns the CSW status (0 good, 1 failed), or -1 for a transport
 * failure. */
static int command_data(const u8* cdb, u8 cdb_len, u32 len, u32 skip, u32 take, void* out, const u8* send) {
    // FatFs seeks and directory traversal may read many disk sectors inside
    // one call. Stop at a command boundary, with no transfer in flight.
    if (operation_cancelled()) return -1;
    u8 cbw[HS_CBW_LEN] = {0};
    const u32 tag = g_tag++;
    cbw[0] = 0x55, cbw[1] = 0x53, cbw[2] = 0x42, cbw[3] = 0x43;
    memcpy(cbw + 4, &tag, 4);
    memcpy(cbw + 8, &len, 4);
    cbw[12] = len && !send ? 0x80 : 0;
    cbw[13] = 0;
    cbw[14] = cdb_len;
    memcpy(cbw + 15, cdb, cdb_len);
    if (hs_send(cbw, sizeof(cbw))) return -1;
    if (send) {
        if (hs_send(send, len)) return -1;
    } else if (len) {
        u32 got = 0;
        const u32 urb = g_info.urb_size;
        int rc;
        if (len <= HS_PAGE) rc = hs_receive(len, 1, &got);
        else if (len % urb == 0 && len / urb <= g_info.urbs) rc = hs_receive(urb, len / urb, &got);
        else return -1;
        if (rc || got != len || skip > len || take > len - skip) return -1;
        memcpy(out, hs_in_data() + skip, take);
    }
    u8 csw[HS_CSW_LEN];
    if (hs_receive_csw(csw)) return -1;
    if (rd32le(csw) != CSW_SIGNATURE || rd32le(csw + 4) != tag || csw[12] > 1 ||
        (csw[12] == 0 && rd32le(csw + 8) != 0)) {
        fail("bad CSW (phase error)");
        return -1;
    }
    g_info.commands++;
    return csw[12];
}

static int command_part(const u8* cdb, u8 cdb_len, u32 len, u32 skip, u32 take, void* out) {
    return command_data(cdb, cdb_len, len, skip, take, out, NULL);
}

static int command(const u8* cdb, u8 cdb_len, u32 len, void* out) {
    return command_part(cdb, cdb_len, len, 0, len, out);
}

static int request_sense(void) {
    const u8 cdb[6] = {0x03, 0, 0, 0, 18, 0};
    u8 sense[18];
    const int rc = command(cdb, 6, 18, sense);
    if (rc == 0) hs_logf("usbms: sense key=%x asc=%02x ascq=%02x", sense[2] & 15, sense[12], sense[13]);
    return rc;
}

/* take bytes into out, from skip bytes after block lba's start: blocks that
 * follow one another on the drive, in commands of at most urbs x urb_size.
 * A data phase is whole URBs (or one of a page at most), so a command reads
 * on to the next whole URB when the bytes wanted end before it: one command
 * with some bytes unused costs far less than several small ones. Only at
 * the drive's very end, where there is nothing to read on into, the tail
 * goes a page at a time. */
static int read_bytes(u32 lba, u32 skip, u32 take, u8* out) {
    const u32 bs = g_info.block_size, urb = g_info.urb_size;
    const u32 most = urb * g_info.urbs;
    if (!bs || !most) return -1;
    lba += skip / bs, skip %= bs;
    while (take) {
        const u64 want = (u64)skip + take;   /* from lba's start */
        u32 bytes;                           /* this command's data phase */
        if (want >= most) {
            bytes = most;
        } else {
            bytes = (u32)((want + bs - 1) / bs * bs);
            if (bytes > HS_PAGE && bytes % urb) {
                const u32 up = (bytes + urb - 1) / urb * urb;
                if ((u64)lba + up / bs <= g_info.block_count) {
                    bytes = up;
                } else {
                    bytes = bytes / urb * urb;
                    if (!bytes) bytes = HS_PAGE;
                }
            }
        }
        if ((u64)lba + bytes / bs > g_info.block_count) {
            fail("a read past the drive's end");
            return -1;
        }
        const u32 n = bytes / bs;
        const u32 part = take < bytes - skip ? take : bytes - skip;
        u8 cdb[10] = {0x28, 0};
        wr32be(cdb + 2, lba);
        cdb[7] = (u8)(n >> 8), cdb[8] = (u8)n;
        int rc = command_part(cdb, 10, bytes, skip, part, out);
        if (rc == 1) {   /* once more after the drive said why */
            rc = request_sense();
            if (rc >= 0) rc = command_part(cdb, 10, bytes, skip, part, out);
        }
        if (rc) {
            g_ready = false;
            fail(rc < 0 ? "USB transfer failed" : "the drive refused a read");
            return -1;
        }
        g_info.bytes_read += bytes;
        lba += n, out += part, take -= part, skip = 0;
    }
    return 0;
}

/* Read-only adapter for file runs. The external source holds its volume
 * lock while traversing the map. Offsets are relative to the partition. */
int usbms_read_volume(u64 offset, u8 *out, u32 size) {
    const u32 bs = g_info.block_size;
    const u64 bytes = (u64)g_volume_blocks * bs;
    if (!g_ready || g_writable || !bs || !out || !size || offset >= bytes || size > bytes - offset)
        return -1;
    return read_bytes(g_info.partition_lba + (u32)(offset / bs), offset % bs, size, out);
}

/* count blocks at lba into out. */
static int read_blocks(u32 lba, u32 count, u8* out) {
    const u32 bs = g_info.block_size;
    if (!bs || !out || (u64)lba + count > g_info.block_count) return -1;
    while (count) {
        const u32 limit = UINT32_MAX / bs;
        const u32 n = count < limit ? count : limit;
        if (read_bytes(lba, 0, n * bs, out)) return -1;
        lba += n, count -= n, out += (size_t)n * bs;
    }
    return 0;
}

/* ---- FatFs's disk ---- */

DSTATUS disk_status(BYTE pdrv) {
    if (pdrv || !g_ready) return STA_NOINIT;
    return g_writable ? 0 : STA_PROTECT;
}

DSTATUS disk_initialize(BYTE pdrv) { return disk_status(pdrv); }

static bool flush_writes(void) {
    if (!g_write_count) return true;
    const u32 blocks = g_write_count;
    g_write_count = 0;
    u8 cdb[10] = {0x2a, 0};
    wr32be(cdb + 2, g_write_start);
    cdb[7] = (u8)(blocks >> 8);
    cdb[8] = (u8)blocks;
    if (!command_data(cdb, sizeof cdb, blocks * g_info.block_size, 0, 0, NULL, g_write_buffer)) {
        g_writes_since_sync = true;
        return true;
    }
    // Do not retry a write with unknown completion, or let FatFs continue
    // publishing allocation metadata after a transport failure.
    g_ready = false;
    return false;
}

static bool overlaps(u32 start, u32 count, u32 other, u32 other_count) {
    return count && other_count && start < (u64)other + other_count && other < (u64)start + count;
}

DRESULT disk_read(BYTE pdrv, BYTE* buff, LBA_t sector, UINT count) {
    if (pdrv || !g_ready) return RES_NOTRDY;
    if (!buff || !count || (u64)sector + count > g_volume_blocks) return RES_PARERR;
    const u32 lba = g_info.partition_lba + sector;
    if (overlaps(lba, count, g_write_start, g_write_count) && !flush_writes()) return RES_ERROR;

    if (!g_read_buffer) return read_blocks(lba, count, buff) ? RES_ERROR : RES_OK;
    const u32 block_size = g_info.block_size;
    const bool sequential = lba == g_read_next;
    g_read_next = lba + count;
    if (g_read_count && lba >= g_read_start && (u64)lba + count <= (u64)g_read_start + g_read_count) {
        memcpy(buff, g_read_buffer + (lba - g_read_start) * block_size, (size_t)count * block_size);
        return RES_OK;
    }
    const u32 max_blocks = g_bound_data / block_size;
    u32 ahead = g_volume_blocks - sector;
    if (ahead > max_blocks) ahead = max_blocks;
    if (g_write_count && g_write_start > lba && ahead > g_write_start - lba) ahead = g_write_start - lba;
    if (!sequential || ahead <= count) return read_blocks(lba, count, buff) ? RES_ERROR : RES_OK;
    g_read_count = 0;
    if (read_blocks(lba, ahead, g_read_buffer)) return RES_ERROR;
    g_read_start = lba;
    g_read_count = ahead;
    memcpy(buff, g_read_buffer, (size_t)count * block_size);
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE* buff, LBA_t sector, UINT count) {
    if (pdrv || !g_ready) return RES_NOTRDY;
    if (!g_writable) return RES_WRPRT;
    if (!buff || !count || (u64)sector + count > g_volume_blocks) return RES_PARERR;
    const u32 block_size = g_info.block_size;
    const u32 max_blocks = HS_OUT_BYTES / block_size;
    u32 lba = g_info.partition_lba + sector;
    if (overlaps(lba, count, g_read_start, g_read_count)) g_read_count = 0;
    while (count) {
        if (g_write_count && lba != (u64)g_write_start + g_write_count && !flush_writes())
            return RES_ERROR;
        if (!g_write_count) g_write_start = lba;
        const u32 free_blocks = max_blocks - g_write_count;
        const u32 blocks = count < free_blocks ? count : free_blocks;
        const u32 size = blocks * block_size;
        memcpy(g_write_buffer + g_write_count * block_size, buff, size);
        g_write_count += blocks;
        lba += blocks;
        count -= blocks;
        buff += size;
        if (g_write_count == max_blocks && !flush_writes()) return RES_ERROR;
    }
    return RES_OK;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void* buff) {
    if (pdrv || !g_ready) return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC:
        if (g_writable && !flush_writes()) return RES_ERROR;
        if (g_writes_since_sync) {
            const u8 sync[10] = {0x35, 0};
            if (command(sync, sizeof sync, 0, NULL)) {
                g_ready = false;
                return RES_ERROR;
            }
            g_writes_since_sync = false;
        }
        return RES_OK;
    case GET_SECTOR_SIZE: *(WORD*)buff = (WORD)g_info.block_size; return RES_OK;
    case GET_SECTOR_COUNT: *(LBA_t*)buff = g_volume_blocks; return RES_OK;
    case GET_BLOCK_SIZE: *(DWORD*)buff = 1; return RES_OK;
    default: return RES_PARERR;
    }
}

/* ---- API ---- */

int usbms_open(UsbmsOpenService open_service, UsbmsLog log, u32 wait_ms) {
    mutexLock(&g_lock);
    hs_set_log(log);
    const int rc = hs_open(open_service, wait_ms);
    if (rc) fail("usb:hs could not be opened");
    mutexUnlock(&g_lock);
    return rc;
}

static bool form_ok(u32 urb_size, u32 urbs) {
    return (urb_size == 0x1000 || urb_size == 0x2000 || urb_size == 0x4000 ||
            urb_size == 0x8000 || urb_size == 0x10000) &&
           urbs >= 1 && urbs <= HS_MAX_URB;
}

int usbms_attach_cancellable(u32 urb_size, u32 urbs, bool (*cancel)(void*), void* user) {
    if (!form_ok(urb_size, urbs)) return -1;
    mutexLock(&g_lock);
    int result = -1;
    HsDrive d;
    g_cancel = cancel;
    g_cancel_user = user;
    g_cancel_seen = false;
    memset(&g_info, 0, sizeof(g_info));
    g_bound_data = urb_size * urbs;
    const int hs = hs_attach(g_bound_data, &d, operation_cancelled);
    if (hs) {
        fail(hs == -2 ? "no USB drive" : "the USB drive could not be taken");
        if (hs == -2) result = USBMS_NO_DRIVE;
        goto out;
    }
    g_info.vid = d.vid, g_info.pid = d.pid, g_info.speed = d.speed;
    g_info.in_max_packet = d.in_mps;
    g_info.urb_size = urb_size, g_info.urbs = urbs;

    u8 inquiry[36];
    const u8 cdb_inquiry[6] = {0x12, 0, 0, 0, 36, 0};
    if (command(cdb_inquiry, 6, 36, inquiry) != 0) {
        fail("INQUIRY failed");
        goto out;
    }
    memcpy(g_info.vendor, inquiry + 8, 8);
    memcpy(g_info.product, inquiry + 16, 16);
    /* A drive may need a moment after power-up. */
    const u8 cdb_ready[6] = {0x00, 0, 0, 0, 0, 0};
    int ready = -1;
    for (int i = 0; i < 20 && ready != 0; i++) {
        ready = command(cdb_ready, 6, 0, NULL);
        if (ready < 0) break;
        if (ready) {
            if (request_sense() < 0) break;
            svcSleepThread(250000000ull);
        }
    }
    if (ready != 0) {
        fail("the drive did not become ready");
        goto out;
    }
    u8 capacity[8];
    const u8 cdb_capacity[10] = {0x25, 0};
    if (command(cdb_capacity, 10, 8, capacity) != 0) {
        fail("READ CAPACITY failed");
        goto out;
    }
    const u32 last = rd32be(capacity);
    g_info.block_size = rd32be(capacity + 4);
    g_info.block_count = last == 0xffffffffu ? 0xffffffffu : last + 1;
    if (g_info.block_size != 512 && g_info.block_size != 4096) {
        fail("unsupported block size");
        goto out;
    }
    hs_logf("usbms: %.8s %.16s, %u blocks of %u, reads of %ux%u",
            g_info.vendor, g_info.product, g_info.block_count, g_info.block_size,
            urbs, urb_size);
    g_ready = true;
    result = 0;
out:
    if (result) hs_detach();
    mutexUnlock(&g_lock);
    return result;
}

int usbms_attach(u32 urb_size, u32 urbs) {
    return usbms_attach_cancellable(urb_size, urbs, NULL, NULL);
}

static bool is_boot_sector(const u8* b) {
    if (b[510] != 0x55 || b[511] != 0xaa) return memcmp(b + 3, "EXFAT   ", 8) == 0;
    return memcmp(b + 3, "EXFAT   ", 8) == 0 || memcmp(b + 0x36, "FAT", 3) == 0 ||
           memcmp(b + 0x52, "FAT32", 5) == 0;
}

/* The volume's first block: the disk itself, the first FAT/exFAT partition
 * of an MBR, or the first partition of a GPT. */
static int find_partition(u32* lba, u32* blocks) {
    const u32 bs = g_info.block_size;
    u8* b = malloc(bs * 2 > 0x2000 ? bs * 2 : 0x2000);
    if (!b) return -1;
    int rc = -1;
    if (read_blocks(0, 1, b)) goto out;
    if (is_boot_sector(b)) {
        *lba = 0, *blocks = g_info.block_count, rc = 0;
        goto out;
    }
    if (b[510] != 0x55 || b[511] != 0xaa) goto out;
    for (int i = 0; i < 4; i++) {
        const u8* e = b + 446 + 16 * i;
        const u8 type = e[4];
        const u32 start = rd32le(e + 8);
        if (type == 0xee) {   /* GPT */
            if (read_blocks(1, 1, b)) goto out;
            if (memcmp(b, "EFI PART", 8)) goto out;
            const u64 entries = rd64le(b + 72);
            const u32 count = rd32le(b + 80), size = rd32le(b + 84);
            if (size < 128 || size > bs || bs % size || entries >= g_info.block_count) goto out;
            for (u32 k = 0; k < count && k < 128; k++) {
                const u64 at = entries * bs + (u64)k * size;
                if (at / bs >= g_info.block_count || read_blocks((u32)(at / bs), 1, b)) goto out;
                const u8* g = b + at % bs;
                static const u8 zero[16];
                if (!memcmp(g, zero, 16)) continue;
                const u64 first = rd64le(g + 32);
                const u64 last = rd64le(g + 40);
                if (!first || last < first || last >= g_info.block_count) goto out;
                *lba = (u32)first, *blocks = (u32)(last - first + 1), rc = 0;
                goto out;
            }
            goto out;
        }
        if (start && start < g_info.block_count && (type == 0x07 || type == 0x0b || type == 0x0c || type == 0x0e ||
                      type == 0x06 || type == 0x04 || type == 0x01)) {
            const u32 count = rd32le(e + 12);
            if (!count || (u64)start + count > g_info.block_count) goto out;
            *lba = start, *blocks = count, rc = 0;
            goto out;
        }
    }
out:
    free(b);
    return rc;
}

int usbms_mount_mode(bool writable) {
    mutexLock(&g_lock);
    int result = -1;
    u32 lba = 0, blocks = 0;
    if (!g_ready) {
        fail("no drive attached");
    } else if (find_partition(&lba, &blocks)) {
        fail("no FAT32 or exFAT partition found");
    } else {
        g_info.partition_lba = lba;
        g_volume_blocks = blocks;
        const FRESULT fr = f_mount(&g_fs, "", 1);
        if (fr != FR_OK) {
            char text[64];
            snprintf(text, sizeof(text), "mount failed (FatFs %d)", fr);
            fail(text);
        } else if (writable && (!(g_write_buffer = malloc(HS_OUT_BYTES)) ||
                                 !(g_read_buffer = malloc(g_bound_data)))) {
            fail("could not allocate the USB preparation buffers");
        } else {
            g_info.fs_type = g_fs.fs_type;
            g_writable = writable;
            result = 0;
            hs_logf("usbms: mounted at block %u, type %u", lba, g_fs.fs_type);
        }
    }
    mutexUnlock(&g_lock);
    return result;
}

int usbms_mount(void) { return usbms_mount_mode(false); }

const char *usbms_volume_info(u64 *bytes) {
    *bytes = (u64)g_volume_blocks * g_info.block_size;
    switch (g_info.fs_type) {
    case FS_EXFAT: return "exFAT";
    case FS_FAT32: return "FAT32";
    case FS_FAT16: return "FAT16";
    case FS_FAT12: return "FAT12";
    default: return NULL;
    }
}

void usbms_close(void) {
    mutexLock(&g_lock);
    f_unmount("");
    g_ready = g_writable = false;
    free(g_write_buffer);
    g_write_buffer = NULL;
    g_write_count = 0;
    g_writes_since_sync = false;
    free(g_read_buffer);
    g_read_buffer = NULL;
    g_read_count = 0;
    g_read_next = UINT32_MAX;
    g_volume_blocks = 0;
    hs_close();
    g_cancel = NULL;
    g_cancel_user = NULL;
    g_cancel_seen = false;
    mutexUnlock(&g_lock);
}
