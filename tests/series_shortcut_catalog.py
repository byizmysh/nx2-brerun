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
#define PINS IZ_SHORTCUT_ROOT "/shortcuts/pins.v1"

static void check_pins(const IzShortcuts *catalog) {
    const char *old = catalog->entries[0].id;
    const char *low = "00000000000000000000000000000000";
    const char *high = "ffffffffffffffffffffffffffffffff";
    IzPinRules pins, loaded;

    // A pre-existing export means explicit pins, even for temporarily unavailable games.
    assert(iz_pins_read(&pins, catalog) == IZ_SHORTCUT_MISSING);
    assert(pins.count == 1 && iz_pin_get(&pins, old) == IZ_PIN_ALWAYS);
    assert(iz_pin_get(&pins, low) == IZ_PIN_DEFAULT && access(PINS, F_OK) != 0);
    assert(!iz_pin_set(&pins, "../game", IZ_PIN_ALWAYS));
    assert(!iz_pin_set(&pins, low, IZ_PIN_NEVER + 1));
    assert(iz_pin_set(&pins, high, IZ_PIN_NEVER));
    assert(iz_pin_set(&pins, low, IZ_PIN_ALWAYS));
    assert(iz_pin_set(&pins, old, IZ_PIN_NEVER));
    assert(pins.count == 3 && !strcmp(pins.rules[0].id, low));
    assert(!strcmp(pins.rules[1].id, old) && !strcmp(pins.rules[2].id, high));
    assert(iz_pins_write(&pins));
    IzShortcuts empty = {0};
    assert(iz_pins_read(&loaded, &empty) == IZ_SHORTCUT_READY);
    assert(loaded.count == 3 && !memcmp(loaded.rules, pins.rules, 3 * sizeof(IzPinRule)));
    assert(iz_pin_set(&pins, old, IZ_PIN_DEFAULT));
    assert(pins.count == 2 && iz_pin_get(&pins, old) == IZ_PIN_DEFAULT);
    assert(iz_pin_get(&pins, high) == IZ_PIN_NEVER);
    assert(iz_pins_write(&pins));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_READY);
    assert(loaded.count == 2 && iz_pin_get(&loaded, old) == IZ_PIN_DEFAULT);

    // A failed write keeps the current file. During replacement only .previous is valid.
    assert(!mkdir(PINS ".tmp", 0700));
    assert(!iz_pins_write(&(IzPinRules){0}) && !rmdir(PINS ".tmp"));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_READY && loaded.count == 2);
    assert(!rename(PINS, PINS ".tmp"));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_READY && loaded.count == 3);
    assert(iz_pin_get(&loaded, old) == IZ_PIN_NEVER);
    assert(!rename(PINS ".tmp", PINS));

    // A valid-looking mode flip must still fail the checksum, even with a valid backup.
    FILE *f = fopen(PINS, "rb+");
    assert(f && !fseek(f, -1, SEEK_END) && fgetc(f) == IZ_PIN_NEVER);
    assert(!fseek(f, -1, SEEK_END) && fputc(IZ_PIN_ALWAYS, f) == IZ_PIN_ALWAYS && !fclose(f));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_INVALID && !loaded.count);
    assert(!truncate(PINS, 20 + sizeof(IzPinRule)));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_INVALID && !loaded.count);
    assert(!truncate(PINS, 7));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_INVALID && !loaded.count);

    // An intentionally empty policy must not re-import the old public catalog.
    pins.count = 0;
    assert(iz_pins_write(&pins));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_READY && !loaded.count);
    for (unsigned i = IZ_PIN_RULE_LIMIT; i > 0; --i) {
        char id[IZ_SHORTCUT_ID_SIZE];
        snprintf(id, sizeof id, "%032x", i);
        assert(iz_pin_set(&pins, id, IZ_PIN_ALWAYS));
    }
    assert(pins.count == IZ_PIN_RULE_LIMIT && !iz_pin_set(&pins, high, IZ_PIN_NEVER));
    assert(iz_pin_set(&pins, pins.rules[0].id, IZ_PIN_NEVER));
    assert(iz_pins_write(&pins));
    assert(iz_pins_read(&loaded, catalog) == IZ_SHORTCUT_READY);
    assert(loaded.count == IZ_PIN_RULE_LIMIT && loaded.rules[0].mode == IZ_PIN_NEVER);
    for (size_t i = 1; i < loaded.count; ++i)
        assert(strcmp(loaded.rules[i - 1].id, loaded.rules[i].id) < 0);
    loaded.rules[1] = loaded.rules[0];
    assert(!iz_pins_write(&loaded));
    assert(iz_pin_set(&pins, pins.rules[0].id, IZ_PIN_DEFAULT));
    assert(iz_pin_set(&pins, high, IZ_PIN_NEVER) && pins.count == IZ_PIN_RULE_LIMIT);
    puts("Shortcut pins: migration, ordering, persistence, interrupted writes, corruption and limits passed.");
}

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
    assert(iz_shortcut_icon(&game,rgba) && iz_shortcut_read_icon(&game,display));
    assert(!truncate(image,12) && !iz_shortcut_read_icon(&game,display));
    assert(iz_shortcut_icon(&game,rgba) && iz_shortcut_read_icon(&game,display));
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
    check_pins(&input);
    assert(iz_shortcuts_read(&input) == IZ_SHORTCUT_READY && input.generation == 2);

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
