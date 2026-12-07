"""TitleID data routes and direct-runtime cross-game read paths."""
from pathlib import Path
import subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-title-data-') as tmp:
    root=Path(tmp);exe=root/'layout'
    flags=['-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
           '-ffunction-sections','-fdata-sections','-I'+str(repo/'src')]
    subprocess.run(['cc',*flags,'-DIZ_HAS_SWITCH1','-DIZ_BRERUN_TEST_INSTALL',repo/'tests/title_data_layout.c',
                    repo/'src/settings.c',repo/'src/save_backup.c','-Wl,--gc-sections','-o',exe],check=True)
    subprocess.run([exe],cwd=root,check=True)
    source=(repo/'src/save_storage.inc').read_text()
    start=source.index('static bool foreign_data_path(');end=source.index('\nstatic bool foreign_save_exists(',start)
    driver=root/'foreign.c'
    driver.write_text((repo/'tests/foreign_slots_host.c').read_text().replace('/* ACTUAL_RUNTIME */',source[start:end]))
    subprocess.run(['cc',*flags,driver,'-o',root/'foreign'],check=True)
    subprocess.run([root/'foreign'],check=True)
print('Direct-runtime foreign reads use the selected numbered slot, preserve IPC/TLS, reject malformed or unreadable selectors and refuse legacy folders.')
