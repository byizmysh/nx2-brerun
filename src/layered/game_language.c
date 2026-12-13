#include "language.h"
#include "file_return.h"
#include "../nso.h"
#include "../nup_lz4b.h"
#include "../sd_rename.h"
#include "../settings.h"

#include <switch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SAVED_SUFFIX ".brerun-original"
#define PENDING_SUFFIX ".brerun-pending"

enum { NSO_HEADER = 0x100, LOCALE_INSTRUCTIONS = 20 };
static const char *const modules[] = {"sdk", "main"};

typedef struct {
    uint32_t file, address, size, stored;
} NsoSegment;

typedef struct {
    unsigned char *bytes;
    size_t size;
    uint32_t flags;
    NsoSegment segment[3];
} NsoFile;

/* This optional save-language override applies only to the verified base
   Odyssey executable. SDK language handling is shared across versions. */
static const unsigned char odyssey_main_hash[32] = {
    0x47, 0xac, 0x74, 0xa6, 0x62, 0x34, 0xbc, 0x1e, 0xb7, 0x17, 0xb1, 0x8e, 0x01, 0xfe, 0x7c, 0x88,
    0x0d, 0x2d, 0xd5, 0x0c, 0xf1, 0x11, 0x5f, 0xd0, 0x46, 0xf5, 0xe5, 0x87, 0x8b, 0xe5, 0xf8, 0x5f
};

static bool absent(const char *path) {
    struct stat status;
    return lstat(path, &status) != 0 && errno == ENOENT;
}

bool iz_layered_language_stage_clear(const char *exefs) {
    char path[400];
    for (size_t i = 0; i < sizeof modules / sizeof *modules; ++i) {
        snprintf(path, sizeof path, "%s/%s" SAVED_SUFFIX, exefs, modules[i]);
        if (!absent(path)) return false;
        snprintf(path, sizeof path, "%s/%s" PENDING_SUFFIX, exefs, modules[i]);
        if (!absent(path)) return false;
    }
    return true;
}

static bool read_module(const char *path, NsoFile *nso) {
    struct stat status;
    if (stat(path, &status) || !S_ISREG(status.st_mode) || status.st_size < NSO_HEADER ||
        (uint64_t)status.st_size > (uint64_t)IZ_EXEFS_MAX_MIB << 20) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    nso->size = (size_t)status.st_size;
    nso->bytes = malloc(nso->size);
    const bool read = nso->bytes && fread(nso->bytes, 1, nso->size, file) == nso->size &&
        fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!read || memcmp(nso->bytes, "NSO0", 4)) return false;
    nso->flags = iz_le32(nso->bytes + 0x0c);
    if (nso->flags & ~0x3fu) return false;
    uint64_t file_end = NSO_HEADER, mapped_end = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned char *b = nso->bytes + 0x10 + 16 * i;
        const NsoSegment seg = {iz_le32(b), iz_le32(b + 4), iz_le32(b + 8), iz_le32(nso->bytes + 0x60 + 4 * i)};
        if (seg.file < file_end || seg.address < mapped_end || !iz_span(seg.file, seg.stored, nso->size) ||
            !iz_span(seg.address, seg.size, (uint64_t)IZ_EXEFS_MAX_MIB << 20) ||
            (!(nso->flags & (1u << i)) && seg.stored < seg.size)) return false;
        nso->segment[i] = seg;
        file_end = (uint64_t)seg.file + seg.stored;
        mapped_end = (uint64_t)seg.address + seg.size;
    }
    return true;
}

static unsigned char *decode_segment(const NsoFile *nso, unsigned index) {
    const NsoSegment seg = nso->segment[index];
    if (!seg.size || !seg.stored) return NULL;
    unsigned char *bytes = malloc(seg.size);
    if (!bytes) return NULL;
    bool ok = true;
    if (nso->flags & (1u << index))
        ok = iz_lz4_decode(nso->bytes + seg.file, seg.stored, bytes, seg.size);
    else memcpy(bytes, nso->bytes + seg.file, seg.size);
    if (ok && (nso->flags & (8u << index))) {
        unsigned char digest[32];
        sha256CalculateHash(digest, bytes, seg.size);
        ok = !memcmp(digest, nso->bytes + 0xa0 + 32 * index, sizeof digest);
    }
    if (ok) return bytes;
    free(bytes);
    return NULL;
}

