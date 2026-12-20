"""Reproduce the installed 01 record / live 04 program mismatch using the launcher's donor picker."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
donors = (root / "src/layered/upstream/lfs_donor.h").read_text()
run = (root / "src/layered/upstream/lfs_run.c").read_text()
session = (root / "src/layered/session.c").read_text()


def section(data, start, end):
    offset = data.index(start)
    return data[offset:data.index(end, offset)]


code = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "layered/session.h"
#include "layered/host_donor.h"
typedef uint64_t u64;
typedef int32_t s32;
typedef struct { u64 application_id; } NsApplicationRecord;
typedef struct { u64 application_id; int meta_type; } NsApplicationContentMetaStatus;
typedef struct { char name[512]; } NacpLanguageEntry;
enum { NcmContentMetaType_Application = 0x80, NcmContentMetaType_Patch, MODE_RANDOM = IZ_DONOR_RANDOM,
       IZ_DONOR_MEMORY_SMALL = 0, IZ_DONOR_MEMORY_FITS = 2 };
#define R_FAILED(rc) ((rc) != 0)
static const u64 base = UINT64_C(0x010013c00e930000), edition = UINT64_C(0x040013c00e930000);
static const u64 ordinary = UINT64_C(0x0100001234567000);
static u64 process, host;
static bool paired, meta, edition_name;
static unsigned name_reads, previews;
static char last_log[192];
static const LfsGame *G;
static u64 folder_of(u64 id) { return id & ~UINT64_C(0xfff); }
uint64_t lfs_host_title(void) { return process; }
static int nsListApplicationRecord(NsApplicationRecord *records, int max, int offset, int *count) {
    assert(max >= 3);
    if (offset) { *count = 0; return 0; }
    records[0].application_id = base; records[1].application_id = ordinary;
    records[2].application_id = edition; *count = paired ? 3 : 2; return 0;
}
static int nsListApplicationContentMetaStatus(u64 id, int offset, NsApplicationContentMetaStatus *entries, int max, int *count) {
    *count = 0;
    if (id == base && meta) {
        memset(entries, 0, max * sizeof *entries);
        if (!offset) *count = max;
        else if (offset == max) { *count = 1; entries[0] = (NsApplicationContentMetaStatus){edition + 0x800, NcmContentMetaType_Patch}; }
    }
    return 0;
}
static void name_of(u64 id, char *out, size_t size) {
    ++name_reads;
    snprintf(out, size, "%s", id == base && edition_name ? "Hollow Knight: Silksong – Nintendo Switch 2 Edition" : "Standard Edition");
}
static int is_self(u64 id) { return id == G->title; }
static u64 missing, low_reserve, low_stack;
static int usable(u64 id) { return id!=missing; }
static int donor_fit(u64 id) { return id==low_stack ? IZ_DONOR_MEMORY_SMALL : IZ_DONOR_MEMORY_FITS; }
static u64 randomGet64(void) { return 7; }
static void say(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(last_log, sizeof last_log, format, args);
    va_end(args);
}
static int npdm_flags(u64 id) { (void)id; return 1; }
'''
code += section(donors, "static u64 lfs_ids[", "// Where a title")
code += section(donors, "static u64 base01(", "// An installed title's main program")
code += r'''
static u64 lfs_host,lfs_self;
static int lfs_aspace, lfs_by_hand;
static int srs_fits(u64 id) {return id!=low_reserve;}
static int bits_unknown(u64 id) {(void)id;return 0;}
static int donor_resources(u64 id,unsigned reserve,unsigned stack) {
    (void)id;(void)reserve;(void)stack;return IZ_DONOR_MEMORY_FITS;
}
static LfsStartupUser donor_policy;
static void name_and_user_of(u64 id,char *name,size_t size,LfsStartupUser *user) {
    name_of(id,name,size);*user=donor_policy;
}
'''
code += section(donors, "static int is_32bit(", "static int lfs_aspace")
code += section(donors, "static int is_native(", "// a title's own kind")
code += section(donors, "static int listed(", "// The size of a user's save")
code += '#include "layered/upstream/lfs_catalog.h"\n'
code += section(donors, "static const char *kind_of_title(", "static const char *kind_name(")
code += section(run, "static u64 read_host(", "uint64_t lfs_host_title(")
code += r'''
enum {MODE_TITLE=IZ_DONOR_TITLE,MODE_CURRENT=IZ_DONOR_CURRENT};
static int save_first,need_save,need_journal;
static int card_saves_planned(void) {return G->sdsaves;}
static int save_fits(u64 id,int size,int journal) {(void)id;(void)size;(void)journal;return 1;}
static int on_card(u64 id) {(void)id;return 0;}
static char why[512];
static unsigned lfs_srs;
static long long title_srs(u64 id) {assert(id==edition);return 0;}
'''
code += section(donors,"static const char *kind_rule(", "// Represent an installed")
code += section(run,"static int allowed(", "// native title, before")
code += section(run, "static u64 pick_ready(", "static u64 read_host(")
code += r'''
static LfsGame make_request(IzLayeredSession *l) {
    strcpy(l->slot,"prepared-save");
    return (LfsGame){.kind=1, .title=l->id, .mode=l->settings.mode, .chosen=l->settings.donor};
}
int lfs_preview(const LfsGame *game, LfsPreview *preview) {
    ++previews; G=game;
    u64 selected = game->mode == IZ_DONOR_TITLE ? (allowed(game->chosen, 0) ? game->chosen : 0) : pick_ready(0);
    *preview = (LfsPreview){.donor=selected, .bits=64};
    return selected ? 0 : -1;
}
'''
code += section(session, "static const char save_folder_error", "bool iz_layered_check_save_folder(")
code += section(session, "void iz_layered_preview(", "bool iz_layered_import_stage(")
code += r'''
int main(void) {
    LfsGame g = {.title=0x0100cd801ce5e000ULL, .kind=1, .mode=IZ_DONOR_AUTO}; G=&g; host=base;
    titles_read(); assert(is_compat(base) && pick_ready(0)==base);
    for (int evidence=0; evidence<4; ++evidence) {
        process=evidence==0 ? edition : base;
        paired=evidence==1; meta=evidence==2; edition_name=evidence==3;
        titles_read(); G=&g;
        assert(read_host()==base && live_program_id==process);
        log_launch_host();
        assert(strstr(last_log,"HOME application used for donor selection: 010013c00e930000"));
        assert(strstr(last_log,evidence==0 ? "Running program ID: 040013c00e930000" : "Running program ID: 010013c00e930000"));
        assert(!strcmp(kind_of_title(base), "Nintendo Switch 2 Edition"));
        assert(!is_compat(base) && !is_compat(edition) && is_compat(ordinary));
        unsigned before=name_reads;
        assert(!is_compat(base) && name_reads==before);
        assert(pick_ready(0)==ordinary);
        g.mode=IZ_DONOR_RANDOM; assert(pick_ready(0)==ordinary); g.mode=IZ_DONOR_AUTO;
        assert((run_id(base)==edition)==paired && !!is_edition(base)==paired);
        lfs_host=read_host();
        u64 ids[4];char names[4][80];LfsStartupUser rows[4];LfsPreview request={0};
        const u64 guest=UINT64_C(0x0400486024dec000);
        assert(switch2_catalog(2,guest,0,0,ids,names,rows,4,&request)==2);
        assert(ids[0]==base && ids[1]==ordinary && rows[0].family==LFS_FAMILY_EDITION);
        assert(rows[0].current==(evidence==0));
        assert(rows[0].blocked==(edition_name ? LFS_DONOR_EDITION_UNKNOWN : LFS_DONOR_OK));
        assert(rows[0].recommended==(process==edition) && rows[1].family==LFS_FAMILY_SWITCH1 && rows[1].blocked);
        for (int game=0; game<=BR_LOGO_MANUAL; ++game)
            for (int logo=0; logo<=BR_LOGO_MANUAL; ++logo)
                for (int read=0; read<=1; ++read) {
                    request.game_logo=game;
                    donor_policy=(LfsStartupUser){.read=read,.logo=logo};
                    assert(switch2_catalog(2,guest,0,0,ids,names,rows,4,&request)==2);
                    const int hazard=read && game==BR_LOGO_AUTO && logo==BR_LOGO_MANUAL;
                    assert(ids[0]==base && ids[1]==ordinary && !br_donor_logo_risk(game,rows[1]));
                    assert(br_donor_logo_risk(game,rows[0])==(hazard && !edition_name));
                    assert(rows[0].recommended==(process==edition && !hazard));
                }
        donor_policy=(LfsStartupUser){0};
        request.game_logo=BR_LOGO_UNKNOWN;
        LfsGame native={.kind=2,.title=guest,.chosen=base,.name="Native guest",.sdsaves=1};
        G=&native;
        native.prefer_running=true;
        assert(pick()==(edition_name ? 0 : base));
        native.prefer_running=false;
        assert(pick()==(edition_name ? 0 : base));
        native.mode=IZ_DONOR_RANDOM;assert(pick()==(edition_name ? 0 : base));
        native.mode=IZ_DONOR_CURRENT;assert(pick()==(process==edition ? base : 0));
        native.mode=IZ_DONOR_TITLE;assert(pick()==(edition_name ? 0 : base));
        assert(switch2_program(2,guest,base)==(edition_name ? base : edition));
        assert(!allowed(ordinary,0) && allowed(base,1)==!edition_name);
        if(!edition_name) {
            assert(switch2_catalog(2,guest,0,edition,ids,names,rows,4,&request)==2);
            assert(rows[0].blocked==LFS_DONOR_REJECTED);
            missing=paired ? edition : base;
            assert(switch2_catalog(2,guest,0,0,ids,names,rows,4,&request)==2);
            assert(rows[0].blocked==LFS_DONOR_MISSING);
            native.mode=IZ_DONOR_AUTO;native.prefer_running=true;
            assert(!pick_ready(1));
            if(paired)assert(!pick());
            missing=base;assert(!pick_ready(0));missing=0;
            low_stack=base;assert(!pick());
            native.prefer_running=false;native.mode=IZ_DONOR_RANDOM;assert(!pick());
            native.mode=IZ_DONOR_TITLE;assert(pick()==base);low_stack=0;
            low_reserve=edition;assert(!pick());low_reserve=0;
            native.title=edition; native.self=1;assert(!pick());
            assert(switch2_catalog(2,edition,1,0,ids,names,rows,4,&request)==2);
            assert(rows[0].blocked==LFS_DONOR_SAME_PROGRAM);
            native.title=guest;
        }
        G=&g;
        assert(switch2_catalog(3,guest,0,0,ids,names,rows,4,&request)==2);
        assert(ids[0]==base && rows[0].blocked==(paired?LFS_DONOR_OK:LFS_DONOR_EDITION_UNKNOWN));
        IzLayeredSession l={.nsz=true,.support.usable=1,.id=g.title,.host_candidate=base};
        strcpy(l.folder,"prepared");strcpy(l.data,"slot");
        previews=0; iz_layered_preview(&l);
        assert(previews==2 && l.preview.donor==ordinary && !l.host_candidate && !l.preview.choose_again && !l.save_folder_unavailable);
        l.settings.mode=IZ_DONOR_CURRENT;l.host_candidate=base;previews=0;
        iz_layered_preview(&l); assert(previews==1 && !l.preview.donor && l.preview.choose_again);
        l.settings.mode=IZ_DONOR_TITLE;l.settings.donor=ordinary;previews=0;
        iz_layered_preview(&l); assert(previews==1 && l.preview.donor==ordinary);
    }
    process=base; paired=meta=edition_name=false; titles_read(); assert(is_compat(base));
    LfsGame stale={.kind=2,.title=UINT64_C(0x0400486024dec000),.mode=IZ_DONOR_TITLE,.chosen=base,.name="Guest"};
    G=&stale; assert(!pick() && switch2_program(2,stale.title,base)==base);
    assert(!strcmp(kind_of_title(base), "compatibility mode, 64-bit"));
    puts("Installed Edition donor: Switch 1 excluded Editions, Switch 2 automatic, random and manual selection verified live, paired and metadata IDs. Name alone, stale and self rejected.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-edition-") as temp:
    directory = Path(temp)
    (directory / "picker.c").write_text(code)
    exe = directory / "picker"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(root / "src"), str(directory / "picker.c"), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
