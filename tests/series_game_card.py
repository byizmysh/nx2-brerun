"""Game-card route selection and cache lifecycle with disposable saves."""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
def run(*cmd, cwd=repo):
    subprocess.run(cmd, cwd=cwd, check=True)

with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    hint=root/'data/contents/0400000000001000/saves/slot-1'
    (hint/('1'*32)).mkdir(parents=True)
    (hint/'device').mkdir()
    for name in ('Translation/romfs','Textures/romfs'):
        (root/'data/mods'/name).mkdir(parents=True)
    for uid in ('a'*32,'b'*32):
        (root/'data/saves/slot-7'/uid/'deep/tree').mkdir(parents=True)
    # A symlink beneath the profile is irrelevant to the shallow card reader.
    (root/'data/saves/slot-7'/('a'*32)/'deep/tree/blocked').symlink_to('missing')
    (root/'data/profiles/presets/Story').mkdir(parents=True)
    config = '/slot=7\nTranslation\nTextures\n'
    for name in ('profiles/selection.txt','profiles/presets/Story/selection.txt'):
        (root/'data'/name).write_text(config)
    flags = ['-Isrc','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections']
    run('cc','-std=gnu17',*flags,'-c','src/game_card.c','-o',root/'card.o')
    run('cc','-std=gnu17',*flags,'-c','src/layered/save_slot.c','-o',root/'slot.o')
    run('cc','-std=gnu17',*flags,'-c','tests/game_card.c','-o',root/'main.o')
    run('c++','-std=c++17',*flags,'src/layered/modsets.cpp',root/'main.o',root/'card.o',root/'slot.o','-Wl,--gc-sections','-o',root/'card')
    run(root/'card',cwd=root)
    browser=(repo/'src/browser.c').read_text()
    def part(start,end):
        i=browser.index(start)
        return browser[i:browser.index(end,i)]
    export=(repo/'src/shortcut_browser.inc').read_text().split('static IzShortcuts *load_shortcuts(')[0]
    (root/'card-fixture.inc').write_text(part('static bool game_is_switch2(', 'static bool host_blocks_game(')+
        part('static const char *display_name(', '#ifndef IZ_PREVIEW')+
        part('static void bytes_label(', 'static const CoverSlot *find_cover(')+
        part('static const char *entry_type(', 'static void draw_notice(')+
        part('static const char *card_time_text(', 'static void draw_card_time(')+
        part('static void card_version(', '#include "library_play.inc"')+
        part('static const char *card_source(', '// The browser')+export)
    run('cc','-std=gnu17',*flags,'-I'+temp,'-pthread','-DIZ_SHORTCUT_ROOT="sd"',
        '-fsanitize=address,undefined','-no-pie','tests/game_card_worker.c','src/shortcut_catalog.c',
        '-lcrypto','-o',root/'worker')
    run(root/'worker',cwd=root)
    for install,stamp in (('switch/nx2-brerun',100),('iz2s/modules/nx2-brerun',200)):
        slot=root/'sdmc:'/install/'contents/0100000000001000/saves/slot-2'
        profile=slot/('0123456789abcdef'*2)/'child'
        profile.mkdir(parents=True)
        save=profile/'progress'
        save.write_bytes(b'game progress')
        os.utime(save,(stamp,stamp))
        # Unrelated metadata and directory changes must never become save timestamps.
        (slot/'diagnostic.log').write_text('ignore')
        os.utime(profile,(999000,999000))
        backup=slot.parent.parent/'backups'/slot.name
        (backup/'.pending-manual-000').mkdir(parents=True)
        (backup/'.retired-0011223344556677-000').mkdir()
        (backup/'0011223344556677-999.managed').write_text('BreRun automatic snapshot v1\n')
    many=root/'sdmc:/switch/nx2-brerun/contents/0100000000001000/saves/slot-8'/('a'*32)
    many.mkdir(parents=True)
    for i in range(1200):
        (many/str(i)).touch()
    run('cc','-std=gnu17',*flags,'tests/game_card_dates.c','src/game_card.c','src/settings.c',
        'src/save_history.c','src/save_backup.c','-Wl,--gc-sections','-lcrypto','-o',root/'dates')
    run(root/'dates',cwd=root)
    assert not (root/'defaults').exists()
    assert not (root/'data/saves/slot-3').exists()
    assert (root/'data/profiles/presets/Story/selection.txt').read_text() == config
print('Game card: direct and LayeredFS routes, profile-bound/self slots, saved accounts, read-only lookup and stale background jobs passed.')
