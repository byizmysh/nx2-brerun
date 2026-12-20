"""Exercise the real Split/Join dialog's large-file confirmation keys."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
handler = (repo / "src/sd_parts_ui.inc").read_text().split("static bool update_sd_parts(", 1)[1]
handler = "static bool update_sd_parts(" + handler
source = r'''
#include "sd_parts.h"
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
typedef uint64_t u64;
typedef struct { int unused; } Scan;
enum { DIALOG_NONE, DIALOG_OPTIONS, VIEW_FILES,
       HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_X=4,
       HidNpadButton_Y=8, HidNpadButton_L=16, HidNpadButton_R=32 };
typedef struct {
    bool parts_running,parts_finished,parts_pending_exists,parts_join,parts_allow_large,show_all;
    bool transfer_refresh;
    unsigned parts_name_index,parts_size_index;
    uint64_t parts_shown, parts_total;
    int dialog;
    char parts_target[512],path[512];
    IzSdPartsResult parts_result;
    atomic_bool parts_stop,parts_done;
    atomic_uint_fast64_t parts_progress, parts_verified_size;
} Browser;
static const uint64_t sd_part_sizes[] = {1,2,3,4};
static int begins,names;
static void sd_parts_begin(Browser *b) {
    ++begins;
    if (b->parts_allow_large) {
        b->parts_running=true;b->parts_finished=false;
    } else {
        b->parts_result.status=IZ_SD_PARTS_LARGE_CONFIRM;
        b->parts_finished=true;
    }
}
static void sd_parts_join_worker(Browser *b,bool stop){(void)b;(void)stop;}
static bool sd_parts_name(Browser *b){(void)b;++names;return true;}
static void switch_view(Browser *b,Scan *s,int view){(void)b;(void)s;(void)view;}
''' + handler + r'''
int main(void) {
    Browser b={0};Scan scan={0};
    b.parts_join=true;
    b.parts_result.status=IZ_SD_PARTS_LARGE_CONFIRM;
    b.parts_finished=true;
    assert(update_sd_parts(&b,&scan,HidNpadButton_A));
    assert(begins==1 && b.parts_allow_large && b.parts_running);
    b.parts_running=false;b.parts_finished=true;
    b.parts_result.status=IZ_SD_PARTS_LARGE_CONFIRM;
    assert(update_sd_parts(&b,&scan,HidNpadButton_Y));
    assert(names==1 && !b.parts_allow_large && !b.parts_finished);
    assert(update_sd_parts(&b,&scan,HidNpadButton_A));
    assert(begins==2 && !b.parts_allow_large && b.parts_finished);
    assert(update_sd_parts(&b,&scan,HidNpadButton_B) && b.dialog==DIALOG_OPTIONS);
    puts("Large Join dialog requires explicit second A and resets consent on rename.");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-large-join-ui-") as temporary:
    runner = Path(temporary) / "runner.c"
    runner.write_text(source)
    binary = Path(temporary) / "runner"
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Isrc",
                    str(runner), "-o", str(binary)], check=True, cwd=repo)
    subprocess.run([binary], check=True, cwd=repo)
