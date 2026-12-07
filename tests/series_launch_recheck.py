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
assert launch.index("if (!game_content_still_matches(g, msg, size)) goto end;") < launch.index(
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

static void put(const char *path, const char *data) {
    FILE *f = std::fopen(path, "wb");
    assert(f && std::fwrite(data, 1, std::strlen(data), f) == std::strlen(data));
    assert(std::fclose(f) == 0);
}
int main() {
    assert(mkdir("prepared", 0777) == 0);
    assert(mkdir("prepared/exefs", 0777) == 0);
    put("prepared/exefs/main", "program");
    put("prepared/romfs.bin", "1234567");
    put("prepared/info.txt", "title_id=0100000000001000\nkind=1\nromfs_size=7\n");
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
    put("prepared/romfs.bin", "1234567");
    put("prepared/info.txt", "title_id=0100000000002000\nkind=1\nromfs_size=7\n");
    assert(!game_content_still_matches(&g, message, sizeof message));
    put("prepared/info.txt", "title_id=0100000000001000\nkind=1\nromfs_size=7\n");
    assert(game_content_still_matches(&g, message, sizeof message));
    assert(iz_layered_inventory_publish("prepared", message, sizeof message));
    assert(game_content_still_matches(&g, message, sizeof message));
    put("prepared/exefs/main", "changed");
    assert(!game_content_still_matches(&g, message, sizeof message));
    assert(std::strstr(message, "ExeFS"));
    IzExternalGame remote{};
    remote.title = g.title; remote.image_bytes = g.content_bytes;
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
    puts("launch recheck: changed RomFS size/title and same-size program change refused");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-launch-recheck-") as temp:
    root = Path(temp)
    (root / "test.cpp").write_text(test)
    executable = root / "test"
    subprocess.run([
        "g++", "-std=gnu++20", "-O2", "-ffunction-sections", "-fdata-sections", "-Isrc",
        str(root / "test.cpp"), "src/layered/bridge.cpp", "src/layered/prepared_exefs.cpp", "src/layered/direct_metadata.c",
        "-Wl,--gc-sections", "-lcrypto", "-o", str(executable),
    ], check=True, cwd=repo)
    subprocess.run([str(executable)], check=True, cwd=root)
