#include "nup_check.h"
#include "virtual_romfs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int fault;
static unsigned reads, io_allocations;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n) {
    if (fault == 5 && n == (256u << 10) && ++io_allocations > 3) return NULL;
    return fault == 1 && n >= 16u << 20 ? NULL : __real_malloc(n);
}

static bool read_at(void *ctx, uint64_t pos, void *p, size_t n) {
    ++reads;
    if (fault == 2 || fseek(ctx, (long)pos, SEEK_SET) || fread(p, 1, n, ctx) != n) return false;
    if (fault == 3 && n == 18) memset(p, 0, n);
    if (fault == 4 && n == 18) {
        // A Zstd header declaring a 128 MiB window with no dictionary.
        const unsigned char wide[] = {0x28, 0xb5, 0x2f, 0xfd, 0, 17 << 3};
        memcpy(p, wide, sizeof wide);
    }
    return true;
}

static uint64_t find_payload(VirtualRomFs *rom, unsigned mib) {
    unsigned char head[80], table[512];
    assert(virtual_romfs_read(rom, 0, head, sizeof head));
    size_t n = iz_le64(head + 64);
    assert(n <= sizeof table && virtual_romfs_read(rom, iz_le64(head + 56), table, n));
    for (size_t at = 0; at < n;) {
        unsigned length = iz_le32(table + at + 28);
        if (length == 10 && !memcmp(table + at + 32, "shared.bin", 10)) {
            assert(iz_le64(table + at + 16) == ((uint64_t)mib << 20));
            return iz_le64(table + at + 8) + iz_le64(head + 72);
        }
        at += 32 + ((length + 3) & ~3u);
    }
    assert(0);
    return 0;
}

