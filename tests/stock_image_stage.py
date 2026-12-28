"""Run stock image staging and recovery on disposable host SD trees."""
import os
import struct
from pathlib import Path
import subprocess
from layered_stage_errors import ROOT, RUN, CORE, HARNESS, function, section


def compile_stock_harness(tmp, cc):
    # Keep real journal, movement and owned image operations. Simulate the
    # console save service so the guest export and donor restore are distinguishable.
    src = '#define _GNU_SOURCE\n' + HARNESS[:HARNESS.index('static int br_lfs_put_back(')]
    src += section(CORE, 'enum { SAVE_DIGEST_SIZE', '\ntypedef struct {')
    src += r'''
#include "layered/launch_observation.h"
#include <time.h>
int iz_read_startup_fault(char *text,size_t room,int64_t first,int64_t last) {
    (void)text;(void)room;(void)first;(void)last;abort();
}
#include "sd_rename.h"
#include "layered/return_snapshot.h"
#include "layered/prepared_romfs.h"
#include "layered/modsets.h"
#include "sd_entry_count.h"
#include "layered/patch_catalog.h"
#undef PATCHES
#define PATCHES IZ_LFS_PATCH_ROOT
#include "external_cache.h"
#include "layered/external_image.h"
// Host capability is simulated; the INI writer, journal and file restoration are real.
int iz_external_image_check(IzPathHost *host) {
    return iz_path_observe(host).confirmed_paths ? 0 : EACCES;
}
#include "save_backup.h"
#include "settings.h"
#define OPENSSL_SUPPRESS_DEPRECATED
#include <openssl/sha.h>
typedef SHA256_CTX Sha256Context;
static void br_stage(const char *label) { if (!label || !*label) abort(); }
static void sha256ContextCreate(Sha256Context *sha) { if (!SHA256_Init(sha)) abort(); }
static void sha256ContextUpdate(Sha256Context *sha, const void *data, size_t size) {
    if (!SHA256_Update(sha, data, size)) abort();
}
static void sha256ContextGetHash(Sha256Context *sha, unsigned char *digest) {
    if (!SHA256_Final(digest, sha)) abort();
}
static unsigned char buf[128];
#include "layered/recovery_paths.h"
#include "layered/split_romfs.h"
// Standard staging fixtures contain no sibling conversion. Never ignore a live record.
bool iz_split_pending(void) { struct stat st;return !lstat(IZ_LFS_SPLIT_RECORD,&st) || errno!=ENOENT; }
bool iz_split_restore(char *message,size_t size) { (void)message;(void)size;return !iz_split_pending(); }
#define BR_LFS_STATE IZ_LFS_JOURNAL
#define BR_LFS_STATE_PREVIOUS BR_LFS_STATE ".previous"
#define SAVES_ROOT "saves"
#define ROOT "sdmc:/nx2"
#define STATE ROOT "/.layered"
#define OLD_ROOT "sdmc:/nx2-relink"
#define OLD_STATE OLD_ROOT "/.layered"
#define stand_in_out(...) true
#define stand_in_recover(...) (abort(),false)
#define swap_out(...) (abort(),-1)
static bool recovery_boundary(void) {
    // Change the card state after the first donor check but before replay.
    if (getenv("REPLACE_JOURNAL") && rename(BR_LFS_STATE ".next", BR_LFS_STATE)) abort();
    if (getenv("LOSE_JOURNAL") && rename(BR_LFS_STATE, BR_LFS_STATE ".hidden")) abort();
    if (getenv("EXTERNAL_APPEARS")) {
        FILE *file=fopen(IZ_EXTERNAL_LFS_LOCK, "wb");
        if (!file || fputs("other",file)<0 || fclose(file)) abort();
    }
    return true;
}
#define iz_layered_language_restore(...) recovery_boundary()
#define iz_return_resume(...) (abort(),false)
#define card_saves_for(...) (getenv("DIRECT") != NULL)
static char recovery_save_warning[300];
static FILE *log_file;
static bool completed_return_committed;
static u64 test_program(const char *variable, u64 fallback) {
    const char *value = getenv(variable);
    return value ? strtoull(value, NULL, 16) : fallback;
}
uint64_t iz_other_running_program(void) { return test_program("RUNNING_PROGRAM", 0); }
static bool cut_at(const char *point) {
    const char *cut = getenv("CUT");
    return cut && !strcmp(cut, point);
}
#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
static int fsdevCommitDevice(const char *device) {
    if (strcmp(device, "sdmc")) abort();
    if (cut_at("finish-commit-denied")) return 1;
    if (cut_at("legacy-proof-commit-denied") ||
        (cut_at("legacy-rename-commit-denied") && completed_return_committed)) return 1;
    completed_return_committed = true;
    if (cut_at("finish-commit")) _Exit(95);
    if (cut_at("legacy-proof-committed")) _Exit(97);
    return 0;
}
size_t __real_fwrite(const void *data, size_t size, size_t count, FILE *file);
size_t __wrap_fwrite(const void *data, size_t size, size_t count, FILE *file) {
    const char *fault = getenv("PATCH_COPY_ERROR");
    if (fault && mods_files == 1 && data == buf && size == 1 && count > 1) {
        char fd[64], path[FS_MAX_PATH];
        snprintf(fd, sizeof fd, "/proc/self/fd/%d", fileno(file));
        ssize_t n = readlink(fd, path, sizeof path - 1);
        if (n <= 0) abort();
        path[n] = 0;
        if (!strstr(path, "/exefs_patches/nx2-brerun/") || !strstr(path, ".ips.brerun-part")) abort();
        size_t partial = count / 2;
        if (__real_fwrite(data, 1, partial, file) != partial) abort();
        errno = !strcmp(fault, "full") ? ENOSPC : EIO;
        return partial;
    }
    if (cut_at("legacy-partial-proof") && size == 1 && count > 16 && !memcmp(data, "!BreRun ", 8)) {
        if (__real_fwrite(data, size, count - 8, file) != count - 8 || fflush(file)) abort();
        _Exit(96);
    }
    return __real_fwrite(data, size, count, file);
}
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to) {
    const bool donor_return = !strcmp(from, CONTENTS "/0000000000001000.kept") &&
                              !strcmp(to, CONTENTS "/0000000000001000");
    if (donor_return && getenv("EXPECT_LEGACY_PROOF") && !completed_return_committed) abort();
    if (donor_return && cut_at("donor-return-denied")) {
        errno = EIO;
        return -1;
    }
    if (cut_at("memory-planned") && strstr(to, "/.brerun-memory.original")) _Exit(81);
    const int result = __real_rename(from, to);
    if (!result && cut_at("memory-parked") && strstr(to, "/.brerun-memory.original")) _Exit(82);
    if (!result && cut_at("memory-returned") && strstr(from, "/.brerun-memory.original")) _Exit(83);
    if (!result && cut_at("stream-code-staged") && !strcmp(to, CONTENTS "/0000000000001000/exefs")) _Exit(85);
    if (!result && cut_at("stream-ini-staged") && !strcmp(to, CONTENTS "/0000000000001000/nx2.ini")) _Exit(86);
    if (!result && donor_return && cut_at("donor-returned")) _Exit(90);
    if (!result && cut_at("journal-replaced") &&
        !strcmp(from, BR_LFS_STATE ".tmp") && !strcmp(to, BR_LFS_STATE))
        _Exit(91);
    if (!result && cut_at("receipt-completed") &&
        strstr(from, "/last-layered-recovery.txt.tmp") && strstr(to, "/last-layered-recovery.txt")) {
        FILE *receipt = fopen(to, "r");
        if (!receipt) abort();
        char line[256];
        while (fgets(line, sizeof line, receipt))
            if (!strcmp(line, "restored\n")) _Exit(94);
        fclose(receipt);
    }
    return result;
}
int __real_remove(const char *path);
int __wrap_remove(const char *path) {
    if (cut_at("previous-remove-denied") && !strcmp(path, BR_LFS_STATE_PREVIOUS)) {
        errno = EIO;
        return -1;
    }
    const int result = __real_remove(path);
    if (!result && cut_at("previous-cleared") && !strcmp(path, BR_LFS_STATE_PREVIOUS)) _Exit(92);
    if (!result && cut_at("journal-cleared") && !strcmp(path, BR_LFS_STATE)) {
        if (!completed_return_committed) abort();
        _Exit(93);
    }
    return result;
}
#define br_lfs_check_direct_saves(...) ((void)snprintf(recovery_save_warning,sizeof recovery_save_warning,"%s",getenv("WARN") ? "Save audit unavailable." : ""))
int __real_lstat(const char *path, struct stat *info);
int __wrap_lstat(const char *path, struct stat *info) {
    const char *card_error = getenv("JOURNAL_IO_ERROR");
    if (card_error && !strcmp(path, card_error)) {
        errno = EIO;
        return -1;
    }
    const char *unreadable = getenv("REPORT_ACCESS_ERROR");
    if (unreadable && !strcmp(path, unreadable)) {
        errno = EACCES;
        return -1;
    }
    return __real_lstat(path, info);
}
static int swap_out_dir_mode(u64 donor, const char *slot, const char *root, SaveRecoveryMode mode,
                             unsigned version, unsigned started) {
    if (!getenv("SAVE_EXCHANGE") || getenv("RECOVERY_MUST_NOT_TOUCH_SAVES") ||
        donor != folder_of(test_program("STAGE_DONOR", 0x1000)) || strcmp(root, SAVES_ROOT) || !version || started) abort();
    if (mode == SAVE_LEGACY_EXPORT) {
        char exported[512];
        if (snprintf(exported, sizeof exported, "%s/guest-export", slot) >= (int)sizeof exported) abort();
        FILE *file = fopen(exported, "wb");
        if (!file || fputs("guest save from donor", file) < 0 || fclose(file)) abort();
    }
    const char *cut = getenv("CUT");
    if (cut && !strcmp(cut, "save-restore")) _Exit(87);
    return 0;
}
#define iz_layered_restore_game_sdk(...) (abort(),false)
#define iz_layered_return_game_sdk(...) (abort(),false)
'''
    src += section(RUN,'enum { BR_LFS_ROMFS_SOURCE_CAPACITY','#define BR_LFS_STATE_PREVIOUS')
    for name in ('exists','is_dir','listed_in','listed_path'):
        src += function(CORE,'static int '+name+'(')
    src += function(CORE,'static bool clear_state(')
    src += function(CORE,'static int legacy_state_donor(')
    src += section(CORE,'static const char legacy_return_tag[]', 'static int put_back_at(')
    src += function(CORE,'static int save_directory(')
    src += function(CORE,'static bool rm_tree(')
    src += function(CORE,'static bool remove_generated_dir(')
    src += function(RUN,'static void copy_tree(')
    src += section(CORE,'typedef struct {\n    size_t count, capacity;', '\n// With no destination, read the same native tree')
    src += function(CORE,'static int put_back_at(')
    src += function(CORE,'static int put_back(')
    for declaration in ('static bool switch_romfs_source(','static int state_write(','static int state_read(','static bool record_swap_phase(',
                        'static int move_back(','static int br_lfs_clear_state(','static bool br_lfs_home_ready(',
                        'static int br_lfs_restore_files(','static void br_lfs_record_recovery(','static int br_lfs_recover(','static int br_lfs_put_back(','static int stage_error('):
        src += function(RUN,declaration)
    src += section(RUN,'static int launch_recorded(void)', '\nstatic bool restore_returned_exefs(')
    for declaration in ('static bool restore_returned_exefs(', 'static int check_recovery_journals(', 'int lfs_put_back('):
        src += function(RUN,declaration)
    src += section(RUN,'typedef struct {\n    BrLaunchState *state;','static bool copy_modset')
    src += 'static bool copy_modset(void *ctx,const char *path,bool flat) {abort();}\n'
    src += function(RUN, 'static int move_in(')
    src += function(RUN, 'static bool stage_native_resources(')
    src += r'''
int iz_stock_harness(const char *action,const char *home,const char *data) {
    if (!strcmp(action, "probe")) {
        printf("busy=%d\n", lfs_in_place());
        return 0;
    }
    if (!strcmp(action,"restore")) {
        IzReturnSnapshot pending={0}, offer={0};
        if (getenv("PUBLIC_RECOVERY")) {
            char msg[512];
            if (lfs_put_back(msg, sizeof msg)) {
                fprintf(stderr, "%s\n", msg);
                return 1;
            }
        } else {
            if (br_lfs_recover(getenv("ROLLBACK")!=NULL,&pending,NULL)) return 1;
            iz_queue_return_snapshot(pending.nonce ? &pending : NULL);
        }
        bool show=iz_take_return_snapshot_offer(&offer);
        printf("foreground offer %u slot %u\n",(unsigned)show,offer.slot);
        if (iz_take_return_snapshot_offer(&offer)) abort();
        return 0;
    }
    char slot[256];
    if (getenv("BARE_SLOT")) snprintf(slot,sizeof slot,"%s/saves/slot-1",data);
    else snprintf(slot,sizeof slot,"%s/saves/slot-%s",data,getenv("SLOT") ? getenv("SLOT") : "1");
    game.home=home; game.data=data; game.saves=slot; game.romfs_source=getenv("BORROW");
    game.title=UINT64_C(0x0100000000010000); game.attempt=17;
    game.recovery_nonce=getenv("NONCE") ? strtoull(getenv("NONCE"),NULL,16) : 0;
    IzExternalGame external = {.title = game.title, .image_bytes = 900, .npdm_bytes = 192, .folder = "/My Game"};
    if (getenv("EXTERNAL")) {
        scenario = "stream";
        game.external = &external;
        game.external_endpoint = getenv("ENDPOINT");
        game.paths_grant = &grant;
        game.confirmed_paths = 1;
    }
    game.standard_whole=!getenv("OLD"); game.whole=1;
    if (!strcmp(action,"report")) {
        bool unresolved = getenv("UNRESOLVED") != NULL;
        LfsPreview preview = {.donor=unresolved ? 0 : 0x1000,.sdsaves=getenv("DIRECT")!=NULL};
        return !iz_write_launch_observation(&game,&preview,preview.donor,NULL,NULL,"Fixture launch.","No user mods.",getenv("HANDOFF")!=NULL);
    }
    if (!strcmp(action,"receipt")) {
        char path[512], raw[4096], detail[320];
        snprintf(path,sizeof path,"%s/" IZ_LAST_LAUNCH_LOG,data);
        if (getenv("LOOKUP")) {
            IzTitleDataCandidates folders;
            char selected[256];
            const bool nup = getenv("NUP") != NULL;
            const char *prefix = nup ? "nup-" : "nsz-", *suffix = nup ? "" : "-layeredfs";
            if (!iz_title_data_candidates(NULL,game.title,prefix,suffix,!nup,&folders) ||
                !iz_title_data_path(NULL,game.title,prefix,suffix,!nup,selected,sizeof selected)) return 1;
            snprintf(path,sizeof path,"%s/" IZ_LAST_LAUNCH_LOG,selected);
            const char *error=NULL;
            IzDiagnosticLog view={0};
            if (!iz_locate_last_launch_report(&folders,game.title,path,sizeof path,&error) ||
                !iz_read_last_launch_log(path,&view,&error)) {
                printf("View error: %s\n",error);
                return 0;
            }
            printf("Report %s\n",path);
            free(view.text);
        }
        if (getenv("OFFER")) {
            IzReturnSnapshot offer={0};
            bool available=iz_return_snapshot_offer(path,game.title,&offer);
            printf("offer %u slot %u\n",(unsigned)available,offer.slot);
            if (getenv("CONFIRM") && available) {
                if (getenv("WRONG_NONCE")) offer.nonce++;
                if (getenv("WRONG_SLOT")) offer.slot=offer.slot%9+1;
                IzSaveBackupResult result=iz_commit_return_snapshot(&offer,detail,sizeof detail);
                printf("copy %u: %s\n",(unsigned)result,detail);
            }
            return 0;
        }
        FILE *f=fopen(path,"rb");
        if (!f) return 1;
        size_t n=fread(raw,1,sizeof raw-1,f);
        if (!feof(f) || ferror(f) || fclose(f)) return 1;
        raw[n]=0;
        if (getenv("EXPORT")) {
            IzDiagnosticLog view = {0};
            const char *error;
            char name[IZ_LOG_EXPORT_NAME_CAP];
            if (!iz_read_diagnostic_log(path,&view,&error)) return 1;
            iz_append_launch_recovery(path,game.title,&view);
            bool ok=iz_export_diagnostic_view(&view,"exports","Fixture","Last Launch",name);
            free(view.text);
            if (!ok) return 1;
        }
        IzRecoveryPhase p=iz_read_recovery(path,raw,game.title,detail,sizeof detail);
        printf("%d\n%s\n%s\n",p,iz_recovery_description(p) ? iz_recovery_description(p) : "legacy",detail);
        return 0;
    }
    BrLaunchState state;
    const u64 donor = test_program("STAGE_DONOR", 0x1000);
    const bool defaults=getenv("DONOR_DEFAULTS")!=NULL;
    if (defaults) { game.kind=2; game.title=UINT64_C(0x04008e001f098000); game_srs_known=1; game_srs=4096; }
    int result=move_in(test_program("STAGE_PROGRAM", 0x1000),donor,&state,defaults);
    if (!result && defaults && !stage_native_resources(&state,NULL,0)) result=-1;
    if (!result && getenv("SAVE_EXCHANGE")) {
        state.donor = folder_of(donor);
        state.saves = state.save_roster = 1;
        result = state_write(&state);
    }
    if (result<0) fprintf(stderr,"%s\n",why);
    return result<0;
}
'''
    file = tmp/'stock.c'; obj=tmp/'stock.o'; file.write_text(src)
    subprocess.run(cc+['-c',file,'-o',obj],cwd=ROOT,check=True)
    return obj


