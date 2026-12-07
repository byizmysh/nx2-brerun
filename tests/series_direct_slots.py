"""Exercise the shared selector and real saved-data paths under ASan/UBSan."""
from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-direct-slots-') as tmp:
 root=Path(tmp);exe=root/'slots'
 subprocess.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
  '-DIZ_HAS_SWITCH1','-DIZ_BRERUN_TEST_INSTALL','-ffunction-sections','-fdata-sections','-Isrc',
  'tests/direct_slots.c','tests/direct_backup_faults.c','src/settings.c','src/save_backup.c','-Wl,--gc-sections,--wrap=readdir,--wrap=fread,--wrap=fwrite,--wrap=fsync,--wrap=renameat2','-lcrypto','-o',exe],cwd=repo,check=True)
 subprocess.run([exe],cwd=root,check=True)
