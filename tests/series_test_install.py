"""The opt-in console candidate must never reuse the stable account-save or settings roots."""
from pathlib import Path
import tempfile
import subprocess

project = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temp:
    card = Path(temp)
    exe = card/'layout'
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-DIZ_HAS_SWITCH1','-DIZ_BRERUN_TEST_INSTALL',
                    '-ffunction-sections','-fdata-sections','-Isrc','tests/test_install_layout.c','src/settings.c',
                    'src/save_backup.c','-Wl,--gc-sections','-o',exe],cwd=project,check=True)
    sd = card/'sdmc:'
    saved = {}
    for folder in ('iz2s/modules/nx2-brerun','switch/nx2-brerun','iz2s/modules/nx-brerun','nx2-brerun'):
        root = sd/folder
        slot = root/'nsz-0100111122223000'/'save'
        slot.mkdir(parents=True)
        for file, value in [(slot/'Progress-Ω.sav',b'original game data'),(root/'library.cfg',b'save_slot=7\n'),
                            (root/'standin.nso',b'original module')]:
            file.write_bytes(value)
            saved[file] = value
    for layout in ('kai','iz'):
        if layout == 'iz':
            (sd/'iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
        subprocess.run([exe,layout],cwd=card,check=True)
    assert all(path.read_bytes()==value for path,value in saved.items())
print('Isolated test NRO: both menu paths, missing/stale argv, module lookup, active slot, old saves, shared settings and marker routing passed.')
