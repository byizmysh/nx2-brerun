#!/usr/bin/env python3
"""Exercise file preparation, error details and donor mod classification on a temporary SD tree."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
DONOR = Path("sdmc:/kaihen/contents/0000000000001000")
DONOR_BACKUP = DONOR.with_name(DONOR.name + ".kept")
RUN = (ROOT / "src/layered/upstream/lfs_run.c").read_text()
CORE = (ROOT / "src/layered/upstream/lfs_core.h").read_text()


def section(source, first, after):
    start = source.index(first)
    return source[start:source.index(after, start)]


def function(source, declaration):
    start = source.index(declaration)
    return source[start:source.index("\n}", start) + 3]


# Stub the launcher, mod selection and the session journal. The donor detector,
# directory listings and renames run against the test filesystem.
HARNESS = r"""
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "library_cache.h"
#include "layered/file_return.h"
#include "layered/native_resources.h"
#include "layered/launch_recovery.h"
#include "layered/romfs_paths.h"
#include "layered/upstream/lfs_run.h"

typedef uint64_t u64;
#define CONTENTS "sdmc:/kaihen/contents"
#define PATCHES "patches"
#define FS_MAX_PATH 0x301
static LfsGame game = {.home = "game", .data = "game", .saves = "slot"};
static const LfsGame *G = &game;
static const char *scenario;
static IzPathHost grant = {27,13};
static unsigned observations;
void lfs_support(LfsSupport *out) {
    ++observations;
    *out = (LfsSupport){.answered=1,.protocol=13,.usable=1,.ready_host_pid=27};
    if (!strcmp(scenario,"host-lost") || (!strcmp(scenario,"host-replaced") && observations==2))
        out->ready_host_pid = !strcmp(scenario,"host-lost") ? 0 : 28;
}
static char why[300];
static int rollbacks, game_srs_known, mods_errors, mods_files;
static unsigned game_srs;
static u64 folder_of(u64 id) { return id & ~0xfffull; }
static void *lfs_progress_context;
static void (*lfs_copied)(void *, const char *);
static void say(const char *format, ...) { (void)format; }
static bool card_saves_for(u64 donor) { (void)donor; return false; }
static int br_lfs_put_back(bool rollback) { if (!rollback) abort(); ++rollbacks; return 0; }

#define iz_external_cache_path(...) (abort(), false)
#define iz_external_image_plan(...) (abort(), EIO)
#define br_lfs_record_recovery(...) ((void)0)
#define state_write(state) (!strcmp(scenario, "journal"))
#define iz_modsets_visit(...) ((!strncmp(scenario, "clean", 5) || !strcmp(scenario,"prepared")) ? (abort(), -1) : 0)
#define iz_modsets_enabled(data) ((!strncmp(scenario, "clean", 5) || !strcmp(scenario,"prepared")) ? (abort(), -1) : 0)
#define iz_prepared_stock_lookup(...) false
#define iz_prepared_stock_move(...) false
#define iz_prepared_stock_space(...) false
#define iz_prepared_romfs_plan(plan,attempt,confirmed,whole,skip,home,borrow,data) (!strcmp(scenario,"prepared") && confirmed && whole && !skip)
#define iz_paths_init(plan, attempt) memset(plan, 0, sizeof *plan)
#define iz_paths_image(...) ((void)0)
#define iz_paths_directory(...) ((void)0)
#define iz_paths_fingerprint(...) (1)
#define iz_paths_temp_available(hash) (strcmp(scenario, "config"))
#define iz_paths_install(...) (strncmp(scenario, "host-", 5) ? true : (abort(), false))
#define iz_patch_prepare_selection(...) 1
#define copy_tree(...) ((void)0)

