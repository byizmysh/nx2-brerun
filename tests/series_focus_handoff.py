"""Run the launch worker's file bookmark through the real request and rollback branches."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
src = repo / 'src'
ui = (src / 'layered/input.inc').read_text()
runtime = (src / 'layered/upstream/lfs_run.c').read_text()
session = (src / 'layered/session.c').read_text()


def section(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


with tempfile.TemporaryDirectory() as temp:
    tmp = Path(temp)
    (tmp / 'observer.inc').write_text(section(ui, 'static void layered_library_handoff(', 'static void run_layered_work('))
    worker = section(ui, 'static void run_layered_work(', 'static void start_layered_work(')
    (tmp / 'work.inc').write_text(section(worker, '        case LAYERED_LAUNCH:', '        case LAYERED_SAVE_SWITCH_SETTINGS:'))
    (tmp / 'route.inc').write_text(section(session, '    game.handoff = handoff;', '    game.recovery_nonce'))
    launch = runtime[runtime.index('int lfs_launch('):]
    (tmp / 'request.inc').write_text(section(launch, '    reached_launch = true;', '\nend:'))
    sources = ['tests/focus_handoff.c', 'src/library_cache.c']
    hooks = ['fwrite', 'fsync', 'rename']
    subprocess.run([os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', '')),
                    '-std=gnu17', '-O1', '-Wall', '-Wextra', '-Werror', '-ffunction-sections',
                    '-fdata-sections', '-fno-builtin-fwrite', '-Isrc', '-I' + str(tmp), *sources,
                    *('-Wl,--wrap=' + hook for hook in hooks), '-Wl,--gc-sections', '-o', tmp/'check'],
                   cwd=repo, check=True)
    subprocess.run([tmp/'check'], cwd=tmp, check=True, timeout=15)
print('LayeredFS request, late save authorization, manual HOME, early process exit, interrupted writes, full card, failed rename and stale cancellation passed.')