static unsigned char *desired_language(const NsoFile *nso, unsigned char *text, const unsigned char *ro) {
    static const char symbol[] = "_ZN2nn2oe18GetDesiredLanguageEv";
    const uint32_t strs = iz_le32(nso->bytes + 0x90), str_size = iz_le32(nso->bytes + 0x94);
    const uint32_t syms = iz_le32(nso->bytes + 0x98), sym_size = iz_le32(nso->bytes + 0x9c);
    if (sym_size % 24 || !iz_span(syms, sym_size, nso->segment[1].size) ||
        !iz_span(strs, str_size, nso->segment[1].size)) return NULL;
    const NsoSegment seg = nso->segment[0];
    for (uint32_t i = 0; i < sym_size; i += 24) {
        const unsigned char *s = ro + syms + i;
        const uint32_t name = iz_le32(s);
        const uint16_t section = (uint16_t)s[6] | (uint16_t)s[7] << 8;
        if ((s[4] & 15) != 2 || !section || section >= 0xff00 ||
            !iz_span(name, sizeof symbol, str_size) || memcmp(ro + strs + name, symbol, sizeof symbol)) continue;
        const uint64_t address = iz_le64(s + 8), size = iz_le64(s + 16);
        if (address < seg.address || (address & 3) || size < LOCALE_INSTRUCTIONS ||
            !iz_span(address - seg.address, size, seg.size)) return NULL;
        unsigned char *entry = text + (address - seg.address);
        const uint32_t first = iz_le32(entry);
        if (first == UINT32_C(0xd503245f) || first == UINT32_C(0xd50324df))
            return size >= LOCALE_INSTRUCTIONS + 4 ? entry + 4 : NULL;
        return entry;
    }
    return NULL;
}

static void set_desired_language(unsigned char *entry, uint64_t code) {
    /* MOVZ/MOVK materialize the exported eight-byte LanguageCode in x0. */
    iz_put32(entry, UINT32_C(0xd2800000) | (uint32_t)(code & 0xffff) << 5);
    for (unsigned half = 1; half < 4; ++half)
        iz_put32(entry + 4 * half, UINT32_C(0xf2800000) | half << 21 |
                 (uint32_t)((code >> (16 * half)) & 0xffff) << 5);
    iz_put32(entry + 16, UINT32_C(0xd65f03c0));
}

/* Locale strings in the known base game's read-only data. */
static uint32_t odyssey_locale(uint64_t code) {
    static const struct { char tag[9]; uint32_t address; } entries[] = {
        {"ja", 0xe99089}, {"en-US", 0xe99084}, {"en-GB", 0xe5acc5}, {"fr", 0xe74568},
        {"fr-CA", 0xe69209}, {"de", 0xe7743d}, {"it", 0xe4f89c}, {"es", 0xe6ec92},
        {"es-419", 0xe71a33}, {"nl", 0xe71a38}, {"ru", 0xe93498},
        {"zh-Hans", 0xe4cd4e}, {"zh-Hant", 0xe481b3},
    };
    for (size_t i = 0; i < sizeof entries / sizeof *entries; ++i)
        if (!memcmp(&code, entries[i].tag, sizeof code)) return entries[i].address;
    return 0;
}

static void locale_pointer(unsigned char *text, uint32_t page_at, uint32_t add_at,
                           uint32_t page_register, uint32_t address) {
    const uint32_t pages = (address >> 12) - (page_at >> 12);
    iz_put32(text + page_at, UINT32_C(0x90000000) | (pages & 3) << 29 |
             ((pages >> 2) & 0x7ffff) << 5 | page_register);  // ADRP
    iz_put32(text + add_at, UINT32_C(0x91000002) | (address & 0xfff) << 10 | page_register << 5);  // ADD X2
}

static bool matching_bytes(FILE *file, const unsigned char *expected, size_t size) {
    unsigned char chunk[8192];
    while (size) {
        const size_t n = size < sizeof chunk ? size : sizeof chunk;
        if (fread(chunk, 1, n, file) != n || memcmp(chunk, expected, n)) return false;
        size -= n;
        expected += n;
    }
    return true;
}

static bool write_module(const char *path, NsoFile *nso, const unsigned char *text, bool verify) {
    const NsoSegment seg = nso->segment[0];
    const uint64_t old_end = (uint64_t)seg.file + seg.stored;
    const size_t padding = (seg.stored - seg.size) & 15u;
    const uint64_t new_end = (uint64_t)seg.file + seg.size + padding;
    const uint64_t ro_file = nso->segment[1].file - old_end + new_end;
    const uint64_t data_file = nso->segment[2].file - old_end + new_end;
    if (data_file > UINT32_MAX) return false;
    const unsigned char zeros[16] = {0};
    /* Keep the original compressed read-only/data segments and their hashes. */
    iz_put32(nso->bytes + 0x0c, nso->flags & ~1u);
    iz_put32(nso->bytes + 0x20, (uint32_t)ro_file);
    iz_put32(nso->bytes + 0x30, (uint32_t)data_file);
    iz_put32(nso->bytes + 0x60, seg.size);
    sha256CalculateHash(nso->bytes + 0xa0, text, seg.size);

    const int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0666);
    if (fd < 0) return false;
    FILE *file = fdopen(fd, "wb");
    if (!file) {
        close(fd);
        return false;
    }
    const size_t remaining = nso->size - (size_t)old_end;
    const bool ok = fwrite(nso->bytes, 1, seg.file, file) == seg.file &&
        fwrite(text, 1, seg.size, file) == seg.size &&
        fwrite(zeros, 1, padding, file) == padding &&
        fwrite(nso->bytes + old_end, 1, remaining, file) == remaining &&
        !fflush(file) && !fsync(fd);
    if (fclose(file) || !ok) return false;
    if (!verify) return true;
    // Verify the exact staged bytes before setting aside the original SDK.
    FILE *check = fopen(path, "rb");
    if (!check) return false;
    const bool match = matching_bytes(check, nso->bytes, seg.file) &&
        matching_bytes(check, text, seg.size) && matching_bytes(check, zeros, padding) &&
        matching_bytes(check, nso->bytes + old_end, remaining) &&
        fgetc(check) == EOF && !ferror(check);
    return fclose(check) == 0 && match;
}

