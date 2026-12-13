"""Run the actual FTP parser under ASan/UBSan with deterministic socket failures."""
from pathlib import Path
import subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    exe=Path(work)/'faults'
    subprocess.run(['cc','-std=gnu17','-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined',
                    '-I'+str(repo/'src'),str(repo/'tests/ftp_protocol_faults.c'),str(repo/'src/mod_ftp_vfs.c'),
                    '-Wl,--wrap=send,--wrap=recv,--wrap=poll,--wrap=getsockname,--wrap=bind,--wrap=listen','-o',exe],check=True)
    subprocess.run([exe],check=True,timeout=10)
