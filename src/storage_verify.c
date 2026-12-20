#include "storage_verify.h"
#include "switch1/romfs_inventory.h"
#include "layered/bridge.h"
#include "layered/prepared_state.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { CHUNK = 64 * 1024, PATH_CAP = 512 };
typedef struct {
    char base[PATH_CAP];
    unsigned count, next;
    enum { WHOLE, DIRECTORY, SIBLINGS } kind;
    FILE *file;
} Image;
typedef struct {
    IzKitCheck *r;
    IzStorageProgress report;
    void *context;
    unsigned char *buffers;
} Check;

static bool child(char out[PATH_CAP], const char *root, const char *leaf) {
    if (!leaf[0] || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, "/\\:\r\n\t"))
        return false;
    int n = snprintf(out, PATH_CAP, "%s/%s", root, leaf);
    return n > 0 && n < PATH_CAP;
}

static bool dir_path(const char *p) {
    struct stat s;
    return !lstat(p, &s) && S_ISDIR(s.st_mode);
}

static FILE *regular(const char *p) {
    struct stat before, after;
    if (lstat(p, &before) || !S_ISREG(before.st_mode))
        return NULL;
    int flags = O_RDONLY;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
    int fd = open(p, flags);
    if (fd < 0)
        return NULL;
    if (fstat(fd, &after) || after.st_dev != before.st_dev || after.st_ino != before.st_ino ||
        !S_ISREG(after.st_mode)) {
        close(fd);
        return NULL;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f)
        close(fd);
    return f;
}

static bool preparation_record(const char *root, const char *name, bool *exists) {
    char path[PATH_CAP];
    struct stat st;
    if (!child(path, root, name)) return false;
    if (lstat(path, &st)) {
        *exists = false;
        return errno == ENOENT;
    }
    *exists = true;
    if (!S_ISREG(st.st_mode) || st.st_size != (off_t)(sizeof(IZ_PREPARE_RECORD) - 1)) return false;
    FILE *f = regular(path);
    if (!f) return false;
    char data[sizeof IZ_PREPARE_RECORD] = {0};
    bool ok = fread(data, 1, sizeof(data) - 1, f) == sizeof(data) - 1 &&
              !memcmp(data, IZ_PREPARE_RECORD, sizeof(data) - 1) &&
              fgetc(f) == EOF && !ferror(f);
    if (fclose(f)) ok = false;
    return ok;
}

static bool advance(Check *c, size_t n) {
    c->r->checked += n;
    if (!c->report || c->report(c->context, c->r->checked))
        return true;
    strcpy(c->r->message, "Verification cancelled.");
    return false;
}

static bool same_file(Check *c, const char *a, const char *b) {
    FILE *x = regular(a), *y = regular(b);
    bool ok = x && y;
    while (ok) {
        size_t n = fread(c->buffers, 1, CHUNK, x);
        size_t m = fread(c->buffers + CHUNK, 1, CHUNK, y);
        ok = !ferror(x) && !ferror(y) && n == m && !memcmp(c->buffers, c->buffers + CHUNK, n) && advance(c, n);
        if (n < CHUNK)
            break;
    }
    if (x && fclose(x))
        ok = false;
    if (y && fclose(y))
        ok = false;
    return ok;
}

// Preparation copies the first control record. Legacy copies may contain the full file.
static bool same_control(Check *c, const char *source, const char *target) {
    struct stat s;
    if (lstat(target,&s) || !S_ISREG(s.st_mode)) return false;
    if (s.st_size != 0x4000) return same_file(c,source,target);
    FILE *a=regular(source), *b=regular(target);
    bool ok=a && b && fread(c->buffers,1,0x4000,a)==0x4000 && !ferror(a) &&
            fread(c->buffers+CHUNK,1,0x4000,b)==0x4000 && fgetc(b)==EOF && !ferror(b) &&
            !memcmp(c->buffers,c->buffers+CHUNK,0x4000) && advance(c,0x4000);
    if (a && fclose(a)) ok=false;
    if (b && fclose(b)) ok=false;
    return ok;
}

static bool dot(const char *name) { return !strcmp(name, ".") || !strcmp(name, ".."); }

static const char *const modules[] = {"rtld",    "main",    "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4",
                                      "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk"};

static bool matching_stub(const char *name, const char *source, const char *target) {
    for (size_t i = 0; i < sizeof modules / sizeof modules[0]; ++i) {
        char stub[24], original[PATH_CAP];
        snprintf(stub, sizeof stub, "%s.stub", modules[i]);
        if (strcmp(stub, name))
            continue;
        struct stat st;
        return child(original, source, modules[i]) && lstat(original, &st) && errno == ENOENT && !lstat(target, &st) &&
               S_ISREG(st.st_mode) && !st.st_size;
    }
    return false;
}

