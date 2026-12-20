"""Exercise the same counters, threaded callbacks and log viewer as the Direct build."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'media'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-pthread','-Isrc',
                    'tests/direct_media.c','src/switch1/direct_media.c',
                    'src/diagnostic_log.c','-o',exe], cwd=repo, check=True)
    for i, case in enumerate(('accepted', 'released', 'rejected', 'blocked and resumed',
                              'start error', 'placeholder copy', 'no presentation',
                              'short read', 'failed read', 'audio only')):
        subprocess.run([exe,str(i)],check=True,timeout=10)
        print('PASS',case,flush=True)

    player = Path(tmp)/'player'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-pthread','-Isrc',
                    'tests/direct_player.c','src/switch1/direct_player.c',
                    '-o',player], cwd=repo, check=True)
    subprocess.run([player],check=True,timeout=10)
    subprocess.run([player,'video-stall'],check=True,timeout=10)

    vp9 = Path(tmp)/'vp9'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer',
                    '-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-no-pie','-Isrc',
                    'tests/direct_vp9.c','-o',vp9],cwd=repo,check=True)
    subprocess.run([vp9],check=True,timeout=10)
