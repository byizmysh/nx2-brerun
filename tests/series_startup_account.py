"""Check automatic startup-user metadata selection with bounded reads."""
from pathlib import Path
import os
import subprocess
import tempfile
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="brerun-startup-account-") as temporary:
    work = Path(temporary)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-ffunction-sections", "-fdata-sections",
                    "tests/startup_account.c", "src/nup.c", "src/nup_lz4b.c", "-lzstd",
                    "-Wl,--gc-sections", "-o", work / "check"], cwd=repo, check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    boot = (repo / "src/boot.c").read_text()
    start = boot.index("int iz_probe_startup_account(")
    probe = boot[start:boot.index("\n}\n", start) + 2]
    (work / "loose.c").write_text(r'''
#include "game_account.h"
#include "nup_parts.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
typedef struct { NupParts parts; } SdNup;
static bool open_nup(SdNup *file, const char *path) { (void)file; (void)path; return false; }
static void close_nup(SdNup *file) { (void)file; }
''' + probe + r'''
int main(int argc, char **argv) {
    assert(argc == 3);
    assert(iz_probe_startup_account(argv[1]) == atoi(argv[2]));
}
''')
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", "-Isrc", "-ffunction-sections", "-fdata-sections",
                    work / "loose.c", "src/nup.c", "src/nup_parts.c", "src/nup_lz4b.c", "-lzstd",
                    "-Wl,--gc-sections", "-o", work / "loose"], cwd=repo, check=True)
    folder = work / "prepared"
    folder.mkdir()
    control = folder / "control.nacp"
    def run(expected):
        subprocess.run([work / "loose", folder, str(expected)], check=True,
                       env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
    run(-1)
    for mode in (0, 1, 2, 255):
        data = bytearray(0x4000)
        data[0x3025] = mode
        control.write_bytes(data)
        run(mode if mode < 3 else -1)
        assert control.read_bytes() == data
    for length in (0x3026, 0x4001):
        control.write_bytes(bytes(length))
        run(-1)
    control.unlink()
    original = work / "external.nacp"
    original.write_bytes(bytes(0x4000))
    control.symlink_to(original)
    run(-1)
    assert original.read_bytes() == bytes(0x4000)
    print("Prepared-game policy: all modes, missing/short/oversized control and symlink rejection passed.")
