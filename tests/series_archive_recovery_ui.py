"""Verify that the archive retry uses the reported folder only after confirmation."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
session = (root / "src/layered/session.c").read_text()
unpack = session.split("void iz_layered_begin_unpack(", 1)[1].split("static bool update_copy_estimate", 1)[0]
input_code = (root / "src/layered/input.inc").read_text()
assert "if (result == IZ_LFS_ARCHIVE_RECOVERY) iz_layered_show(l, IZ_LFS_ARCHIVE_RECOVERY);" in input_code
confirmation = input_code.split("case IZ_LFS_ARCHIVE_RECOVERY:", 1)[1].split("case ", 1)[0]
assert "if (accept)" in confirmation and "iz_layered_begin_unpack(l, self);" in confirmation

source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define IZ_SHARED_DATA "sdmc:/nx2"
#define GAME_ROOT IZ_SHARED_DATA "/games"
enum { IZ_LFS_EXTRACT, IZ_LFS_EXTRACTING, IZ_LFS_ARCHIVE_RECOVERY, IZ_LFS_MESSAGE, IZ_LFS_SETTINGS };
typedef struct { int unused; } IzCopyEstimate;
typedef struct { char error[384], recovery[512], stage[128]; } IzLayeredProgress;
typedef struct {
    bool cancel_unpack, nsz, replace_confirmed, replace_previous;
    unsigned screen;
    uint64_t id, archive_title;
    char data[256], path[512], keys[512], folder[256], message[640], archive_unfinished[512];
    IzLayeredProgress extraction;
    IzCopyEstimate copy_estimate;
} IzLayeredSession;
static unsigned starts, continues;
static const char expected[] = GAME_ROOT "/.unpacking-archive-fixture";
static bool ready_folder(const char *path) { return path[0] != 0; }
static void iz_layered_show(IzLayeredSession *l, unsigned screen) { l->screen = screen; }
static void iz_layered_log_step(const IzLayeredSession *l, const char *app, const char *step, const char *message) {
    (void)l; (void)app; (void)step; (void)message;
}
static bool iz_layered_unpack(const char *source, const char *destination, const char *keys, uint64_t title,
                             char *error, size_t cap) {
    assert(!strcmp(source, "sdmc:/Games/example.nsp") && keys[0] && title == 0x10000);
    assert(!strcmp(destination, GAME_ROOT "/0000000000010000") && error && cap);
    ++starts;
    return true;
}
static bool iz_layered_recover_archive(const char *source, const char *destination, const char *keys, uint64_t title,
                                      const char *confirmed, char *error, size_t cap) {
    assert(!strcmp(confirmed, expected));
    ++continues;
    return iz_layered_unpack(source, destination, keys, title, error, cap);
}
static void read_extraction(IzLayeredSession *l, const char *app) { (void)l; (void)app; }
static void iz_layered_preview(IzLayeredSession *l) { (void)l; }
''' + "void iz_layered_begin_unpack(" + unpack + r'''
int main(void) {
    IzLayeredSession l = {.screen = IZ_LFS_EXTRACT, .id = 0x10000, .archive_title = 0x10000,
        .path = "sdmc:/Games/example.nsp", .keys = "sdmc:/switch/prod.keys", .data = "sdmc:/nx2/game"};
    iz_layered_begin_unpack(&l, "self");
    assert(starts == 1 && !continues && l.screen == IZ_LFS_EXTRACTING);
    strcpy(l.extraction.recovery, expected);
    strcpy(l.extraction.error, "This archive has an unfinished preparation.");
    finish_unpack(&l, "self");
    assert(starts == 1 && !continues && l.screen == IZ_LFS_ARCHIVE_RECOVERY);
    assert(!strcmp(l.archive_unfinished, expected));
    iz_layered_begin_unpack(&l, "self");
    assert(starts == 2 && continues == 1 && l.screen == IZ_LFS_EXTRACTING);
    puts("Archive preparation requests explicit confirmation and retains the exact reported path.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-archive-recovery-ui-") as directory:
    temp = Path(directory)
    script = temp / "test.c"
    script.write_text(source)
    runner = temp / "runner"
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", str(script), "-o", str(runner)], check=True)
    subprocess.run([str(runner)], check=True)
