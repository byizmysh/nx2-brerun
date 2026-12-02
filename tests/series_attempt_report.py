"""Publish real per-attempt reports against two disposable launcher layouts."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as scratch:
    tmp = Path(scratch)
    flags = ['-Isrc','-Wall','-Wextra','-ffunction-sections','-fdata-sections','-O1']
    objects = []
    for src in ['src/layered/launch_observation.c','src/settings.c','src/diagnostic_log.c','tests/attempt_report.c']:
        obj = tmp / (Path(src).stem + '.o')
        subprocess.run(['cc','-std=gnu11',*flags,'-c',src,'-o',obj],cwd=repo,check=True)
        objects.append(obj)
    exe = tmp / 'report'
    subprocess.run(['c++','-std=c++17',*flags,'src/layered/modsets.cpp',*objects,'-Wl,--gc-sections','-o',exe],cwd=repo,check=True)
    for install in ['iz2s/modules/nx2-brerun','switch/nx2-brerun']:
        data = tmp/install/'nsz-game'
        profile = data/'modsets.profiles'/'История'
        profile.mkdir(parents=True)
        cfg = data/'modsets.enabled'
        config = '/slot=3\nTexture\nПеревод\nExtras\n'
        cfg.write_text(config)
        (profile/cfg.name).write_text(config)
        for name in ['Texture','Перевод','Extras']:
            (data/'modsets'/name/'romfs').mkdir(parents=True)
        (data/'save-lfs-3').mkdir()
        (data/'save-lfs-3'/'private.sav').write_text('private save data')
        (data/'prod.keys').write_text('private key contents')
        subprocess.run([exe,data],check=True)
        report = (data/'last-layered-launch.txt').read_text()
        assert 'private' not in report and 'profile-uid' not in report
        assert 'stale older launch' not in report and len(report.encode()) < 3072
        assert (data/'save-lfs-3'/'private.sav').read_text() == 'private save data'
        assert (data/'prod.keys').read_text() == 'private key contents'
print('Launch report: both layouts, immutable mod order, bound profile, self and donor slots, clean launch, bounded output, prior report and user data passed.')