def check_running_recovery(tmp, exe, synthetic):
    sd = Path("sdmc:")
    home = sd / "guest"
    state = sd / "switch/nx2-brerun/.layered"
    previous = state.with_name(state.name + ".previous")
    image = synthetic({"live-data": b"staged game"})
    close_notice = "The previous LayeredFS game is still open"
    program = "0400000000001888"
    donor = "0100000000001111"
    content = sd / "kaihen/contents/0400000000001000"
    held = content.with_name(content.name + ".kept")

    def put(card, name, data):
        path = card / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)

    def run(card, action, original, data, expected=0, **env):
        result = subprocess.run([exe, action, str(original), str(data)], cwd=card, capture_output=True, text=True,
                                env={**os.environ, "OLD": "1", "PUBLIC_RECOVERY": "1", **env})
        assert result.returncode == expected, (action, card.name, env, result.returncode, result.stdout, result.stderr)
        return result.stdout + result.stderr

    probe_card = tmp / "recovery-journal-card"
    (probe_card / sd).mkdir(parents=True)
    restore_log = sd / "switch/nx2-brerun/layered-restore.txt"
    assert "busy=0" in run(probe_card, "probe", home, sd)
    run(probe_card, "restore", home, sd)
    put(probe_card, restore_log, b"prior recovery log")
    foreign = sd / "nx2-flow/.layered"
    journals = (state, previous, foreign, sd / "nx2/.layered", sd / "nx2-relink/.layered",
                sd / "switch/nx2-brerun-test/.layered")
    put(probe_card, foreign, b"partial")
    assert "busy=1" in run(probe_card, "probe", home, sd)
    message = run(probe_card, "restore", home, sd, 1)
    assert "launcher that last used the donor" in message and "Reopen NX2-flow" not in message
    assert "SD:/nx2-flow/.layered" in message and "SD:/switch/nx2-brerun/.layered" not in message
    assert "Cannot check local recovery" in run(probe_card, "restore", home, sd, 1, JOURNAL_IO_ERROR=str(state))
    assert (probe_card / foreign).read_bytes() == b"partial"
    assert (probe_card / restore_log).read_bytes() == b"prior recovery log"
    (probe_card / foreign).unlink()
    assert "busy=0" in run(probe_card, "probe", home, sd)
    for journal in journals:
        inject = {"JOURNAL_IO_ERROR": str(journal)}
        assert "busy=1" in run(probe_card, "probe", home, sd, **inject)
        assert "Could not check the LayeredFS recovery journals" in run(probe_card, "restore", home, sd, 1, **inject)
        assert (probe_card / restore_log).read_bytes() == b"prior recovery log"
    malformed = probe_card / previous
    malformed.mkdir()
    assert "busy=1" in run(probe_card, "probe", home, sd)
    assert "Could not check the LayeredFS recovery journals" in run(probe_card, "restore", home, sd, 1)
    assert (probe_card / restore_log).read_bytes() == b"prior recovery log"
    malformed.rmdir()
    assert "busy=0" in run(probe_card, "probe", home, sd)

    layouts = ("switch/nx2-brerun", "iz2s/modules/nx2-brerun")
    for i, layout in enumerate(layouts):
        card = tmp / f"live-recovery-{i}"
        data = sd / layout / "contents/0100000000010000"
        alternate = sd / layouts[1 - i] / data.name
        report = data / "last-layered-launch.txt"
        receipt = data / "last-layered-recovery.txt"
        user_save = data / "saves/slot-1/user/save"
        alternate_save = alternate / "saves/slot-1/user/save"
        exported = data / "saves/slot-1/guest-export"
        put(card, home / "exefs/main", b"guest code")
        put(card, home / "romfs.bin", image)
        put(card, content / "romfs/donor.txt", b"donor original")
        put(card, user_save, b"recorded slot progress")
        put(card, alternate_save, b"alternate layout progress")
        staged = {"STAGE_PROGRAM": program, "STAGE_DONOR": donor, "SAVE_EXCHANGE": "1", "NONCE": "fc10"}
        run(card, "report", home, data, **staged, UNRESOLVED="1")
        run(card, "stage", home, data, **staged)
        journal = state if not i else previous
        if i:
            (card / state).rename(card / previous)
        before = (card / journal).read_bytes()
        old_receipt = (card / receipt).read_bytes()
        old_report = (card / report).read_bytes()
        assert b"report_v1\t" in before and f"{donor} {program}\n".encode() in before
        assert b"saves\t1\n" in before

        assert "busy=1" in run(card, "probe", home, data)
        claim = f"nx2-flow layered 1\nhome\tother\nfolder\t{donor}\n".encode()
        put(card, foreign, claim)
        message = run(card, "restore", home, data, 1, RECOVERY_MUST_NOT_TOUCH_SAVES="1")
        assert "Two recovery records" in message and "check both launchers" in message
        assert "SD:/nx2-flow/.layered" in message and "Reopen NX2-flow" not in message
        assert (card / foreign).read_bytes() == claim and (card / journal).read_bytes() == before
        assert (card / held / "romfs/donor.txt").read_bytes() == b"donor original"
        assert (card / user_save).read_bytes() == b"recorded slot progress"
        (card / foreign).unlink()
        message = run(card, "restore", home, data, 1, JOURNAL_IO_ERROR=str(journals[-1]),
                      RECOVERY_MUST_NOT_TOUCH_SAVES="1")
        assert "Could not check the LayeredFS recovery journals" in message
        assert (card / journal).read_bytes() == before and (card / user_save).read_bytes() == b"recorded slot progress"
        assert (card / held / "romfs/donor.txt").read_bytes() == b"donor original"

        for running in (content.name, program, donor, "0100000000001000"):
            message = run(card, "restore", home, alternate, 1, **staged, RUNNING_PROGRAM=running,
                          RECOVERY_MUST_NOT_TOUCH_SAVES="1")
            assert close_notice in message
            assert (card / journal).read_bytes() == before and (card / receipt).read_bytes() == old_receipt
            assert (card / report).read_bytes() == old_report
            assert (card / content / "exefs/main").read_bytes() == b"guest code"
            assert (card / content / "romfs.bin").read_bytes() == image
            assert (card / held / "romfs/donor.txt").read_bytes() == b"donor original"
            assert not (card / home / "exefs/main").exists() and not (card / exported).exists()
            assert (card / user_save).read_bytes() == b"recorded slot progress"
            assert (card / alternate_save).read_bytes() == b"alternate layout progress"

        # A record from the other BreRun installation must block recovery.
        conflict = sd / 'switch/nx2-brerun-test' / journal.name
        put(card, conflict, before)
        run(card, "restore", home, alternate, 1, **staged, RECOVERY_MUST_NOT_TOUCH_SAVES="1")
        assert (card / conflict).read_bytes() == before == (card / journal).read_bytes()
        (card / conflict).unlink()
        assert close_notice in run(card, "restore", home, alternate, 1, **staged,
                                   RUNNING_PROGRAM=donor, RECOVERY_MUST_NOT_TOUCH_SAVES="1")
        assert (card / journal).read_bytes() == before
        # A different program family or no observed application allows the same recovery to finish.
        running = "0400000000002888" if not i else "0"
        message = run(card, "restore", home, alternate, **staged, RUNNING_PROGRAM=running)
        assert (card / restore_log).exists()
        assert close_notice not in message and not (card / state).exists() and not (card / previous).exists()
        assert b"\nrestored\n" in (card / receipt).read_bytes()
        assert (card / home / "exefs/main").read_bytes() == b"guest code"
        assert (card / home / "romfs.bin").read_bytes() == image and not (card / held).exists()
        assert (card / content / "romfs/donor.txt").read_bytes() == b"donor original"
        assert (card / user_save).read_bytes() == b"recorded slot progress"
        assert (card / exported).read_bytes() == b"guest save from donor"
        assert (card / alternate_save).read_bytes() == b"alternate layout progress"

        file_only = {"STAGE_PROGRAM": program, "STAGE_DONOR": donor, "NONCE": "fc11"}
        run(card, "report", home, data, **file_only, UNRESOLVED="1")
        run(card, "stage", home, data, **file_only)
        before = (card / state).read_bytes()
        binding = f"{donor} {program}\n".encode()
        assert binding in before and b"donor\t0000000000000000\n" in before and b"saves\t0\n" in before
        message = run(card, "restore", home, data, 1, **file_only, RUNNING_PROGRAM=donor)
        assert close_notice in message and (card / state).read_bytes() == before
        # A conflicting optional report must not veto an otherwise safe return.
        bad_program = "0400000000004888"
        (card / state).write_bytes(before.replace(binding, f"{donor} {bad_program}\n".encode()))
        running = bad_program if not i else donor
        message = run(card, "restore", home, data, **file_only, RUNNING_PROGRAM=running)
        assert close_notice not in message and not (card / state).exists()
        assert (card / home / "exefs/main").read_bytes() == b"guest code"
        assert (card / content / "romfs/donor.txt").read_bytes() == b"donor original"
        assert (card / user_save).read_bytes() == b"recorded slot progress"

        for old_root in ("nx2", "nx2-relink"):
            card = tmp / f"live-legacy-{i}-{old_root}"
            legacy = sd / old_root / ".layered"
            original = legacy.parent / "fixture"
            legacy_title = "0100000000003000"
            source = sd / "kaihen/contents" / legacy_title
            parked = source.with_name(source.name + ".kept")
            record = f"fixture {legacy_title} 1\n".encode()
            put(card, legacy, record)
            (card / original).mkdir()
            put(card, source / "exefs/main", b"legacy guest code")
            put(card, source / "romfs.bin", image)
            put(card, parked / "romfs/donor.txt", b"legacy donor original")
            put(card, user_save, b"do not replace")
            for broken in (record.rstrip()+b" unreadable\n", record.replace(b"fixture",b".."),
                           record.replace(b" 1\n",b" 1 0000000000003000 1 4 garbage\n")):
                put(card, legacy, broken)
                run(card, "restore", original, data, 1)
                assert (card / legacy).read_bytes() == broken
                assert (card / source / "exefs/main").read_bytes() == b"legacy guest code"
                assert (card / source / "romfs.bin").read_bytes() == image
                assert (card / parked / "romfs/donor.txt").read_bytes() == b"legacy donor original"
                assert (card / user_save).read_bytes() == b"do not replace"
            put(card, legacy, record)
            message = run(card, "restore", original, data, 1, RUNNING_PROGRAM="0100000000003002")
            assert close_notice in message and (card / legacy).read_bytes() == record
            assert (card / source / "exefs/main").read_bytes() == b"legacy guest code"
            assert (card / source / "romfs.bin").read_bytes() == image
            assert (card / parked / "romfs/donor.txt").read_bytes() == b"legacy donor original"
            assert (card / user_save).read_bytes() == b"do not replace"
            assert not (card / original / "exefs").exists()
            run(card, "restore", original, data, RUNNING_PROGRAM="0")
            assert not (card / legacy).exists() and not (card / parked).exists()
            assert (card / original / "exefs/main").read_bytes() == b"legacy guest code"
            assert (card / original / "romfs.bin").read_bytes() == image
            assert (card / source / "romfs/donor.txt").read_bytes() == b"legacy donor original"
            assert (card / user_save).read_bytes() == b"do not replace"
    print("Both SD layouts deferred public modern and legacy donor recovery while their program was live and retried once clear.")