static bool cancel(void *state) { return state != NULL; }
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        FILE *f = fopen(argv[i], "rb");
        assert(f && !fseek(f, 0, SEEK_END));
        NupSource src = {.read = read_at, .user = f, .size = (uint64_t)ftell(f)};
        Nup nu;
        const char *why = NULL;
        const uint64_t title = UINT64_C(0x0400001000100000);
        const NupPackage *layers[NUP_PACKAGE_LIMIT];
        assert(nup_open(&nu, src, &why));
        const size_t count = nup_layers(&nu, layers);
        NupRomSet roms = {0};
        fault = 0;
        if (!strncmp(argv[i], "small", 5)) {
            assert(nup_rom_set_open(&roms,&nu,layers,count,true,&why));
            VirtualRomFs *image=roms.images[0];
            const uint64_t pos=find_payload(image,3);
            const bool valid=!strstr(argv[i],"27") && !strstr(argv[i],"damaged");
            unsigned char data[32],head[80];
            assert(roms.addons>=1 && virtual_romfs_read(roms.images[1],0,head,sizeof head));
            const uint64_t addon=iz_le64(head+72);
            fault=1; // No new large allocation may be required once the reader is open.
            for (int attempt=0;attempt<2;++attempt) {
                bool got=virtual_romfs_read(image,pos+(3u<<20)-32,data,sizeof data);
                if (got!=valid) fprintf(stderr,"Unexpected %s read: %d\n",argv[i],got);
                assert(got==valid);
                if (got) {
                    assert(!memcmp(data,"abcdefghijklmnopqrstuvwxyz012345",32));
                    assert(virtual_romfs_read(image,pos,data,sizeof data) &&
                           !memcmp(data,"abcdefghijklmnopqrstuvwxyz012345",32));
                }
                // A failed or unusual frame must leave the shared reader usable by the DLC.
                assert(virtual_romfs_read(roms.images[1],addon,data,sizeof data));
                for(unsigned j=0;j<sizeof data;++j) assert(data[j]==(j*7+31)%251);
            }
            nup_rom_set_close(&roms);
            nup_close(&nu);
            fclose(f);
            printf("PASS %s: bounded short entry and shared reader reuse\n",argv[i]);
            continue;
        }
        if (!strncmp(argv[i], "end-", 4)) {
            assert(nup_rom_set_open(&roms, &nu, layers, count, true, &why));
            VirtualRomFs *image = roms.images[0];
            const uint64_t pos = find_payload(image,68);
            unsigned char tail[32];
            const bool valid = strstr(argv[i], "multiframe") != NULL;
            for (int attempt=0;attempt<2;++attempt) {
                bool got = virtual_romfs_read(image, pos + (68ull << 20) - 32, tail, sizeof tail);
                if (got != valid) fprintf(stderr, "Unexpected read result for %s: %d\n",argv[i],got);
                assert(got == valid);
                if (got) assert(!memcmp(tail, "abcdefghijklmnopqrstuvwxyz012345", 32));
            }
            nup_rom_set_close(&roms);
            nup_close(&nu);
            fclose(f);
            printf("PASS %s: exact size and complete frame boundary\n", argv[i]);
            continue;
        }
        fault = 3;
        assert(!nup_check_game(src, title, &why) && why && strstr(why, "header"));
        assert(!nup_rom_set_open(&roms, &nu, layers, count, true, &why) && !roms.reader);
        fault = 4;
        assert(!nup_check_game(src, title, &why) && why && strstr(why, "64 MiB"));
        assert(!nup_rom_set_open(&roms, &nu, layers, count, true, &why) && !roms.reader);
        fault = 1;
        assert(!nup_rom_set_open(&roms, &nu, layers, count, true, &why) && !roms.reader);
        assert(why && strstr(why, "memory"));
        fault = 0;
        BrImageCheck report = {0};
        assert(nup_inspect_game(src, title, &report, &why));
        assert(!why && strstr(report.text, "Matching updates") && strstr(report.text, "64 MiB") &&
               strstr(report.text, "Executable entry found."));
        report.cancelled = cancel;
        report.context = &report;
        assert(!nup_inspect_game(src, title, &report, &why) && why && strstr(why, "cancelled"));
        assert(nup_check_game(src, title, &why));
        assert(nup_rom_set_open(&roms, &nu, layers, count, true, &why));
        VirtualRomFs *rom = roms.images[0];
        uint64_t pos = find_payload(rom,68);
        unsigned char out[32];
        fault = 2;
        assert(!virtual_romfs_read(rom, pos, out, sizeof out));
        fault = 0;
        assert(virtual_romfs_read(rom, pos, out, sizeof out));
        assert(!memcmp(out, "abcdefghijklmnopqrstuvwxyz012345", 32));
        assert(virtual_romfs_read(rom, pos + (68ull << 20) - 32, out, sizeof out));
        assert(!memcmp(out, "abcdefghijklmnopqrstuvwxyz012345", 32));
        // The large middle portion was never requested. The first block
        // should survive a seek to the end and must be keyed by image.
        const unsigned before = reads;
        for (unsigned j = 0; j < 80; ++j) {
            uint64_t at = j % 2 ? pos : pos + (68ull << 20) - 32;
            assert(virtual_romfs_read(rom, at, out, sizeof out));
            assert(!memcmp(out, "abcdefghijklmnopqrstuvwxyz012345", 32));
        }
        assert(reads == before);
        nup_rom_set_close(&roms);
        fault = 5;
        io_allocations = 0;
        assert(nup_rom_set_open(&roms, &nu, layers, count, true, &why));
        assert(io_allocations == 4);
        fault = 0;
        rom = roms.images[0];
        assert(virtual_romfs_read(rom, pos + (68ull << 20) - 32, out, sizeof out));
        unsigned cold = reads;
        assert(virtual_romfs_read(rom, pos, out, sizeof out));
        assert(reads > cold && !memcmp(out, "abcdefghijklmnopqrstuvwxyz012345", 32));
        printf("PASS %s: 80 alternating requests with zero source reads, fallback without cache\n", argv[i]);
        nup_rom_set_close(&roms);
        nup_close(&nu);
        fclose(f);
        printf("PASS %s: window, first and last blocks, bad header, allocation failure and read retry\n", argv[i]);
    }
}
