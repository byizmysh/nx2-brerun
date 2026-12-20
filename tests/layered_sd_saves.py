#!/usr/bin/env python3
"""Host fault tests of the launcher helpers and snapshot gate, without Switch IPC.

Usage: python3 tests/layered_sd_saves.py /path/to/published/standin.nso
Requires a C compiler and OpenSSL's development library. All writes are in a
temporary tree. This tests launcher staging/recovery, not the Horizon runtime.
"""
import pathlib
import os
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUN = (ROOT / "src/layered/upstream/lfs_run.c").read_text()
CORE = (ROOT / "src/layered/upstream/lfs_core.h").read_text()


def function(source, name):
    # File-level function braces are unindented in the production sources.
    start = source.rfind("\n", 0, source.index(name + "(")) + 1
    end = source.index("\n}\n", start) + 3
    return source[start:end]


def stand_in_helpers():
    paths = (function(CORE, name) for name in ("listed_in", "listed_path"))
    start = CORE.index("static bool same_recovery_file(")
    end = CORE.index("static const char legacy_return_tag", start)
    return "\n".join(paths) + CORE[start:end]


PREAMBLE = r'''
#include <assert.h>
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <openssl/sha.h>
#include "display_text.h"
#include "layered/file_return.h"
#include "layered/save_slot.h"
#include "layered/loose_exefs.h"
#include "save_backup.h"
#include "sd_rename.h"
#include "settings.h"
#include "embedded_assets.h"
#include "layered/addon_catalog.h"
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
#define FS_MAX_PATH 0x301
typedef struct { const char *saves, *data, *home, *external, *romfs_source; u64 title, attempt, content_bytes; int standin, sdsaves, kind; const IzAddonCatalog *addons; } LfsGame;
uint64_t iz_probe_exefs_title(const char *home) {
    return !strcmp(home,"sdmc:/nx2-relink/zelda") ? UINT64_C(0x0400486024dec000) : 0;
}
typedef u32 Result;
#define R_FAILED(rc) ((rc) != 0)
bool iz_return_move_file(const char *from, const char *to) {
    (void)from; (void)to;
    abort(); // The normal journal must never enter the manual return path.
}
bool iz_return_retain_file(const char *path, const char *claim, const char *group) {
    (void)path; (void)claim; (void)group;
    abort();
}
static bool sd_standin_available, sd_card_available;
static bool host_ready=true;
static Result probe_result;
static int is_self(u64 donor); // defined after G
static bool sd_layered_ready(const LfsGame *game, char *error,size_t capacity) {
    (void)game;
    if(!host_ready) snprintf(error,capacity,"LayeredFS unavailable");
    return host_ready;
}
static Result sd_host_probe(void) {return probe_result;}
static const LfsGame *G;
enum { TITLE_EDITION_CONFIRMED=3 };
static int home01_class(u64 d) {return d==UINT64_C(0x010013c00e930000) ? TITLE_EDITION_CONFIRMED : 0;}
static u64 base04(u64 d) {return (d & UINT64_C(0x00ffffffffffffff)) | UINT64_C(0x0400000000000000);}
static int is_self(u64 donor) {return donor==G->title;}
static const char *donor_services = "fsp-srv ldr:ro sm: 12345678 too-long-name  ";
static u64 expected_service_donor = 42;
static const char *title_services(u64 donor) { assert(donor == expected_service_donor); return donor_services; }
static void sha256CalculateHash(void *out, const void *in, size_t n) { SHA256(in, n, out); }
static char say_log[1024];
static void fixture_say(const char *format, ...) {
    size_t used = strlen(say_log);
    if (used + 1 >= sizeof say_log) return;
    va_list args;
    va_start(args, format);
    int n = vsnprintf(say_log + used, sizeof say_log - used, format, args);
    va_end(args);
    assert(n >= 0);
}
#define say(...) fixture_say(__VA_ARGS__)
static int fail_write, fail_flush, corrupt_write;
static int stub_sync_cut;
int __real_fsync(int);
int __wrap_fsync(int fd) {
    if (stub_sync_cut > 0 && !--stub_sync_cut) { errno=ENOSPC; return -1; }
    return __real_fsync(fd);
}
static ssize_t test_write(int fd, const void *p, size_t n) {
    if (fail_write) { errno = ENOSPC; return write(fd, p, n / 2); }
    if (corrupt_write) {
        u8 *copy = malloc(n); assert(copy); memcpy(copy, p, n); copy[n / 2] ^= 1;
        ssize_t result = write(fd, copy, n); free(copy); return result;
    }
    return write(fd, p, n);
}
static int test_fsync(int fd) {
    if (fail_flush) { errno = EIO; return -1; }
    return fsync(fd);
}
#define write test_write
#define fsync test_fsync
'''