def check_patch_copy_errors(tmp, exe, synthetic):
    card = tmp/'patch-copy-failure'
    sd = Path('sdmc:')
    data = sd/'switch/nx2-brerun/contents/0100000000010000'
    home = sd/'guest'
    donor = sd/'kaihen/contents/0000000000001000'
    generated = sd/'kaihen/exefs_patches/nx2-brerun'
    journal = sd/'switch/nx2-brerun/.layered'
    originals = {home/'romfs.bin': synthetic({'file': b'guest data'}),
                 donor/'romfs/keep': b'donor data', data/'saves/slot-1/profile': b'saved game',
                 generated.parent/'other-pack/ffff.ips': b'other pack'}
    patches = {}
    for module, name in [('main', '1234'), ('subsdk0', '5678'), ('subsdk1', '3456'), ('subsdk2', '7890')]:
        # Inert module metadata and file contents. The normal selection reader
        # checks the prepared module ID and the selected file's recorded digest.
        metadata = bytearray(512)
        metadata[:4] = b'NSO0'
        metadata[0x40:0x42] = bytes.fromhex(name)
        struct.pack_into('<III', metadata, 0x10, 256, 0, 256)
        originals[home/'exefs'/module] = bytes(metadata)
        filename = name + '.ips'
        contents = b'PATCH' + bytes.fromhex('0001100001') + b'D' + b'EOF'
        if module in ('main', 'subsdk0'):
            patches[filename] = contents
        originals[data/'exefs_patches'/filename] = contents
    for path, contents in originals.items():
        (card/path).parent.mkdir(parents=True, exist_ok=True)
        (card/path).write_bytes(contents)
    (card/journal.parent).mkdir(parents=True, exist_ok=True)

    def run(action, expected=0, **env):
        result = subprocess.run([exe, action, home, data], cwd=card, capture_output=True, text=True,
                                env={**os.environ, 'OLD':'1', **env})
        assert result.returncode == expected, (action, expected, result.returncode, result.stderr)
        return result.stderr

    for filename in ('1234.ips', '5678.ips', '3456.ips', '7890.ips'):
        run('toggle-patch', PATCH_NAME=filename)
        if filename != '3456.ips':  # Leave this patch paused in the normal catalog.
            run('toggle-patch', PATCH_NAME=filename)
    changed = home/'exefs/subsdk2'
    updated = bytearray(originals[changed]); updated[0x40:0x42] = bytes.fromhex('eeee')
    originals[changed] = bytes(updated)
    (card/changed).write_bytes(updated)  # Its previously selected patch now has a different Build ID.
    choices = card/data/'.brerun-paused-ips'
    markers = sorted(item.name for item in choices.iterdir())
    assert len(markers) == 4

    def restored():
        assert not (card/journal).exists() and not (card/generated).exists()
        assert sorted(item.name for item in choices.iterdir()) == markers
        for path, contents in originals.items():
            assert (card/path).read_bytes() == contents, path

    for fault in ('full', 'io'):
        extra = {'JOURNAL_IO_ERROR': str(generated)} if fault == 'io' else {}
        message = run('stage', 1, PATCH_COPY_ERROR=fault, **extra)
        assert 'Could not finish copying game patches' in message
        if extra:
            assert 'finish recovery' in message and (card/journal).is_file()
            staged = list((card/generated).iterdir())
            assert len(staged) == 1 and staged[0].read_bytes() == patches[staged[0].name]
            run('restore', PUBLIC_RECOVERY='1')
        restored()
        run('stage')
        assert {file.name:file.read_bytes() for file in (card/generated).iterdir()} == patches
        run('restore', PUBLIC_RECOVERY='1')
        restored()
    run('stage')
    assert (card/journal).read_bytes().startswith(b'nx2-brerun layered 1\n')
    run('restore', PUBLIC_RECOVERY='1')
    restored()
    # A pre-existing host patch directory is never taken over by this attempt.
    (card/generated).mkdir()
    foreign = card/generated/'existing.ips'
    foreign.write_bytes(b'pre-existing user file')
    run('stage'); run('restore', PUBLIC_RECOVERY='1')
    assert list((card/generated).iterdir()) == [foreign] and foreign.read_bytes() == b'pre-existing user file'
    print('Selected patch copies stopped on ENOSPC and EIO. Journal recovery and retry preserved originals and donor files.')


