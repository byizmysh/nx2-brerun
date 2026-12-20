"""Exercise the generated add-on IPC handler with host-created requests."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-addons-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    rom = (work / "runtime/rom.c").read_text()
    def function(signature):
        start = rom.index(signature)
        return rom[start:rom.index("\n}", start) + 2] + "\n"
    code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
static struct { int ok; u32 index; } images[4];
static unsigned image_count;
static bool disabled;
static u32 buf_mode;
static bool iz_rom_addons_disabled(void) { return disabled; }
#define nx2_log(...) ((void)0)
'''
    code += '\n'.join(line for line in rom.splitlines() if line.startswith(('static u32 rd32(', 'static void wr32('))) + '\n'
    for signature in ('static const u8 *data_bounds(', 'static const u8 *data_of(', 'static void answer(', 'int nx2_aoc_ipc('):
        code += function(signature)
    svc = (work / "runtime/svc.c").read_text()
    assert "iz_addon_service(who) && nx2_aoc_ipc(m)" in svc
    start = svc.index("static int iz_addon_service(")
    code += svc[start:svc.index("\n}", start)+2] + "\n"
    code += r'''
static u8 buffer[16]; // Non-PIE: this address fits the platform's buffer descriptor.
static void request(u8 *m, bool domain, u32 command, u32 from, u32 want, u32 capacity) {
    memset(m, 0, 256);
    memset(buffer, 0xcc, sizeof buffer);
    wr32(m, 4 | (1u << 24));
    wr32(m + 4, 20);
    const u64 address = (u64)buffer;
    assert(!(address >> 39));
    wr32(m + 8, capacity);
    wr32(m + 12, (u32)address);
    wr32(m + 16, (u32)((address >> 32 & 15) << 28 | (address >> 36 & 7) << 2));
    u8 *q = m + 32;
    if (domain) { q[0] = 1; q += 16; }
    wr32(q, 0x49434653);
    wr32(q + 8, command);
    wr32(q + 16, from);
    wr32(q + 20, want);
}
static u32 reply(const u8 *m, bool domain) {
    const u8 *q = m + (domain ? 32 : 16);
    assert(rd32(q) == 0x4f434653 && !rd32(q + 8));
    return rd32(q + 16);
}
int main(void) {
    assert(iz_addon_service("aoc:u") && iz_addon_service("aoc:a"));
    assert(!iz_addon_service("aoc:u.100") && !iz_addon_service("aoc:u.101"));
    assert(!iz_addon_service("aoc:u.100.2") && !iz_addon_service("") && !iz_addon_service("aoc"));
    u8 m[256], before[256];
    for (unsigned d = 0; d < 2; ++d) {
        const bool domain = d;
        for (image_count = 0; image_count <= 4; ++image_count) {
            images[0].ok = true;
            for (unsigned i = 1; i < 4; ++i) images[i].index = i * 7;
            for (unsigned off = 0; off < 2; ++off) {
                disabled = off;
                const u32 expected = off || !image_count ? 0 : image_count - 1;
                request(m, domain, 2, 0, 0, 0);
                assert(nx2_aoc_ipc(m) && reply(m, domain) == expected);
                request(m, domain, 3, 0, 100, sizeof buffer);
                assert(nx2_aoc_ipc(m) && reply(m, domain) == expected);
                for (u32 i = 0; i < expected; ++i) assert(rd32(buffer + i * 4) == (i + 1) * 7);
                for (u32 i = expected * 4; i < sizeof buffer; ++i) assert(buffer[i] == 0xcc);
                request(m, domain, 3, 1, 100, 4);
                const u32 clipped = expected > 1 ? 1 : 0;
                assert(nx2_aoc_ipc(m) && reply(m, domain) == clipped);
                if (clipped) assert(rd32(buffer) == 14);
                request(m, domain, 3, UINT32_MAX, UINT32_MAX, sizeof buffer);
                assert(nx2_aoc_ipc(m) && !reply(m, domain));
                request(m, domain, 3, 0, 1, 3);
                assert(nx2_aoc_ipc(m) && !reply(m, domain) && buffer[0] == 0xcc);
                request(m, domain, 999, 0, 0, 0);
                memcpy(before, m, sizeof m);
                assert(!nx2_aoc_ipc(m) && !memcmp(before, m, sizeof m));
            }
        }
        image_count = 0; images[0].ok = false; disabled = false;
        request(m, domain, 2, 0, 0, 0);
        memcpy(before, m, sizeof m);
        assert(!nx2_aoc_ipc(m) && !memcmp(before, m, sizeof m));
        disabled = true;
        assert(nx2_aoc_ipc(m) && !reply(m, domain));
        request(m, domain, 2, 0, 0, 0); wr32(m, 2);
        assert(!nx2_aoc_ipc(m));
    }
    puts("Add-on IPC: absent/enabled/disabled content, both sessions, list clipping, no base, unknown command and control messages passed.");
}
'''
    (work / "check.c").write_text(code)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", work / "check.c", "-o", work / "check"], check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
