from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-game-layout-') as tmp:
 root=Path(tmp);exe=root/'test'
 subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
  '-DIZ_HAS_SWITCH1','-DIZ_BRERUN_TEST_INSTALL','-ffunction-sections','-fdata-sections','-I'+str(repo/'src'),
  *[repo/p for p in ['tests/game_layout.c','src/settings.c','src/save_backup.c','src/save_history.c','src/save_history_settings.c','src/layered/save_slot.c']],
  '-Wl,--gc-sections','-lcrypto','-o',exe],check=True)
 subprocess.run([exe],cwd=root,check=True)
