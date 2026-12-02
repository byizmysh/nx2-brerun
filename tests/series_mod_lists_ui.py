"""Use the real LayeredFS task dispatcher on both SD layouts with blocked reads."""
import os
from pathlib import Path
import shlex
import subprocess
import tempfile
from zipfile import ZipFile


repo = Path(__file__).resolve().parents[1]
src = repo / 'src'
browser = (src / 'browser.c').read_text()
ui = (src / 'layered/input.inc').read_text()
draw = (src / 'layered/draw.inc').read_text()
session = (src / 'layered/session.c').read_text()


def section(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


with tempfile.TemporaryDirectory() as work:
    directory = Path(work)
    update = ui[ui.index('static bool update_layered_work('):]
    lists_start = '        case LAYERED_MOD_SETS:'
    lists_end = '        case LAYERED_HOME_PACKS:'
    install_start = '        case LAYERED_MOD_INSTALL:'
    install_end = '        case LAYERED_RESTORE:'
    chunks = {
        'types': section(browser, 'typedef enum { LAYERED_RESTORE,', 'typedef struct {') +
                 section(browser, 'typedef struct {\n    Thread thread;\n    atomic_bool finished, stop_preparing;', '#endif'),
        'pages': section(session, 'void iz_layered_show(', 'void iz_layered_choose_archive(') +
                 section(ui, 'static void layered_note(', 'static void layered_end_clean('),
        'actions': section(draw, 'static const char *const layered_actions', 'static void draw_return_snapshot('),
        'reads': section(ui, lists_start, lists_end),
        'install': section(ui, install_start, install_end),
        'complete_worker': section(ui, '    lfs_hooks(NULL, NULL, NULL);', '\n}\n\nstatic void start_layered_work('),
        'schedule': section(ui, 'static void start_layered_work(', 'static void layered_prepare(') +
                    section(ui, 'static void open_mod_inbox(', 'static bool layered_recovery_action('),
        'poll': section(update, '    if ((keys & HidNpadButton_B)', '    switch (work->action)'),
        'show_lists': section(update, lists_start, lists_end),
        'show_install': section(update, install_start, install_end),
        'mods_row': section(ui, '        case IZ_LAYERED_MODS_ROW:', '        case IZ_LAYERED_IMPORT_ROW:'),
        'profiles_button': section(ui, '    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_ZL))',
                                   '    if (l->screen == IZ_LFS_MODPROFILES)'),
    }
    for name, source in chunks.items():
        (directory / (name + '.inc')).write_text(source)
    flags = ['-Isrc', '-I' + work, '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections']
    cc = [os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', ''))]
    cxx = [os.environ.get('CXX', 'c++'), *shlex.split(os.environ.get('CXXFLAGS', ''))]
    objects = []
    for name in ('tests/mod_lists_ui.c', 'src/settings.c'):
        obj = directory / (Path(name).stem + '.o')
        subprocess.run([*cc, '-std=gnu17', *flags, '-pthread', '-c', name, '-o', obj], cwd=repo, check=True)
        objects.append(obj)
    executable = directory / 'check'
    subprocess.run([*cxx, '-std=c++17', *flags, *objects, 'src/layered/modsets.cpp', 'src/layered/modimport.cpp',
                    '-pthread', '-lminizip', '-lz', '-Wl,--gc-sections', '-Wl,--wrap=opendir',
                    '-Wl,--wrap=lstat', '-o', executable], cwd=repo, check=True)
    for layout, install in [('kaiHEN', 'switch'), ('IZ2S', 'iz2s/modules')]:
        root = directory / layout
        card = root / 'sdmc:'
        if layout == 'IZ2S':
            (card / 'iz2s').mkdir(parents=True)
            (card / 'iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
        game = card / install / 'nx2-brerun/nsz-0100000000001000-layeredfs'
        for path in ('modsets/Translation/romfs', 'modsets/Textures/romfs', 'modsets.inbox', 'modsets.profiles/Default'):
            (game / path).mkdir(parents=True)
        selection = '/slot=3\nTranslation\n'
        (game / 'modsets.enabled').write_text(selection)
        (game / 'modsets.profiles/Default/modsets.enabled').write_text(selection)
        with ZipFile(game / 'modsets.inbox/NewPack.zip', 'w') as archive:
            archive.writestr('romfs/menu.txt', 'translation resources')
        subprocess.run([executable], cwd=root, check=True, timeout=15)
        assert (game / 'modsets/NewPack/romfs/menu.txt').read_text() == 'translation resources'
        assert (game / 'modsets.enabled').read_text() == selection
print('RomFS mod sets, profiles, ZIP inbox and import refresh use the worker. Back, failed reads, retry and unchanged selections passed in both SD layouts.')
