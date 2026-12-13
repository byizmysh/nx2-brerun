"""Exercise the actual BreRun publisher and its bounded reader on a host SD fixture."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROGRAM = r'''
#include "shortcut_catalog.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CATALOG IZ_SHORTCUT_ROOT "/shortcuts/v1/catalog.brc"

int main(void) {
    IzShortcuts out, input;
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_MISSING);
    assert(!iz_shortcut_id("a") && !iz_shortcut_id("../games/abcdef"));
    assert(!mkdir(IZ_SHORTCUT_ROOT, 0700));
    IzShortcut game = {.id = "0123456789abcdef0123456789abcdef",
        .title = "Game", .version = "1.2", .confirmed = "1.0.0-6",
        .title_id = "0400123456789000", .revision = "abcdef0123456789abcdef0123456789",
        .available = 1, .platform = 2};
    unsigned char rgba[IZ_SHORTCUT_ICON_BYTES];
    memset(rgba, 0x7f, sizeof rgba);
    assert(iz_shortcut_icon(&game, rgba));
    assert(iz_shortcut_icon(&game, rgba));
    unsigned char display[IZ_SHORTCUT_ICON_BYTES];
    assert(iz_shortcut_read_icon(&game, display) && !memcmp(display, rgba, sizeof rgba));
    char image[256];
    snprintf(image, sizeof image, IZ_SHORTCUT_ROOT "/shortcuts/v1/icons/%s-%s.rgba",game.id,game.icon);
    FILE *art = fopen(image,"rb+");
    assert(art && fputc(0,art)==0 && !fclose(art));
    assert(!iz_shortcut_read_icon(&game,display));
    assert(!truncate(image,12) && !iz_shortcut_read_icon(&game,display));
    assert(!unlink(image) && !iz_shortcut_read_icon(&game,display));
    assert(iz_shortcut_icon(&game,rgba));
    out = (IzShortcuts){.count = 1, .entries = {game}};
    assert(iz_shortcuts_publish(&out, "1.0.0-6"));
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_READY);
    assert(input.count == 1 && input.generation == 1);
    assert(!memcmp(iz_shortcut_find(&input, game.id), &game, sizeof game));
    assert(!iz_shortcut_find(&input, "00000000000000000000000000000000"));

    out.entries[1] = game;
    out.count = 2;
    assert(!iz_shortcuts_publish(&out, "1.0.0-6"));
    out.count = 1;
    strcpy(out.entries[0].icon, "../look");
    assert(!iz_shortcuts_publish(&out, "1.0.0-6"));
    out.entries[0] = game;
    out.entries[0].available = 0;
    assert(iz_shortcuts_publish(&out, "1.0.0-7"));
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_READY && input.generation == 2);
    assert(!input.entries[0].available && !strcmp(input.provider, "1.0.0-7"));

    assert(!rename(CATALOG, CATALOG ".tmp"));
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_READY && input.generation == 1);
    assert(!rename(CATALOG ".tmp", CATALOG));
    FILE *f = fopen(CATALOG, "ab");
    assert(f && fputc(0, f) == 0 && !fclose(f));
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_INVALID && !input.count);
    assert(!unlink(CATALOG));
    assert(!symlink(CATALOG ".previous", CATALOG));
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_INVALID);
    assert(!iz_shortcuts_publish(&out, "1.0.0-6"));
    puts("Shortcut publisher: validation, icons, versions and interrupted replacement passed.");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-shortcut-test-") as directory:
    work = Path(directory)
    source = work / "test.c"
    source.write_text(PROGRAM)
    binary = work / "test"
    subprocess.run(
        ["cc", "-D_POSIX_C_SOURCE=200809L", '-DIZ_SHORTCUT_ROOT="sd"', "-std=c11",
         "-Wall", "-Wextra", "-Werror", "-fno-omit-frame-pointer", "-no-pie",
         "-fsanitize=address,undefined", "-I", str(ROOT / "src"), str(source),
         str(ROOT / "src/shortcut_catalog.c"), "-o", str(binary)], check=True)
    subprocess.run([binary], cwd=work, check=True, env={
        **os.environ, "ASAN_OPTIONS": "halt_on_error=1", "UBSAN_OPTIONS": "halt_on_error=1"})
