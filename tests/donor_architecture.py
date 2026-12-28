#!/usr/bin/env python3
"""Exercise the real donor filters and preview with unreadable donor metadata."""
import os
import pathlib
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
DONOR = (ROOT / "src/layered/upstream/lfs_donor.h").read_text()
RUN = (ROOT / "src/layered/upstream/lfs_run.c").read_text()


def function(source, name):
    start = source.rfind("\n", 0, source.index(name + "(")) + 1
    return source[start:source.index("\n}\n", start) + 3]


PREAMBLE = r'''
#define _POSIX_C_SOURCE 200809L
#include <sys/stat.h>
#include "display_text.h"
#include <assert.h>
enum {FS_MAX_PATH=512};
typedef struct {unsigned char padding[16],logo_handling,tail[16];} NacpStruct;
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "layered/upstream/lfs_run.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef u32 Result;
#define R_FAILED(rc) ((rc)!=0)
enum {MODE_CURRENT=1,MODE_RANDOM=2,MODE_TITLE=3,IZ_DONOR_MEMORY_SMALL=0};
#include "automatic_logo.c"
static const u64 candidate=UINT64_C(0x0100c3601518c000); // Civilization VII
static bool installed_base;
static int has(u64 id) { return installed_base && id == candidate; }
static const LfsGame *G;
static u64 host,lfs_host,lfs_self;
static int lfs_aspace,lfs_by_hand,asked_n,flags,exits;
static u32 lfs_srs,game_srs,game_stack;
static bool memory_fits,layered_ready,module_ready;
static bool sd_standin_available,sd_card_available;
static Result probe_result;
static char why[300]="Donor is incompatible";
static int npdm_flags(u64 id) {assert(try_logo || id==candidate);return flags;}
static int srs_fits(u64 id) {(void)id;return memory_fits;}
static int is_compat(u64 id) {return id==candidate;}
static int is_edition(u64 id) {(void)id;return 0;}
static u64 switch2_program(int kind,u64 game,u64 d) {assert(try_logo || kind!=2 || (game>>56)!=4);return d==edition_home?edition_program:d;}
static int is_native(u64 id) {(void)id;return 0;}
static int bits_unknown(u64 id) {return npdm_flags(id)<0;}
static bool sd_layered_ready(const LfsGame *game, char *error,size_t capacity) {
    (void)game;
    if(!layered_ready)snprintf(error,capacity,"LayeredFS disabled");
    return layered_ready;
}
static bool sd_slot_valid(const LfsGame *game) {(void)game;return true;}
static int sd_free_slot(const char *home) {(void)home;return 0;}
static int iz_loose_subsdk(const char *home, u64 title, bool launch) {
    (void)home;(void)title;(void)launch;assert(0);return -1;
}
static bool sd_module_load(bool device,char *error,size_t capacity) {
    (void)device;
    if(!module_ready)snprintf(error,capacity,"Module unavailable");
    return module_ready;
}
static Result sd_host_probe(void) {return probe_result;}
static Result nsInitialize(void) {return 0;}
static void nsExit(void) {exits++;}
static void titles_read(void) {}
static void br_stage(const char *label) { assert(label && *label); }
static void need_of(const LfsGame *game) {(void)game;}
static u64 read_host(void) {return try_logo ? choice : candidate;}
static void game_npdm(void) {}
static int donor_fit(u64 id) {if (try_logo && id!=choice) {resource_checks++;return alt_fit;} return 2;}
static void say(const char *format,...) {(void)format;}
static void log_launch_host(void) {}
static void name_of(u64 id,char *name,size_t size) {(void)id;snprintf(name,size,"Donor");}
static void name_and_user_of(u64 id,char *name,size_t size,LfsStartupUser *user) {
    if (try_logo) {
        snprintf(name,size,"%s",id==choice ? "Original":"Alternative");
        *user=(LfsStartupUser){.read=1,.mode=2,.logo=id==choice ? current_logo:changed ? BR_LOGO_MANUAL:alt_logo};
        return;
    }
    name_of(id,name,size);
    *user=(LfsStartupUser){.read=1,.mode=2};
}
static int is_self(u64 id) {return id==G->title;}
static int usable(u64 id) {return !unavailable || id==choice;}
static int game_services_missing(u64 id,char *out,size_t size) {snprintf(out,size,"%s",missing_services && id!=choice ? "missing":"");return !!out[0];}
static void check_save_allocation(LfsPreview *preview) {(void)preview;}
static const char *self_slot(void) {return G->self_saves;}
static u64 pick(void);
'''

