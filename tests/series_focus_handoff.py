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
    (tmp / 'observer.inc').write_text(section(ui, 'static void layered_library_handoff(', 'static void delete_verified_duplicates('))
    worker = section(ui, 'static void run_layered_work(', 'static void start_layered_work(')
    (tmp / 'work.inc').write_text(section(worker, '        case LAYERED_LAUNCH:', '        case LAYERED_SAVE_SWITCH_SETTINGS:'))
    (tmp / 'route.inc').write_text(section(session, '    game.handoff = handoff;', '    game.recovery_nonce'))
    launch = runtime[runtime.index('int lfs_launch('):]
    assert launch.index('swap_in(donor, slot, &s)') < launch.index('    AccountUid player = {0};')
    (tmp / 'pick.inc').write_text(section(launch, '    AccountUid player = {0};', '    if (s.sdsaves && !sd_layered_ready('))
    assert 'psel' not in ui[ui.index('static void layered_note('):]
    assert 'psel' not in launch
    assert launch.index('swap_in(donor, slot, &s)') < launch.index('    reached_launch = true;')
    (tmp / 'request.inc').write_text(section(launch, '    reached_launch = true;', '\nend:'))
    sources = ['tests/focus_handoff.c', 'src/library_cache.c']
    hooks = ['fwrite', 'fsync', 'rename']
    subprocess.run([os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', '')),
                    '-std=gnu17', '-O1', '-Wall', '-Wextra', '-Werror', '-ffunction-sections',
                    '-fdata-sections', '-fno-builtin-fwrite', '-Isrc', '-I' + str(tmp), *sources,
                    *('-Wl,--wrap=' + hook for hook in hooks), '-Wl,--gc-sections', '-o', tmp/'check'],
                   cwd=repo, check=True)
    subprocess.run([tmp/'check'], cwd=tmp, check=True, timeout=15)
    browser = (src / 'browser.c').read_text()
    (tmp / 'user_state.inc').write_text(section(browser, 'enum { LFS_USER_IDLE,', '\n'))
    subprocess.run(['cc', '-std=gnu17', '-Wall', '-Wextra', '-Werror', '-pthread', '-Isrc', '-I'+temp,
                    '-fsanitize=address,undefined', '-no-pie', 'tests/launch_user.c', '-o', tmp/'user'],
                   cwd=repo, check=True)
    subprocess.run([tmp/'user'], cwd=tmp, check=True, timeout=10)
print('LayeredFS request, late user selection, save authorization, manual HOME, early process exit, interrupted writes, full card, failed rename and stale cancellation passed.')