PRELAUNCH = r'''
static bool uses_card, prepare_ok, audit_ok, snapshot_reused;
static IzSaveBackupResult snapshot_result;
static unsigned prelaunch_step;

static bool fixture_card_saves(u64 donor) {
    assert(donor == 42);
    return uses_card;
}

static bool fixture_prepare(const LfsGame *game, char *message, size_t capacity) {
    assert(prelaunch_step == 0 && !strcmp(game->saves, "fixture/saves/slot-1"));
    ++prelaunch_step;
    if (!prepare_ok) snprintf(message, capacity, "Prepare failed");
    return prepare_ok;
}

static IzSaveBackupResult fixture_snapshot(const char *slot, const char *attempt,
                                           char *path, size_t capacity, bool *reused) {
    assert(prelaunch_step == 1 && !strcmp(slot, "fixture/saves/slot-1"));
    assert(!strcmp(attempt, "0000000000000001"));
    assert(reused && !*reused);
    ++prelaunch_step;
    *reused = snapshot_reused;
    if (snapshot_result == IZ_SAVE_BACKUP_DONE || snapshot_result == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED)
        snprintf(path, capacity, "fixture/.backups/0000000000000001-001");
    return snapshot_result;
}

static bool fixture_donor_audit(const char *slot, u64 donor, u64 attempt,
                                char *message, size_t capacity) {
    assert(prelaunch_step == 2 && !strcmp(slot, "fixture/saves/slot-1"));
    assert(donor == 42 && attempt == 1);
    ++prelaunch_step;
    if (!audit_ok) snprintf(message, capacity, "Audit failed");
    return audit_ok;
}

#define card_saves_for fixture_card_saves
#define sd_prepare_slot fixture_prepare
#define iz_prepare_prelaunch_snapshot fixture_snapshot
#define iz_donor_save_audit_before fixture_donor_audit
static bool fixture_prelaunch(const LfsGame *g, u64 donor, char *msg, size_t size) {
'''

PRELAUNCH_END = r'''
    return true;
end:
    return false;
}
#undef card_saves_for
#undef sd_prepare_slot
#undef iz_prepare_prelaunch_snapshot
#undef iz_donor_save_audit_before

static void check_prelaunch_gate(void) {
    static const LfsGame game = {.saves = "fixture/saves/slot-1", .attempt = 1};
    char msg[512];
    static const IzSaveBackupResult outcomes[] = {
        IZ_SAVE_BACKUP_DONE, IZ_SAVE_BACKUP_EMPTY, IZ_SAVE_BACKUP_ERROR,
        IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED, IZ_SAVE_BACKUP_INVALID_SNAPSHOT,
    };
    uses_card = prepare_ok = audit_ok = true;
    for (size_t i = 0; i < sizeof outcomes / sizeof *outcomes; ++i) {
        snapshot_result = outcomes[i];
        snapshot_reused = false;
        const bool may_launch = snapshot_result == IZ_SAVE_BACKUP_DONE || snapshot_result == IZ_SAVE_BACKUP_EMPTY;
        prelaunch_step = 0;
        say_log[0] = 0;
        msg[0] = 0;
        assert(fixture_prelaunch(&game, 42, msg, sizeof msg) == may_launch);
        assert(prelaunch_step == (may_launch ? 3 : 2));
        if (snapshot_result == IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED)
            assert(strstr(msg, "did not confirm the pre-launch snapshot"));
        else if (!may_launch)
            assert(strstr(msg, "The game was not started"));
        else
            assert(!msg[0]);
        if (snapshot_result == IZ_SAVE_BACKUP_DONE)
            assert(strstr(say_log, "pre-launch save snapshot: fixture/.backups/0000000000000001-001") &&
                   !strstr(say_log, "reused verified pre-launch save snapshot:"));
        else if (snapshot_result == IZ_SAVE_BACKUP_EMPTY)
            assert(strstr(say_log, "pre-launch save snapshot: the account save slot is empty"));
    }
    snapshot_result = IZ_SAVE_BACKUP_DONE;
    snapshot_reused = true;
    prelaunch_step = 0;
    say_log[0] = msg[0] = 0;
    assert(fixture_prelaunch(&game, 42, msg, sizeof msg));
    assert(prelaunch_step == 3 && !msg[0]);
    assert(strstr(say_log, "reused verified pre-launch save snapshot: fixture/.backups/0000000000000001-001"));
    assert(strstr(say_log, "donor save audit baseline:"));
    audit_ok = false;
    prelaunch_step = 0;
    msg[0] = 0;
    assert(!fixture_prelaunch(&game, 42, msg, sizeof msg));
    assert(prelaunch_step == 3 && !strcmp(msg, "Audit failed"));
    audit_ok = true;
    snapshot_reused = false;
    prepare_ok = false;
    prelaunch_step = 0;
    assert(!fixture_prelaunch(&game, 42, msg, sizeof msg));
    assert(prelaunch_step == 1 && !strcmp(msg, "Prepare failed"));
    prepare_ok = true;
    audit_ok = false;
    snapshot_result = IZ_SAVE_BACKUP_DONE;
    prelaunch_step = 0;
    assert(!fixture_prelaunch(&game, 42, msg, sizeof msg));
    assert(prelaunch_step == 3 && !strcmp(msg, "Audit failed"));
    uses_card = false;
    prelaunch_step = 0;
    assert(fixture_prelaunch(&game, 42, msg, sizeof msg) && !prelaunch_step);
}
'''

