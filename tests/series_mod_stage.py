"""Exercise the actual RomFS merge, including a clean early EOF mid-file."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
src = (repo / 'src/layered/upstream/lfs_run.c').read_text()
copy = src[src.index('static int mods_errors, mods_files;'):src.index('static int move_back(')]
driver = r'''
#include "layered/modsets.h"
#include "sd_entry_count.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#define FS_MAX_PATH 0x301
#define iz_patch_file_held(name) false
#define iz_patch_file_selected(name) false
#define iz_patch_publish_selected(name, part, dst) false
#define say(...) fprintf(stderr, __VA_ARGS__)
static bool is_dir(const char *p) { struct stat s; return !lstat(p,&s) && S_ISDIR(s.st_mode); }
static unsigned char buf[4096];
static void (*lfs_copied)(void *,const char *);
static void *lfs_progress_context;
static size_t read_block(void *data, size_t size, size_t count, FILE *file) {
    if (getenv("EARLY_EOF") && ftell(file) > 0) return 0;
    return fread(data, size, count, file);
}
static struct dirent *next_entry(DIR *d) {
    struct dirent *e;
    do {
        e = readdir(d);
        if (!e || strcmp(e->d_name,"model")) break;
        if (getenv("READ_ERROR")) { errno=EIO;return NULL; }
    } while (getenv("OMIT_FILE"));
    return e;
}
static int close_dir(DIR *d) {
    const int result=closedir(d);
    if (getenv("DIR_CLOSE")) {errno=EIO;return -1;}
    return result;
}
#define readdir next_entry
#define closedir close_dir
#define fread read_block
''' + copy + r'''
int main(int argc, char **argv) {
    if (mkdir("merged", 0700)) return 4;
    for (int i = 1; i < argc; ++i) {
        copy_tree(argv[i], "merged", false, 0, false);
        if (mods_errors) return 3;
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    test = root / 'stage.c'
    test.write_text(driver)
    exe = root / 'stage'
    subprocess.run(['cc', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-O1', '-g', '-Isrc',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                    test, '-o', exe], cwd=repo, check=True)
    for case in ('normal', 'reverse', 'short', 'conflict', 'read', 'missing', 'close'):
        card = root / case
        first = card / 'First/romfs/ObjectData'
        last = card / 'Last/romfs/ObjectData'
        first.mkdir(parents=True)
        last.mkdir(parents=True)
        data = bytes(range(256)) * 257
        (first / 'model').write_bytes(data)
        (last / 'model').write_bytes(b'last')
        (last / 'extra').write_bytes(b'extra')
        if case == 'conflict':
            (first / 'extra').mkdir()
        env = os.environ.copy()
        if case == 'short':
            env['EARLY_EOF'] = '1'
        faults={'read':'READ_ERROR', 'missing':'OMIT_FILE', 'close':'DIR_CLOSE'}
        if case in faults:
            env[faults[case]]='1'
        packs = [first.parent, last.parent]
        if case == 'reverse':
            packs.reverse()
        result = subprocess.run([exe, *packs], cwd=card, env=env, capture_output=True, timeout=15)
        assert result.returncode == (0 if case in ('normal','reverse') else 3), (case,result)
        if case == 'short':
            assert b'ObjectData/model' in result.stderr
        if result.returncode == 0:
            assert (card / 'merged/ObjectData/model').read_bytes() == (data if case == 'reverse' else b'last')
            assert (card / 'merged/ObjectData/extra').read_bytes() == b'extra'
        assert (first / 'model').read_bytes() == data and (last / 'model').read_bytes() == b'last'
print('RomFS merge order, short file and directory reads, close failures, file/folder conflicts and source preservation passed.')
