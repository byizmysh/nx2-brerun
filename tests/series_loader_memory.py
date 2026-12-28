"""Heap samples must stay distinct from the host's memory and graphics limits."""
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess

root = Path(__file__).resolve().parents[1]
with TemporaryDirectory() as folder:
    d = Path(folder)
    (d/'switch2/memory').mkdir(parents=True)
    (d/'switch2/memory/heap.h').write_text("""
static uint64_t available, total=272ull<<20;
static uint64_t heapGetTotalSize(void) { return total; }
static uint64_t heapGetFreeSize(void) { return available; }
""")
    (d/'test.c').write_text("""
#include <assert.h>
#include "loader_memory.h"
BrLoaderHeap br_loader_heap;
int main(void) {
    BrLoaderHeap *s = &br_loader_heap;
    br_heap_observe(s,0,0);
    br_heap_observe(s,10,11);
    assert(!s->samples);
    available=171ull<<20; br_loader_sample();
    available=88ull<<20; br_loader_sample();
    available=122ull<<20; br_loader_sample();
    br_heap_observe(s,10,0);
    assert(s->samples==3 && s->total-s->least_free==(184ull<<20));
    available=0; br_loader_sample();
    assert(s->samples==4 && !s->least_free);
}
""")
    subprocess.run(['cc','-std=c11','-DBR_RECORD_HEAP','-Wall','-Werror','-I'+str(root/'src'),
                    '-I'+folder,d/'test.c','-o',d/'test'], check=True)
    subprocess.run([d/'test'],check=True)
    print('PASS loader samples, invalid counters, changed pool, high watermark, full heap')
    source=(root/'src/boot.c').read_text()
    checkpoint=source.split('#ifdef BR_HEAP_METRICS\n',1)[1].split('#endif',1)[0]
    (d/'checkpoint.c').write_text("""
#include <assert.h>
#include "loader_memory.h"
#include "direct_room.h"
static unsigned room=272, lines;
static bool can_trim=true;
static bool iz_map_allows_trim(void) {return can_trim;}
static unsigned iz_loader_room_mib(void) {return room;}
static void nx2_log(const char *fmt, ...) {assert(fmt); ++lines;}
""" + checkpoint + """
int main(void) {
    const unsigned normal=IZ_ROOM_HINT|272;
    BrRun r={.host=1,.seconds=14,.samples=600,.timing=18,.read_bytes=1000,
             .state=BR_RUN_CHECKPOINT,.room_hint=normal};
    // Start with the actual 1.3-34 high-water measurement (KiB).
    total=280448ull<<10;
    br_loader_heap=(BrLoaderHeap){total,138688ull<<10,7};
    br_biggest_copy=79136ull<<10;
    available=150ull<<20;
    br_loader_checkpoint(&r,0);
    assert(!lines && br_loader_heap.samples==7); // manual settings
    br_auto_room=true;
    br_loader_checkpoint(&r,1);
    assert(!lines && br_loader_heap.samples==7 && r.room_hint==normal);
    br_loader_checkpoint(&r,0);
    assert(lines==1 && r.room_hint==(IZ_ROOM_FIT|272));
    room=264; br_fitted_room=true;
    r.room_hint=normal;
    br_loader_checkpoint(&r,0);
    assert(lines==1 && r.room_hint==(IZ_ROOM_FIT|272)); // no compounding
    r.room_hint=normal; can_trim=false;
    br_loader_checkpoint(&r,0);
    assert(r.room_hint==normal);
    can_trim=true; br_biggest_copy=89ull<<20;
    br_loader_checkpoint(&r,0);
    assert(r.room_hint==normal);
    br_biggest_copy=80ull<<20; available=119ull<<20;
    br_loader_checkpoint(&r,0);
    assert(r.room_hint==normal && lines==1);
    available=200ull<<20;
    br_loader_checkpoint(&r,0);
    assert(r.room_hint==normal); // later idle periods cannot erase pressure
}
""")
    subprocess.run(['cc','-std=gnu11','-DBR_RECORD_HEAP','-Wall','-Werror','-I'+str(root/'src'),
                    '-I'+folder,d/'checkpoint.c','-o',d/'checkpoint'], check=True)
    subprocess.run([d/'checkpoint'],check=True)
    print('PASS real checkpoint policy, observed startup, synthetic runtime samples, stale copies, fault and manual budgets')
