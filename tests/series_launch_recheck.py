"""Check the production launch recheck against metadata edits after selection."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/layered/upstream/lfs_run.c").read_text()
start = source.index("static bool game_content_still_matches(")
end = source.index("\nint lfs_launch(", start)
gate = source[start:end]
launch = source[end:]
assert launch.index("if (preview->content_changed) goto end;") < launch.index(
    'report_step = "Checking the SD save module";'
)

test = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>
#include "layered/bridge.h"
static bool cache_valid, host_valid;
#define iz_external_cache_verify(...) (!cache_valid)
#define iz_external_image_check(...) (!host_valid)

''' + gate + r'''

static void put(const char *path, const void *data, size_t size) {
    FILE *f = std::fopen(path, "wb");
    assert(f && std::fwrite(data, 1, size, f) == size);
    assert(std::fclose(f) == 0);
}
static void put(const char *path, const char *data) { put(path, data, std::strlen(data)); }
int main() {
    assert(mkdir("prepared", 0777) == 0);
    assert(mkdir("prepared/exefs", 0777) == 0);
    put("prepared/exefs/main", "program");
    unsigned char image[128]{};
    const unsigned char fields[] = {80, 80, 4, 84, 24, 108, 4, 112, 0, 112};
    for (size_t i = 0; i < sizeof fields; ++i) image[8 * i] = fields[i];
    put("prepared/romfs.bin", image, sizeof image);
    put("prepared/info.txt", "title_id=0100000000001000\nkind=1\nromfs_size=128\n");
    IzLayeredMetadata metadata{};
    assert(iz_layered_switch_folder("prepared", nullptr, &metadata));
    LfsGame g{};
    g.home = "prepared";
    g.title = metadata.title;
    g.content_bytes = metadata.bytes;
    g.content_parts = metadata.romfs_parts;
    g.save = 0x100000;
    g.journal = 0x80000;
    g.aspace = metadata.aspace;
    char message[256] = {};
    // Imported control data can fill save sizes without changing info.txt.
    assert(game_content_still_matches(&g, message, sizeof message));
    put("prepared/romfs.bin", "12345678");
    assert(!game_content_still_matches(&g, message, sizeof message));
    assert(std::strstr(message, "changed since selection"));
    put("prepared/romfs.bin", image, sizeof image);
    put("prepared/info.txt", "title_id=0100000000002000\nkind=1\nromfs_size=128\n");
    assert(!game_content_still_matches(&g, message, sizeof message));
    put("prepared/info.txt", "title_id=0100000000001000\nkind=1\nromfs_size=128\n");
    assert(game_content_still_matches(&g, message, sizeof message));
    image[0] = 0;
    put("prepared/romfs.bin", image, sizeof image);
    assert(!game_content_still_matches(&g, message, sizeof message) && std::strstr(message, "header"));
    image[0] = 80;
    assert(unlink("prepared/romfs.bin") == 0 && mkdir("prepared/romfs.bin", 0777) == 0);
    put("prepared/romfs.bin/00", image, 32);
    put("prepared/romfs.bin/01", image + 32, sizeof image - 32);
    g.content_parts = 2;
    assert(game_content_still_matches(&g, message, sizeof message));
    image[32] = 20;  // Directory table now points inside the header.
    put("prepared/romfs.bin/01", image + 32, sizeof image - 32);
    assert(!game_content_still_matches(&g, message, sizeof message) && std::strstr(message, "header"));
    image[32] = fields[4];
    put("prepared/romfs.bin/01", image + 32, sizeof image - 32);
    assert(iz_layered_inventory_publish("prepared", message, sizeof message));
    assert(game_content_still_matches(&g, message, sizeof message));
    put("prepared/exefs/main", "changed");
    assert(!game_content_still_matches(&g, message, sizeof message));
    assert(std::strstr(message, "ExeFS"));
    IzExternalGame remote{};
    remote.title = g.title; remote.image_bytes = g.content_bytes; remote.parts = g.content_parts;
    g.external = &remote;
    assert(!game_content_still_matches(&g, message, sizeof message));
    cache_valid = true; host_valid = true;
    assert(!game_content_still_matches(&g, message, sizeof message));
    g.confirmed_paths = 1;
    assert(game_content_still_matches(&g, message, sizeof message));
    host_valid = false;
    assert(!game_content_still_matches(&g, message, sizeof message));
    host_valid = true;
    remote.title++;
    assert(!game_content_still_matches(&g, message, sizeof message));
    puts("launch recheck: changed size/title, corrupt whole/split RomFS header and same-size ExeFS edits refused");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-launch-recheck-") as temp:
    root = Path(temp)
    (root / "test.cpp").write_text(test)
    executable = root / "test"
    c_objects = []
    for source in ("src/virtual_romfs.c", "src/nup.c", "src/nup_lz4b.c"):
        obj = root / (Path(source).stem + ".o")
        subprocess.run(["cc", "-std=gnu11", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc",
                        "-c", source, "-o", obj], check=True, cwd=repo)
        c_objects.append(obj)
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc",
        str(root / "test.cpp"), "src/layered/bridge.cpp", "src/layered/prepared_exefs.cpp", "src/layered/direct_metadata.c",
        *c_objects, "-Wl,--gc-sections", "-lzstd", "-lcrypto", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
