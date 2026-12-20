#include "storage_verify.h"
#include "layered/bridge.h"
#include "layered/prepared_state.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TID UINT64_C(0x0100000000001000)
#define SRC "sdmc:/import/base"
#define COPY "sdmc:/nx2-brerun/native-switch/0100000000001000-0011223344556677"
#define INFO "title_id=0100000000001000\nkind=1\nsave=65536\njournal=8192\n"
static void file(const char *p, const char *s) {
    char text[512];
    assert(strlen(p) < sizeof text);
    strcpy(text, p);
    for (char *q = text; *q; ++q)
        if (*q == '/') {
            *q = 0;
            assert(!mkdir(text, 0700) || errno == EEXIST);
            *q = '/';
        }
    size_t n = strlen(s);
    FILE *f = fopen(p, "wb");
    assert(f && fwrite(s, 1, n, f) == n && !fclose(f));
}
static bool cancel(void *ctx, uint64_t checked) {
    (void)ctx;
    (void)checked;
    return false;
}
static IzKitCheck check(bool valid) {
    IzKitCheck r;
    iz_storage_verify_kit(SRC, COPY, TID, NULL, NULL, &r);
    if (r.verified != valid)
        fprintf(stderr, "unexpected verification: %s\n", r.message);
    assert(r.verified == valid && r.message[0]);
    return r;
}
int main(void) {
    file(SRC "/exefs/main", "program");
    file(COPY "/exefs/main", "program");
    file(SRC "/exefs/main.npdm", "identity");
    file(COPY "/exefs/main.npdm", "identity");
    file(SRC "/control.nacp", "metadata");
    file(COPY "/control.nacp", "metadata");
    const char *names[] = {"rtld",    "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4",
                           "subsdk5", "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
        char path[512];
        snprintf(path, sizeof path, COPY "/exefs/%s.stub", names[i]);
        file(path, "");
    }
    file(COPY "/info.txt", INFO "borrow_romfs=0\ntitle=Example\n");
    file(SRC "/romfs.bin.00", "012");
    file(SRC "/romfs.bin.01", "3456");
    file(COPY "/romfs.bin/00", "01234");
    file(COPY "/romfs.bin/01", "56");
    IzKitCheck r = check(true);
    assert(!r.borrowed && r.checked == 30);
    file(COPY "/romfs.bin/01", "57");
    check(false);
    file(COPY "/romfs.bin/01", "56");
    file(COPY "/exefs/main", "Program");
    check(false);
    file(COPY "/exefs/main", "program");
    file(COPY "/note.txt", "mine");
    check(false);
    assert(!unlink(COPY "/note.txt"));
    file(COPY "/exefs/custom.txt", "mine");
    check(false);
    assert(!unlink(COPY "/exefs/custom.txt"));
    file(COPY "/romfs.bin/03", "unexpected");
    check(false);
    assert(!unlink(COPY "/romfs.bin/03"));
    assert(!symlink("missing", COPY "/arbitrary"));
    check(false);
    assert(!unlink(COPY "/arbitrary"));
    iz_storage_verify_kit(SRC, COPY, TID, cancel, NULL, &r);
    assert(!r.verified && strstr(r.message, "cancelled"));
    assert(!unlink(COPY "/romfs.bin/00") && !unlink(COPY "/romfs.bin/01") && !rmdir(COPY "/romfs.bin"));
    assert(!unlink(SRC "/romfs.bin.00") && !unlink(SRC "/romfs.bin.01"));
    file(SRC "/romfs.bin", "0123456");
    file(COPY "/info.txt", INFO "borrow_romfs=1\ntitle=Example\n");
    r = check(true);
    assert(r.borrowed);
    file(SRC "/romfs.bin.03", "stale");
    check(false);
    assert(!iz_storage_fresh_image(SRC, TID, 7));
    assert(!unlink(SRC "/romfs.bin.03"));
    file(SRC "/romfs.bin.bak", "backup");
    check(true);
    assert(!unlink(SRC "/romfs.bin.bak"));
    // Staging may reuse only this session's own completed, checked import.
    const char *work = IZ_SWITCH_STAGE_ROOT "/.nsz-preparing-444";
    file(COPY "/" IZ_PREPARE_INTENT_NAME, IZ_PREPARE_RECORD);
    file(COPY "/info.txt", INFO "borrow_romfs=1\nromfs_size=7\ntitle=Example\n");
    assert(!rename(COPY, work));
    uint64_t stamp = iz_storage_fresh_image(SRC, TID, 7);
    assert(stamp && !iz_storage_fresh_image(SRC, TID, 8));
    iz_storage_verify_staged(SRC, work, TID, stamp, NULL, NULL, &r);
    assert(r.verified && r.borrowed && r.checked==23);
    iz_storage_verify_staged(SRC, work, TID, 0, NULL, NULL, &r);
    assert(r.verified && r.checked==30);
    file(SRC "/romfs.bin", "012x456");
    iz_storage_verify_staged(SRC, work, TID, stamp, NULL, NULL, &r);
    assert(!r.verified && strstr(r.message,"changed"));
    assert(!unlink(SRC "/romfs.bin"));
    iz_storage_verify_staged(SRC, work, TID, stamp, NULL, NULL, &r);
    assert(!r.verified);
    file(SRC "/romfs.bin/00", "0123");
    file(SRC "/romfs.bin/01", "456");
    stamp=iz_storage_fresh_image(SRC, TID, 7);
    assert(stamp);
    iz_storage_verify_staged(SRC, work, TID, stamp, NULL, NULL, &r);
    assert(r.verified && r.checked==23);
    assert(!unlink(SRC "/romfs.bin/00"));
    assert(!iz_storage_fresh_image(SRC, TID, 7));
    iz_storage_verify_staged(SRC, work, TID, stamp, NULL, NULL, &r);
    assert(!r.verified);
    assert(!unlink(SRC "/romfs.bin/01") && !rmdir(SRC "/romfs.bin"));
    assert(!rename(work, COPY));
    assert(!unlink(COPY "/" IZ_PREPARE_INTENT_NAME));
    file(SRC "/romfs.bin", "0123456");
    puts("Fresh staged image: second full read skipped, cold/full read retained, changed/removed files and missing parts rejected.");
    file(COPY "/control.nacp", "different");
    check(false);
    file(COPY "/control.nacp", "metadata");
    FILE *large=fopen(SRC "/control.nacp","wb"), *first=fopen(COPY "/control.nacp","wb");
    assert(large && first);
    for (unsigned i=0;i<0x4000;i++) { assert(fputc(i&255,large)!=EOF && fputc(i&255,first)!=EOF); }
    assert(fputs("additional control data",large)>=0 && !fclose(large) && !fclose(first));
    check(true);
    file(COPY "/info.txt", INFO "borrow_romfs=0\ntitle=Example\n");
    file(COPY "/romfs.bin","0123456"); check(true);
    file(COPY "/" IZ_PREPARE_INTENT_NAME, IZ_PREPARE_RECORD);
    check(false);
    file(COPY "/" IZ_PREPARE_READY_NAME, IZ_PREPARE_RECORD);
    check(true);
    file(COPY "/" IZ_PREPARE_INTENT_NAME, "incomplete");
    check(false);
    file(COPY "/" IZ_PREPARE_INTENT_NAME, IZ_PREPARE_RECORD);
    file(COPY "/" IZ_PREPARE_READY_NAME, "incomplete");
    check(false);
    file(COPY "/" IZ_PREPARE_READY_NAME, IZ_PREPARE_RECORD);
    check(true);
    assert(!unlink(COPY "/" IZ_PREPARE_INTENT_NAME));
    check(false);
    assert(!unlink(COPY "/" IZ_PREPARE_READY_NAME));
    check(true);
    file(COPY "/info.txt", INFO "borrow_romfs=0\nromfs_size=7\ntitle=Example\n");
    check(true);
    file(COPY "/info.txt", INFO "borrow_romfs=0\nromfs_size=8\ntitle=Example\n");
    check(false);
    file(COPY "/info.txt", INFO "borrow_romfs=0\nromfs_size=abc\ntitle=Example\n");
    check(false);
    file(COPY "/info.txt", INFO "borrow_romfs=0\nromfs_size=7\ntitle=Example\n");
    check(true);
    IzKitCheck other;
    iz_storage_verify_kit(SRC, COPY, TID + 0x1000, NULL, NULL, &other);
    assert(!other.verified);
    file(COPY "/" IZ_PREPARE_INTENT_NAME, IZ_PREPARE_RECORD);
    file(COPY "/" IZ_PREPARE_READY_NAME, IZ_PREPARE_RECORD);
    char error[256] = {0};
    assert(iz_layered_inventory_publish(COPY, error, sizeof error));
    check(true);
    assert(!unlink(COPY "/" IZ_PREPARE_EXEFS_INVENTORY_NAME));
    check(false);
    puts("Prepared kit: whole, split and shared data, publication records, wrong title, corruption, unmanaged files and cancellation "
         "passed.");
}
