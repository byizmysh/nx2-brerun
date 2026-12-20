"""Exercise the real keyboard request and callback state machine."""
import subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as name:
    exe=Path(name)/'keyboard'
    subprocess.run(['cc','-no-pie','-g','-O1','-std=gnu11','-Wall','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-Isrc',
                    'tests/direct_keyboard.c','-o',exe],cwd=root,check=True)
    subprocess.run([exe],check=True,timeout=10)
source=(root/'src/switch1/direct_keyboard.inc').read_text()
assert 'nx2_log' not in source and 'swkbdInlineClose' in source and 'swkbdShow' in source
print('PASS keyboard lifecycle, cancellation, delayed responses, input bounds and reporting')
