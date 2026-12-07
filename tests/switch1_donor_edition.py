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
       IZ_DONOR_MEMORY_FITS = 2 };
#define R_FAILED(rc) ((rc) != 0)
static const u64 base = UINT64_C(0x010013c00e930000), edition = UINT64_C(0x040013c00e930000);
static const u64 ordinary = UINT64_C(0x0100001234567000);
static u64 process, host;
static bool paired, meta, edition_name;
static unsigned name_reads, previews;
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
static int usable(u64 id) { (void)id; return 1; }
static int donor_fit(u64 id) { (void)id; return IZ_DONOR_MEMORY_FITS; }
static u64 randomGet64(void) { return 7; }
static void say(const char *format, ...) { (void)format; }
'''
code += section(donors, "static u64 lfs_ids[", "// Where a title")
code += section(donors, "static u64 base01(", "// An installed title's main program")
code += r'''
static int allowed(u64 id, int prefer) { (void)prefer; return is_compat(id); }
'''
code += section(run, "static u64 pick_ready(", "static u64 pick(void) {")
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
        assert(!is_compat(base) && !is_compat(edition) && is_compat(ordinary));
        unsigned before=name_reads;
        assert(!is_compat(base) && name_reads==before);
        assert(pick_ready(0)==ordinary);
        g.mode=IZ_DONOR_RANDOM; assert(pick_ready(0)==ordinary); g.mode=IZ_DONOR_AUTO;
        assert((run_id(base)==edition)==paired && !!is_edition(base)==paired);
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
    puts("Installed Edition donor: live 04 host, paired ID, content metadata and advertised Edition skipped; ordinary host and manual selection retained.");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-edition-") as temp:
    directory = Path(temp)
    (directory / "picker.c").write_text(code)
    exe = directory / "picker"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(root / "src"), str(directory / "picker.c"), "-o", str(exe)], check=True)
    subprocess.run([exe], check=True)
