#!/usr/bin/env python3
"""Exercise the actual recovery-status helper with host files and an audit mock."""
import os
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/layered/upstream/lfs_run.c").read_text()
core = (root / "src/layered/upstream/lfs_core.h").read_text()
version_start = core.index("enum { SAVE_DIGEST_SIZE")
save_versions = core[version_start:core.index("};", version_start) + len("};")]
start = source.index("static bool runtime_status_value(")
end = source.index("\n}\n", source.index("static void br_lfs_check_direct_saves(", start)) + 3
def function(name):
    start = source.rfind("\n", 0, source.index(name + "(")) + 1
    return source[start:source.index("\n}\n", start) + 3]

br_lfs_type = source[source.index("enum { BR_LFS_ROMFS_SOURCE_CAPACITY"):source.index("#define BR_LFS_STATE_PREVIOUS")]
journal = function("state_write") + function("state_read")
preamble = r'''
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "external_cache.h"
typedef uint64_t u64;
#include "layered/native_resources.h"
BR_LFS_TYPE
#include "layered/recovery_paths.h"
#define BR_LFS_STATE IZ_LFS_JOURNAL
#define BR_LFS_STATE_PREVIOUS BR_LFS_STATE ".previous"
static bool is_dir(const char *path) {struct stat st;return !stat(path,&st)&&S_ISDIR(st.st_mode);}
static u64 folder_of(u64 id) {return id&~UINT64_C(0xfff);}
static bool switch_romfs_source(const char *path) {(void)path;return false;}
static unsigned runtime_opens;
static FILE *tracked_fopen(const char *path,const char *mode) {
    if(strstr(path,".brerun-runtime.txt")) runtime_opens++;
    return fopen(path,mode);
}
#define fopen tracked_fopen
typedef enum { IZ_DONOR_AUDIT_ERROR=-1, IZ_DONOR_AUDIT_SAME=0, IZ_DONOR_AUDIT_CHANGED=1, IZ_DONOR_AUDIT_EMPTY_ACCOUNT=2 } IzDonorAuditResult;
static IzDonorAuditResult audit_result;
static unsigned audit_calls;
static char recovery_save_warning[300];
static char log_text[4096];
static void say(const char *format, ...) {
    va_list args; va_start(args, format);
    const size_t used = strlen(log_text);
    vsnprintf(log_text + used, sizeof log_text - used, format, args);
    va_end(args);
}
static IzDonorAuditResult iz_donor_save_audit_after(const char *slot, uint64_t donor, uint64_t attempt, char *out, size_t capacity) {
    assert(!strcmp(slot, "slot") && donor==42 && attempt==7);
    ++audit_calls;
    snprintf(out, capacity, "mock audit result %d", audit_result);
    return audit_result;
}
'''
harness = r'''
#undef fopen
static BrLaunchState state = {.sdsaves=1,.slot="slot",.donor=42,.save_audit_attempt=7};
static void check(bool warning) {
    recovery_save_warning[0]=0;
    log_text[0]=0;
    unsigned before=audit_calls, before_opens=runtime_opens;
    br_lfs_check_direct_saves(&state);
    assert(audit_calls==before+1);
    assert(runtime_opens==before_opens+(state.stock_standin?0:1));
    assert((recovery_save_warning[0]!=0)==warning);
}
static void put(const char *text, size_t size) {
    char data[256]={0};
    assert(strlen(text)<sizeof data && size<=sizeof data);
    strcpy(data,text);
    FILE *f=fopen("slot/.brerun-runtime.txt","wb"); assert(f);
    assert(fwrite(data,1,size,f)==size && !fclose(f));
}
static void check_journal(const char *header, const char *folder, const char *extra, bool ok) {
    FILE *f=fopen(BR_LFS_STATE,"wb"); assert(f);
    // Exercise a different field order.
    assert(fprintf(f,"%s\nhome\tprepared\nfolder\t%s\nkept\t1\ndonor\t000000000000002a\nsaves\t1\n%s",
                   header,folder,extra)>0 && !fclose(f));
    BrLaunchState read;
    assert(state_read(&read)==(ok?1:-1));
}
int main(void) {
    assert(!mkdir("slot",0700));
    assert(!mkdir("sdmc:",0700));
    assert(!mkdir("sdmc:/switch",0700));
    assert(!mkdir(KAIHEN_APP_ROOT,0700));
    const char *signature="nx2-brerun layered 1", *folder="0000000000001000";
    const char *rest="slot\tslot\nmods\t\npatches\t\nromfs_dir\t0\n";
    check_journal("nx2-brerun layered 2",folder,rest,false);
    check_journal(signature,folder,rest,true);
    check_journal(signature,folder,"slot\tslot\n",false);
    check_journal("bad header",folder,rest,false);
    check_journal(signature,"0000000000001000?",rest,false);
    check_journal(signature,"0000000000001000\rignored",rest,false);
    char edited[512];
    const char *bad[]={"kept\t0","donor\t0000000000000000","slot\tother","mods\toverride","patches\textra",
                       "romfs_dir\t1","sdsaves\t1","native_memory2\t3 0 0","native_memory2\t3 00000000 00000000x"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;++i) {
        snprintf(edited,sizeof edited,"%s%s\n",rest,bad[i]);
        check_journal(signature,folder,edited,false);
    }
    snprintf(edited,sizeof edited,"slot\t%0300d\nmods\t\npatches\t\nromfs_dir\t0\n",0);
    check_journal(signature,folder,edited,false);
    check_journal(signature,folder,"slot\tslot\nmods\t\npatches\t\nromfs_dir\t2\n",false);
    check_journal(signature,folder,"slot\tslot\nmods\t\npatches\t\nromfs_dir\t1\nreport_v1\tbad\n",true);
    strcpy(state.home,"prepared"); state.folder=0x1000;
    BrLaunchState restored;
    assert(!state_write(&state) && state_read(&restored)==1);
#ifdef IZ_BRERUN_TEST_INSTALL
    assert(!strcmp(BR_LFS_STATE,"sdmc:/switch/nx2-brerun-test/.layered"));
#else
    assert(!strcmp(BR_LFS_STATE,"sdmc:/switch/nx2-brerun/.layered"));
#endif
    assert(access("sdmc:/switch/.layered",F_OK) && errno==ENOENT);
    assert(restored.sdsaves && !restored.stock_standin && restored.save_audit_attempt==7);
    state.stock_standin=1;
    BrLaunchState invalid_state=state;
    memset(invalid_state.home,'x',sizeof invalid_state.home);
    assert(state_write(&invalid_state)==-1 && state_read(&restored)==1 && !restored.stock_standin);
    invalid_state=state;
    strcpy(invalid_state.mods,"name\nsaves\t2");
    assert(state_write(&invalid_state)==-1 && state_read(&restored)==1 && !restored.stock_standin);
    // Stale directories and links must never be treated as journal files.
    assert(!mkdir(BR_LFS_STATE ".tmp",0700));
    assert(state_write(&state)==-1 && !rmdir(BR_LFS_STATE ".tmp"));
    assert(!symlink(".layered",BR_LFS_STATE ".tmp"));
    assert(state_write(&state)==-1 && state_read(&restored)==1 && !restored.stock_standin);
    assert(!unlink(BR_LFS_STATE ".tmp"));
    BrJournalText oversized={0};
    br_journal_add(&oversized,"%05000d",7);
    assert(!br_journal_stage(BR_LFS_STATE ".tmp",&oversized));
    assert(access(BR_LFS_STATE ".tmp",F_OK) && errno==ENOENT);
    // Never delete a directory in place of a recovery record, even on first publication.
    assert(!mkdir(BR_LFS_STATE_PREVIOUS,0700));
    assert(state_write(&state)==-1 && state_read(&restored)==1 && !restored.stock_standin);
    assert(!unlink(BR_LFS_STATE));
    assert(state_write(&state)==-1 && access(BR_LFS_STATE,F_OK)==-1 && errno==ENOENT);
    assert(!rmdir(BR_LFS_STATE_PREVIOUS));
    assert(!state_write(&state) && state_read(&restored)==1);
    assert(restored.sdsaves && restored.stock_standin && restored.save_audit_attempt==7);
    state.stock_standin=0; state.sdsaves=0; state.saves=1; state.save_audit_attempt=0;
    assert(!state_write(&state) && state_read(&restored)==1); // Old swap journal is still valid.
    assert(restored.saves==1 && !restored.stock_standin && !restored.sdsaves);
    state.stock_standin=1; assert(!state_write(&state) && state_read(&restored)==-1);
    state.sdsaves=1; assert(!state_write(&state) && state_read(&restored)==-1); // SD+swap is contradictory.
    state.stock_standin=0; state.saves=0; state.save_audit_attempt=7;
    assert(!state_write(&state));
    FILE *invalid=fopen(BR_LFS_STATE,"a"); assert(invalid);
    assert(fputs("stock_standin\t0\n",invalid)>=0 && !fclose(invalid));
    assert(state_read(&restored)==-1);
    check(true); // Missing status cannot imply successful startup.
    put("NXBR-SD1\nstate=ready\n",20); check(true); // Truncated report.
    put("BAD-HEADER\nstate=ready\n",256); check(true);
    put("NXBR-SD1\nstate=ready\n",256); check(false);
    put("NXBR-SD1\nstate=account-open\n",256); check(false);
    put("NXBR-SD1\nstate=commit-ok\n",256); check(false);
    put("NXBR-SD1\nstate=io-error\n",256); check(true);
    put("NXBR-SD1\nstate=hook-install-failed\n",256); check(true);
    assert(strstr(recovery_save_warning,"no failure stage"));
    put("NXBR-SD1\nstate=hook-install-failed\nresult=0007d402\n",256); check(true);
    assert(strstr(recovery_save_warning,"no failure stage") && !strstr(recovery_save_warning,"0x0007d402"));
    put("NXBR-SD1\nstate=hook-install-failed\nstage=write-sites\ndetail=code-write-failed\nresult=00000123\n",256); check(true);
    assert(strstr(recovery_save_warning,"write-sites") && strstr(recovery_save_warning,"code-write-failed") &&
        strstr(recovery_save_warning,"0x00000123"));
    assert(strstr(log_text,"stage=write-sites\n") && strstr(log_text,"result=00000123\n"));
    audit_result=IZ_DONOR_AUDIT_CHANGED; check(true);
    assert(strstr(recovery_save_warning,"write-sites") && strstr(recovery_save_warning,"Donor saves changed"));
    audit_result=IZ_DONOR_AUDIT_ERROR; check(true);
    assert(strstr(recovery_save_warning,"0x00000123") && strstr(recovery_save_warning,"Donor save comparison failed"));
    audit_result=IZ_DONOR_AUDIT_SAME;
    put("NXBR-SD1\nstate=hook-install-failed\nstage=branch-range\ndetail=site-out-of-range\n",256); check(true);
    assert(strstr(recovery_save_warning,"branch-range") && strstr(recovery_save_warning,"site-out-of-range") &&
        !strstr(recovery_save_warning,"result 0x"));
    put("NXBR-SD1\nstate=hook-install-failed\nstage=sdk-query\nresult=not-hex!\n",256); check(true);
    assert(strstr(recovery_save_warning,"sdk-query") && !strstr(recovery_save_warning,"result 0x"));
    put("NXBR-SD1\nstate=launcher-awaiting-module\n",256); check(true);
    put("NXBR-SD1\nstate=initializing\n",256); check(true);
    put("NXBR-SD1\nstate=future-state\n",256); check(true);
    assert(strstr(recovery_save_warning,"unrecognized"));
    put("NXBR-SD1\nstate=ready\nstate=hook-install-failed\n",256); check(true);
    put("NXBR-SD1\nfake-state=ready\n",256); check(true);
    put("NXBR-SD1\nstate=ready-with-extra-text\n",256); check(true);
    put("NXBR-SD1\nstate=commit-ok\n",256);
    audit_result=IZ_DONOR_AUDIT_CHANGED; check(true);
    audit_result=IZ_DONOR_AUDIT_ERROR; check(true);
    // Stock upstream sessions never expect, read or modify the old custom report.
    state.stock_standin=1;
    assert(!unlink("slot/.brerun-runtime.txt"));
    audit_result=IZ_DONOR_AUDIT_SAME; check(false);
    assert(!strstr(log_text,"runtime"));
    put("NXBR-SD1\nstate=hook-install-failed\n",256); check(false);
    assert(!strstr(log_text,"runtime"));
    assert(!unlink("slot/.brerun-runtime.txt"));
    assert(!mkdir("slot/.brerun-runtime.txt",0700)); check(false);
    audit_result=IZ_DONOR_AUDIT_CHANGED; check(true);
    assert(strstr(recovery_save_warning,"donor's save list or files changed"));
    audit_result=IZ_DONOR_AUDIT_EMPTY_ACCOUNT; check(true);
    assert(strstr(recovery_save_warning,"new empty account save") && strstr(recovery_save_warning,"Previous saves match"));
    audit_result=IZ_DONOR_AUDIT_ERROR; check(true);
    assert(strstr(recovery_save_warning,"donor save comparison could not be completed"));
    assert(!strstr(recovery_save_warning,"runtime"));
    puts("SD recovery: legacy runtime diagnostics retained; stock sessions audit without runtime reports");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-runtime-report-") as temp:
    folder = Path(temp)
    test = folder / "test.c"
    test.write_text(preamble.replace("BR_LFS_TYPE", save_versions + "\n" + br_lfs_type) + journal + source[start:end] + harness)
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1")
    for profile, flags in [('full', []), ('test', ['-DIZ_BRERUN_TEST_INSTALL'])]:
        work = folder / profile
        work.mkdir()
        subprocess.run(["cc", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        *flags, "-ffunction-sections", "-fdata-sections", "-I", root / "src", test, root / "src/external_cache.c",
                        "-Wl,--gc-sections", "-lz", "-o", work / "run"], check=True)
        subprocess.run([str(work / "run")], cwd=work, env=env, check=True)
