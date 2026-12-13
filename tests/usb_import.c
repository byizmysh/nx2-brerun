// SPDX-License-Identifier: GPL-2.0-or-later
#include "usb_import.h"
#include "virtual_romfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    const char *names[4];
    uint64_t sizes[4];
    unsigned count;
    unsigned char *data;
    uint64_t size, fail_at, copied;
    bool cancelled;
} Fixture;

static int list(void *ctx, const char *path, IzExternalVisit visit, void *user) {
    Fixture *f = ctx;
    assert(!strcmp(path,"/"));
    for (unsigned i = 0; i < f->count; ++i)
        if (!visit(f->names[i], false, f->sizes[i], user)) return ECANCELED;
    return 0;
}

static int read_file(void *ctx, const char *path, uint64_t size, uint64_t offset, void *out, size_t count) {
    Fixture *f = ctx;
    uint64_t base = 0;
    for (unsigned i = 0; i < f->count; ++i) {
        if (!strcmp(f->names[i], path + 1)) {
            if (size != f->sizes[i] || offset > size || count > size - offset) return EIO;
            assert(base + offset + count <= f->size);
            if (base + offset + count > f->fail_at) return EIO;
            memcpy(out, f->data + base + offset, count);
            return 0;
        }
        base += f->sizes[i];
    }
    return ENOENT;
}

static bool stop(void *ctx) { return ((Fixture *)ctx)->cancelled; }
static void progress(void *ctx, uint64_t copied, uint64_t total) {
    Fixture *f = ctx;
    assert(copied > f->copied && copied <= total && total == f->size);
    f->copied = copied;
}

static void check_file(const char *path, const Fixture *fixture) {
    FILE *file = fopen(path, "rb");
    assert(file);
    for (uint64_t i = 0; i < fixture->size; ++i) assert(fgetc(file) == fixture->data[i]);
    assert(fgetc(file) == EOF && !ferror(file) && !fclose(file));
}

static int import(Fixture *f, char destination[512]) {
    IzExternalSource src = {f, list, read_file};
    f->copied = 0;
    return iz_usb_import_dump(&src, "/", f->names[0], f->sizes[0], "Games", stop, progress, f, destination);
}

static int import_mod(Fixture *f, uint64_t selected_bytes) {
    IzExternalSource src = {f, list, read_file};
    f->copied = 0;
    return iz_usb_copy_mod_archive(&src, "/", f->names[0], selected_bytes, "GameData", stop, progress, f);
}

