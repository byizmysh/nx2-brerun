"""Exercise direct loader crash reports through interrupted SD publication and recovery."""
from pathlib import Path
import os
import subprocess as sp
import tempfile

source = Path(__file__).resolve().parents[1]
relink = Path(os.environ.get('NX2_RELINK_SOURCE', Path.home() / '.local/opt/nx2-relink-0.1.12'))
sdk = Path(os.environ.get('DEVKITPRO', relink / 'devkitpro'))

HOST = r'''
#define _GNU_SOURCE
#include <errno.h>
#include <assert.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "diagnostic_log.h"
#include "direct_crash_paths.h"
#include <linux/fs.h>

#define R_SUCCEEDED(result) (!(result))
#define HOSVER_MAJOR(x) (x)
#define HOSVER_MINOR(x) 0
#define HOSVER_MICRO(x) 0
#define NX2_TOOL "nx2-brerun"
#define NX2_VERSION "host test"
#define IZ_NUP_VERSION "0.9.0-test"
#define NX2_NAME "test game"
#define NX2_F(name) game_path(name)
#define __SWITCH2__
typedef int FsFileSystem;
typedef uint32_t u32;
static u32 hosversionGet(void) { return 20; }
static const char *names[] = {IZ_CRASH_CURRENT, IZ_CRASH_PREVIOUS, IZ_CRASH_RETIRED, IZ_CRASH_PENDING, IZ_CRASH_WRITING, "log.txt"};
static char paths[6][512];
static char fault;
static unsigned fail_at, rename_count, commit_count;
static const char *game_path(const char *leaf) {
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
        if (!strcmp(leaf, names[i])) return paths[i];
    abort();
}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *name) {
    static FsFileSystem sd;
    assert(!strcmp(name, "sdmc"));
    return &sd;
}
static int fsdevCommitDevice(const char *name) {
    assert(!strcmp(name, "sdmc"));
    ++commit_count;
    if (fault == 'c' && commit_count == fail_at) { errno = ENOSPC; return 1; }
    if (fault == 'd' && commit_count == fail_at) _exit(70);
    return 0;
}
static int fsFsRenameFile(FsFileSystem *sd, const char *from, const char *to) {
    assert(sd && *from == '/' && *to == '/');
    char a[512], b[512];
    assert(snprintf(a, sizeof a, "sdmc:%s", from) < (int)sizeof a);
    assert(snprintf(b, sizeof b, "sdmc:%s", to) < (int)sizeof b);
    ++rename_count;
    if (fault == 'r' && rename_count == fail_at) { errno = ENOSPC; return 1; }
    int rc = renameat2(AT_FDCWD, a, AT_FDCWD, b, RENAME_NOREPLACE);
    if (!rc && fault == 'q' && rename_count == fail_at) _exit(70);
    return rc;
}
static int test_fsync(int fd) {
    if (fault == 's') { errno = ENOSPC; return -1; }
    return fsync(fd);
}
static int test_fflush(FILE *f) {
    if (fault == 'f') { errno = ENOSPC; return EOF; }
    return fflush(f);
}
static size_t test_fwrite(const void *p, size_t width, size_t count, FILE *f) {
    if (fault == 'w') { errno = ENOSPC; count /= 2; }
    return fwrite(p, width, count, f);
}
static int test_fclose(FILE *f) {
    const bool output = (fcntl(fileno(f), F_GETFL) & O_ACCMODE) != O_RDONLY;
    int rc = fclose(f);
    if (fault == 'l' && output) { errno = ENOSPC; return EOF; }
    return rc;
}
#define fsync test_fsync
#define fflush test_fflush
#define fwrite test_fwrite
#define fclose test_fclose
#include "crash-production.inc"
#undef fsync
#undef fflush
#undef fwrite
#undef fclose
int main(int argc, char **argv) {
    assert(argc >= 4);
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
        assert(snprintf(paths[i], sizeof(paths[i]), "%s/%s", argv[1], names[i]) < (int)sizeof(paths[i]));
    fault = *argv[3];
    fail_at = argc > 4 ? strtoul(argv[4], NULL, 10) : 0;
    active_crash_run = (CrashRun){1700000000, 89204};
    switch (argv[2][0]) {
        case 'p': return !crash_file("new report", NULL, game_path("log.txt"), active_crash_run);
        case 'r': return !crash_recover_reports();
        case 'm': {
            if (argc > 4) active_crash_run.token = fail_at;
            return !crash_reported(active_crash_run);
        }
        default: {
            char path[512];
            strcpy(path, argv[1]);
            if (!iz_diagnostic_crash_path(path, sizeof path, argv[2][0] == 'o')) return 1;
            puts(path);
            return 0;
        }
    }
}
'''