static bool same_modules(Check *c, const char *imported, const char *prepared) {
    char src[PATH_CAP], dst[PATH_CAP];
    if (!child(src, imported, "exefs") || !child(dst, prepared, "exefs") || !dir_path(src) || !dir_path(dst))
        return false;
    bool main = false, npdm = false;
    for (int pass = 0; pass < 2; ++pass) {
        DIR *d = opendir(pass ? dst : src);
        if (!d)
            return false;
        bool ok = true;
        while (ok) {
            errno = 0;
            struct dirent *e = readdir(d);
            if (!e) {
                ok = errno == 0;
                break;
            }
            if (dot(e->d_name))
                continue;
            char a[PATH_CAP], b[PATH_CAP];
            struct stat st;
            ok = child(a, src, e->d_name) && child(b, dst, e->d_name);
            if (!ok)
                break;
            if (pass) {
                if (lstat(a, &st))
                    ok = errno == ENOENT && matching_stub(e->d_name, src, b);
                else
                    ok = S_ISREG(st.st_mode);
            } else {
                if (e->d_name[0] == '.') {
                    ok = false;
                    break;
                }
                ok = same_file(c, a, b);
                main |= !strcmp(e->d_name, "main");
                npdm |= !strcmp(e->d_name, "main.npdm");
            }
        }
        if (closedir(d) || !ok)
            return false;
    }
    for (size_t i = 0; i < sizeof modules / sizeof modules[0]; ++i) {
        char p[PATH_CAP], stub[24];
        struct stat st;
        if (!child(p, src, modules[i]))
            return false;
        if (!lstat(p, &st))
            continue;
        if (errno != ENOENT)
            return false;
        snprintf(stub, sizeof stub, "%s.stub", modules[i]);
        if (!child(p, dst, stub) || !matching_stub(stub, src, p))
            return false;
    }
    return main && npdm;
}

static bool read_info(const char *file, uint64_t title, bool *borrowed, uint64_t *image_size) {
    FILE *f = regular(file);
    if (!f)
        return false;
    char text[385] = {0}, head[40];
    size_t n = fread(text, 1, sizeof text - 1, f);
    bool ok = !ferror(f) && n > 0 && n < sizeof text - 1 && strlen(text) == n && text[n - 1] == '\n';
    if (fclose(f) || !ok)
        return false;
    snprintf(head, sizeof head, "title_id=%016llx\n", (unsigned long long)title);
    if (strncmp(text, head, strlen(head)))
        return false;
    char *p = text + strlen(head);
    if (strncmp(p, "kind=", 5) || !p[5] || !strchr("134", p[5]) || p[6] != '\n')
        return false;
    p += 7;
    const char *keys[] = {"save=", "journal="};
    for (size_t i = 0; i < 2; ++i) {
        if (strncmp(p, keys[i], strlen(keys[i])))
            return false;
        p += strlen(keys[i]);
        size_t n = strspn(p, "0123456789");
        if (!n || n > 20 || p[n] != '\n')
            return false;
        p += n + 1;
    }
    if (!strncmp(p, "borrow_romfs=1\n", 15))
        *borrowed = true;
    else if (!strncmp(p, "borrow_romfs=0\n", 15))
        *borrowed = false;
    else
        return false;
    p += 15;
    *image_size = 0; // Older prepared copies have no recorded image size.
    if (!strncmp(p, "romfs_size=", 11)) {
        p += 11;
        size_t n = strspn(p, "0123456789");
        if (!n || n > 20 || p[n] != '\n') return false;
        errno = 0;
        char *end = NULL;
        unsigned long long parsed = strtoull(p, &end, 10);
        if (errno || end != p + n || !parsed) return false;
        *image_size = (uint64_t)parsed;
        p += n + 1;
    }
    if (strncmp(p, "title=", 6) || p[strcspn(p, "\r\n")] != '\n') return false;
    p += strcspn(p, "\r\n") + 1;
    return !*p || !strcmp(p, IZ_PREPARE_EXEFS_INVENTORY_FIELD) ||
        !strcmp(p, IZ_PREPARE_EXEFS_INVENTORY_FIELD IZ_PREPARE_EXEFS_CONTENT_FIELD);
}

