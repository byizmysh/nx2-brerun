#!/usr/bin/env python3
"""Exercise the real orphan-file return worker and confirmation UI branches."""

from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
INPUT = (ROOT / "src/layered/input.inc").read_text()


def action_case(start: str) -> str:
    location = INPUT.index("        case LAYERED_RETURN_FILES:", INPUT.index(start))
    return INPUT[location:INPUT.index("        case LAYERED_DONORS:", location)]


def confirmation_block() -> str:
    marker = "    if (l->screen == IZ_LFS_RETURN_SELECT || l->screen == IZ_LFS_RETURN_CONFIRM) {"
    start = INPUT.index(marker)
    opening = INPUT.index("{", start)
    depth = 1
    index = opening + 1
    while depth:
        if INPUT[index] == "{":
            depth += 1
        elif INPUT[index] == "}":
            depth -= 1
        index += 1
    return INPUT[start:index]


PREAMBLE = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "layered/file_return.h"

typedef uint64_t u64;
typedef int Result;
enum { HidNpadButton_A=1, HidNpadButton_B=2, grid_up=4, grid_down=8,
       LAYERED_RETURN_FILES=20, DIALOG_LAYERED=30, DIALOG_LAYERED_WAIT,
       DIALOG_LIBRARY, DIALOG_DIAGNOSTICS, IZ_LFS_RETURN_SELECT=40, IZ_LFS_RETURN_CONFIRM };
typedef struct {
    int screen, cursor;
    u64 return_donor;
    char return_home[256], message[640];
    bool return_new;
} IzLayeredSession;
typedef struct {
    IzLayeredSession layered;
    int dialog, layered_parent;
    bool transfer_refresh;
} Browser;
typedef struct { int action, result, previous; } Work;

static int configured_result, launches, notices, recoveries, clears, pending_queries;
static bool pending;
static char noticed[640], recovered[640];
static const char *self_path = "app";

static int lfs_return_files(u64 donor, const char *home, bool create, char *message, size_t capacity) {
    assert(donor == 0x1000 && !strcmp(home, "sdmc:/Games/Original") && !create);
    snprintf(message, capacity, "%s", configured_result == -7 ?
             IZ_RECOVERY_DONOR_OPEN : configured_result ? "Card error." : "Files returned.");
    return configured_result;
}
bool iz_return_pending(void) { ++pending_queries; return pending; }
void iz_return_clear(void) { ++clears; }
static void recovery_interrupted(Browser *b, const char *self, const char *message) {
    assert(!strcmp(self, self_path));
    ++recoveries;
    snprintf(recovered, sizeof recovered, "%s", message);
    b->dialog = DIALOG_DIAGNOSTICS;
}
static void notice(Browser *b, const char *message) {
    (void)b;
    ++notices;
    snprintf(noticed, sizeof noticed, "%s", message);
}
static void start_layered_work(Browser *b, const char *self, int action) {
    assert(!strcmp(self, self_path) && action == LAYERED_RETURN_FILES && b->dialog == DIALOG_LAYERED);
    ++launches;
    b->dialog = DIALOG_LAYERED_WAIT;
}
#define R_FAILED(rc) ((rc) != 0)
typedef int SwkbdConfig;
static Result swkbdCreate(SwkbdConfig *config, int mode) { (void)config; (void)mode; return 1; }
static void swkbdConfigMakePresetDefault(SwkbdConfig *config) { (void)config; }
static void swkbdConfigSetHeaderText(SwkbdConfig *config, const char *text) { (void)config; (void)text; }
static Result swkbdShow(SwkbdConfig *config, char *out, size_t size) {
    (void)config; (void)out; (void)size; return 1;
}
static void swkbdClose(SwkbdConfig *config) { (void)config; }
size_t iz_return_count(void) { return 1; }
const char *iz_return_choice(size_t index) { return index == 0 ? "sdmc:/Games/Original" : NULL; }
bool iz_return_new_home(const char *name, char home[256]) { (void)name; (void)home; return false; }
'''

HARNESS = r'''
static void reset(Browser *b) {
    *b = (Browser){.dialog=DIALOG_LAYERED_WAIT,.layered_parent=DIALOG_LIBRARY};
    b->layered.screen = IZ_LFS_RETURN_CONFIRM;
    b->layered.cursor = 3;
    b->layered.return_donor = 0x1000;
    strcpy(b->layered.return_home, "sdmc:/Games/Original");
    launches = notices = recoveries = clears = pending_queries = 0;
    noticed[0] = recovered[0] = 0;
    pending = false;
}
static void assert_selection(const Browser *b) {
    assert(b->layered.screen == IZ_LFS_RETURN_CONFIRM && b->layered.cursor == 3 &&
           b->layered.return_donor == 0x1000 && !b->layered.return_new &&
           !strcmp(b->layered.return_home, "sdmc:/Games/Original"));
}
int main(void) {
    Browser b;
    Work work = {.action=LAYERED_RETURN_FILES,.result=0,.previous=DIALOG_LAYERED};

    reset(&b);
    configured_result = -7;
    run_return(&b, &work);
    assert(work.result == -7 && strstr(b.layered.message, "still open"));
    finish_return(&b, &work);
    assert_selection(&b);
    assert(b.dialog == DIALOG_LAYERED && !b.transfer_refresh && !clears && !notices && !recoveries);
    assert(confirmation_key(&b, HidNpadButton_A) && launches == 1 && b.dialog == DIALOG_LAYERED_WAIT);

    pending = true;
    run_return(&b, &work);
    finish_return(&b, &work);
    assert(clears == 1 && recoveries == 1 && b.dialog == DIALOG_DIAGNOSTICS &&
           strstr(recovered, "still open"));

    reset(&b);
    configured_result = 0;
    run_return(&b, &work);
    finish_return(&b, &work);
    assert(clears == 1 && notices == 1 && !recoveries && b.dialog == DIALOG_LIBRARY &&
           b.transfer_refresh && !strcmp(noticed, "Files returned."));

    reset(&b);
    configured_result = -1;
    run_return(&b, &work);
    finish_return(&b, &work);
    assert(clears == 1 && notices == 1 && !recoveries && b.dialog == DIALOG_LIBRARY &&
           b.transfer_refresh && !strcmp(noticed, "Card error."));

    puts("Orphan return UI: open donor retains choice for A retry; pending journal routes recovery; ordinary results exit.");
    return 0;
}
'''


def main() -> None:
    code = PREAMBLE
    code += "\nstatic void run_return(Browser *b, Work *work) {\n"
    code += "IzLayeredSession *l = &b->layered; switch (work->action) {\n"
    code += action_case("static void run_layered_work(")
    code += "default: assert(0); } }\n"
    code += "\nstatic void finish_return(Browser *b, Work *work) {\n"
    code += "IzLayeredSession *l = &b->layered; const char *self = self_path; b->dialog = DIALOG_LAYERED; switch (work->action) {\n"
    code += action_case("static bool update_layered_work(")
    code += "default: assert(0); } }\n"
    code += "\nstatic bool confirmation_key(Browser *b, u64 keys) {\n"
    code += "IzLayeredSession *l = &b->layered; const char *self = self_path;\n"
    code += confirmation_block() + "\nreturn false; }\n"
    code += HARNESS
    with tempfile.TemporaryDirectory(prefix="brerun-orphan-return-ui-") as temp:
        directory = Path(temp)
        source, binary = directory / "ui.c", directory / "ui"
        source.write_text(code)
        subprocess.run(
            ["cc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I" + str(ROOT / "src"),
             str(source), "-o", str(binary)],
            check=True,
        )
        subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    main()