with tempfile.TemporaryDirectory(prefix='brerun-direct-crash-') as temp:
    temp = Path(temp)
    runtime = temp / 'runtime'
    sp.run(['python3', source / 'adapt_runtime.py', relink, runtime], check=True)
    log_c = (runtime / 'log.c').read_text()
    start = log_c.index('#include "crash_report.inc"')
    end = log_c.index('\n#ifdef __SWITCH2__\n// How the console', start)
    (temp / 'crash-production.inc').write_text(log_c[start:end])
    (temp / 'host.c').write_text(HOST)
    binary = temp / 'host'
    sp.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-no-pie',
            '-I', source / 'src', '-I', runtime, temp / 'host.c', source / 'src/diagnostic_log.c', '-o', binary], check=True)
    sp.run([sdk / 'devkitA64/bin/aarch64-none-elf-gcc', '-O2', '-Wall', '-Werror', '-D__SWITCH__', '-D__SWITCH2__',
            '-DNX2_GAME_MB=8192', '-DIZ_NUP_VERSION="0.9.0-test"', '-march=armv8-a+crc+crypto', '-mtune=cortex-a57', '-mtp=soft',
            '-I', sdk / 'libounce/include', '-I', source / 'src', '-I', runtime, '-c', runtime / 'log.c', '-o', temp / 'log.o'], check=True)
    old = b'COMPLETED EARLIER DISTINCT CRASH REPORT\n' * 177
    latest = b'COMPLETED PRIOR CRASH REPORT\n' * 531
    log = b'complete payload from the recent crash\n' * 932
    cases = 0
    for layout in ('switch/nx2-brerun', 'iz2s/modules/nx2-brerun'):
        leaf = Path('sdmc:/') / layout / 'nup-0400486024dec000'
        def scenario(name):
            case = temp / f'{layout.split("/")[0]}-{name}'
            folder = case / leaf
            folder.mkdir(parents=True)
            (folder/'crash.txt').write_bytes(latest)
            (folder/'crash.prev.txt').write_bytes(old)
            (folder/'log.txt').write_bytes(log)
            return case, folder
        def run(case, *args, result=0):
            seen = sp.run([binary, leaf, *map(str, args)], cwd=case, text=True, capture_output=True,
                          env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0', 'UBSAN_OPTIONS': 'halt_on_error=1'})
            assert seen.returncode == result, (case, args, seen.returncode, result, seen.stderr)
            return seen.stdout.strip()
        def view(case, mode):
            return (case / run(case, mode, '-')).read_bytes()
        def exact(folder):
            content = (folder/'crash.txt').read_bytes()
            assert content.endswith(log + b'\n-- End of BreRun crash report --\n')
            assert b'ended:    new report\n' in content and b'BreRun:   0.9.0-test\n' in content
            assert (folder/'crash.prev.txt').read_bytes() == latest
            assert not list(folder.glob('.crash-report.*'))
        case, folder = scenario('success')
        run(case, 'publish', '-')
        exact(folder)
        run(case, 'match', '-')
        run(case, 'match', '-', 89205, result=1)
        assert view(case, 'older') == latest
        cases += 1
        for fault in 'wsfl':
            case, folder = scenario(f'full-{fault}')
            run(case, 'publish', fault, result=1)
            assert view(case, 'current') == latest and view(case, 'older') == old
            assert not list(folder.glob('.crash-report.*'))
            cases += 1
        for move in range(1, 5):
            for fault, status in (('q', 70), ('r', 1)):
                case, folder = scenario(f'rename-{fault}-{move}')
                run(case, 'publish', fault, move, result=status)
                known = [view(case, 'current'), view(case, 'older')]
                assert latest in known
                assert old in known or (folder/'.crash-report.retired').read_bytes() == old
                run(case, 'recover', '-')
                if fault == 'r' and move == 1:
                    assert view(case, 'current') == latest and view(case, 'older') == old
                    run(case, 'publish', '-')
                exact(folder)
                run(case, 'match', '-')
                cases += 1
        for count in range(1, 7):
            for fault, status in (('c', 1), ('d', 70)):
                case, folder = scenario(f'commit-{fault}-{count}')
                run(case, 'publish', fault, count, result=status)
                assert latest in [view(case, 'current'), view(case, 'older')]
                run(case, 'recover', '-')
                exact(folder)
                cases += 1
        case, folder = scenario('occupied-pending')
        (folder/'.crash-report.pending').mkdir()
        (folder/'.crash-report.pending'/'user.txt').write_bytes(b'preserve this')
        run(case, 'publish', '-', result=1)
        assert view(case, 'current') == latest and view(case, 'older') == old
        assert (folder/'.crash-report.pending'/'user.txt').read_bytes() == b'preserve this'
        cases += 1
        case, folder = scenario('invalid-pending')
        (folder/'.crash-report.pending').write_bytes(b'nx2-brerun host test crash report\nrun:      1700000000 89204\ntruncated')
        run(case, 'publish', '-', result=1)
        assert view(case, 'current') == latest and view(case, 'older') == old
        assert (folder/'.crash-report.pending').read_bytes().endswith(b'truncated')
        cases += 1
        case, folder = scenario('only-older')
        (folder/'crash.txt').unlink()
        assert view(case, 'current') == old
        run(case, 'older', '-', result=1)
        cases += 1
    print(f'{cases} direct crash report scenarios passed on both SD layouts, with SDK compile and ASan/UBSan.')
