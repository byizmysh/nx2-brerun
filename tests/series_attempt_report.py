"""Publish real per-attempt reports against two disposable launcher layouts."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo/'src/browser.c').read_text()
open_screen = browser.split('static void open_diagnostic_log(', 1)[1].split('static bool check_switch_image(', 1)[0]
assert 'b->diagnostic == DIAG_LAST_GAME ? iz_read_last_launch_log(path, &b->log, &error)' in ' '.join(open_screen.split())
export_screen = browser.split('static bool update_diagnostics(', 1)[1].split('const int step =', 1)[0]
assert 'b->diagnostic == DIAG_LAST_GAME ? iz_export_diagnostic_view(&b->log,' in ' '.join(export_screen.split())
with tempfile.TemporaryDirectory() as scratch:
    tmp = Path(scratch)
    flags = ['-Isrc','-Wall','-Wextra','-ffunction-sections','-fdata-sections','-O1']
    subprocess.run(['cc','-std=gnu11',*flags,'tests/startup_reports.c','-o',tmp/'startup'],cwd=repo,check=True)
    subprocess.run([tmp/'startup'],check=True)
    objects = []
    for src in ['src/layered/launch_observation.c','src/layered/launch_recovery.c','src/settings.c','src/diagnostic_log.c','tests/attempt_report.c']:
        obj = tmp / (Path(src).stem + '.o')
        subprocess.run(['cc','-std=gnu11',*flags,'-c',src,'-o',obj],cwd=repo,check=True)
        objects.append(obj)
    exe = tmp / 'report'
    subprocess.run(['c++','-std=c++17',*flags,'src/layered/modsets.cpp',*objects,'-Wl,--gc-sections','-Wl,--wrap=fsync','-o',exe],cwd=repo,check=True)
    for install in ['iz2s/modules/nx2-brerun','switch/nx2-brerun']:
        data = tmp/install/'nsz-game'
        profile = data/'profiles/presets'/'Story ★'
        profile.mkdir(parents=True)
        cfg = data/'profiles/selection.txt'
        config = '/slot=3\nTexture\nText pack ★\nExtras\n'
        cfg.write_text(config)
        (profile/cfg.name).write_text(config)
        for name in ['Texture','Text pack ★','Extras']:
            (data/'mods'/name/'romfs').mkdir(parents=True)
        (data/'saves/slot-3').mkdir(parents=True)
        (data/'sdmc:'/install/'contents/04008E001F098000/saves/slot-1').mkdir(parents=True)
        (data/'saves/slot-3'/'private.sav').write_text('private save data')
        (data/'prod.keys').write_text('private key contents')
        subprocess.run([exe,data,'sdmc:/'+install+'/contents/04008E001F098000'],check=True)
        report = (data/'last-layered-launch.txt').read_text()
        assert 'private' not in report and 'profile-uid' not in report
        assert 'stale older launch' not in report and len(report.encode()) < 3072
        assert (data/'saves/slot-3'/'private.sav').read_text() == 'private save data'
        assert (data/'prod.keys').read_text() == 'private key contents'
print('Launch report: both layouts, interrupted report update, accepted request PID, rejected and legacy evidence, mod order, save routes, exact export and user data passed.')
