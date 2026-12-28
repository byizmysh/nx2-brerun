#!/usr/bin/env python3
"""Exercise the production read-only USB filesystem and SCSI layers on real images."""
import hashlib
import os
import shutil
import pathlib
import struct
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
USB = ROOT / "src/usb"
HOST = ROOT / "tests/usb_host"
FATFS = [USB / "fatfs/ff.c", USB / "fatfs/ffunicode.c"]


def run(*args, **kwargs):
    subprocess.run(args, check=True, timeout=90, env={**os.environ, "ASAN_OPTIONS": "detect_leaks=0:halt_on_error=1"}, **kwargs)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").digest()


def partitioned(target, volume, gpt):
    start = 64
    header = bytearray(start * 512)
    header[510:512] = b"\x55\xaa"
    header[450] = 0xee if gpt else 0x0c
    struct.pack_into("<II", header, 454, 1 if gpt else start, volume.stat().st_size // 512)
    if gpt:
        header[512:520] = b"EFI PART"
        struct.pack_into("<QII", header, 512 + 72, 2, 128, 128)
        header[1024:1040] = bytes.fromhex("a2a0d0ebe5b9334487c068b6b72699c7")
        struct.pack_into("<QQ", header, 1024 + 32, start, start + volume.stat().st_size // 512 - 1)
    with target.open("wb") as disk, volume.open("rb") as src:
        disk.write(header)
        shutil.copyfileobj(src, disk)


def check_report_wait(work):
    hs = (USB / "usbms_hs.c").read_text()
    report = hs[hs.index("static int reap("):hs.index("/* urbs URBs")]
    release = hs[hs.index("static void ep_release("):hs.index("void hs_detach(void) {")]
    (work / "usb_report_functions.inc").write_text(report + release)
    run("cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-fno-pie", "-no-pie",
        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", work,
        HOST / "report_wait.c", "-o", work / "report_wait")
    run(work / "report_wait")
    print("USB report waits: shared deadlines, partial cancellation, completed and outstanding buffers passed.")


def check_offer_wait(work):
    hs = (USB / "usbms_hs.c").read_text()
    function = hs[hs.index("static int wait_for_offer("):hs.index("// Opening a new client")]
    case = work / "offer.c"
    case.write_text("""#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t u64;
#define OFFER_POLL_NS 50000000ull
#define R_SUCCEEDED(rc) ((rc)==0)
static u64 ticks, ready_at, cancel_at;
static unsigned queries, g_profile[1];
static int query_offered(void) { ++queries; *g_profile=ticks>=ready_at ? 7 : 0; return *g_profile ? 0 : 1; }
static unsigned rd32(const unsigned *p) { return *p; }
static u64 armGetSystemTick(void) { return ticks; }
static u64 armTicksToNs(u64 n) { return n; }
static void svcSleepThread(u64 n) { assert(n && n<=OFFER_POLL_NS); ticks+=n; }
static bool cancelled(void) { return ticks>=cancel_at; }
""" + function + """
int main(void) {
    assert(!wait_for_offer(2000000000,0) && queries==1 && !ticks);
    ready_at=123000000; queries=0;
    assert(!wait_for_offer(2000000000,0) && ticks==150000000 && queries==4);
    ticks=queries=0; ready_at=UINT64_MAX;
    assert(wait_for_offer(123000000,0)==-2 && ticks==123000000 && queries==4);
    ticks=queries=0; cancel_at=50000000;
    assert(wait_for_offer(2000000000,cancelled)==-1 && ticks==cancel_at && queries==1);
    ticks=queries=0;
    assert(wait_for_offer(0,0)==-2 && !ticks && queries==1);
}
""")
    run("cc", "-std=c11", "-Wall", "-Wextra", "-Werror", case, "-o", work / "offer")
    run(work / "offer")
    print("USB offer wait: immediate, delayed, cancelled, absent, and zero-timeout requests passed.")


def check_events(work):
    hs = (USB / "usbms_hs.c").read_text()
    function = hs[hs.index("int hs_watch_drive(bool first)"):hs.index("int hs_attach(")]
    case = work / "events.c"
    case.write_text("""#include <assert.h>
#include <stdbool.h>
typedef unsigned u32;
static bool g_open = true, g_attached, change;
static int g_state = 1, queries, error;
static u32 g_profile[1], offered;
#define INVALID_HANDLE 0
#define R_SUCCEEDED(result) ((result)==0)
static int hs_changed(void) { bool fired = change; change=false; return fired; }
static u32 rd32(const u32 *p) { return *p; }
static int query_offered(void) { ++queries; *g_profile=error?0:offered; return error; }
""" + function + """
int main(void) {
    /* The scan has just read this drive. A fresh client initially reports
       no offer, then receives the same physical drive with a new ID. */
    g_profile[0]=7; error=1;
    assert(hs_watch_drive(true)==0);
    error=0; offered=13; change=true;
    assert(hs_watch_drive(false)==0);
    for (unsigned i=0; i<20; ++i) {
        ++offered; change=true;
        assert(hs_watch_drive(false)==0);
    }
    int previous_queries=queries;
    assert(hs_watch_drive(false)==0 && queries==previous_queries);
    /* A transient empty offer does not interrupt the list. */
    change=true; error=1; assert(hs_watch_drive(false)==0);
    error=0; assert(hs_watch_drive(false)==0);
    /* Confirm removal, then insertion, even when each has just one event. */
    error=1; change=true;
    assert(hs_watch_drive(false)==0);
    assert(hs_watch_drive(false)==0);
    assert(hs_watch_drive(false)==2);
    assert(hs_watch_drive(false)==0);
    error=0; offered=21; change=true;
    assert(hs_watch_drive(false)==0);
    assert(hs_watch_drive(false)==0);
    assert(hs_watch_drive(false)==1);
    /* Even if the scan cannot acquire the reinserted drive, rearming
       the observer must not start a self-sustaining rescan. */
    g_profile[0]=0;
    for (unsigned i=0; i<20; ++i) {
        assert(hs_watch_drive(true)==0);
        change=true;
        assert(hs_watch_drive(false)==0);
    }
    g_state=INVALID_HANDLE; assert(hs_watch_drive(true)<0);
}
""")
    run("cc", "-std=c11", "-Wall", "-Wextra", "-Werror", case, "-o", work / "events")
    run(work / "events")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        tmp = pathlib.Path(tmp)
        check_offer_wait(tmp)
        check_events(tmp)
        check_report_wait(tmp)
        cfg = (USB / "ffconf.h").read_text().replace("FF_FS_READONLY\t1", "FF_FS_READONLY\t0")
        (tmp / "writer.h").write_text(cfg)
        flags = ["-std=gnu11", "-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections", "-fno-pie", "-no-pie",
                 "-I", ROOT / "src", "-I", USB, "-I", HOST]
        run("cc", *flags, "-DCREATE_FIXTURE", "-include", tmp / "writer.h", HOST / "volume.c",
            *FATFS, "-o", tmp / "writer")
        run("cc", *flags, "-DIZ_USB_DEVICE_HOST_TEST", "-pthread", HOST / "volume.c", ROOT / "src/usb_source.c", ROOT / "src/external_source.c",
            USB / "usbms.c", ROOT / "src/nup.c", ROOT / "src/virtual_romfs.c", *FATFS, "-lzstd", "-lcrypto", "-o", tmp / "reader")
        for fmt, command in [("FAT32", ["mkfs.fat", "-F", "32"]), ("exFAT", ["mkfs.exfat"])]:
            volume = tmp / fmt
            with volume.open("wb") as file:
                file.truncate(64 * 1024 * 1024)
            run(*command, volume, stdout=subprocess.DEVNULL)
            run(tmp / "writer", volume)
            for layout in ("volume", "MBR", "GPT"):
                path = volume if layout == "volume" else tmp / layout
                if path != volume:
                    partitioned(path, volume, layout == "GPT")
                before = digest(path)
                run(tmp / "reader", path)
                assert digest(path) == before
                print(f"{fmt} {layout}: listing, fragmented reads, EOF, cancellation, SCSI errors, reconnect, SHA-256 OK")
                writable = tmp / "writable"
                shutil.copyfile(path, writable)
                run(tmp / "reader", "write", writable)
                assert digest(path) == before and digest(writable) != before
                print(f"{fmt} {layout}: protected read mount, explicit write, sync, unplug, and read-back OK")



if __name__ == "__main__":
    main()
