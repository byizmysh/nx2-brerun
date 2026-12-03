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
    for name in ('Translation/romfs','Textures/romfs'):
        (root/'data/modsets'/name).mkdir(parents=True)
    for uid in ('a'*32,'b'*32):
        (root/'data/save-lfs-7'/uid/'deep/tree').mkdir(parents=True)
    # A symlink beneath the profile is irrelevant to the shallow card reader.
    (root/'data/save-lfs-7'/('a'*32)/'deep/tree/blocked').symlink_to('missing')
    (root/'data/modsets.profiles/Story').mkdir(parents=True)
    config = '/slot=7\nTranslation\nTextures\n'
    for name in ('modsets.enabled','modsets.profiles/Story/modsets.enabled'):
        (root/'data'/name).write_text(config)
    flags = ['-Isrc','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections']
    run('cc','-std=gnu17',*flags,'-c','src/game_card.c','-o',root/'card.o')
    run('cc','-std=gnu17',*flags,'-c','src/layered/save_slot.c','-o',root/'slot.o')
    run('cc','-std=gnu17',*flags,'-c','tests/game_card.c','-o',root/'main.o')
    run('c++','-std=c++17',*flags,'src/layered/modsets.cpp',root/'main.o',root/'card.o',root/'slot.o','-Wl,--gc-sections','-o',root/'card')
    run(root/'card',cwd=root)
    run('cc','-std=gnu17',*flags,'-pthread','tests/game_card_worker.c','-o',root/'worker')
    run(root/'worker')
    for install,stamp in (('switch/nx2-brerun',100),('iz2s/modules/nx2-brerun',200)):
        slot=root/'sdmc:'/install/'nsz-0100000000001000-layeredfs/save-lfs-2'
        profile=slot/('0123456789abcdef'*2)/'child'
        profile.mkdir(parents=True)
        save=profile/'progress'
        save.write_bytes(b'game progress')
        os.utime(save,(stamp,stamp))
        # Unrelated metadata and directory changes must never become save timestamps.
        (slot/'diagnostic.log').write_text('ignore')
        os.utime(profile,(999000,999000))
        backup=slot.with_suffix('.backups')
        (backup/'.pending-manual-000').mkdir(parents=True)
        (backup/'.retired-0011223344556677-000').mkdir()
        (backup/'0011223344556677-999.managed').write_text('BreRun automatic snapshot v1\n')
    many=root/'sdmc:/switch/nx2-brerun/nsz-0100000000001000-layeredfs/save-lfs-8'/('a'*32)
    many.mkdir(parents=True)
    for i in range(1200):
        (many/str(i)).touch()
    run('cc','-std=gnu17',*flags,'tests/game_card_dates.c','src/game_card.c','src/settings.c',
        'src/save_history.c','src/save_backup.c','-Wl,--gc-sections','-lcrypto','-o',root/'dates')
    run(root/'dates',cwd=root)
    assert not (root/'defaults').exists()
    assert not (root/'data/save-lfs-3').exists()
    assert (root/'data/modsets.profiles/Story/modsets.enabled').read_text() == config
print('Game card: direct and LayeredFS routes, profile-bound/self slots, saved accounts, read-only lookup and stale background jobs passed.')