static bool publish_module(const char *exefs, const char *name, NsoFile *nso, const unsigned char *text, bool verify) {
    char active[400], pending[400], original[400];
    snprintf(active, sizeof active, "%s/%s", exefs, name);
    snprintf(pending, sizeof pending, "%s/%s" PENDING_SUFFIX, exefs, name);
    snprintf(original, sizeof original, "%s/%s" SAVED_SUFFIX, exefs, name);
    if (!write_module(pending, nso, text, verify) || !absent(original)) return false;
    if (verify) return iz_sd_rename_no_replace(active, original, false) &&
                       iz_sd_rename_no_replace(pending, active, false);
    return !rename(active, original) && !rename(pending, active);
}

static const char *stage_sdk(const char *exefs, uint64_t code, bool verify) {
    char path[400];
    snprintf(path, sizeof path, "%s/sdk", exefs);
    NsoFile nso = {0};
    unsigned char *text = NULL, *ro = NULL;
    const char *error = verify ? "Cannot read the game SDK." : "Cannot read a supported Switch 1 SDK.";
    if (read_module(path, &nso) && (text = decode_segment(&nso, 0)) && (ro = decode_segment(&nso, 1))) {
        unsigned char *entry = desired_language(&nso, text, ro);
        error = "The SDK does not export the supported language function.";
        if (entry) {
            set_desired_language(entry, code);
            error = publish_module(exefs, "sdk", &nso, text, verify) ? NULL :
                (verify ? "Could not write or verify the temporary SDK." : "Could not write the language-modified SDK.");
        }
    }
    free(ro);
    free(text);
    free(nso.bytes);
    return error;
}

static const char *stage_odyssey_saved_language(const char *exefs, uint64_t code, bool *staged) {
    const uint32_t locale = odyssey_locale(code);
    if (!locale) return NULL;
    char path[400];
    snprintf(path, sizeof path, "%s/main", exefs);
    NsoFile nso = {0};
    const char *error = NULL;
    if (read_module(path, &nso)) {
        unsigned char digest[32];
        sha256CalculateHash(digest, nso.bytes, nso.size);
        if (!memcmp(digest, odyssey_main_hash, sizeof digest)) {
            unsigned char *text = decode_segment(&nso, 0);
            if (text) {
                /* Both Common.bin readers pass the saved locale in x2. */
                locale_pointer(text, 0x4db914, 0x4db924, 2, locale);
                locale_pointer(text, 0x4dba44, 0x4dba64, 20, locale);
                *staged = publish_module(exefs, "main", &nso, text, false);
                free(text);
            }
            if (!*staged) error = "Could not stage the saved language for Odyssey.";
        }
    }
    free(nso.bytes);
    return error;
}

const char *iz_layered_stage_game_language(const char *exefs, uint64_t title, uint64_t code, bool verify, bool *saved_language) {
    *saved_language = false;
    const char *error = stage_sdk(exefs, code, verify);
    if (!error && title == UINT64_C(0x0100000000010000))
        error = stage_odyssey_saved_language(exefs, code, saved_language);
    return error;
}

static bool retire_language_file(const char *path, const char *claim) {
    return claim ? iz_return_retain_file(path, claim, "language") : !unlink(path) || errno == ENOENT;
}

static bool restore_game_sdk(const char *exefs, const char *claim) {
    char active[400], pending[400], original[400];
    for (size_t i = 0; i < sizeof modules / sizeof *modules; ++i) {
        const char *name = modules[i];
        if (snprintf(pending, sizeof pending, "%s/%s" PENDING_SUFFIX, exefs, name) >= (int)sizeof pending ||
            snprintf(original, sizeof original, "%s/%s" SAVED_SUFFIX, exefs, name) >= (int)sizeof original ||
            snprintf(active, sizeof active, "%s/%s", exefs, name) >= (int)sizeof active) return false;
        struct stat status;
        const bool saved = !lstat(original, &status);
        if ((saved ? !S_ISREG(status.st_mode) : errno != ENOENT) || !retire_language_file(pending, claim)) return false;
        if (!saved) continue;
        if (!retire_language_file(active, claim) ||
            !(claim ? iz_return_move_file(original, active) : iz_sd_rename_no_replace(original, active, false))) return false;
    }
    return true;
}

bool iz_layered_restore_game_sdk(const char *exefs) {
    return restore_game_sdk(exefs, NULL);
}

bool iz_layered_return_game_sdk(const char *exefs, const char *claim) {
    return restore_game_sdk(exefs, claim);
}