HARNESS = r'''
static u8 original[0x20000];
static size_t original_size;
static char error[512];
static u8 overlay_fixture[BR_OVERLAY32_BYTES];
const uint8_t *iz_embedded_overlay32(size_t *size) {
    *size = sizeof overlay_fixture;
    return overlay_fixture;
}
static u8 embedded_fixture[0x20000];
static size_t embedded_size;
static u8 device_fixture[0x20000];
static size_t device_size;
static u8 addon_fixture[0x20000];
static size_t addon_size;
const uint8_t *iz_embedded_addon_standin(size_t *size) {
    *size = addon_size;
    return addon_fixture;
}
const uint8_t *iz_embedded_device_standin(size_t *size) {
    *size = device_size;
    return device_fixture;
}
const uint8_t *iz_embedded_standin(size_t *size) {
    *size = embedded_size;
    return embedded_fixture;
}
static void put(const void *p, size_t n) {
    assert(n <= sizeof embedded_fixture);
    memcpy(embedded_fixture, p, n);
    embedded_size = n;
}
static void reset(void) { put(original, original_size); }
static bool absent(const char *p) { return access(p, F_OK) != 0; }
static void restored(void) {
    struct stat s;
    assert(!lstat("stage/exefs/subsdk9.stub", &s) && S_ISREG(s.st_mode) && !s.st_size);
    assert(absent("stage/exefs/subsdk9"));
    assert(absent("stage/exefs/subsdk9.stub.nx2"));
}
static void check_loose_native(void) {
    // Ocarina of Time loose ExeFS listing. Sparse fixtures, no game bytes.
    const char *home="sdmc:/nx2-relink/zelda";
    LfsGame game={.home=home,.title=UINT64_C(0x0400486024dec000),.kind=2,
        .content_bytes=UINT64_C(26251385180),.standin=1,.sdsaves=1,
        .data="sdmc:/iz2s/modules/nx2-brerun/contents/0400486024DEC000",
        .saves="sdmc:/iz2s/modules/nx2-brerun/contents/0400486024DEC000/saves/slot-1"};
    const u64 donor=UINT64_C(0x040012f028bc2000);
    expected_service_donor=donor;
    G=&game;
    assert(!mkdir("sdmc:/nx2-relink",0700) && !mkdir(home,0700));
    const char *exefs="sdmc:/nx2-relink/zelda/exefs";
    assert(!mkdir(exefs,0700));
    const char *names[]={"main","main.npdm","rtld","sdk","subsdk0"};
    const off_t sizes[]={29953289,1828,10524,7833714,533396};
    struct stat saved[5], st;
    char file[128];
    for (int i=0;i<5;++i) {
        snprintf(file,sizeof file,"%s/%s",exefs,names[i]);
        int fd=open(file,O_WRONLY|O_CREAT|O_EXCL,0600);
        assert(fd>=0 && !ftruncate(fd,sizes[i]) && !fstat(fd,&saved[i]) && !close(fd));
    }
    const char *first="sdmc:/nx2-relink/zelda/exefs/subsdk1.stub";
    assert(sd_free_slot(home)<0);
    assert(sd_preflight(&game,error,sizeof error,false));
    assert(standin_planned(donor) && card_saves_for(donor) && absent(first));
    assert(iz_loose_subsdk(home,game.title+0x1000,true)<0 && absent(first));
    game.external="external";
    assert(sd_preflight(&game,error,sizeof error,true) && !card_saves_for(donor) && absent(first));
    game.external=NULL;
    const char *receipt="sdmc:/nx2-relink/zelda/.brerun-exefs-inventory-v1";
    assert(!close(open(receipt,O_CREAT|O_EXCL|O_WRONLY,0600)));
    assert(iz_loose_subsdk(home,game.title,true)==0 && absent(first));
    assert(!unlink(receipt));
    // Detect a conflict anywhere before making even the first marker.
    const char *bad[]={"subsdk0.stub","subsdk7","subsdk8.stub.nx2","subsdk9.stub"};
    for (int i=0;i<4;++i) {
        snprintf(file,sizeof file,"%s/%s",exefs,bad[i]);
        int fd=open(file,O_WRONLY|O_CREAT|O_EXCL,0600);
        assert(fd>=0 && !ftruncate(fd,i==1 || i==3) && !close(fd));
        assert(!sd_preflight(&game,error,sizeof error,true) && !card_saves_for(donor));
        assert(absent(first) && !unlink(file));
    }
    assert(!symlink("subsdk0",first));
    assert(!sd_preflight(&game,error,sizeof error,true) && !unlink(first));
    for (int i=1;i<=9;++i) {
        stub_sync_cut=i;
        assert(!sd_preflight(&game,error,sizeof error,true));
        assert(!standin_planned(donor) && !card_saves_for(donor));
        assert(iz_loose_subsdk(home,game.title,false)==9-i);
        assert(sd_preflight(&game,error,sizeof error,true) && card_saves_for(donor));
        assert(sd_free_slot(home)==1 && iz_loose_subsdk(home,game.title,true)==0);
        if (i<9) for (int j=1;j<=9;++j) {
            snprintf(file,sizeof file,"%s/subsdk%d.stub",exefs,j);
            assert(!unlink(file));
        }
    }
    assert(sd_inject(home,donor,game.saves,error,sizeof error));
    assert(absent(first) && !absent("sdmc:/nx2-relink/zelda/exefs/subsdk1.stub.nx2"));
    assert(stand_in_out(exefs,home) && sd_free_slot(home)==1);
    for (int i=0;i<5;++i) {
        snprintf(file,sizeof file,"%s/%s",exefs,names[i]);
        assert(!lstat(file,&st) && st.st_size==sizes[i] && st.st_ino==saved[i].st_ino);
    }
    assert(iz_loose_subsdk(home,game.title,false)==0);
    puts("Ocarina loose ExeFS: read-only preview, nine sync failures, retry, conflicts, subsdk1, direct SD and recovery passed.");
    G=NULL;
    expected_service_donor=42;
}
int main(int argc, char **argv) {
    assert(argc == 5);
    FILE *ovl = fopen(argv[4],"rb"); assert(ovl);
    assert(fread(overlay_fixture,1,sizeof overlay_fixture,ovl)==sizeof overlay_fixture);
    assert(fgetc(ovl)==EOF && !ferror(ovl) && !fclose(ovl));
    check_prelaunch_gate();
    FILE *f = fopen(argv[1], "rb"); assert(f);
    original_size = fread(original, 1, sizeof original, f);
    assert(original_size > 0x100 && original_size < sizeof original && !ferror(f));
    assert(!fclose(f));
    f=fopen(argv[3],"rb"); assert(f);
    addon_size=fread(addon_fixture,1,sizeof addon_fixture,f);
    assert(addon_size == 39373 && !ferror(f) && !fclose(f));
    f=fopen(argv[2],"rb"); assert(f);
    device_size=fread(device_fixture,1,sizeof device_fixture,f);
    assert(device_size>0x100 && device_size<sizeof device_fixture && !ferror(f) && !fclose(f));
    assert(!mkdir("sdmc:", 0700));
    assert(!mkdir("sdmc:/switch", 0700));
    assert(!mkdir("sdmc:/switch/nx2-brerun", 0700));
    assert(!mkdir("sdmc:/games", 0700));
    assert(!mkdir("sdmc:/games/example", 0700));
    assert(!mkdir("sdmc:/games/example/saves", 0700));
    assert(!mkdir("stage", 0700));
    assert(!mkdir("stage/exefs", 0700));
    assert(!mkdir("home", 0700));
    f = fopen("stage/exefs/subsdk9.stub", "wb"); assert(f && !fclose(f));
    LfsGame game = {.saves="sdmc:/games/example/saves/slot-1", .data="sdmc:/games/example",
        .title=0x0100000000001000ULL, .attempt=1, .home="stage", .standin=1, .sdsaves=1, .kind=1};
    G = &game;
    IzAddonCatalog catalog;
    const char *path = "sdmc:/games/example/aoc/0400000000011002/romfs.bin";
    const u64 guest = 0x0400000000010000ULL;
    assert(iz_addon_catalog(game.data, guest, &catalog) && !catalog.count);
    assert(!mkdir("sdmc:/games/example/aoc",0700));
    assert(!mkdir("sdmc:/games/example/aoc/0400000000011002",0700));
    assert(!mkdir("sdmc:/games/example/aoc/0400000000021001",0700));
    assert(!iz_addon_catalog(game.data, guest, &catalog));
    u64 header[] = {80,512,12,524,24,548,12,560,32,512};
    f=fopen(path,"wb"); assert(f && fwrite(header,1,80,f)==80 && !fflush(f) && !ftruncate(fileno(f),592) && !fclose(f));
    assert(iz_addon_catalog(game.data, guest, &catalog) && catalog.count==1 && catalog.ids[0]==2);
    LfsGame bundle = {.home=game.data, .title=guest, .kind=2, .addons=&catalog};
    G=&bundle;
    assert(sd_module_load(true,error,sizeof error) && sd_module_size==addon_size);
    u8 *record = memmem(sd_module, sd_module_size, "NX2STANDIN-AOC1",16);
    assert(record); record+=16;
    assert(!strcmp((char *)record, "/games/example/aoc") && !memcmp(record+512,&guest,8));
    assert(sd_word(record+520)==1 && record[528]==2 && !record[529]);
    addon_fixture[35000]^=1;
    assert(!sd_module_load(true,error,sizeof error));
    addon_fixture[35000]^=1;
    assert(!truncate(path,591) && !iz_addon_catalog(game.data,guest,&catalog));
    G=&game;
    assert(sd_slot_valid(&game));
    const char *bad_paths[] = {"sdmc:/games/../example/saves/slot-1", "sdmc:/games/example/saves/slot-0",
        "sdmc:/games/example/saves/slot-10", "sdmc:/games/example/saves/slot-1/x", "saves/slot-1",
        "sdmc:/games/example/saves/slot-1\n", "sdmc:/games/other/saves/slot-1"};
    for (unsigned i=0; i<sizeof bad_paths/sizeof *bad_paths; ++i) {
        LfsGame bad=game; bad.saves=bad_paths[i]; assert(!sd_slot_valid(&bad));
    }
    assert(!sd_module_load(false,error, sizeof error)); // incomplete embedded resource
    assert(strstr(error, "embedded save module"));
    reset(); assert(sd_module_load(false,error, sizeof error));
    assert(!mkdir("sdmc:/iz2s", 0700));
    assert(!mkdir("sdmc:/iz2s/modules", 0700));
    assert(!mkdir("sdmc:/iz2s/modules/nx2-brerun", 0700));
    f = fopen("sdmc:/iz2s/iz2sciv-sd-manifest.json", "wb");
    assert(f && fputs("{\"format\":\"iz2sciv.sd.v1\"}", f) >= 0 && !fclose(f));
    assert(!strcmp(iz_install_root(), "sdmc:/iz2s/modules/nx2-brerun"));
    assert(sd_module_load(false,error, sizeof error)); // No companion file is needed in either SD layout.
    reset(); assert(sd_module_load(false,error, sizeof error));
    const size_t config = sd_config_offset, sac = sd_sac_offset;
    u8 bad[sizeof original];
    const size_t cuts[] = {0, 3, 0xff, original_size - 1};
    for (unsigned i=0; i<sizeof cuts/sizeof *cuts; ++i) {
        put(original, cuts[i]); assert(!sd_module_load(false,error, sizeof error));
    }
    memcpy(bad, original, original_size); bad[0] ^= 1;
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error));
    memcpy(bad, original, original_size); bad[sd_word(original + 0x10)] ^= 1;
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error)); // text hash
    memcpy(bad, original, original_size); bad[config + 5] ^= 1;
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error)); // data hash
    memcpy(bad, original, original_size); bad[0xc] |= 1;
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error)); // compressed
    memcpy(bad, original, original_size); bad[config - 16] = 'Z';
    sha256CalculateHash(bad + 0xe0, bad + sd_word(bad + 0x30), sd_word(bad + 0x38));
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error)); // valid hashes, wrong ABI
    memcpy(bad, original, original_size); memset(bad + 0x30, 0xff, 4);
    put(bad, original_size); assert(!sd_module_load(false,error, sizeof error)); // invalid segment bounds
    reset();
    assert(sd_prepare_slot(&game, error, sizeof error));
    assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(42) && card_saves_planned() && card_saves_for(42));
    assert(!standin_planned(game.title) && !card_saves_for(game.title));
    game.sdsaves=0; assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(42) && !card_saves_planned());
    game.sdsaves=1; game.standin=0; assert(sd_preflight(&game,error,sizeof error,true));
    assert(!standin_planned(42) && !card_saves_planned());
    game.standin=1; game.kind=4; assert(sd_preflight(&game,error,sizeof error,true));
    assert(!standin_planned(42) && !card_saves_planned()); // 32-bit uses normal route, not blocked.
    game.kind=3; assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(42) && card_saves_for(42)); // An edition can explicitly opt in.
    probe_result=0x615; assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(42) && !card_saves_planned());
    probe_result=0; host_ready=false; assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(42) && !card_saves_planned());
    host_ready=true;
    const char *valid_saves=game.saves; game.saves="sdmc:/outside/saves/slot-1";
    assert(!sd_preflight(&game,error,sizeof error,true)); game.saves=valid_saves;
    assert(!unlink("stage/exefs/subsdk9.stub")); assert(sd_preflight(&game,error,sizeof error,true));
    assert(!standin_planned(42) && !card_saves_planned());
    f=fopen("stage/exefs/subsdk9.stub","wb"); assert(f && !fclose(f));
    memcpy(bad,original,original_size); bad[0]^=1; put(bad,original_size);
    assert(sd_preflight(&game,error,sizeof error,true));
    assert(!standin_planned(42) && !card_saves_planned()); // Untrusted blob is never staged.
    reset(); assert(sd_preflight(&game,error,sizeof error,true));
    game.attempt++; fail_flush=1;
    assert(!sd_prepare_slot(&game, error, sizeof error));
    fail_flush=0; game.attempt++;
    assert(sd_prepare_slot(&game, error, sizeof error));
    assert(sd_inject("stage", 42, game.saves, error, sizeof error));
    assert(absent("stage/exefs/subsdk9.stub"));
    f=fopen("stage/exefs/subsdk9", "rb"); assert(f);
    assert(fread(bad, 1, sizeof bad, f)==original_size && !ferror(f)); assert(!fclose(f));
    assert(!strcmp((char *)bad + config, game.saves + 5));
    assert(!memcmp(bad + config + 0x200, &game.title, 8));
    assert(!memcmp(bad, original, 0x100)); // Stock NSO header/attributes are unchanged.
    assert(sd_word(bad+sac)==4);
    // Exactly the two upstream configuration areas may differ, never SDK code.
    u8 expected[sizeof original]; memcpy(expected,original,original_size);
    memset(expected+config,0,0x208);
    memcpy(expected+config,game.saves+5,strlen(game.saves+5));
    memcpy(expected+config+0x200,&game.title,8);
    memset(expected+sac+8,0,192*8);
    u32 count=4; memcpy(expected+sac,&count,4);
    memcpy(expected+sac+8,"fsp-srv",7); memcpy(expected+sac+16,"ldr:ro",6);
    memcpy(expected+sac+24,"sm:",3); memcpy(expected+sac+32,"12345678",8);
    assert(!memcmp(expected,bad,original_size));
    assert(stand_in_out("stage/exefs", "home")); restored();
    donor_services=NULL; // Upstream unknown donor SAC: count=0 and zero names.
    assert(sd_inject("stage",42,game.saves,error,sizeof error));
    assert(sd_word(sd_module+sac)==0);
    for(size_t i=0;i<192*8;i++) assert(!sd_module[sac+8+i]);
    assert(stand_in_out("stage/exefs","home")); restored();
    const LfsGame original_game=game;
    check_loose_native();
    G=&game;
    game.title=0x04008e001f098000ULL;
    game.kind=2;
    game.data="sdmc:/iz2s/modules/nx2-brerun/contents/04008E001F098000";
    game.saves="sdmc:/iz2s/modules/nx2-brerun/contents/04008E001F098000/saves/slot-1";
    const u64 native_donor=0x040012f028bc2000ULL;
    expected_service_donor=native_donor;
    // Same module layout as the Switch 2 Sports Resort preparation.
    char part[64];
    for(int k=0;k<9;k++) {
        snprintf(part,sizeof part,"stage/exefs/subsdk%d%s",k,k<5?"":".stub");
        f=fopen(part,"wb"); assert(f);
        if(k<5) assert(fputc('N',f)=='N');
        assert(!fclose(f));
    }
    assert(sd_free_slot("stage")==5);
    G=&original_game;
    assert(sd_free_slot("stage")==9);
    assert(arm32_overlay("stage",false,error,sizeof error) && absent("stage/exefs/subsdk9"));
    overlay_fixture[12345]^=1;
    assert(!arm32_overlay("stage",true,error,sizeof error) && absent("stage/exefs/subsdk9"));
    overlay_fixture[12345]^=1;
    assert(arm32_overlay("stage",true,error,sizeof error) && !absent("stage/exefs/subsdk9"));
    assert(stand_in_out("stage/exefs","home") && sd_free_slot("stage")==9);
    assert(absent("stage/exefs/subsdk9") && !absent("stage/exefs/subsdk9.stub"));
    puts("ARM32 overlay: read-only preview, corrupted module, staging and full restoration passed.");
    G=&game;
    assert(!rename("stage/exefs/subsdk5.stub","stage/exefs/subsdk5.stub.nx2"));
    assert(sd_free_slot("stage")<0);
    assert(!rename("stage/exefs/subsdk5.stub.nx2","stage/exefs/subsdk5.stub"));
    device_fixture[0x101]^=1;
    assert(!sd_preflight(&game,error,sizeof error,true) && !sd_module_size);
    assert(!sd_inject("stage",native_donor,game.saves,error,sizeof error) && sd_free_slot("stage")==5);
    assert(sd_module_load(false,error,sizeof error) && !memcmp(sd_module,original,original_size));
    device_fixture[0x101]^=1;
    assert(!sd_inject("stage",native_donor,"sdmc:/other",error,sizeof error) && sd_free_slot("stage")==5);
    assert(sd_preflight(&game,error,sizeof error,true));
    assert(standin_planned(native_donor) && card_saves_for(native_donor) && !card_saves_for(game.title));
    assert(sd_inject("stage",native_donor,game.saves,error,sizeof error));
    assert(!absent("stage/exefs/subsdk5") && absent("stage/exefs/subsdk5.stub"));
    assert(!absent("stage/exefs/subsdk5.stub.nx2") && !absent("stage/exefs/subsdk9.stub"));
    assert(sd_module_size==device_size);
    f=fopen("stage/exefs/subsdk5", "rb"); assert(f);
    assert(fread(bad,1,sizeof bad,f)==device_size && !ferror(f) && !fclose(f));
    memcpy(expected,device_fixture,device_size);
    memset(expected+sd_config_offset,0,0x208);
    memcpy(expected+sd_config_offset,game.saves+5,strlen(game.saves+5));
    memcpy(expected+sd_config_offset+0x200,&game.title,8);
    memset(expected+sd_sac_offset,0,4);
    memset(expected+sd_sac_offset+8,0,192*8);
    assert(!memcmp(bad,expected,device_size));
    assert(stand_in_out("stage/exefs","home")); restored();
    // The Edition has a different HOME ID. Keep the guest's account and device slot.
    expected_service_donor=UINT64_C(0x040013c00e930000);
    assert(sd_inject("stage",UINT64_C(0x010013c00e930000),game.saves,error,sizeof error));
    assert(sd_module_size==device_size && !memcmp(sd_module,expected,device_size));
    assert(stand_in_out("stage/exefs","home"));restored();
    expected_service_donor=native_donor;
    assert(sd_inject("stage",native_donor,NULL,error,sizeof error));
    assert(sd_module_size==original_size && !memcmp(sd_module,original,0x100));
    assert(!sd_module[sd_config_offset]);
    assert(stand_in_out("stage/exefs","home")); restored();
    assert(absent("stage/exefs/subsdk5") && !absent("stage/exefs/subsdk5.stub"));
    assert(absent("stage/exefs/subsdk5.stub.nx2"));
    for (int fault=0; fault<3; ++fault) {
        fail_write=fault==0; fail_flush=fault==1; corrupt_write=fault==2;
        assert(!sd_inject("stage",native_donor,game.saves,error,sizeof error));
        fail_write=fail_flush=corrupt_write=0;
        assert(stand_in_out("stage/exefs","home") && sd_free_slot("stage")==5);
        assert(absent("stage/exefs/subsdk5") && absent("stage/exefs/subsdk5.stub.nx2"));
        assert(!absent("stage/exefs/subsdk4") && !absent("stage/exefs/subsdk9.stub"));
    }
    probe_result=0x615;
    assert(sd_preflight(&game,error,sizeof error,true) && !card_saves_for(native_donor) && strstr(error,"615"));
    probe_result=0;
    game=original_game;
    for(int k=0;k<9;k++) {
        snprintf(part,sizeof part,"stage/exefs/subsdk%d%s",k,k<5?"":".stub");
        assert(!unlink(part));
    }
    expected_service_donor=42;
    assert(sd_preflight(&game,error,sizeof error,true));
    puts("Switch 2 IZ2S slot 1: donor SD staging, exact title, self exclusion, cleanup and offline host passed.");
    donor_services="fsp-srv ldr:ro";
    assert(sd_inject("stage",42,NULL,error,sizeof error)); // Stand-in without SD leaves SAV1 blank.
    for(size_t i=0;i<0x208;i++) assert(!sd_module[config+i]);
    assert(sd_word(sd_module+sac)==2);
    assert(stand_in_out("stage/exefs","home")); restored();
    for (int fault=0; fault<3; ++fault) {
        fail_write=fault==0; fail_flush=fault==1; corrupt_write=fault==2;
        assert(!sd_inject("stage", 42, game.saves, error, sizeof error));
        fail_write=fail_flush=corrupt_write=0;
        assert(stand_in_out("stage/exefs", "home")); restored();
    }
    // Recovery must retain conflicting original files rather than overwrite them.
    assert(sd_inject("stage", 42, game.saves, error, sizeof error));
    f=fopen("stage/exefs/subsdk9.stub", "wb"); assert(f && !fclose(f));
    assert(!stand_in_out("stage/exefs", "home"));
    assert(!absent("stage/exefs/subsdk9.stub.nx2"));
    assert(!unlink("stage/exefs/subsdk9.stub"));
    assert(stand_in_out("stage/exefs", "home")); restored();
    puts("layered SD save staging: validation, patching, write/flush/readback faults, recovery and pre-launch snapshot gate passed");
}
'''


