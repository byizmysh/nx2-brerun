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
typedef struct { int usable, protocol; } LfsSupport;
static LfsSupport live;
static void lfs_support(LfsSupport *out) { *out = live; }
""" + ready + """
int main(void) {
    char message[300];
    live = (LfsSupport){1, 14};
    assert(sd_layered_ready(message, sizeof message));
    live.usable = 0;
    assert(!sd_layered_ready(message, sizeof message));
    assert(!unlink("sdmc:/kaihen/layeredfs/disabled"));
    assert(!sd_layered_ready(message, sizeof message));
    live = (LfsSupport){1, 13};
    assert(!sd_layered_ready(message, sizeof message));
    live.protocol = 15;
    assert(sd_layered_ready(message, sizeof message));
}
""")
    subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "active.c", "-o", "active"], cwd=work, check=True)
    subprocess.run(["./active"], cwd=work, check=True)
print("Live LayeredFS status, protocol and stale SD settings passed.")
