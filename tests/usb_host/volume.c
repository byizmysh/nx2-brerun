// SPDX-License-Identifier: GPL-2.0-or-later
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "fatfs/ff.h"
#include "fatfs/diskio.h"

static FILE *image;
static unsigned char pattern(unsigned long i) { return (unsigned char)(i * 43 + i / 256); }
enum { FILE_BYTES = 66037, SECTOR = 512, STRIPE = 128 * 1024, STRIPES = 24 };
static const char fragmented[] = "/Fragmented.bin";
static unsigned char stripe_pattern(unsigned i) { return pattern(i) ^ (i / STRIPE); }

#ifdef CREATE_FIXTURE
#include "../empty_romfs.h"
// The writer is a separate host-only executable. It only opens the temporary
// image just formatted by the test and never links with the production reader.
DSTATUS disk_initialize(BYTE drive) { return drive != 0; }
DSTATUS disk_status(BYTE drive) { return drive != 0; }
DRESULT disk_read(BYTE drive, BYTE *out, LBA_t lba, UINT n) {
    return drive == 0 && !fseek(image, (long)lba * SECTOR, SEEK_SET) && fread(out, SECTOR, n, image) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_write(BYTE drive, const BYTE *in, LBA_t lba, UINT n) {
    return drive == 0 && !fseek(image, (long)lba * SECTOR, SEEK_SET) && fwrite(in, SECTOR, n, image) == n ? RES_OK : RES_ERROR;
}
DRESULT disk_ioctl(BYTE drive, BYTE op, void *out) {
    if (drive) return RES_PARERR;
    if (op == GET_SECTOR_SIZE) { *(WORD *)out = SECTOR; return RES_OK; }
    if (op == CTRL_SYNC) return fflush(image) ? RES_ERROR : RES_OK;
    return RES_PARERR;
}
static void write_file(const char *dir, const char *leaf, const void *data, size_t size) {
    char path[256];
    assert(snprintf(path, sizeof path, "%s/%s", dir, leaf) < (int)sizeof path);
    FIL f;
    UINT wrote = 0;
    assert(f_open(&f, path, FA_WRITE | FA_CREATE_NEW) == FR_OK);
    assert(f_write(&f, data, size, &wrote) == FR_OK && wrote == size && f_close(&f) == FR_OK);
}
static void write_fragmented(FATFS *fs) {
    FIL f, filler;
    UINT wrote;
    static unsigned char data[STRIPE];
    assert(f_open(&f, fragmented, FA_WRITE | FA_CREATE_NEW) == FR_OK);
    assert(f_open(&filler, "/Gap.bin", FA_WRITE | FA_CREATE_NEW) == FR_OK);
    for (unsigned n = 0; n < STRIPES; ++n) {
        for (unsigned i = 0; i < STRIPE; ++i) data[i] = stripe_pattern(n * STRIPE + i);
        assert(f_write(&f, data, STRIPE, &wrote) == FR_OK && wrote == STRIPE);
        memset(data, 0xaa, sizeof data);
        assert(f_write(&filler, data, STRIPE, &wrote) == FR_OK && wrote == STRIPE);
    }
    assert(f_close(&filler) == FR_OK && f_close(&f) == FR_OK);
    assert(f_open(&f, fragmented, FA_READ) == FR_OK);
    if (fs->fs_type == FS_EXFAT) assert(f.obj.stat != 2);
    assert(f_lseek(&f, STRIPE) == FR_OK);
    DWORD last = f.clust;
    assert(f_lseek(&f, STRIPE + SECTOR) == FR_OK && f.clust != last + 1);
    assert(f_close(&f) == FR_OK);
}

static void write_game(const char *folder) {
    unsigned char meta[192] = {0}, romfs[256] = {0};
    memcpy(meta, "META", 4); meta[12] = 1; meta[0x70] = 128; meta[0x74] = 64;
    memcpy(meta+128, "ACI0", 4); meta[145] = 0x10; meta[151] = 0x04;
    write_empty_romfs(romfs);
    char exefs[160];
    assert(snprintf(exefs, sizeof exefs, "%s/exefs", folder) < (int)sizeof exefs);
    assert(f_mkdir(folder) == FR_OK && f_mkdir(exefs) == FR_OK);
    write_file(exefs, "main", "test", 4);
    write_file(exefs, "main.npdm", meta, sizeof meta);
    if (!strcmp(folder, "/Split")) {
        assert(f_mkdir("/Split/romfs.bin") == FR_OK);
        write_file("/Split/romfs.bin", "00", romfs, 37);
        write_file("/Split/romfs.bin", "01", romfs+37, sizeof romfs-37);
    } else write_file(folder, "romfs.bin", romfs, sizeof romfs);
}
int main(int argc, char **argv) {
    assert(argc == 2 && (image = fopen(argv[1], "r+b")));
    FATFS fs;
    FIL f;
    UINT wrote = 0;
    unsigned char data[FILE_BYTES];
    for (size_t i = 0; i < sizeof data; ++i) data[i] = pattern(i);
    assert(f_mount(&fs, "", 1) == FR_OK);
    assert(f_mkdir("/Folder-Ω;#=1") == FR_OK);
    write_file("/Folder-Ω;#=1", "Dump-Ω.nup.001", "raw", 3);
    assert(f_mkdir("/Games") == FR_OK);
    assert(f_mkdir("/Dumps") == FR_OK);
    write_file("/Dumps", "Test.nsp.001", "raw", 3);
    assert(f_open(&f, "/Games/Long test file.bin", FA_WRITE | FA_CREATE_NEW) == FR_OK);
    assert(f_write(&f, data, sizeof data, &wrote) == FR_OK && wrote == sizeof data);
    assert(f_close(&f) == FR_OK);
    write_fragmented(&fs);
    write_game("/Prepared");
    write_game("/Split");
    assert(f_mkdir("/$Recycle.Bin") == FR_OK && f_mkdir("/$Recycle.Bin/S-1-5-21") == FR_OK);
    write_game("/$Recycle.Bin/S-1-5-21/$R12345");
    assert(f_mkdir("/.hidden") == FR_OK && f_mkdir("/System Volume Information") == FR_OK);
    write_file("/.hidden", "Ignored.nsp", "raw", 3);
    write_game("/.hidden/Other");
    write_game("/System Volume Information/Other");
    assert(f_unmount("") == FR_OK);
    assert(fclose(image) == 0);
}
#else
#include "usb/usbms_hs.h"
#include "usb_source.h"
#include <fcntl.h>
#include <stdlib.h>
#include <sys/iosupport.h>

static const devoptab_t *device;
int AddDevice(const devoptab_t *current) {
    assert(!device && !strcmp(current->name, IZ_USB_PREPARED_DEVICE));
    device = current;
    return 3;
}
int RemoveDevice(const char *name) {
    assert(device && !strcmp(name, IZ_USB_PREPARED_DEVICE ":"));
    device = NULL;
    return 0;
}

static u8 cbw[HS_CBW_LEN], input[0x4000 * HS_MAX_URB];
static unsigned blocks, faults, attempts, reads, writes, syncs;
static u32 bad_sector, bad_cluster, replacement;
static bool write_test, awaiting_output;
static const u8 *unplug_after_first_sector;
enum { NO_SERVICE = 1, NO_DRIVE, SHORT_READ, BAD_CSW, UNPLUG, BAD_RESIDUE, REFUSE_ONCE,
       WRITE_DISCONNECT, SYNC_DISCONNECT };
Result smGetService(Service *out, const char *name) {
    assert(strcmp(name, "usb:hs") == 0); *out = 1; return faults == NO_SERVICE;
}
void hs_set_log(UsbmsLog log) { (void)log; }
void hs_logf(const char *fmt, ...) { (void)fmt; }
static unsigned service_wait, held;
int hs_open(UsbmsOpenService service, u32 wait) {
    Service out; assert(wait <= 2000 && !held); service_wait = wait;
    if (service(&out)) return -1;
    held=1;
    return 0;
}
static unsigned watch_reads, attaches;
int hs_watch_drive(bool first) {
    assert(service_wait==0 && held);
    ++watch_reads;
    return first ? 0 : 1;
}
int hs_attach(u32 bytes, HsDrive *d, bool (*cancelled)(void)) {
    if (cancelled && cancelled()) return -1;
    ++attaches;
    memset(d, 0, sizeof *d); assert(bytes == HS_PAGE * HS_MAX_URB || (write_test && bytes == sizeof input)); return faults == NO_DRIVE ? USBMS_NO_DRIVE : 0;
}
static bool needs_restart;
bool hs_needs_restart(void) { return needs_restart; }
void hs_close(void) { held=0; }
void hs_detach(void) {}
const u8 *hs_in_data(void) { return input; }
static unsigned get_be(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void put_be(u8 *p, unsigned v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
int hs_send(const void *in, u32 size) {
    if (awaiting_output) {
        awaiting_output = false;
        const u32 lba = get_be(cbw + 17), sectors = (u32)cbw[22] << 8 | cbw[23];
        assert(write_test && sectors && (u64)lba + sectors <= blocks && size == sectors * SECTOR);
        if (faults == WRITE_DISCONNECT) return -1;
        assert(!fseek(image, (long)lba * SECTOR, SEEK_SET) && fwrite(in, 1, size, image) == size);
        ++writes;
        return 0;
    }
    assert(size == sizeof cbw);
    memcpy(cbw, in, size);
    assert(!memcmp(cbw, "USBC", 4));
    switch (cbw[15]) {
    case 0x2a: assert(write_test && cbw[12] == 0); awaiting_output = true; break;
    case 0x35:
        assert(write_test && cbw[12] == 0);
        ++syncs;
        if (faults == SYNC_DISCONNECT) return -1;
        assert(!fflush(image));
        break;
    case 0x00: assert(cbw[12] == 0); break;
    case 0x03: case 0x12: case 0x25: case 0x28: assert(cbw[12] == 0x80); break;
    default: assert(!"Unexpected SCSI command");
    }
    return 0;
}
int hs_receive(u32 bytes, u32 n, u32 *got) {
    unsigned len = bytes * n;
    assert(len <= sizeof input && n && n <= HS_MAX_URB);
    memset(input, 0, len);
    if (cbw[15] == 0x25) {
        assert(len == 8); put_be(input, blocks - 1); put_be(input + 4, SECTOR);
    } else if (cbw[15] == 0x28) {
        ++reads;
        u32 lba = get_be(cbw + 17), sectors = (u32)cbw[22] << 8 | cbw[23];
        assert(sectors && (u64)lba + sectors <= blocks && len == sectors * SECTOR);
        // Wait until actual file bytes have reached the caller's buffer.
        if (unplug_after_first_sector) {
            size_t i = 0;
            while (i < SECTOR && unplug_after_first_sector[i] == pattern(i)) ++i;
            if (i == SECTOR) {
                unplug_after_first_sector = NULL;
                faults = UNPLUG;
            }
        }
        if (faults == UNPLUG) return -1;
        assert(!fseek(image, (long)lba * SECTOR, SEEK_SET) && fread(input, 1, len, image) == len);
        if (bad_sector && lba <= bad_sector && bad_sector < lba + sectors) {
            u8 *entry = input + (bad_sector - lba) * SECTOR + (4 * bad_cluster) % SECTOR;
            for (unsigned i = 0; i < 4; ++i) entry[i] = replacement >> (8 * i);
        }
        if (faults == SHORT_READ) --len;
    }
    *got = len;
    return 0;
}
int hs_receive_csw(u8 *out) {
    memset(out, 0, HS_CSW_LEN);
    memcpy(out, "USBS", 4);
    memcpy(out + 4, cbw + 4, 4);
    if (cbw[15] == 0x28) {
        if (faults == BAD_CSW) out[4] ^= 0x24;
        if (faults == BAD_RESIDUE) out[8] = 1;
        if (faults == REFUSE_ONCE && !attempts++) out[12] = 1;
    }
    return 0;
}
static const char file[] = "/Games/Long test file.bin";
typedef struct { IzExternalSource *src; unsigned dirs, files; } Probe;
static bool check_file(const char *name, bool directory, uint64_t bytes, void *user) {
    Probe *p = user;
    assert(!strcmp(name, "Long test file.bin") && !directory && bytes == FILE_BYTES);
    unsigned char out[49167];
    assert(!p->src->read(p->src->ctx, file, bytes, 1539, out, sizeof out));
    for (size_t i = 0; i < sizeof out; ++i) assert(out[i] == pattern(1539 + i));
    ++p->files;
    return true;
}
static bool check_dir(const char *name, bool directory, uint64_t bytes, void *user) {
    Probe *p = user;
    if (strcmp(name, "Games")) return true;
    assert(directory && bytes == 0);
    assert(!p->src->list(p->src->ctx, "/Games", check_file, p));
    ++p->dirs;
    return true;
}
static bool found(const IzExternalGame *game, void *ctx) {
    if (strcmp(game->folder, "/Prepared") && strcmp(game->folder, "/Split")) fprintf(stderr, "Unexpected game in system folder: %s\n", game->folder);
    assert(!strcmp(game->folder, "/Prepared") || !strcmp(game->folder, "/Split"));
    ++*(unsigned *)ctx;
    return true;
}
static bool found_file(const char *folder, const char *name, uint64_t size, void *ctx) {
    if (strstr(name, ".nsp")) {
        assert(!strcmp(folder, "/Dumps") && !strcmp(name, "Test.nsp.001") && size == 3);
        ++((unsigned *)ctx)[1];
    }
    return true;
}
static bool raw_entry(const char *name, bool directory, uint64_t bytes, void *ctx) {
    assert(!directory && bytes == 3 && !strcmp(name, "Dump-Ω.nup.001"));
    ++*(unsigned *)ctx;
    return true;
}
static bool reopen(const char *name, bool dir, uint64_t bytes, void *user) {
    (void)name; (void)dir; (void)bytes;
    IzExternalSource *src = user;
    iz_usb_source_close(src);
    assert(!iz_usb_source_open(src));
    return true;
}
static bool cancel(const char *name, bool dir, uint64_t len, void *ctx) {
    (void)name; (void)dir; (void)len; (void)ctx;
    return false;
}
typedef struct { unsigned checks, limit; } Back;
static bool back_after_commands(void *ctx) {
    Back *back = ctx;
    return ++back->checks > back->limit;
}

static void check_writes(const char *path) {
    assert((image = fopen(path, "r+b")));
    assert(!fseek(image, 0, SEEK_END));
    blocks = ftell(image) / SECTOR;
    write_test = true;
    IzExternalSource unused = {0};
    assert(!iz_usb_source_open(&unused) && !writes && !syncs);
    u8 block[SECTOR] = {0};
    assert(disk_write(0, block, 0, 1) == RES_WRPRT && !writes);
    iz_usb_source_close(&unused);
    assert(!iz_usb_preparation_read_only(&unused, NULL, NULL) && device);
    struct _reent reent = {0};
    void *readonly = calloc(1, device->structSize);
    assert(readonly && !device->open_r(&reent, readonly, "brusb:/Games/Long test file.bin", O_RDONLY, 0));
    assert(device->read_r(&reent, readonly, (char *)block, sizeof block) == sizeof block);
    for (size_t i = 0; i < sizeof block; ++i) assert(block[i] == pattern(i));
    assert(!device->close_r(&reent, readonly));
    assert(device->mkdir_r(&reent, "brusb:/Games/Switch1", 0) < 0 && reent._errno == EROFS);
    assert(!writes && !syncs && !iz_usb_preparation_close(&unused) && !device);
    free(readonly);
    assert(!iz_usb_preparation_open(&unused) && device);
    LBA_t volume = 0;
    assert(disk_ioctl(0,GET_SECTOR_COUNT,&volume) == RES_OK && volume);
    assert(disk_write(0,block,volume,1) == RES_PARERR && !writes);
    struct statvfs capacity;
    assert(!device->statvfs_r(&reent, "brusb:/Games/", &capacity) && capacity.f_bavail > 0);
    void *handle = calloc(1, device->structSize);
    const char *existing = "brusb:/Games/Long test file.bin";
    struct stat by_path, by_handle;
    assert(!device->lstat_r(&reent, existing, &by_path));
    assert(!device->open_r(&reent, handle, existing, O_RDONLY, 0));
    assert(!device->fstat_r(&reent, handle, &by_handle));
    assert(by_path.st_size == by_handle.st_size && by_path.st_mtime == by_handle.st_mtime);
    assert(!device->close_r(&reent, handle));
    assert(handle);
    assert(device->open_r(&reent,handle,"brusb:/Games/Long test file.bin",O_TRUNC|O_WRONLY,0) < 0);
    assert(reent._errno == EROFS);
    assert(device->mkdir_r(&reent,"brusb:/Games/Switch1",0) == 0);
    assert(device->mkdir_r(&reent,"brusb:/Games/Switch1/.scratch",0) == 0);
    assert(device->open_r(&reent,handle,"brusb:/Games/Switch1/.scratch/payload.bin",O_CREAT|O_EXCL|O_WRONLY,0) == 0);
    u8 data[8192];
    for (unsigned i = 0; i < sizeof data; ++i) data[i] = pattern(i);
    assert(device->write_r(&reent,handle,(char *)data,sizeof data) == sizeof data);
    assert(device->fsync_r(&reent,handle) == 0 && device->close_r(&reent,handle) == 0);
    free(handle);
    assert(device->rename_r(&reent,"brusb:/Games/Switch1/.scratch","brusb:/Games/Switch1/Prepared") == 0);
    assert(device->mkdir_r(&reent,"brusb:/Games/Switch1/.foreign",0) == 0);
    assert(device->rename_r(&reent,"brusb:/Games/Switch1/Prepared","brusb:/Games/Switch1/.foreign") < 0);
    assert(reent._errno == EEXIST && iz_usb_preparation_commit() && writes && syncs);
    const unsigned committed = syncs;
    assert(iz_usb_preparation_commit() && iz_usb_preparation_commit() && syncs == committed);
    // A sequential run crosses small FatFs clusters without dozens of commands.
    const u32 read_start = volume / 2;
    u8 expected[HS_OUT_BYTES];
    assert(disk_read(0, expected, read_start, HS_OUT_BYTES / SECTOR) == RES_OK);
    unsigned before_reads = reads;
    u8 page[HS_PAGE];
    for (unsigned j = 0; j < HS_OUT_BYTES / HS_PAGE; ++j) {
        assert(disk_read(0, page, read_start + j * HS_PAGE / SECTOR, HS_PAGE / SECTOR) == RES_OK);
        assert(!memcmp(page, expected + j * HS_PAGE, sizeof page));
    }
    assert(reads - before_reads == 2);
    // A queued write must invalidate any cached view of the same sectors.
    memcpy(block, expected + 2 * HS_PAGE, sizeof block);
    block[0] ^= 0x80;
    const u32 changed = read_start + 2 * HS_PAGE / SECTOR;
    assert(disk_write(0, block, changed, 1) == RES_OK);
    assert(disk_read(0, page, changed, 1) == RES_OK && !memcmp(page, block, sizeof block));
    assert(disk_write(0, expected + 2 * HS_PAGE, changed, 1) == RES_OK);
    assert(disk_ioctl(0, CTRL_SYNC, NULL) == RES_OK);
    // A chain of 4 KiB FatFs writes generates one 64 KiB bulk command.
    const u32 tail = volume - HS_OUT_BYTES / SECTOR;
    u8 window[HS_OUT_BYTES];
    assert(disk_read(0, window, tail, HS_OUT_BYTES / SECTOR) == RES_OK);
    unsigned before = writes;
    for (unsigned j = 0; j < HS_OUT_BYTES / HS_PAGE; ++j)
        assert(disk_write(0, window + j * HS_PAGE, tail + j * HS_PAGE / SECTOR, HS_PAGE / SECTOR) == RES_OK);
    assert(writes == before + 1);
    // An overlapping read flushes pending sectors. A disjoint read need not.
    assert(disk_write(0, window, tail, 1) == RES_OK && writes == before + 1);
    assert(disk_read(0, block, 0, 1) == RES_OK && writes == before + 1);
    assert(disk_read(0, block, tail, 1) == RES_OK && writes == before + 2);
    assert(!memcmp(block, window, sizeof block));
    const unsigned pending = syncs;
    assert(iz_usb_preparation_commit() && syncs == pending + 1);
    // A failed deferred write makes the commit and later writes fail.
    assert(disk_write(0,window,tail,1) == RES_OK);
    faults = WRITE_DISCONNECT;
    assert(disk_ioctl(0,CTRL_SYNC,NULL) == RES_ERROR);
    assert(disk_write(0,block,0,1) == RES_NOTRDY);
    faults = 0;
    assert(!iz_usb_preparation_close(&unused) && !device);
    assert(!iz_usb_preparation_open(&unused) && device);
    assert(disk_write(0, window, tail, 1) == RES_OK);
    faults = SYNC_DISCONNECT;
    assert(!iz_usb_preparation_commit() && disk_ioctl(0, CTRL_SYNC, NULL) == RES_NOTRDY);
    faults = 0;
    assert(!iz_usb_preparation_close(&unused) && !device);
    unsigned previous_writes = writes;
    assert(!iz_usb_source_open(&unused));
    u8 verified[8192];
    assert(!unused.read(unused.ctx,"/Games/Switch1/Prepared/payload.bin",sizeof verified,0,verified,sizeof verified));
    assert(!memcmp(data,verified,sizeof data) && writes == previous_writes);
    assert(!iz_usb_source_close(&unused));
    assert(!fclose(image));
}

static void check_fragmented(IzExternalSource *source) {
    const size_t bytes = STRIPE * STRIPES;
    static u8 dest[STRIPE * 2 + 777];
    FIL f;
    assert(f_open(&f, fragmented, FA_READ) == FR_OK);
    bool exfat = f.obj.fs->fs_type == FS_EXFAT;
    LBA_t volume;
    assert(disk_ioctl(0, GET_SECTOR_COUNT, &volume) == RES_OK);
    bad_cluster = f.obj.sclust;
    u32 first_link = blocks - volume + f.obj.fs->fatbase + 4 * bad_cluster / SECTOR;
    assert(f_close(&f) == FR_OK);
    char volume_label[96];
    unsigned probes = reads;
    iz_usb_volume_label(volume_label, sizeof volume_label);
    assert(strstr(volume_label, exfat ? "exFAT" : "FAT32") && strstr(volume_label,"64.0 MiB"));
    assert(reads == probes && !strstr(volume_label, "fragments"));
    // A small probe should not walk the whole chain.
    unsigned before = reads;
    assert(!source->read(source->ctx, fragmented, bytes, 0, dest, 37));
    assert(reads - before < 10);
    const size_t positions[] = {STRIPE * 17 - 129, STRIPE - 9, bytes - sizeof dest, 512, 0};
    for (unsigned k = 0; k < sizeof positions / sizeof positions[0]; ++k) {
        size_t pos = positions[k];
        before = reads;
        assert(!source->read(source->ctx, fragmented, bytes, pos, dest, sizeof dest));
        for (unsigned i = 0; i < sizeof dest; ++i) assert(dest[i] == stripe_pattern(pos + i));
        if (k && exfat) assert(reads - before <= 20); // One 16 KiB command per block plus edges.
    }
    probes = reads;
    iz_usb_volume_label(volume_label, sizeof volume_label);
    assert(reads == probes && (strstr(volume_label, "24 fragments") != NULL) == exfat);
    memset(dest, 0xa5, sizeof dest);
    unplug_after_first_sector = dest;
    assert(source->read(source->ctx, fragmented, bytes, 0, dest, sizeof dest) == EIO);
    assert(!unplug_after_first_sector && faults == UNPLUG && dest[sizeof dest-1] == 0xa5);
    assert(!iz_usb_source_close(source));
    faults = 0;
    assert(!iz_usb_source_open(source));
    iz_usb_volume_label(volume_label, sizeof volume_label);
    assert(!strstr(volume_label, "fragments"));
    assert(!source->read(source->ctx, fragmented, bytes, bytes - 1, dest, 1));
    assert(dest[0] == stripe_pattern(bytes - 1) && !writes);
    if (!exfat) return;

    // Corrupt only the simulated USB response. Never change the disk image.
    const u32 cases[] = {bad_cluster, 0xffffffffu, 0xfffffff7u};
    for (unsigned n = 0; n < sizeof cases / sizeof cases[0]; ++n) {
        assert(!iz_usb_source_close(source));
        bad_sector = first_link;
        replacement = cases[n]; // Loop, premature end, bad cluster.
        assert(!iz_usb_source_open(source));
        before = reads;
        assert(source->read(source->ctx, fragmented, bytes, 0, dest, sizeof dest) == EIO);
        assert(reads - before < 10);
        bad_sector = 0;
    }
    assert(!iz_usb_source_close(source));
    assert(!iz_usb_source_open(source));
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "write")) {
        check_writes(argv[2]);
        return 0;
    }
    assert(argc == 2 && (image = fopen(argv[1], "rb")));
    assert(!fseek(image, 0, SEEK_END));
    blocks = ftell(image) / SECTOR;
    IzExternalSource source = {0}, other = {0};
    assert(iz_usb_watch_drive(true)==0 && !attaches && watch_reads==1);
    assert(iz_usb_watch_drive(false)==1 && !attaches && watch_reads==2);
    iz_usb_watch_close();
    assert(!held && iz_usb_watch_drive(false)==-1 && watch_reads==2);
    assert(iz_usb_watch_drive(true)==0 && held);
    faults = NO_SERVICE;
    assert(iz_usb_source_open(&source) == ENOTSUP && !held);
    faults = NO_DRIVE;
    assert(iz_usb_source_open(&source) == ENODEV);
    faults = 0;
    unsigned raw_files = 0;
    assert(!iz_usb_list_directory("/Folder-Ω;#=1", raw_entry, NULL, &raw_files));
    assert(raw_files == 1 && !held);
    assert(iz_usb_list_directory("/../Games", raw_entry, NULL, &raw_files) == EINVAL);
    assert(iz_usb_list_directory("/missing", raw_entry, NULL, &raw_files) == ENOENT && !held);
    assert(iz_usb_list_directory("/", cancel, NULL, NULL) == ECANCELED && !held);
    faults = REFUSE_ONCE;
    assert(!iz_usb_source_open(&source) && attempts >= 2);
    faults = 0;
    assert(iz_usb_source_open(&other) == EBUSY);
    Probe p = {&source, 0, 0};
    assert(!source.list(source.ctx, "/", check_dir, &p) && p.dirs == 1 && p.files == 1);
    unsigned visible[2] = {0}, invalid = 0;
    assert(!iz_external_scan(&source, NULL, found, found_file, visible, &invalid));
    assert(!invalid && visible[0] == 2 && visible[1] == 1);
    IzExternalGame regular = {0}, multipart = {0};
    uint8_t sample[32], other_sample[32];
    assert(!iz_external_game_at(&source, "/Prepared", &regular) && !regular.parts);
    assert(!iz_external_game_at(&source, "/Split", &multipart) && multipart.parts==2);
    assert(!iz_external_sample(&source, &regular, false, sample));
    assert(!iz_external_sample(&source, &multipart, false, other_sample) && !memcmp(sample, other_sample, 32));
    assert(source.list(source.ctx, "", cancel, NULL) == ECANCELED);
    assert(source.list(source.ctx, "/", reopen, &source) == ENODEV);
    assert(source.list(source.ctx, "../Games", cancel, NULL) == EINVAL);
    assert(source.list(source.ctx, "0:/Games", cancel, NULL) == EINVAL);
    assert(source.list(source.ctx, "Games//bad", cancel, NULL) == EINVAL);
    assert(source.list(source.ctx, "/missing", cancel, NULL) == ENOENT);
    unsigned char out = 0;
    assert(!source.read(source.ctx, file, FILE_BYTES, FILE_BYTES, NULL, 0));
    assert(source.read(source.ctx, file, FILE_BYTES-1, 0, &out, 1) == EIO);
    assert(source.read(source.ctx, file, FILE_BYTES, FILE_BYTES, &out, 1) == EINVAL);
    assert(source.read(source.ctx, file, FILE_BYTES, UINT64_MAX, &out, 1) == EINVAL);
    assert(source.read(source.ctx, "/missing", 1, 0, &out, 1) == ENOENT);
    assert(disk_write(0, &out, 0, 1) == RES_WRPRT);
    check_fragmented(&source);
    IzExternalSource stale = source;
    iz_usb_source_close(&source);
    for (unsigned err = SHORT_READ; err <= BAD_RESIDUE; ++err) {
        faults = err;
        assert(iz_usb_source_open(&source) == EIO);
        faults = 0;
        assert(!iz_usb_source_open(&source));
        assert(stale.read(stale.ctx, file, FILE_BYTES, 0, &out, 1) == ENODEV);
        IzExternalSource stale_copy = stale;
        iz_usb_source_close(&stale_copy);
        faults = err;
        assert(source.read(source.ctx, file, FILE_BYTES, 32, &out, 1) != 0);
        iz_usb_source_close(&source);
    }
    faults = 0;
    assert(!iz_usb_source_open(&source));
    assert(!source.read(source.ctx, file, FILE_BYTES, FILE_BYTES - 1, &out, 1) && out == pattern(FILE_BYTES-1));
    iz_usb_source_close(&source);
    Back back = {.limit=2};
    assert(iz_usb_source_open_cancellable(&source, back_after_commands, &back) == ECANCELED);
    assert(!held && !source.ctx);
    back = (Back){.limit=UINT32_MAX};
    assert(!iz_usb_source_open_cancellable(&source, back_after_commands, &back));
    u8 all[FILE_BYTES];
    back.limit = back.checks + 2;
    assert(source.read(source.ctx, file, FILE_BYTES, 0, all, sizeof all) == ECANCELED);
    assert(back.checks == back.limit + 1);
    iz_usb_source_close(&source);
    assert(!held && !usbms_cancel_observed());
    assert(!iz_usb_source_open(&source));
    memset(all, 0xa5, sizeof all);
    unplug_after_first_sector = all;
    assert(source.read(source.ctx, file, FILE_BYTES, 0, all, sizeof all) == EIO);
    assert(!unplug_after_first_sector && faults == UNPLUG && all[FILE_BYTES-1] == 0xa5);
    assert(!iz_usb_source_close(&source) && !held);
    faults = 0;
    assert(!iz_usb_source_open(&source));
    memset(all, 0xa5, sizeof all);
    assert(!source.read(source.ctx, file, FILE_BYTES, 0, all, sizeof all));
    for (unsigned i = 0; i < sizeof all; ++i) assert(all[i] == pattern(i));
    needs_restart = true; // Mock a teardown without the final controller report.
    assert(iz_usb_source_close(&source) == ENOTRECOVERABLE);
    const unsigned previous_attaches = attaches;
    assert(iz_usb_source_open(&source) == ENOTRECOVERABLE);
    assert(attaches == previous_attaches && !held);

    assert(!fclose(image));
}
#endif
