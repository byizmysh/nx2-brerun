#include "storage_cleanup.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define ID UINT64_C(0x0100000000001000)
#define SRC "sdmc:/Games/example.nsz.nxbrerun/game"
#define COPY "sdmc:/nx2-brerun/native-switch/0100000000001000-0011223344556677"
#define TX COPY ".reclaim"
#define PARK TX "/copy"
#define SAVE_KAI "sdmc:/switch/nx2-brerun/nsz-0100000000001000/save-lfs-1/profile/data"
#define SAVE_IZ "sdmc:/iz2s/modules/nx2-brerun/nsz-0100000000001000/save-lfs-2.backups/old/profile/data"
static bool pinned, session, recovery;
static long fail_rename, fail_unlink, fail_sync;
int __real_rename(const char *, const char *);
int __real_unlink(const char *);
int __real_fsync(int);
static bool fail(long *count) { return *count > 0 && --*count == 0; }
int __wrap_rename(const char *a, const char *b) {
    if (fail(&fail_rename)) {
        errno = EIO;
        return -1;
    }
    return __real_rename(a, b);
}
int __wrap_unlink(const char *p) {
    if (fail(&fail_unlink)) {
        errno = EIO;
        return -1;
    }
    return __real_unlink(p);
}
int __wrap_fsync(int fd) {
    if (fail(&fail_sync)) {
        errno = ENOSPC;
        return -1;
    }
    return __real_fsync(fd);
}
bool iz_layered_switch_pinned(uint64_t id) {
    assert(id == ID);
    return pinned;
}
int lfs_in_place(void) { return session; }
int lfs_language_pending(void) { return 0; }
bool iz_return_pending(void) { return recovery; }
static bool known_source = true;
bool iz_find_prepared_import(const char *target, char imported[256]) {
    if (!known_source || strcmp(target, COPY))
        return false;
    strcpy(imported, SRC);
    return true;
}
bool iz_layered_switch_kit_location(const char *s, uint64_t id, char target[256]) {
    if (strcmp(s, SRC) || id != ID)
        return false;
    strcpy(target, COPY);
    return true;
}
static void put(const char *p, const char *s) {
    char dir[512];
    assert(strlen(p) < sizeof dir);
    strcpy(dir, p);
    for (char *q = dir; *q; q++)
        if (*q == '/') {
            *q = 0;
            assert(!mkdir(dir, 0700) || errno == EEXIST);
            *q = '/';
        }
    FILE *f = fopen(p, "wb");
    size_t n = strlen(s);
    assert(f && fwrite(s, 1, n, f) == n && !fclose(f));
}
static void content(const char *p, const char *expected) {
    char a[120];
    FILE *f = fopen(p, "rb");
    assert(f);
    size_t n = fread(a, 1, sizeof a, f);
    assert(!ferror(f) && !fclose(f));
    assert(n == strlen(expected) && !memcmp(a, expected, n));
}
static void fixture(bool borrowed) {
    put(SAVE_KAI, "my progress");
    put(SAVE_IZ, "my backup");
    put(SRC "/exefs/main", "program");
    put(COPY "/exefs/main", "program");
    put(SRC "/exefs/main.npdm", "identity");
    put(COPY "/exefs/main.npdm", "identity");
    put(SRC "/control.nacp", "metadata");
    put(COPY "/control.nacp", "metadata");
    put(SRC "/source.id", "import identity");
    const char *names[] = {"rtld",    "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4",
                           "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        char p[512];
        snprintf(p, sizeof p, COPY "/exefs/%s.stub", names[i]);
        put(p, "");
    }
    char info[256];
    snprintf(info, sizeof info,
             "title_id=0100000000001000\nkind=1\nsave=65536\njournal=8192\nborrow_romfs=%u\ntitle=Example\n", borrowed);
    put(COPY "/info.txt", info);
    if (borrowed)
        put(SRC "/romfs.bin", "0123456");
    else {
        put(SRC "/romfs.bin.00", "012");
        put(SRC "/romfs.bin.01", "3456");
        put(COPY "/romfs.bin/00", "01234");
        put(COPY "/romfs.bin/01", "56");
    }
}
static bool monotonic_progress(void *context, uint64_t checked) {
    uint64_t *previous = context;
    assert(checked >= *previous);
    *previous = checked;
    return true;
}
static IzKitCheck run(bool undo, bool success) {
    IzKitCheck r;
    uint64_t checked = 0;
    iz_storage_cleanup(SRC, COPY, ID, undo, monotonic_progress, &checked, &r);
    if (r.verified != success)
        fprintf(stderr, "unexpected cleanup result: %d / %s\n", (int)r.verified, r.message);
    assert(r.verified == success && r.message[0]);
    content(SAVE_KAI, "my progress");
    content(SAVE_IZ, "my backup");
    return r;
}
static void complete(bool borrowed) {
    run(false, true);
    assert(access(COPY, F_OK) && access(TX, F_OK));
    assert(!iz_storage_cleanup_pending(COPY, ID));
    content(SRC "/exefs/main", "program");
    if (borrowed)
        content(SRC "/romfs.bin", "0123456");
    else
        content(SRC "/romfs.bin.01", "3456");
}
int main(int argc, char **argv) {
    assert(argc == 2);
    const char *scenario = argv[1];
    bool borrowed = !strcmp(scenario, "borrowed");
    fixture(borrowed);
    if (!strcmp(scenario, "pin")) {
        pinned = true;
        run(false, false);
        pinned = false;
    } else if (!strcmp(scenario, "session")) {
        session = true;
        run(false, false);
        session = false;
        recovery = true;
        run(false, false);
        recovery = false;
    } else if (!strcmp(scenario, "foreign")) {
        put(COPY "/save-lfs-1/profile", "mine");
        run(false, false);
        content(COPY "/save-lfs-1/profile", "mine");
        assert(!unlink(COPY "/save-lfs-1/profile") && !rmdir(COPY "/save-lfs-1"));
    } else if (!strcmp(scenario, "modern_record")) {
        put(COPY "/.brerun-ready-v2", "publication record");
        IzKitCheck result = run(false, false);
        assert(result.checked == 0 && access(TX, F_OK));
        content(COPY "/.brerun-ready-v2", "publication record");
        content(COPY "/exefs/main", "program");
        content(SRC "/exefs/main", "program");
        assert(!unlink(COPY "/.brerun-ready-v2"));
    } else if (!strcmp(scenario, "links")) {
        assert(!rename(COPY "/exefs/main", COPY "/hold"));
        assert(!symlink(SAVE_KAI, COPY "/exefs/main"));
        run(false, false);
        assert(!unlink(COPY "/exefs/main") && !rename(COPY "/hold", COPY "/exefs/main"));
        assert(!symlink("../../../../switch", TX));
        run(false, false);
        assert(!unlink(TX));
    } else if (!strcmp(scenario, "source")) {
        put(SRC "/exefs/main", "changed");
        run(false, false);
        content(COPY "/exefs/main", "program");
        put(SRC "/exefs/main", "program");
    } else if (!strcmp(scenario, "space")) {
        fail_sync = 1;
        run(false, false);
        content(COPY "/exefs/main", "program");
    } else if (!strcmp(scenario, "intent") || !strcmp(scenario, "parked") || !strcmp(scenario, "undo") ||
               !strcmp(scenario, "newkit")) {
        fail_rename = !strcmp(scenario, "intent") ? 2 : 3;
        run(false, false);
        assert(iz_storage_cleanup_pending(COPY, ID));
        if (!strcmp(scenario, "undo")) {
            run(true, true);
            content(COPY "/exefs/main", "program");
        }
        if (!strcmp(scenario, "newkit")) {
            put(COPY "/mine.txt", "new");
            run(true, false);
            run(false, true);
            content(COPY "/mine.txt", "new");
            return 0;
        }
    } else if (!strcmp(scenario, "partial") || !strcmp(scenario, "changed_receipt") ||
               !strcmp(scenario, "changed_source") || !strcmp(scenario, "changed_copy") ||
               !strcmp(scenario, "parked_foreign")) {
        fail_unlink = 2;
        run(false, false);
        assert(iz_storage_cleanup_pending(COPY, ID));
        run(true, false);
        if (!strcmp(scenario, "changed_receipt")) {
            put(TX "/committed", "corrupt receipt");
            run(false, false);
            content(PARK "/exefs/main", "program");
            return 0;
        }
        if (!strcmp(scenario, "changed_source")) {
            put(SRC "/source.id", "other");
            run(false, false);
            put(SRC "/source.id", "import identity");
        }
        if (!strcmp(scenario, "changed_copy")) {
            put(PARK "/exefs/main", "other");
            run(false, false);
            content(PARK "/exefs/main", "other");
            put(PARK "/exefs/main", "program");
        }
        if (!strcmp(scenario, "parked_foreign")) {
            put(PARK "/exefs/manual.txt", "mine");
            run(false, false);
            content(PARK "/exefs/manual.txt", "mine");
            assert(!unlink(PARK "/exefs/manual.txt"));
        }
    }
    if (!strcmp(scenario, "automatic")) {
        const char *root = "sdmc:/nx2-brerun/native-switch";
        const char *folder = strrchr(COPY, '/') + 1;
        known_source = false;
        assert(!iz_storage_cleanup_previous(root, folder, NULL, NULL));
        known_source = true;
        assert(!iz_storage_cleanup_previous(SAVE_KAI, folder, NULL, NULL));
        assert(!iz_storage_cleanup_previous(root, "../save-lfs-1", NULL, NULL));
        pinned = true;
        assert(!iz_storage_cleanup_previous(root, folder, NULL, NULL));
        pinned = false;
        put(COPY "/mine.txt", "keep");
        assert(!iz_storage_cleanup_previous(root, folder, NULL, NULL));
        content(COPY "/mine.txt", "keep");
        assert(!unlink(COPY "/mine.txt"));
        assert(iz_storage_cleanup_previous(root, folder, NULL, NULL));
        assert(access(COPY, F_OK));
        content(SRC "/exefs/main", "program");
        content(SAVE_KAI, "my progress");
        content(SAVE_IZ, "my backup");
        return 0;
    }
    complete(borrowed);
    return 0;
}
