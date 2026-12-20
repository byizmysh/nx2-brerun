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
assert browser.rfind('    if (b.layered_work.active) {') < browser.rfind('    stop_history_reader(&b.history_reader);'), (
    'History reader shutdown must follow the active LayeredWork join')


def section(source, start, end):
    first = source.index(start)
    return source[first:source.index(end, first)]


def case(source, name):
    first = source.index('        case ' + name + ':')
    return source[first:min(end for end in (source.find('\n        case ', first + 1),
                                            source.find('\n    }', first + 1)) if end >= 0)]


with tempfile.TemporaryDirectory() as work:
    directory = Path(work)
    update = ui[ui.index('static bool update_layered_work('):]
    lists_start = '        case LAYERED_ATMOSPHERE_READ:'
    lists_end = '        case LAYERED_HOME_PACKS:'
    install_start = '        case LAYERED_MOD_INSTALL:'
    install_end = '        case LAYERED_RESTORE:'
    chunks = {
        'types': section(browser, 'typedef enum { DIALOG_NONE,', 'enum { GAME_OPTION_LAUNCH,') +
                 section(browser, 'typedef enum { LAYERED_RESTORE,', 'typedef struct {') +
                 section(browser, 'typedef struct {\n    Thread thread;\n    atomic_bool finished, stop_preparing;', '#endif'),
        'pages': section(session, 'void iz_layered_show(', 'void iz_layered_choose_archive(') +
                 section(ui, 'static void layered_note(', 'static void layered_end_clean('),
        'actions': section(draw, 'static const char *const layered_actions', 'static void draw_return_snapshot('),
        'usb_return': section(browser, '        if (b->external.mod_return) {', '        return changed;'),
        'home_refresh': section(session, 'bool iz_layered_data_candidates(', 'bool iz_layered_recover_home(') +
                        section(ui, 'static bool refresh_home_packs(', 'static bool prepare_home_packs('),
        'reads': section(ui, lists_start, lists_end),
        'update_read': section(browser, 'static void read_switch_content(Browser *b) {', 'static void open_switch_content('),
        'update_archive': section((src/'switch1/launch.inc').read_text(), 'static bool switch1_update_file(', 'bool iz_switch1_member_preview('),
        'update_jobs': case(ui, 'LAYERED_UPDATE_READ') + case(ui, 'LAYERED_UPDATE_CHANGE'),
        'show_update': case(update, 'LAYERED_UPDATE_READ') + case(update, 'LAYERED_UPDATE_CHANGE'),
        'update_buttons': section(browser[browser.index('static bool update_dialog('):],
                                 '    if (b->dialog == DIALOG_SWITCH_CONTENT) {', '    if (b->dialog == DIALOG_GLOBAL_SETTINGS ||'),
        'install': section(ui, install_start, install_end),
        'import_save': case(ui, 'LAYERED_IMPORT_SAVE'),
        'direct_backup': case(ui, 'LAYERED_DIRECT_BACKUP'),
        'show_direct_backup': case(update, 'LAYERED_DIRECT_BACKUP'),
        'backup_button': section(browser[browser.index('static bool update_dialog('):],
                                 '    if (b->dialog == DIALOG_SAVE_BACKUP) {', '    if (b->dialog == DIALOG_CANCEL_TRANSFER)'),
        'external_check': case(ui, 'LAYERED_EXTERNAL_CHECK'),
        'check_cancelled': section(ui, 'static bool stop_image_work(', 'static void layered_library_handoff('),
        'show_external_check': case(update, 'LAYERED_EXTERNAL_CHECK') + case(update, 'LAYERED_ENLARGE'),
        'history_save': case(ui, 'LAYERED_HISTORY_SAVE'),
        'history_targets': case(ui, 'LAYERED_HISTORY_TARGETS'),
        'complete_worker': section(ui, '    lfs_hooks(NULL, NULL, NULL);', '\n}\n\nstatic void start_layered_work('),
        'schedule': section(ui, 'static void start_layered_work(', 'static void layered_prepare(') +
                    section(ui, 'static void open_mod_upload(', 'static bool layered_recovery_action('),
        'finish_mod_refresh': section(ui, 'static void finish_mod_refresh(', 'static bool update_layered_work('),
        'poll': section(update, '    if ((keys & HidNpadButton_B)', '    switch (work->action)'),
        'show_lists': section(update, lists_start, lists_end),
        'show_install': section(update, install_start, install_end) + case(update, 'LAYERED_MOD_DELETE_REVIEW') + case(update, 'LAYERED_MOD_DELETE'),
        'show_import': case(update, 'LAYERED_IMPORT_SAVE'),
        'show_history_save': case(update, 'LAYERED_HISTORY_SAVE'),
        'show_history_targets': case(update, 'LAYERED_HISTORY_TARGETS'),
        'mods_row': section(ui, '        case IZ_LAYERED_MODS_ROW:', '        case IZ_LAYERED_IMPORT_ROW:'),
        'import_row': case(ui, 'IZ_LAYERED_IMPORT_ROW'),
        'import_confirm': case(ui, 'IZ_LFS_CONFIRM_IMPORT'),
        'import_back': section(ui, '    if ((keys & HidNpadButton_B) || ((l->screen == IZ_LFS_MESSAGE',
                               '    if (layered_recovery_action(b, self, keys))'),
        'dialog_dispatch': section(browser, '    if (b->dialog == DIALOG_LAYERED_WAIT)\n        return update_layered_work',
                                   '    if (b->dialog == DIALOG_NUP_PREPARE)'),
        'launcher_exit': section(browser, '        if (keys == HidNpadButton_Plus && b.dialog < DIALOG_LAYERED',
                                  '        if ((!in_grid || library_idle) && poll_transfer'),
        'worker_shutdown': section(browser, '    if (b.layered_work.active) {',
                                    '    if (b.dialog == DIALOG_LAYERED && b.layered.screen == IZ_LFS_EXTRACTING)'),
        'mod_cards': case(ui, 'IZ_LFS_MODSETS') + case(ui, 'IZ_LFS_MOD_UPLOAD'),
        'mod_zip_upload': section(ui, '    if (l->screen == IZ_LFS_MODZIP && (keys & HidNpadButton_Y))', '    if (l->screen == IZ_LFS_EXTRACTING)'),
        'mod_tools': section(ui, '    if (l->screen == IZ_LFS_MODSETS && !l->external.title && (keys & HidNpadButton_Y))', '    if ((keys & HidNpadButton_Y) && b->layered_entry.name[0])'),
        'mod_delete_buttons': section(ui, '    if (l->screen == IZ_LFS_MOD_DELETE) {', '    if ((l->screen == IZ_LFS_MODSETS ||'),
        'mods_menu': section(ui, '    if (l->screen == IZ_LFS_MODS_MENU) {', '    if (l->screen == IZ_LFS_MODSETS && !l->mods_loaded)'),
        'atmosphere_button': section(ui, '    if (l->screen == IZ_LFS_MODSETS && !l->mods_loaded)',
                                     '    if (l->screen == IZ_LFS_MODSETS && !l->external.title && (keys & HidNpadButton_StickR))'),
        'profiles_button': section(ui, '    if (l->screen == IZ_LFS_MODSETS && (keys & HidNpadButton_ZL))',
                                   '    if (l->screen == IZ_LFS_MODPROFILES)'),
    }
    for name, source in chunks.items():
        (directory / (name + '.inc')).write_text(source)
    flags = ['-Isrc', '-I' + work, '-Wall', '-Wextra', '-Werror', '-ffunction-sections', '-fdata-sections']
    cc = [os.environ.get('CC', 'cc'), *shlex.split(os.environ.get('CFLAGS', ''))]
    cxx = [os.environ.get('CXX', 'c++'), *shlex.split(os.environ.get('CXXFLAGS', ''))]
    objects = []
    for name in ('tests/mod_lists_ui.c', 'src/layered/switch_dlc.c', 'src/settings.c', 'src/switch_archive.c', 'src/nup.c', 'src/nup_parts.c'):
        obj = directory / (Path(name).stem + '.o')
        subprocess.run([*cc, '-std=gnu17', *flags, '-pthread', '-c', name, '-o', obj], cwd=repo, check=True)
        objects.append(obj)
    executable = directory / 'check'
    subprocess.run([*cxx, '-std=c++17', *flags, *objects, 'src/layered/modsets.cpp', 'src/layered/modimport.cpp',
                    '-pthread', '-lminizip','-larchive', '-lz', '-lzstd', '-Wl,--gc-sections', '-Wl,--wrap=opendir',
                    '-Wl,--wrap=lstat', '-o', executable], cwd=repo, check=True)
    for layout, install in [('kaiHEN', 'switch'), ('IZ2S', 'iz2s/modules')]:
        root = directory / layout
        card = root / 'sdmc:'
        if layout == 'IZ2S':
            (card / 'iz2s').mkdir(parents=True)
            (card / 'iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
        game = card / install / 'nx2-brerun/contents/0100000000001000'
        (card / install / 'nx2-brerun/contents/0100000000003000/mods').mkdir(parents=True)
        for path in ('mods/Translation/romfs', 'mods/Textures/romfs', 'downloads',
                     'profiles/presets/Default', 'save-import', 'history-save', 'history-targets'):
            (game / path).mkdir(parents=True)
        (card/'Games').mkdir(parents=True,exist_ok=True)
        (card/'Games/test.nsp').write_bytes(b'PFS0'+bytes(60))
        (card/'Games/test.nsp.update.nsp').write_bytes(b'PFS0'+b'U'*60)
        selection = '/slot=3\nTranslation\n'
        (game / 'profiles/selection.txt').write_text(selection)
        (game / 'profiles/presets/Default/selection.txt').write_text(selection)
        with ZipFile(game / 'downloads/NewPack.zip.ready', 'w') as archive:
            archive.writestr('romfs/menu.txt', 'translation resources')
        usb_game = card / install / 'nx2-brerun/contents/0100000000004000'
        (usb_game / 'mods/Alpha/romfs').mkdir(parents=True)
        (usb_game / 'downloads').mkdir()
        for pack in ('Frost', 'Pixel', 'ZetaHD', 'Zeta'):
            with ZipFile(usb_game / f'downloads/{pack}.zip.ready', 'w') as archive:
                archive.writestr('romfs/menu.txt', pack)
        subprocess.run([executable], cwd=root, check=True, timeout=15)
        assert not (game / 'mods/NewPack').exists()
        assert not (game / 'downloads/NewPack.zip').exists()
        assert (game / 'profiles/presets/Default/selection.txt').read_text() == selection
        assert (game / 'mods/Textures/romfs').is_dir()
        assert (game / 'profiles/selection.txt').read_text() == selection
print('Mod/ZIP deletion confirmation, B cancellation, worker execution, selection disabling and profile preservation passed. RomFS mod sets, profiles, ZIP inbox and import refresh use the worker. Back, failed reads, retry and unchanged selections passed in both SD layouts.')
print('Direct save import uses the real confirmation and worker; blocked I/O, start failures, input suppression, sleep ownership and joined shutdown passed.')
print('History save and restore-target jobs use the same scheduler; blocked I/O, no double start, wait input suppression, sleep ownership, failed starts and joined shutdown passed.')
print('Manual file return and its retry hold the sleep flag until the worker joins; ordinary recovery retains its previous behavior.')
print('Manual Direct backup remained responsive with blocked I/O; thread-start failure, result handoff, final commit errors and sleep ownership passed.')