def check_stock_launch(tmp,exe,synthetic,read_image):
    for short, install, split in [('kaihen','switch/nx2-brerun',False),('iz2s','iz2s/modules/nx2-brerun',True)]:
        card=tmp/('card-'+short); card.mkdir()
        sd=Path('sdmc:')
        data=sd/install/'contents/0100000000010000'; home=sd/'guest'
        donor=sd/'kaihen/contents/0000000000001000'; state=card/sd/'switch/nx2-brerun/.layered'
        cache=data/'.brerun-resource-cache-v1/active/romfs.bin'
        save='saves/slot-1'
        def put(path,contents):
            out=card/path;out.parent.mkdir(parents=True,exist_ok=True);out.write_bytes(contents)
        def run(action,rc=0,app_data=data,**env):
            result=subprocess.run([exe,action,str(home),str(app_data)],cwd=card,capture_output=True,text=True,
                                  env={**os.environ,**({} if split else {'BARE_SLOT':'1'}),**env})
            assert result.returncode==rc,(action,env,rc,result.returncode,result.stdout,result.stderr)
        base=synthetic({'orig':b'x'*(25000 if split else 20),'shared':b'base'})
        update=synthetic({'shared':b'update','updated':b'present'})
        put(home/'romfs.bin',base);put(home/'romfs.layer.bin',update);put(home/'exefs/main',b'guest code')
        put(home/'romfs/shared',b'loose');put(home/'romfs.whole',b'original marker')
        put(data/'romfs/shared',b'chosen mod');put(data/save/'user/save',b'progress')
        put(donor/'romfs/donor.txt',b'donor resource')
        run('build')
        assert (card/cache).is_dir()==split
        run('stage',1,NO_ROOM='1')
        assert not state.exists() and (card/cache).exists()
        for stop in ('stock-staged',None):
            run('stage',86 if stop else 0,**({'CUT':stop} if stop else {}))
            assert 'romfs_source\tprepared-image-v1\n' in state.read_text()
            assert not (card/cache).exists()
            assert read_image(card/donor/'romfs.bin')['shared']==b'chosen mod'
            assert (card/home/'romfs.bin').read_bytes()==base and (card/home/'romfs.layer.bin').read_bytes()==update
            assert (card/home/'romfs.whole').read_bytes()==b'original marker'
            if not stop:
                original_journal=state.read_bytes()
                stripped=original_journal.replace(b'romfs_source\tprepared-image-v1\n',b'')
                state.write_bytes(stripped); run('restore',1)
                assert not (card/cache).exists() and (card/donor/'romfs.bin').exists()
                state.write_bytes(original_journal)
                assert (card/donor/'romfs.replace').read_bytes()==b''
                assert not (card/donor/'romfs').exists() and not (card/donor/'nx2.ini').exists()
                # A replacement at the cache destination must never be overwritten.
                put(cache,b'foreign');run('restore',1); assert (card/cache).read_bytes()==b'foreign'
                (card/cache).unlink()
                # An edited staged image must stay available for inspection and retry.
                checked=card/donor/'romfs.bin'
                if split: checked=checked/'00'
                before=checked.read_bytes(); checked.write_bytes(b'!'+before[1:])
                run('restore',1); assert checked.read_bytes()[0]==ord('!')
                checked.write_bytes(before)
            run('restore',86,CUT='stock-returned')
            run('restore')
            assert not state.exists() and read_image(card/cache)['updated']==b'present'
            assert (card/donor/'romfs/donor.txt').read_bytes()==b'donor resource'
            assert (card/home/'exefs/main').read_bytes()==b'guest code'
            assert (card/data/save/'user/save').read_bytes()==b'progress'
        # Separate processes exercise the real journal on both sides of each rename.
        original=b"guest descriptor"
        native_id='040012f028bc2000'
        native=sd/'kaihen/contents'/native_id
        defaults={'DONOR_DEFAULTS':'1','STAGE_PROGRAM':native_id,'STAGE_DONOR':native_id}
        put(native/'exefs/main.npdm',b'donor descriptor')
        put(home/'exefs/main.npdm',original)
        for cut,rc in [('memory-planned',81),('memory-parked',82),('',0)]:
            run('stage',rc,CUT=cut,**defaults)
            journal=state.read_bytes()
            line=next(x for x in journal.splitlines(True) if x.startswith(b'native_memory2\t'))
            assert line.startswith(b'native_memory2\t3 ') and line.endswith(b' 00000000\n')
            assert not list((card/native/'exefs').glob('main.npdm.srs.*'))
            if cut=='memory-planned':
                assert (card/native/'exefs/main.npdm').read_bytes()==original
            else:
                backup=card/native/'.brerun-memory.original'
                assert backup.read_bytes()==original and not (card/native/'exefs/main.npdm').exists()
                for bad in [line+line, line.replace(b' 00000000\n',b' 00000001\n')]:
                    state.write_bytes(journal.replace(line,bad))
                    run('restore',1)
                    assert backup.read_bytes()==original and state.exists()
                state.write_bytes(journal)
                run('restore',83,CUT='memory-returned')
                assert (card/native/'exefs/main.npdm').read_bytes()==original
            run('restore')
            assert not state.exists() and (card/home/'exefs/main.npdm').read_bytes()==original
            assert (card/native/'exefs/main.npdm').read_bytes()==b'donor descriptor'
            assert (card/data/save/'user/save').read_bytes()==b'progress'
        (card/home/'exefs/main.npdm').unlink()
        run('stage',**defaults)
        assert b'native_memory2' not in state.read_bytes() and not (card/native/'exefs/main.npdm').exists()
        run('restore')
        assert not (card/home/'exefs/main.npdm').exists()
        assert (card/native/'exefs/main.npdm').read_bytes()==b'donor descriptor'
        # An unconfirmed older host rejects selected resources, then uses its ordinary route after disabling them.
        run('stage',1,OLD='1')
        (card/data/'romfs/shared').unlink()
        (card/data/'romfs').rmdir()
        run('stage',OLD='1')
        assert b'romfs_loan' not in state.read_bytes() and (card/cache).exists()
        assert (card/donor/'romfs.bin').read_bytes()==base
        run('restore')
        assert (card/home/'romfs.bin').read_bytes()==base and (card/cache).exists()
        exchange={'OLD':'1','SAVE_EXCHANGE':'1'}
        live=card/data/save/'user/save'
        exported=card/data/save/'guest-export'
        pending=state.with_suffix('.tmp')
        run('stage',**exchange)
        run('restore',ROLLBACK='1',**exchange)
        assert not exported.exists(), 'Rollback exported a guest save although launch was cancelled'
        run('stage',**exchange)
        before=state.read_bytes()
        assert b'\nsaves\t1\n' in before
        pending.mkdir()
        run('restore',1,ROLLBACK='1',**exchange)
        assert state.read_bytes()==before and not exported.exists()
        assert (card/donor/'exefs/main').read_bytes()==b'guest code'
        pending.rmdir()
        run('restore',87,ROLLBACK='1',CUT='save-restore',**exchange)
        assert b'\nsaves\t2\n' in state.read_bytes() and not exported.exists()
        # A fresh launcher process must still use donor-only rollback.
        run('restore',**exchange)
        assert not state.exists() and not exported.exists() and live.read_bytes()==b'progress'
        assert (card/donor/'romfs/donor.txt').read_bytes()==b'donor resource'
        run('stage',**exchange)
        run('restore',**exchange)
        assert not state.exists() and exported.read_bytes()==b'guest save from donor'
        assert live.read_bytes()==b'progress'
        # If the global journal could not be replaced, the completed rollback
        # intent still belongs to the slot recorded by that journal.
        exported.unlink()
        cancelled={**exchange,'NONCE':'c010'}
        run('report',**cancelled)
        run('stage',**cancelled)
        before=state.read_bytes()
        pending.mkdir()
        run('restore',1,ROLLBACK='1',**cancelled)
        receipt=card/data/'last-layered-recovery.txt'
        assert b'\nrollback-incomplete\n' in receipt.read_bytes()
        assert state.read_bytes()==before and b'\nsaves\t1\n' in before
        pending.rmdir()
        alternate_install='iz2s/modules/nx2-brerun' if short=='kaihen' else 'switch/nx2-brerun'
        other=sd/alternate_install/data.name
        put(other/'saves/slot-1/unrelated/save',b'other installation progress')
        if short=='kaihen':
            put(sd/'iz2s/iz2sciv-sd-manifest.json',b'{"format":"iz2sciv.sd.v1"}')
        run('restore',app_data=other,**cancelled)
        assert not state.exists() and not exported.exists(), (short, 'Recorded cancellation exported the donor save')
        assert b'\nrolled-back\n' in receipt.read_bytes()
        assert (card/other/'saves/slot-1/unrelated/save').read_bytes()==b'other installation progress'

        cancelled={**exchange,'NONCE':'c011'}
        run('report',**cancelled)
        run('stage',**cancelled)
        before=state.read_bytes()
        run('restore',88,ROLLBACK='1',CUT='rollback-journal',**cancelled)
        assert state.read_bytes()==before and b'\nrolling-back\n' in receipt.read_bytes()
        run('restore',app_data=other,**cancelled)
        assert not state.exists() and not exported.exists() and b'\nrolled-back\n' in receipt.read_bytes()

        played={**exchange,'NONCE':'c012'}
        old_receipt=receipt.read_bytes().replace(b'\nrolled-back\n',b'\nrolling-back\n')
        run('report',**played)
        run('stage',**played)
        # A stale exact-filename receipt and a different installation must not suppress a normal export.
        receipt.write_bytes(old_receipt)
        put(other/receipt.name,old_receipt.replace(b'000000000000c011',b'000000000000c012').replace(str(data).encode(),str(other).encode()))
        run('restore',app_data=other,**played)
        assert not state.exists() and exported.read_bytes()==b'guest save from donor'
        assert (card/other/'saves/slot-1/unrelated/save').read_bytes()==b'other installation progress'
    print('Standard whole-image move, real journal recovery, space, split output and refusals passed for both SD layouts.')
    print('Save exchange honored the recorded rollback intent after a failed journal update and process cuts, including when reopening from the other layout.')
    check_running_recovery(tmp, exe, synthetic)
    check_patch_copy_errors(tmp, exe, synthetic)