static bool image_open(Image *s, const char *root, bool siblings) {
    struct stat st;
    if (!child(s->base, root, "romfs.bin"))
        return false;
    if (!br_romfs_inventory(root, s->base, &st, &s->count)) return false;
    if (s->count) {
        if (!siblings) return false;
        s->kind = SIBLINGS;
    } else if (S_ISDIR(st.st_mode)) {
        s->kind = DIRECTORY;
        if (!br_romfs_part_count(s->base, true, &s->count)) return false;
    } else {
        s->kind = WHOLE;
        s->count = 1;
        return true;
    }
    for (unsigned i = 0; i < s->count; ++i) {
        char path[PATH_CAP];
        int n = snprintf(path, sizeof path, "%s%c%02u", s->base, s->kind == DIRECTORY ? '/' : '.', i);
        if (n < 0 || (size_t)n >= sizeof path || lstat(path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0)
            return false;
    }
    return true;
}

// A newly imported image has already passed a full readback. When staging the
// very same file, check its identity and every part again. This stamp is never
// stored on disk or used by maintenance, cleanup or interrupted-work recovery.
static uint64_t stamp_bytes(uint64_t state, const void *data, size_t count) {
    const unsigned char *p = data;
    while (count--) state = (state ^ *p++) * UINT64_C(1099511628211);
    return state;
}

uint64_t iz_storage_fresh_image(const char *imported, uint64_t title, uint64_t size) {
    Image image = {0};
    if (!title || !size || !imported || !dir_path(imported) || !image_open(&image, imported, false)) return 0;
    uint64_t stamp = stamp_bytes(UINT64_C(14695981039346656037), imported, strlen(imported));
    stamp = stamp_bytes(stamp, &title, sizeof title);
    unsigned char sample[4096];
    for (unsigned i = 0; i < image.count; ++i) {
        char path[PATH_CAP];
        if (image.kind == WHOLE) strcpy(path, image.base);
        else {
            const int n = snprintf(path, sizeof path, "%s/%02u", image.base, i);
            if (n <= 0 || (size_t)n >= sizeof path) return 0;
        }
        FILE *file = regular(path);
        if (!file) return 0;
        struct stat st;
        bool ok = !fstat(fileno(file), &st) && st.st_size > 0 && (uint64_t)st.st_size <= size;
        if (ok) {
            uint64_t info[] = {i, image.kind, st.st_dev, st.st_ino, st.st_size, st.st_mtime};
            stamp = stamp_bytes(stamp, info, sizeof info);
            size -= st.st_size;
            const size_t n = (uint64_t)st.st_size < sizeof sample ? (size_t)st.st_size : sizeof sample;
            const off_t last = st.st_size - (off_t)n;
            const off_t positions[] = {0, last / 2, last};
            for (int j = 0; ok && j < (last ? 3 : 1); ++j) {
                ok = !fseeko(file, positions[j], SEEK_SET) && fread(sample, 1, n, file) == n && !ferror(file);
                if (ok) stamp = stamp_bytes(stamp, sample, n);
            }
        }
        if (fclose(file) || !ok) return 0;
    }
    return size ? 0 : stamp;
}

/* Return equally sized logical chunks even when the two layouts split files at different offsets. */
static bool image_read(Image *s, unsigned char *out, size_t *got) {
    *got = 0;
    while (*got < CHUNK && (s->file || s->next < s->count)) {
        if (!s->file) {
            char path[PATH_CAP];
            if (s->kind == WHOLE)
                strcpy(path, s->base);
            else if (snprintf(path, sizeof path, "%s%c%02u", s->base, s->kind == DIRECTORY ? '/' : '.', s->next) >=
                     (int)sizeof path)
                return false;
            s->file = regular(path);
            if (!s->file)
                return false;
            ++s->next;
        }
        *got += fread(out + *got, 1, CHUNK - *got, s->file);
        if (ferror(s->file))
            return false;
        if (feof(s->file)) {
            int rc = fclose(s->file);
            s->file = NULL;
            if (rc)
                return false;
        }
    }
    return true;
}

static bool check_images(Check *c, const char *imported, const char *prepared, bool borrowed,
                         uint64_t expected_size, uint64_t title, uint64_t fresh) {
    Image from = {0}, to = {0};
    if (!image_open(&from, imported, true))
        return false;
    if (borrowed) {
        if (from.kind == SIBLINGS)
            return false;
        char p[PATH_CAP];
        struct stat st;
        if (!child(p, prepared, "romfs.bin") || !lstat(p, &st) || errno != ENOENT)
            return false;
        if (fresh) {
            if (fresh != iz_storage_fresh_image(imported, title, expected_size)) {
                strcpy(c->r->message, "The verified RomFS changed or became unreadable. Check the SD card and retry.");
                return false;
            }
            return advance(c, 0);
        }
    } else if (!image_open(&to, prepared, false))
        return false;
    bool ok = true;
    uint64_t image_bytes = 0;
    for (;;) {
        size_t n = 0, m = 0;
        ok = image_read(&from, c->buffers, &n) &&
             (borrowed ||
              (image_read(&to, c->buffers + CHUNK, &m) && n == m && !memcmp(c->buffers, c->buffers + CHUNK, n))) &&
             (!expected_size || n <= expected_size - image_bytes) &&
             advance(c, n);
        if (ok) image_bytes += n;
        if (!ok || !n)
            break;
    }
    if (from.file && fclose(from.file))
        ok = false;
    if (to.file && fclose(to.file))
        ok = false;
    return ok && (!expected_size || image_bytes == expected_size);
}

static void verify_contents(const char *imported, const char *prepared, uint64_t title, bool staged, uint64_t fresh,
                            IzStorageProgress progress, void *context, IzKitCheck *r) {
    *r = (IzKitCheck){0};
    char info[PATH_CAP];
    uint64_t expected_image = 0;
    if (!title || !imported[0] || !prepared[0] ||
        !dir_path(imported) || !dir_path(prepared) || !child(info, prepared, "info.txt") ||
        !read_info(info, title, &r->borrowed, &expected_image)) {
        strcpy(r->message, "The selected import or its prepared metadata is unavailable or invalid.");
        return;
    }
    bool intent = false, ready = false;
    if (!preparation_record(prepared, IZ_PREPARE_INTENT_NAME, &intent) ||
        !preparation_record(prepared, IZ_PREPARE_READY_NAME, &ready) ||
        (staged ? !intent || ready : intent != ready)) {
        strcpy(r->message, "The prepared copy has an incomplete or invalid publication record.");
        return;
    }
    Check c = {r, progress, context, malloc(2 * CHUNK)};
    if (!c.buffers) {
        strcpy(r->message, "Not enough memory to verify the prepared copy.");
        return;
    }
    DIR *d = opendir(prepared);
    bool ok = d != NULL;
    while (ok) {
        errno = 0;
        struct dirent *e = readdir(d);
        if (!e) {
            ok = errno == 0;
            break;
        }
        const char *name = e->d_name;
        if (dot(name) || !strcmp(name, "info.txt") || !strcmp(name, "exefs") || !strcmp(name, "romfs.bin") ||
            !strcmp(name, IZ_PREPARE_INTENT_NAME) || !strcmp(name, IZ_PREPARE_READY_NAME) ||
            !strcmp(name, IZ_PREPARE_EXEFS_INVENTORY_NAME) || !strcmp(name, IZ_PREPARE_EXEFS_CONTENT_NAME) ||
            !strcmp(name, ".brerun-switch-intent"))
            continue;
        char a[PATH_CAP], b[PATH_CAP];
        ok = !strcmp(name, "control.nacp") && child(a, imported, name) && child(b, prepared, name) &&
             same_control(&c, a, b);
    }
    if (d && closedir(d))
        ok = false;
    if (!ok && !r->message[0])
        strcpy(r->message, "Unexpected or changed files in the prepared folder.");
    if (ok && !(ok = same_modules(&c, imported, prepared)) && !r->message[0])
        strcpy(r->message, "Prepared program files differ from the import, or contain extra files.");
    if (ok && !staged)
        ok = iz_layered_inventory_verify(prepared, r->message, sizeof r->message);
    if (ok && !(ok = check_images(&c, imported, prepared, r->borrowed, expected_image, title, fresh)) && !r->message[0])
        strcpy(r->message, "Game data is unreadable, incomplete or differs from the import.");
    free(c.buffers);
    r->verified = ok;
    if (ok)
        strcpy(r->message, r->borrowed ? "Program files match. The shared game image is readable."
                                       : "Prepared program files and game image match the import.");
}

void iz_storage_verify_kit(const char *imported, const char *prepared, uint64_t title, IzStorageProgress progress,
                           void *context, IzKitCheck *result) {
    char prefix[128];
    snprintf(prefix, sizeof prefix, IZ_SWITCH_STAGE_ROOT "/%016llx-", (unsigned long long)title);
    const size_t n = strlen(prefix);
    const bool valid = !strncmp(prepared, prefix, n) && strlen(prepared + n) == 16 &&
                       strspn(prepared + n, "0123456789abcdef") == 16;
    verify_contents(imported, valid ? prepared : "", title, false, 0, progress, context, result);
}

void iz_storage_verify_staged(const char *imported, const char *prepared, uint64_t title, uint64_t fresh,
                              IzStorageProgress progress,
                              void *context, IzKitCheck *result) {
    static const char prefix[] = IZ_SWITCH_STAGE_ROOT "/.nsz-preparing-";
    const size_t n = sizeof prefix - 1;
    const bool valid = !strncmp(prepared, prefix, n) && prepared[n] &&
                       prepared[n + strspn(prepared + n, "0123456789")] == 0;
    verify_contents(imported, valid ? prepared : "", title, true, fresh, progress, context, result);
}
