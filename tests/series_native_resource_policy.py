"""Run actual game metadata and fresh-donor selection code against host fixtures."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/layered/upstream/lfs_run.c").read_text()
def function(declaration):
    start = source.index(declaration)
    return source[start:source.index("\n}", start) + 3]

prefix = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/direct_metadata.h"
#include "layered/native_resources.h"
#include "layered/donor_fit.h"
#include "layered/upstream/donor_snapshot.h"
#include "layered/upstream/lfs_run.h"
typedef uint64_t u64;
typedef uint32_t u32;
typedef uint8_t u8;
static LfsGame game = {.home="game", .title=0x2000, .kind=4, .native_resources=1};
static const LfsGame *G = &game;
static LfsSupport observed;
static unsigned observations;
void lfs_support(LfsSupport *out) { *out = observed; ++observations; }
static u32 game_srs, game_stack, game_gpu;
static int game_srs_known, lfs_aspace;
static char game_sac[1024], npdm_sac_last[1024];
static u8 donor_image[0x10000], native_memory_file[sizeof donor_image], fixture[0x110];
static size_t live_donor_bytes;
static u64 npdm_id_now;
static DonorRevision npdm_revision_now;
static int reads, read_mode;
static void put32(u8 *p, u32 v) { memcpy(p, &v, 4); }
static void say(const char *format, ...) { (void)format; }
static void npdm_services(const u8 *d, size_t n) { (void)d; (void)n; strcpy(npdm_sac_last, "nvdrv"); }
static int is_self(u64 id) { return id == G->title; }
static int is_dir(const char *path) { struct stat s; return !stat(path, &s) && S_ISDIR(s.st_mode); }
static const u64 donor_id = 0x040012f028bc2000ULL;
static int location = 1, storage = 4, fit = IZ_DONOR_MEMORY_UNKNOWN;
static unsigned unavailable = 4;
static bool edition;
static int is_native(u64 id) { return !edition && (id>>56)==4; }
static int lfs_where(u64 id, int *out) { assert(id==donor_id); *out=storage; return location; }
static int donor_fit(u64 id) { assert(id==donor_id); return fit; }
static DonorRevision donor_revision(u64 run) { assert(run == 0x1000 || run == 0x2000 || run == donor_id); return (DonorRevision){1,2}; }
static int npdm_by_loader(u64 run, IzDonorAccess *access) {
    *access=(IzDonorAccess){0};
    ++reads;
    assert(npdm_id_now == run && npdm_revision_now.base == 1 && npdm_revision_now.patch == 2);
    if (read_mode >= 6) {
        access->unavailable_storages=1u<<unavailable;
        access->opened=read_mode==7;
        return -1;
    }
    if (read_mode == 1) return -1;
    if (read_mode == 2) return 0; // success without a fresh descriptor is not a cache hit
    memcpy(donor_image, fixture, sizeof fixture);
    if (read_mode != 3) memcpy(donor_image + 0x90, &run, 8);
    live_donor_bytes = read_mode == 4 ? 0x7f : sizeof fixture;
    if (read_mode == 5) { put32(donor_image + 0x78, 0); put32(donor_image + 0x7c, 0); }
    return 0;
}
static void file(const char *path, const void *data, size_t n) {
    FILE *f = fopen(path, "wb"); assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}
static IzDirectRequirements manifest(const char *text) {
    FILE *f = tmpfile(); assert(f && fputs(text, f) >= 0 && !fseek(f, 0, SEEK_SET));
    IzDirectRequirements result; iz_read_direct_requirements(f, &result); assert(!fclose(f)); return result;
}
'''
main = r'''
int main(void) {
    memcpy(fixture, "META", 4);
    put32(fixture + 0x70, 0x80); put32(fixture + 0x74, 0x80);
    put32(fixture + 0x78, 0x100); put32(fixture + 0x7c, 0x10);
    memcpy(fixture + 0x80, "ACI0", 4);
    memcpy(fixture + 0x100, "native-policy", 13);
    IzDirectRequirements req = manifest("gpu 67108864\r\nstack 8192\nsrs 4096\nservices nvdrv audren:u\n");
    assert(req.gpu_known && req.gpu_bytes == 64u << 20 && req.stack_known && req.stack_bytes == 8192);
    assert(req.resource_known && req.resource_bytes == 4096 && !strcmp(req.services, "nvdrv audren:u"));
    const char *invalid[] = {"gpu -1\n", "gpu +4096\n", "gpu 4294967296\n", "gpu 4097\n",
                           "gpu 18446744073709551616\n", "gpu 4096x\n", "gpu \n", "unknown 4096\n"};
    for (unsigned i = 0; i < sizeof invalid / sizeof *invalid; ++i) {
        req = manifest(invalid[i]); assert(!req.gpu_known && !req.gpu_bytes);
    }
    req = manifest("gpu 0\n"); assert(req.gpu_known && !req.gpu_bytes);
    req = manifest("gpu 4294963200\n"); assert(req.gpu_known && req.gpu_bytes == UINT32_C(4294963200));
    req = manifest("gpu 4096\ngpu -1\ngpu 8192"); assert(req.gpu_known && req.gpu_bytes == 8192);
    char long_line[1300]; memset(long_line, '9', sizeof long_line);
    memcpy(long_line, "gpu ", 4); strcpy(long_line + 1280, "\ngpu 4096\n");
    req = manifest(long_line); assert(req.gpu_known && req.gpu_bytes == 4096);
    assert(!mkdir("game", 0700) && !mkdir("game/exefs", 0700));
    const char text[] = "gpu 67108864\nstack 8192\nsrs 4096\n";
    file("game/direct.txt", text, sizeof text - 1);
    game_npdm(); assert(game_gpu == 64u << 20 && game_srs == 4096 && game_stack == 8192);
    put32(fixture + 0x10, 32u << 20); put32(fixture + 0x14, 12288); put32(fixture + 0x1c, 16384);
    file("game/exefs/main.npdm", fixture, sizeof fixture);
    game_npdm(); assert(game_gpu == 32u << 20 && game_srs == 12288 && game_stack == 16384);
    file("game/exefs/main.npdm", fixture, 12);
    game_npdm(); assert(!game_gpu && !game_srs && !game_stack); // damaged binary never falls through to text
    put32(fixture + 0x10, 4097);
    file("game/exefs/main.npdm", fixture, sizeof fixture);
    game_npdm(); assert(!game_gpu && game_srs == 12288);
    fixture[0] = 'x'; file("game/exefs/main.npdm", fixture, sizeof fixture);
    game_npdm(); assert(!game_gpu && !game_srs && !game_stack);
    fixture[0] = 'M'; put32(fixture + 0x10, 32u << 20);
    assert(!unlink("game/exefs/main.npdm"));
    game_npdm(); assert(game_gpu == 64u << 20 && game_stack == 8192);

    const char *failed = "stale";
    bool defaults = true;
    game.native_resources = 0;
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && !failed && !reads);
    game.native_resources = 1;
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 1, &failed,&defaults) && failed && !reads);
    assert(strstr(failed, "game card"));
    game.home = "absent";
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && failed && !reads);
    assert(strstr(failed, "ExeFS"));
    game.home = "game";
    for (read_mode = 1; read_mode <= 5; ++read_mode) {
        memset(donor_image, 0xaa, sizeof donor_image); live_donor_bytes = sizeof fixture;
        assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && failed);
        assert(strstr(failed, "main.npdm") && !strstr(failed, "memory"));
        assert(!npdm_id_now);
    }
    assert(reads == 5);
    read_mode = 0;
    assert(prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) == sizeof fixture && !failed);
    u8 expected[sizeof fixture]; memcpy(expected, fixture, sizeof expected);
    u64 run = 0x1000; memcpy(expected + 0x90, &run, 8); put32(expected + 0x10, game_gpu);
    assert(!memcmp(expected, native_memory_file, sizeof expected));
    assert(donor_word(donor_image + 0x10) == 32u << 20); // native source wasn't modified
    put32(fixture + 0x10, 128u << 20);
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && !failed && reads == 7);
    // Its own installed copy may have lower requirements than the prepared update.
    game_gpu = 256u << 20; game_srs = 32768; game_stack = 65536;
    assert(prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) == sizeof fixture && !failed);
    memcpy(expected, fixture, sizeof expected); run = 0x2000; memcpy(expected + 0x90, &run, 8);
    put32(expected + 0x10, game_gpu); put32(expected + 0x14, game_srs); put32(expected + 0x1c, game_stack);
    assert(!memcmp(expected, native_memory_file, sizeof expected));
    assert(donor_word(donor_image + 0x10) == 128u << 20 && donor_word(donor_image + 0x1c) == 16384);
    // No GPU request must still check a known larger stack/system reserve.
    game_gpu = 0;
    assert(prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) == sizeof fixture && !failed);
    put32(expected + 0x10, 128u << 20);
    assert(!memcmp(expected, native_memory_file, sizeof expected));
    for (read_mode = 1; read_mode <= 5; ++read_mode) {
        assert(!prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) && failed);
        assert(!npdm_id_now);
    }
    read_mode = 0;
    int before = reads;
    assert(!prepare_native_resources(&game, 0x2000, 0x2000, 1, &failed,&defaults) && failed && reads == before);
    game_srs = 4096; game_stack = 8192;
    assert(!prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) && !failed);
    game_gpu = game_stack = game_srs = 0; before = reads;
    assert(!prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) && !failed && reads == before);
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && !failed && reads == before);
    put32(fixture + 0x10, 0); game_gpu = 256u << 20;
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && !failed);
    game_stack = 65536;
    assert(prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) == sizeof fixture && !failed);
    assert(!donor_word(native_memory_file + 0x10) && donor_word(native_memory_file + 0x1c) == game_stack);
    assert(!launch_host_ready(&game) && observations == 1);
    game.launch_host = (IzPathHost){5,14};
    observed = (LfsSupport){.answered=1,.protocol=14,.usable=1,.ready_host_pid=5};
    assert(launch_host_ready(&game) && observations == 2);
    game.gpu_mib = 64;
    assert(launch_host_ready(&game) && observations == 3);
    observed.ready_host_pid++; assert(!launch_host_ready(&game));
    observed.ready_host_pid = 0; assert(!launch_host_ready(&game));
    observed.ready_host_pid = 5; observed.protocol = 13; assert(!launch_host_ready(&game));
    observed.protocol = 14; observed.usable = 0; assert(!launch_host_ready(&game));
    observed.usable = 1; observed.answered = 0; assert(!launch_host_ready(&game));
    game_gpu = game_stack = game_srs = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const u32 native_gpu[] = {0, 128u << 20, 32u << 20};
        put32(fixture + 0x10, native_gpu[i]);
        assert(prepare_native_resources(&game, 0x2000, 0x2000, 0, &failed,&defaults) == sizeof fixture && !failed);
        assert(donor_word(native_memory_file + 0x10) == 64u << 20);
        assert(donor_word(donor_image + 0x10) == native_gpu[i]);
        assert(!memcmp(native_memory_file + 0x14,donor_image + 0x14,sizeof fixture - 0x14));
    }
    put32(fixture + 0x10, 64u << 20);
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && !failed);
    read_mode=3;assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && failed);
    read_mode=0; game.native_resources=0;
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && failed);
    game.native_resources=1; game.gpu_mib=4096;
    assert(!prepare_native_resources(&game, 0x1000, 0x1000, 0, &failed,&defaults) && failed);
    assert(!defaults);
    game.gpu_mib=0; game.kind=2; game.title=0x04008e001f098000ULL;
    game_gpu=128u<<20; game_srs=4096; game_stack=8192;
    read_mode=6;
    for (storage=4; storage<=5; ++storage) {
        unavailable=storage; live_donor_bytes=42;
        assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && !failed && defaults);
        assert(!live_donor_bytes && !npdm_id_now);
        unavailable=storage==4 ? 5 : 4;
        assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    }
    unavailable=storage=4;
    for (read_mode=1;read_mode<=7;read_mode++) {
        if (read_mode==6) continue;
        assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    }
    // Even a stack-only request cannot silently ignore an opened but damaged descriptor.
    game_gpu=0; read_mode=7;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    read_mode=6;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && !failed && defaults);
    game_gpu=128u<<20;
    for (int kind=1; kind<=4; kind++) {
        if (kind==2) continue;
        game.kind=kind;
        assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    }
    game.kind=2; edition=true;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    edition=false; game.gpu_mib=64;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    assert(strstr(failed,"Auto")); game.gpu_mib=0;
    assert(!prepare_native_resources(&game,donor_id,donor_id,1,&failed,&defaults) && failed && !defaults);
    for (location=0;location<=2;location+=2)
        assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    location=1; storage=0x45;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    storage=4; fit=IZ_DONOR_MEMORY_SMALL;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    assert(strstr(failed,"too small")); fit=IZ_DONOR_MEMORY_UNKNOWN;
    game.title=donor_id;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && failed && !defaults);
    game.title=0x04008e001f098000ULL;
    assert(!prepare_native_resources(&game,donor_id,0x1000,0,&failed,&defaults) && failed && !defaults);
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && !failed && defaults);
    read_mode=0;
    assert(prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults)==sizeof fixture && !failed && !defaults);
    // Recorded Witcher host reserve and stack with a Sports Resort request.
    // Simulate compatible GPU settings and verify the guest descriptor stays out.
    game_stack=1u<<20; game_srs=32u<<20; game_gpu=64u<<20;
    put32(fixture+0x1c,2u<<20); put32(fixture+0x14,64u<<20); put32(fixture+0x10,64u<<20);
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && !failed && defaults);
    assert(!memcmp(donor_image,native_memory_file,sizeof fixture));
    game.kind=1;
    assert(!prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults) && !failed && !defaults);
    game.kind=2;
    put32(fixture+0x10,32u<<20);
    assert(prepare_native_resources(&game,donor_id,donor_id,0,&failed,&defaults)==sizeof fixture && !failed && !defaults);
    assert(donor_word(native_memory_file+0x10)==game_gpu && donor_word(donor_image+0x10)==32u<<20);
    puts("Native resource policy: metadata, exact-title reads, native donor defaults, recovery and failures passed.");
}
'''
with tempfile.TemporaryDirectory(prefix="brerun-native-policy-") as temporary:
    work = Path(temporary)
    test = work / "policy.c"
    test.write_text(prefix + function("static void game_npdm(") + function("static size_t prepare_native_resources(") + function("static bool launch_host_ready(") + main)
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-no-pie", "-Isrc", test,
                    "src/layered/direct_metadata.c", "src/layered/native_resources.c", "-o", work / "check"],
                   cwd=repo, check=True)
    subprocess.run([work / "check"], cwd=work, check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
