"""Run the generated runtime's slot publication against real read-only memory.

Only the publication block is compiled on the host: unrelated AArch64 trace
register reads and platform services stay in the console build.
"""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-binding-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    loader = (work / "runtime/loader.c").read_text()
    start = loader.index("    if (plt_on && plt[i].slot && plt[i].target")
    end = loader.index("\n}", start)
    publication = loader[start:end]
    source = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
typedef uint64_t u64;
static void unresolved(void) {}
static void resolved(void) {}
static struct { void *target; u64 *slot; } plt[1];
static int plt_on, nx2_noplt, nx2_tracein_count, nx2_tracebt, nx2_trace_on, nx2_net_on;
static char nx2_slow[8];
static void *publish(unsigned i) {
''' + publication + r'''
}
int main(void) {
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    u64 *slot = mmap(NULL, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(slot != MAP_FAILED);
    const u64 original = 123;
    *slot = original;
    plt[0].target = (void *)resolved;
    plt[0].slot = slot;
    plt_on = 1;
    nx2_noplt = 1;
    assert(!mprotect(slot, page, PROT_READ));
    for (unsigned repeat = 0; repeat < 1000; ++repeat) {
        assert(publish(0) == (void *)resolved);
        assert(*slot == original);
    }
    assert(!mprotect(slot, page, PROT_READ | PROT_WRITE));
    nx2_noplt = 0;
    assert(publish(0) == (void *)resolved && *slot == (u64)resolved);
    int *disabled[] = {&nx2_tracein_count, &nx2_tracebt, &nx2_trace_on, &nx2_net_on};
    for (unsigned k = 0; k < sizeof disabled / sizeof *disabled; ++k) {
        *slot = original;
        *disabled[k] = 1;
        assert(publish(0) == (void *)resolved && *slot == original);
        *disabled[k] = 0;
    }
    nx2_slow[0] = 'x';
    assert(publish(0) == (void *)resolved && *slot == original);
    nx2_slow[0] = 0;
    plt_on = 0;
    assert(publish(0) == (void *)resolved && *slot == original);
    plt_on = 1;
    plt[0].target = (void *)unresolved;
    assert(publish(0) == (void *)unresolved && *slot == original);
    plt[0].slot = NULL;
    plt[0].target = (void *)resolved;
    assert(publish(0) == (void *)resolved);
    assert(!munmap(slot, page));
    puts("Runtime binding: read-only slot, repeated calls, writable slot, tracing, unresolved and absent slots passed.");
}
'''
    (work / "check.c").write_text(source)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-D__SWITCH2__",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie",
                    work / "check.c", "-o", work / "check"], check=True)
    subprocess.run([work / "check"], check=True,
                   # LeakSanitizer cannot run under the workspace's ptrace sandbox.
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
