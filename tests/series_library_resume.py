"""Reopen the real library controller with a persisted launch and a changing catalog."""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
src = repo / 'src'
browser = (src / 'browser.c').read_text()
worker = (src / 'library_scan_worker.inc').read_text()
layered = (src / 'layered/input.inc').read_text()


def function(source, signature):
    start = source.index(signature)
    return source[start:source.index('\n}', start) + 2] + '\n'


functions = [
    function(browser, 'static size_t page_size('),
    function(browser, 'static size_t game_rows('),
    function(browser, 'static const char *view_path('),
    function(browser, 'static bool library_game('),
    function(browser, 'static bool game_is_switch2('),
    function(browser, 'static inline bool switch1_nup('),
    function(browser, 'static bool host_blocks_game('),
    function(browser, 'static const char *display_name('),
    function(browser, 'static size_t grid_max('),
    function(browser, 'static int entry_order('),
    function(browser, 'static void notice('),
    function(browser, 'static bool join_path('),
    function(browser, 'static void select_entry('),
    function(browser, 'static const Entry *find_game('),
    function(browser, 'static const Entry *find_member('),
    function(browser, 'static uint32_t library_focus_offset('),
    function(browser, 'static void position_library_card('),
    function(browser, 'static bool apply_launch_focus('),
    function(browser, 'static IzLibraryFocus capture_launch_focus('),
    function(browser, 'static void remember_launch_focus('),
    function(browser, 'static void load_library_cache('),
    function(browser, 'static void open_archives('),
    function(browser, 'static const Entry *archive_entry('),
    function(browser, 'static void move(Browser'),
    function(browser, 'static void move_game('),
    function(browser, 'static bool update_grid_scroll('),
    function(worker, 'static void apply_library_scan('),
    function(layered, 'static bool shortcut_single_user('),
    function(layered, 'static bool queue_direct_with_account('),
    function(layered, 'static bool queue_direct('),
    function(layered, 'static void open_layered(Browser *b, const char *self, const char *path,'),
    function((src/'game_card_worker.inc').read_text(), 'static bool card_key_equal('),
    function(browser, 'static bool offer_layered_copy('),
    function(browser, 'static bool open_entry('),
    function(browser, 'static bool browse('),
]
functions.append(function(browser, 'static bool update_launch_error('))

# Execute the same startup sequence that precedes the controller loop.
startup = browser[browser.index('int iz_browser('):]
start = startup.index('    if (cache_ready && !b.shortcut_launch)')
end = startup.index('    const uint64_t indexed=', start)
functions.append('static void startup_library(Browser *state) {\n'
                 '    Browser b = *state; const bool cache_ready=iz_library_cache_open(b.self,b.cache_dir);\n' +
                 startup[start:end] + '    *state = b;\n}\n')

with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    grid = browser[browser.index('enum { WIDTH ='):browser.index('enum { BRAND_X')]
    (tmp / 'grid_sizes.inc').write_text(grid)
    (tmp / 'resume_controller.inc').write_text('\n'.join(functions))
    for edition in ('release', 'test'):
        flags = ['-DIZ_BRERUN_TEST_INSTALL'] if edition == 'test' else []
        exe = tmp / edition
        subprocess.run([os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', '')),
                        '-std=gnu17', '-O1', '-Wall', '-Wextra', '-Werror', '-ffunction-sections',
                        '-fdata-sections', *flags, '-Isrc', '-I' + str(tmp), 'tests/library_resume_ui.c',
                        'src/library_cache.c', 'src/archive_inventory.c', 'src/settings.c', 'src/switch_archive.c',
                        '-Wl,--gc-sections', '-o', exe], cwd=repo, check=True)
        for layout in ('kaiHEN', 'IZ2S'):
            card = tmp / (edition + '-' + layout)
            (card / 'sdmc:/Games').mkdir(parents=True)
            if layout == 'IZ2S':
                marker = card / 'sdmc:/iz2s/iz2sciv-sd-manifest.json'
                marker.parent.mkdir()
                marker.write_text('{"format":"iz2sciv.sd.v1"}\n')
            install = 'nx2-brerun-test' if edition == 'test' else 'nx2-brerun'
            parent = 'iz2s/modules' if layout == 'IZ2S' else 'switch'
            subprocess.run([exe, f'sdmc:/{parent}/{install}/.library-cache'], cwd=card,
                           check=True, timeout=10)
print('Library focus survived reopening, changed sort order and a stale or missing index. '
      'Manual navigation won over a late scan result in both layouts and both editions.')