static int rename_card(const char *source, const char *target) {
    if (!strcmp(scenario, "rename") && !strcmp(source, "game/exefs")) {
        errno = ENOSPC;
        return -1;
    }
    return rename(source, target);
}
#define rename rename_card
"""

MAIN = r"""
int main(int argc, char **argv) {
    if (argc != 2) return 2;
    scenario = argv[1];
    game.paths_grant = &grant;
    if (!strncmp(scenario,"host-",5)) game.confirmed_paths=1;
    if (!strcmp(scenario, "import")) game.romfs_source = "invalid-romfs.bin";
    if (!strcmp(scenario,"prepared")) game.confirmed_paths = game.whole = 1;
    if (!strcmp(scenario, "config")) game.confirmed_paths = 1;
    if (!strncmp(scenario, "clean", 5)) game.skip_user_mods = 1;
    if (!strcmp(scenario, "clean-external")) game.confirmed_paths = 1;
    BrLaunchState state;
    const int result = move_in(0x1000, 0x1000, &state, false);
    if (!strncmp(scenario, "clean", 5) && (strcmp(state.slot, "slot") || state.folder != 0x1000)) abort();
    if (!strncmp(scenario,"host-",5) && grant.pid) abort();
    printf("%d\n%d\n%s\n", result, rollbacks, why);
    return 0;
}
"""


def compile_harness(directory):
    test = directory / "stage.c"
    test.write_text(
        HARNESS
        + section(RUN, "enum { BR_LFS_ROMFS_SOURCE_CAPACITY", "#define BR_LFS_STATE_PREVIOUS")
        + section(RUN, "typedef struct {\n    BrLaunchState *state;", "static bool copy_modset")
        + "".join(function(CORE, f"static int {name}(")
                  for name in ("exists", "is_dir", "listed_in", "listed_path"))
        + function(RUN, "static bool switch_romfs_source(")
        + function(RUN, "static int stage_error(")
        + function(RUN, "static int move_in(")
        + MAIN
    )
    executable = directory / "stage"
    subprocess.run([
        os.environ.get("CC", "cc"), "-std=gnu11", "-ffunction-sections", "-fdata-sections",
        "-I" + str(ROOT / "src"), str(test), str(ROOT / "src/layered/file_return.c"),
        str(ROOT / "src/library_cache.c"), "-Wl,--gc-sections", "-o", str(executable),
    ], check=True)
    return executable


def write(folder, path, contents=b"guest"):
    target = folder / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(contents)


def run_case(executable, directory, scenario, expected, rollbacks=0):
    card = directory / scenario
    (card / DONOR.parent).mkdir(parents=True)
    (card / "game/exefs").mkdir(parents=True)
    if scenario != "code":
        write(card, "game/exefs/main")
    if scenario != "image":
        write(card, "game/romfs.bin")
    if scenario.startswith("clean"):
        write(card, "game/exefs_patches/resource", b"optional")
        if scenario == "clean-loose": write(card, "game/romfs/example")
    if scenario == "backup":
        (card / DONOR_BACKUP).mkdir()
    if scenario in ("stranded", "mod"):
        write(card, DONOR / "romfs.bin", b"existing image")
    if scenario == "stranded":
        write(card, DONOR / "exefs/main", b"existing game")
    if scenario == "unreadable":
        # A regular file in place of the donor directory is an invalid layout,
        # including when the tests run with broad filesystem permissions.
        write(card, DONOR)

    output = subprocess.check_output([executable, scenario], cwd=card, text=True)
    raw_result, raw_rollbacks, reason = output.splitlines()
    assert int(raw_result) == (-1 if expected else 0), (scenario, reason)
    assert int(raw_rollbacks) == rollbacks, (scenario, raw_rollbacks)
    if expected:
        for detail in expected:
            assert detail in reason, (scenario, detail, reason)
    else:
        assert not reason.strip(), (scenario, reason)
    if scenario.startswith("clean"):
        assert (card / "game/exefs_patches/resource").read_bytes() == b"optional"
        assert not (card / "patches").exists()
    if scenario == "prepared":
        assert (card / "game/romfs.bin").read_bytes() == b"guest" and not (card / DONOR / "romfs.bin").exists()
    if scenario == "stranded":
        assert (card / DONOR / "exefs/main").read_bytes() == b"existing game"
        assert (card / "game/exefs/main").read_bytes() == b"guest"
        assert not (card / DONOR_BACKUP).exists()
    if scenario == "mod":
        assert (card / DONOR_BACKUP / "romfs.bin").read_bytes() == b"existing image"
        assert (card / DONOR / "romfs.bin").read_bytes() == b"guest"


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="brerun-stage-errors-") as temp:
        directory = Path(temp)
        executable = compile_harness(directory)
        run_case(executable, directory, "code", ("exefs/main", "exefs.nsp", "game"))
        for clean in ("clean-copy", "clean-loose", "clean-external"):
            run_case(executable, directory, clean, ())
        run_case(executable, directory, "image", ("romfs.bin", "romfs/", "game"))
        run_case(executable, directory, "import", ("invalid-romfs.bin",))
        run_case(executable, directory, "backup", (str(DONOR_BACKUP),))
        run_case(executable, directory, "journal", ("journal",))
        run_case(executable, directory, "config", ("RomFS",))
        run_case(executable, directory, "host-lost", ("confirmation expired",))
        run_case(executable, directory, "host-replaced", ("confirmation expired",), rollbacks=1)
        run_case(executable, directory, "rename", ("exefs", str(DONOR)), rollbacks=1)
        run_case(executable, directory, "unreadable", (str(DONOR),))
        run_case(executable, directory, "stranded", ("recovery",))
        run_case(executable, directory, "mod", ())
        run_case(executable, directory, "prepared", ())
        run_case(executable, directory, "ready", ())
        print("17 preparation scenarios passed, including a stranded game and a donor's own RomFS mod.")
