"""Exercise the explicit NRO menu return on stock kaiHEN and IZ2S DualBoot."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define IZ_NUP_VERSION "test"
#define R_SUCCEEDED(value) ((value) == 0)
typedef unsigned Result;
static bool supported = true;
static unsigned calls;
static Result next_result;
static const char *selected;
static bool envHasNextLoad(void) { return supported; }
static Result envSetNextLoad(const char *path, const char *args) {
    assert(!strcmp(path, args));
    selected = path;
    ++calls;
    return next_result;
}
static bool iz_app_data_path(const char *self, const char *leaf, char *out, size_t size) {
    (void)self;
    return snprintf(out, size, "%s", leaf) == (int)strlen(leaf);
}
#include "launcher_return.inc"

static void put(const char *path, const void *bytes, size_t size) {
    FILE *file = fopen(path, "wb");
    assert(file && fwrite(bytes, 1, size, file) == size && !fclose(file));
}
static void record(const char *program, const char *result) {
    char text[256];
    const int size = snprintf(text, sizeof text, "program: %s\nresult: %s\n", program, result);
    assert(size > 0 && size < (int)sizeof text);
    put("sdmc:/kaihen/nro-cleanup.txt", text, size);
}
static void expect_log(const char *line) {
    FILE *file = fopen("launcher-return.txt", "rb");
    char buf[512] = {0};
    assert(file && fread(buf, 1, sizeof buf - 1, file) && !fclose(file));
    assert(strstr(buf, line));
}
int main(void) {
    assert(!mkdir("sdmc:", 0700) && !mkdir("sdmc:/kaihen", 0700));
    assert(!mkdir("sdmc:/iz2s", 0700) && !mkdir("sdmc:/iz2s/assets", 0700));
    assert(!mkdir("sdmc:/iz2s/backup", 0700));
    static const char themed[] = "sdmc:/iz2s/iz2s.nro", stock[] = "sdmc:/iz2s/backup/hbmenu.nro";
    unsigned char nro[128] = {0};
    memcpy(nro + 16, "NRO0", 4);
    nro[24] = sizeof nro;
    put(themed, nro, sizeof nro);
    put(stock, nro, sizeof nro);

    assert(!launcher_return_target());
    record("sdmc:/hbmenu.nro", "clean");
    assert(!launcher_return_target());
    record("sdmc:/switch/foreign/foreign.nro", "clean");
    assert(!launcher_return_target());
    record(stock, "not loaded (0x1234)");
    assert(!launcher_return_target());
    record(themed, "clean");
    assert(!launcher_return_target());

    unsigned char assets[512] = {0};
    put("sdmc:/iz2s/assets/app.iza", assets, sizeof assets);
    put("sdmc:/iz2s/assets/app.romfs", assets, 80);
    const char *captured = launcher_return_target();
    assert(captured && !strcmp(captured, themed));
    assert(launcher_is_iz2s(captured) && !launcher_is_iz2s(NULL));
    record(stock, "left resources behind");
    assert(!strcmp(launcher_return_target(), stock));
    assert(!launcher_is_iz2s(launcher_return_target()));
    assert(!launcher_is_iz2s("sdmc:/hbmenu.nro") && !launcher_is_iz2s("sdmc:/iz2s/other.nro"));
    launcher_return(NULL, captured);
    assert(calls == 1 && !strcmp(selected, themed));
    expect_log("Return: sdmc:/iz2s/iz2s.nro");
    next_result = 0x1234;
    launcher_return(NULL, launcher_return_target());
    assert(calls == 2 && !strcmp(selected, stock));
    expect_log("Return: loader default");
    expect_log("Next load result: 0x00001234");
    supported = false;
    launcher_return(NULL, launcher_return_target());
    assert(calls == 2);
    expect_log("Return: loader default");

    nro[25] = 1; // Header describes an image bigger than the file.
    put(stock, nro, sizeof nro);
    assert(!launcher_return_target());
    assert(!unlink(stock) && !symlink("../iz2s.nro", stock));
    assert(!launcher_return_target());
    puts("Launcher return: both menus, captured caller, stock default, missing files and scheduling errors passed.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-launcher-return-") as temp:
    folder = Path(temp)
    test = folder / "return.c"
    test.write_text(source)
    program = folder / "test"
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                    "-fsanitize=address,undefined", "-I", str(root / "src"),
                    str(test), "-o", str(program)], check=True)
    subprocess.run([program], cwd=folder, check=True)