TEST = r'''
static bool missing;
static u64 pick(void) {if (try_logo) return choice;return !missing && listed(candidate) && of_kind(G->kind,candidate,0)?candidate:0;}
#include "automatic_logo_cases.c"
int main(void) {
    const u64 edition = UINT64_C(0x0400c3601518c000);
    assert(listed(edition));
    installed_base = true;
    assert(listed(candidate) && !listed(edition));
    LfsGame game={.home="fixture",.saves="sdmc:/fixture/save-lfs-1",.sdsaves=1,.standin=1,
        .kind=3,.aspace=-1,.title=UINT64_C(0x0100cd801ce5e000),.name="Balatro",.mode=MODE_TITLE};
    LfsPreview preview;
    flags=-1;memory_fits=layered_ready=module_ready=true;
    assert(lfs_preview_impl(&game,&preview)==0);
    assert(preview.donor==candidate && preview.bits==0 && preview.sdsaves && !preview.why[0]);
    assert(exits==1); // Unknown architecture remains unknown, without blocking.
    assert(preview.startup_user.read && !game.require_user && preview.game_logo==BR_LOGO_UNKNOWN);
    assert(!mkdir("fixture",0700));
    FILE *f=fopen("fixture/control.nacp","wb");assert(f && fputc(1,f)==1 && !fclose(f));
    assert(game_startup_logo(&game)==BR_LOGO_UNKNOWN);
    NacpStruct nacp={.logo_handling=0};
    f=fopen("fixture/control.nacp","wb");
    assert(f && fwrite(&nacp,1,sizeof nacp,f)==sizeof nacp && !fclose(f));
    assert(game_startup_logo(&game)==BR_LOGO_AUTO);
    missing=true;
    assert(lfs_preview_impl(&game,&preview)<0 && !preview.donor && preview.game_logo==BR_LOGO_AUTO);
    missing=false;
    game.title=UINT64_C(0x0400cd801ce5e000);
    assert(lfs_preview_impl(&game,&preview)==0 && preview.startup_user.read && preview.startup_user.mode==2);
    game.title=UINT64_C(0x0100cd801ce5e000);
    game.kind=1;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.bits==0);
    assert(!of_kind(3,candidate,1)); // Enhanced-edition preference remains.
    assert(of_kind(3,candidate,0));
    flags=1;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.bits==64);
    flags=0; // A positively identified incompatible donor still fails the generic filter.
    assert(lfs_preview_impl(&game,&preview)<0 && !preview.donor);
    game.kind=3;
    assert(lfs_preview_impl(&game,&preview)<0 && !preview.donor);
    flags=0;game.kind=4;
    assert(lfs_preview_impl(&game,&preview)==0 && !preview.standin && !preview.sdsaves);
    flags=-1;game.kind=3;module_ready=false;
    assert(lfs_preview_impl(&game,&preview)==0 && !preview.standin && !preview.sdsaves);
    assert(strstr(preview.save_reason,"Module") && !preview.why[0]);
    assert(lfs_needs_save_choice(1,&preview,0) && !lfs_needs_save_choice(1,&preview,candidate));
    assert(lfs_needs_save_choice(1,&preview,candidate+1) && !lfs_needs_save_choice(0,&preview,0));
    module_ready=true;probe_result=0x615;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.standin && !preview.sdsaves);
    assert(strstr(preview.save_reason,"615"));
    probe_result=0;layered_ready=false;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.standin && !preview.sdsaves);
    layered_ready=true;game.sdsaves=0;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.standin && !preview.sdsaves);
    game.sdsaves=1;game.standin=0;
    assert(lfs_preview_impl(&game,&preview)==0 && !preview.standin && !preview.sdsaves);
    game.standin=game.self=1;game.title=candidate;
    assert(lfs_preview_impl(&game,&preview)==0 && preview.self && !preview.standin && !preview.sdsaves);
    assert(!lfs_needs_save_choice(1,&preview,0) && !preview.save_reason[0]);
    logo_cases();
    puts("donor preview: Civilization VII, edition deduplication, unknown metadata, module availability, self donor, 32-bit and legacy routes passed");
}
'''


def main():
    base01 = DONOR[DONOR.index("static u64 base01("):DONOR.index("static u64 base04(")]
    source = PREAMBLE + base01 + function(DONOR, "listed") + function(DONOR, "is_32bit") + function(DONOR, "of_kind")
    source += function((ROOT / "src/layered/upstream/lfs_catalog.h").read_text(), "donor_available")
    source += RUN[RUN.index("static int standin_planned("):RUN.index("static u32 sd_word(")]
    source += function(RUN, "sd_device_game") + function(RUN, "sd_preflight") + function(RUN, "game_startup_logo") + (ROOT / "src/layered/logo_choice.h").read_text() + function(RUN, "lfs_preview_impl") + TEST
    with tempfile.TemporaryDirectory(prefix="brerun-donor-check-") as temp:
        folder = pathlib.Path(temp)
        src = folder / "preview.c"
        src.write_text(source)
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="halt_on_error=1")
        for name, path in [("preview", src), ("host", ROOT / "tests/host_donor.c")]:
            output = folder / name
            subprocess.run(["cc", "-I"+str(ROOT / "tests"), "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-I" + str(ROOT / "src"),
                            str(path), "-o", str(output)], check=True)
            subprocess.run([str(output)], cwd=folder, env=env, check=True)


if __name__ == "__main__":
    main()
