// SPDX-License-Identifier: GPL-2.0-or-later
// Run inside an empty temporary working directory.
#include "../src/layered/native_resources.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void file(const char *path, const uint8_t *data, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(data, 1, size, f) == size && !fclose(f));
}
static void equals(const char *path, const uint8_t *data, size_t size) {
    uint8_t readback[1024];
    FILE *f = fopen(path, "rb");
    assert(f && fread(readback, 1, sizeof readback, f) == size && !ferror(f));
    assert(!memcmp(readback, data, size));
    fclose(f);
}
int main(void) {
    const uint64_t id = UINT64_C(0x0100000000010000);
    uint8_t base[0x110] = {0}, native[sizeof base], expected[sizeof base];
    memcpy(base, "META", 4);
    put32(base + 0x70, 0x80);
    put32(base + 0x74, 0x80);
    put32(base + 0x78, 0x100);
    put32(base + 0x7c, 0x10);
    memcpy(base + 0x80, "ACI0", 4);
    memcpy(base + 0x90, &id, sizeof id);
    memcpy(base + 0x100, "native-signed", 13);
    const uint8_t original[] = "original guest descriptor", foreign[] = "foreign";
    put32(base + 0x10, 32u << 20);
    memcpy(expected, base, sizeof base);
    put32(expected + 0x14, 16384);
    put32(expected + 0x1c, 8192);
    put32(expected + 0x10, 64u << 20);
    memcpy(native, base, sizeof base);
    assert(!iz_native_resource_sizes(native, sizeof native, id + 1, 16384, 8192, 64u << 20, false));
    assert(!iz_native_resource_sizes(native, sizeof native, id, 23, 45, 37, false));
    assert(!memcmp(native, base, sizeof native));
    assert(iz_native_resource_sizes(native, sizeof native, id, 16384, 8192, 64u << 20, false));
    assert(!memcmp(native, expected, sizeof native));
    assert(!iz_native_resource_sizes(native, sizeof native, id, 4096, 4096, 32u << 20, false));
    assert(!memcmp(native, expected, sizeof native));

    const char *path = "exefs/main.npdm", *backup = ".brerun-memory.original";
    IzNativeResourceEdit edit = {0};
    assert(!mkdir("exefs", 0700));
    file(path, original, sizeof original);
    assert(iz_native_resource_plan(".", native, sizeof native, &edit) && edit.mode == 1);
    assert(iz_native_resource_restore(".", &edit));
    // Power loss after the temporary file was created or the original was renamed.
    file(".brerun-memory.new", native, 11);
    assert(iz_native_resource_restore(".", &edit) && access(".brerun-memory.new", F_OK));
    assert(!rename(path, backup));
    assert(iz_native_resource_restore(".", &edit));
    equals(path, original, sizeof original);
    assert(iz_native_resource_apply(".", native, sizeof native, &edit));
    equals(path, expected, sizeof expected);
    equals(backup, original, sizeof original);
    file(path, foreign, sizeof foreign);
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, original, sizeof original);
    equals(path, foreign, sizeof foreign);
    file(path, native, sizeof native);
    assert(iz_native_resource_restore(".", &edit) && iz_native_resource_restore(".", &edit));
    equals(path, original, sizeof original);
    assert(!unlink(path));
    assert(iz_native_resource_plan(".", native, sizeof native, &edit) && edit.mode == 2);
    assert(iz_native_resource_apply(".", native, sizeof native, &edit));
    assert(iz_native_resource_restore(".", &edit) && access(path, F_OK));
    // Defaults never synthesize an NPDM or discard a file that appears mid-flight.
    assert(!iz_native_resource_plan(".", NULL, 1, &edit));
    assert(!iz_native_resource_plan(".", native, 0, &edit));
    assert(iz_native_resource_plan(".", NULL, 0, &edit) && !edit.mode);
    assert(iz_native_resource_apply(".", NULL, 0, &edit) && access(path, F_OK));
    file(path, original, sizeof original);
    assert(!iz_native_resource_apply(".", NULL, 0, &edit));
    assert(iz_native_resource_plan(".", NULL, 0, &edit) && edit.mode == IZ_NATIVE_DONOR_DEFAULTS);
    assert(!edit.replacement && iz_native_resource_restore(".", &edit));
    file(path, foreign, sizeof foreign);
    assert(!iz_native_resource_apply(".", NULL, 0, &edit));
    assert(!iz_native_resource_restore(".", &edit));
    equals(path, foreign, sizeof foreign);
    file(path, original, sizeof original);
    assert(iz_native_resource_apply(".", NULL, 0, &edit) && access(path, F_OK));
    equals(backup, original, sizeof original);
    file(path, foreign, sizeof foreign);
    assert(!iz_native_resource_restore(".", &edit));
    equals(path, foreign, sizeof foreign);
    assert(!unlink(path));
    file(".brerun-memory.new", foreign, sizeof foreign);
    assert(!iz_native_resource_restore(".", &edit));
    equals(".brerun-memory.new", foreign, sizeof foreign);
    assert(!unlink(".brerun-memory.new"));
    file(backup, foreign, sizeof foreign);
    assert(!iz_native_resource_restore(".", &edit));
    equals(backup, foreign, sizeof foreign);
    assert(!unlink(backup) && !iz_native_resource_restore(".", &edit));
    file(backup, original, sizeof original);
    assert(iz_native_resource_restore(".", &edit) && iz_native_resource_restore(".", &edit));
    equals(path, original, sizeof original);
    assert(!unlink(path));
    file(backup, foreign, sizeof foreign);
    assert(!iz_native_resource_plan(".", NULL, 0, &edit));
    assert(!iz_native_resource_plan(".", native, sizeof native, &edit));
    equals(backup, foreign, sizeof foreign);
    return 0;
}
