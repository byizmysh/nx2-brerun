"""Check the launcher's SD route against the live host and stale files from both layouts."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
source = (root / "src/layered/upstream/lfs_run.c").read_text()
start = source.index("static bool sd_layered_ready(")
ready = source[start:source.index("\n}", start) + 2]
with tempfile.TemporaryDirectory() as temporary:
    work = Path(temporary)
    (work / "sdmc:/kaihen/layeredfs").mkdir(parents=True)
    (work / "sdmc:/kaihen/config").mkdir()
    (work / "sdmc:/kaihen/layeredfs/disabled").touch()
    (work / "sdmc:/kaihen/config/kaihen.ini").write_text("[layeredfs]\nenabled = 0\n")
    (work / "active.c").write_text("""
#include <stdbool.h>
#include <stdio.h>
#include <assert.h>
#include <unistd.h>
#include "layered/upstream/lfs_run.h"
static LfsSupport live;
void lfs_support(LfsSupport *out) { *out = live; }
""" + ready + """
int main(void) {
    char message[300];
    IzPathHost grant = {81, 14};
    LfsGame game = {.paths_grant = &grant};
    live = (LfsSupport){.usable=1, .answered=1, .ready_host_pid=81, .protocol=14};
    assert(sd_layered_ready(&game,message, sizeof message));
    live.usable = 0;
    assert(!sd_layered_ready(&game,message, sizeof message));
    assert(!grant.pid);
    assert(!unlink("sdmc:/kaihen/layeredfs/disabled"));
    assert(!sd_layered_ready(&game,message, sizeof message));
    live = (LfsSupport){.usable=1, .protocol=13};
    assert(!sd_layered_ready(&game,message, sizeof message));
    live.protocol = 15;
    assert(sd_layered_ready(&game,message, sizeof message));
}
""")
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-I" + str(root / "src"), "active.c", "-o", "active"], cwd=work, check=True)
    subprocess.run(["./active"], cwd=work, check=True)
print("Live LayeredFS status, protocol and stale SD settings passed.")