static void check_mod_import(void) {
    const char *pending = "GameData/downloads/.brerun-usb-mod-copy";
    const char *zip = "GameData/downloads/Costume.ZIP";
    const char *seven = "GameData/downloads/Texture.7z";
    assert(!mkdir("GameData", 0700));
    assert(!mkdir("GameData/downloads", 0700));
    FILE *residue = fopen(pending, "wb");
    assert(residue && fputs("interrupted copy", residue) >= 0 && !fclose(residue));
    static unsigned char payload[300 * 1024] = "PK\x03\x04";
    Fixture f = {.names = {"Costume.ZIP"}, .sizes = {sizeof payload}, .count = 1,
                 .data = payload, .size = sizeof payload, .fail_at = 280 * 1024};
    assert(iz_usb_mod_candidate(f.names[0]) && iz_usb_mod_candidate("Texture.7z"));
    assert(!iz_usb_mod_candidate(NULL) && !iz_usb_mod_candidate("../mod.zip") &&
           !iz_usb_mod_candidate("mod.zip.001") && !iz_usb_mod_candidate("mod .zip"));
    assert(import_mod(&f, f.size) == EIO && f.copied == 256 * 1024);
    assert(access(zip, F_OK) && access(pending, F_OK));
    f.fail_at = UINT64_MAX;
    assert(import_mod(&f, f.size + 1) == ESTALE && access(zip, F_OK));
    f.cancelled = true;
    assert(import_mod(&f, f.size) == ECANCELED && access(zip, F_OK));
    f.cancelled = false;
    assert(import_mod(&f, f.size) == 0 && import_mod(&f, f.size) == 0);
    check_file(zip, &f);
    payload[sizeof payload - 1] = 'X';
    assert(import_mod(&f, f.size) == EEXIST && access(pending, F_OK));
    payload[sizeof payload - 1] = 0;
    check_file(zip, &f);
    f.names[0] = "Texture.7z";
    assert(import_mod(&f, f.size) == EBADMSG && access(seven, F_OK));
    memcpy(payload, "7z\xBC\xAF\x27\x1C", 6);
    assert(import_mod(&f, f.size) == 0);
    check_file(seven, &f);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    check_mod_import();
    unsigned char pfs[512] = "PFS0\1";
    pfs[8] = 9;
    pfs[24] = 4;
    memcpy(pfs + 40, "main.nca\0NCA0", 13);
    Fixture f = {.names = {"Game.nsp.001", "Game.nsp.002"}, .sizes = {23, sizeof pfs - 23},
                 .count = 2, .data = pfs, .size = sizeof pfs, .fail_at = UINT64_MAX};
    char destination[512];
    assert(iz_usb_dump_candidate(f.names[0]) && !iz_usb_dump_candidate(f.names[1]));
    assert(!iz_usb_dump_candidate("../Game.nsp") && !iz_usb_dump_candidate("mods.zip"));
    assert(import(&f,destination) == 0 && !strcmp(destination, "Games/Switch1/Game") && f.copied == f.size);
    check_file("Games/Switch1/Game/Game.nsp",&f);
    assert(import(&f,destination) == EEXIST && !destination[0]);
    f.names[0] = "New.nsp.001"; f.names[1] = "New.nsp.003";
    assert(import(&f,destination) == EBADMSG && access("Games/Switch1/New",F_OK));
    f.names[1] = "New.nsp.002";
    f.fail_at = 100;
    assert(import(&f,destination) == EIO && access("Games/Switch1/New",F_OK));
    f.fail_at = UINT64_MAX;
    f.cancelled = true;
    assert(import(&f,destination) == ECANCELED && access("Games/Switch1/New",F_OK));
    f.cancelled = false;
    f.data[0] = 'X';
    assert(import(&f,destination) == EBADMSG && access("Games/Switch1/New",F_OK));
    f.data[0] = 'P';
    assert(import(&f,destination) == 0);
    check_file("Games/Switch1/New/New.nsp",&f);

    // Prefixed XCI, with HEAD spanning the two USB files.
    unsigned char card[0x1300] = {0};
    memcpy(card + 0x1100, "HEAD", 4);
    card[0x1131] = 2;
    unsigned char *root = card + 0x1200;
    memcpy(root, "HFS0", 4);
    root[4] = 1; root[8] = 7; root[24] = 0x60;
    memcpy(root + 0x50, "secure", 7);
    unsigned char *secure = root + 0x57;
    memcpy(secure, "HFS0", 4);
    secure[4] = 1; secure[8] = 9; secure[24] = 4;
    memcpy(secure + 0x50, "main.nca\0NCA0", 13);
    f = (Fixture){.names = {"Card.xci.001", "Card.xci.02"}, .sizes = {0x1102, sizeof card - 0x1102},
                  .count = 2, .data = card, .size = sizeof card, .fail_at = 0x1102};
    assert(import(&f,destination) == EIO && access("Games/Switch1/Card", F_OK));
    f.fail_at = UINT64_MAX;
    f.count = 3; f.names[2] = "Card.xci.part002"; f.sizes[2] = 100;
    assert(import(&f,destination) == EBADMSG && access("Games/Switch1/Card", F_OK));
    f.count = 2;
    secure[24] = 8; // inside the physical file but outside the secure partition
    assert(import(&f,destination) == EBADMSG && access("Games/Switch1/Card", F_OK));
    secure[24] = 4;
    assert(import(&f,destination) == 0 && !strcmp(destination, "Games/Switch1/Card"));
    check_file("Games/Switch1/Card/Card.xci",&f);

    FILE *nup = fopen(argv[1], "rb");
    assert(nup && !fseek(nup,0,SEEK_END));
    const long length = ftell(nup);
    assert(length > 200 && !fseek(nup,0,SEEK_SET));
    unsigned char *data = malloc((size_t)length);
    assert(data && fread(data,1,(size_t)length,nup) == (size_t)length && !fclose(nup));
    f = (Fixture){.names = {"Native.nup.00", "Native.nup.01"}, .sizes = {123, (uint64_t)length - 123},
                  .count = 2, .data = data, .size = (uint64_t)length, .fail_at = UINT64_MAX};
    assert(import(&f,destination) == 0 && !strcmp(destination, "Games/Switch2/Native"));
    check_file("Games/Switch2/Native/Native.nup", &f);
    IzExternalSource usb = {&f, list, read_file};
    IzUsbDumpReader *reader = NULL;
    NupSource source;
    assert(!iz_usb_nup_reader_open(&usb, "/Native.nup.00", stop, &f, &reader, &source));
    assert(reader && source.size == f.size);
    Nup container;
    assert(nup_open(&container, source, NULL));
    const NupPackage *layers[NUP_PACKAGE_LIMIT];
    const size_t count = nup_layers(&container, layers);
    NupRomSet rom;
    assert(nup_rom_set_open(&rom, &container, layers, count, true, NULL));
    unsigned char rom_header[80];
    assert(virtual_romfs_read(rom.images[0], 0, rom_header, sizeof rom_header));
    const uint64_t payload = iz_le64(rom_header + 72);
    unsigned char actual[16];
    f.fail_at = 0;
    assert(!virtual_romfs_read(rom.images[0], payload, actual, sizeof actual));
    f.fail_at = UINT64_MAX;
    assert(virtual_romfs_read(rom.images[0], payload, actual, sizeof actual));
    nup_rom_set_close(&rom);
    nup_close(&container);
    iz_usb_nup_reader_close(reader);
    --f.sizes[1];
    f.names[0] = "Short.nup.00"; f.names[1] = "Short.nup.01";
    assert(import(&f,destination) == EBADMSG && access("Games/Switch2/Short",F_OK));
    free(data);
    puts("USB game and mod import: routing, integrity, corruption, disconnect, cancel, collision and retry passed.");
}