def main():
    module = pathlib.Path(sys.argv[1]).resolve()
    donors = (ROOT / "src/layered/upstream/lfs_donor.h").read_text()
    helpers = [stand_in_helpers(), function(donors, "switch2_program")]
    helpers += [function(RUN, name) for name in
                ("sd_word", "sd_device_game", "sd_module_load", "sd_slot_valid", "sd_free_slot", "sd_prepare_slot", "sd_preflight", "standin_planned", "card_saves_planned", "card_saves_for", "stage_session_module", "arm32_overlay", "sd_inject")]
    with tempfile.TemporaryDirectory(prefix="brerun-sd-launcher-") as temp:
        folder = pathlib.Path(temp)
        src = folder / "test.c"
        config = RUN[RUN.index('static const char sd_save_magic'):RUN.index('static bool sd_standin_available')]
        gate_start = RUN.index('    if (card_saves_for(donor)) {',
                               RUN.index('report_step = "Verifying the selected save slot and donor backup";'))
        gate = RUN[gate_start:RUN.index('    BrLaunchState s;', gate_start)]
        src.write_text(PREAMBLE + config + "\n".join(helpers) + PRELAUNCH + gate + PRELAUNCH_END + HARNESS)
        subprocess.run(["cc", "-D_GNU_SOURCE", "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wno-format-truncation",
                        "-fsanitize=address,undefined", "-g", "-ffunction-sections", "-fdata-sections",
                        "-I" + str(ROOT / "src"), str(src), str(ROOT / "src/settings.c"),
                        str(ROOT / "src/layered/loose_exefs.c"), str(ROOT / "src/library_cache.c"),
                        "-Wl,--gc-sections,--wrap=fsync", "-lcrypto", "-o", str(folder / "test")], check=True)
        # LeakSanitizer cannot run under the desktop sandbox's ptrace monitor.
        # Address and undefined-behavior checks remain enabled.
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
        subprocess.run([str(folder / "test"), str(module), str(ROOT / "standin/switch2/device.nso"), str(ROOT / "standin/addons/provider.nso"), str(ROOT / "standin/arm32/overlay.nso")],
                       cwd=folder, env=env, check=True)


if __name__ == "__main__":
    main()
