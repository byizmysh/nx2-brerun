"""Exercise the actual Switch 2 folder allocator and the SD slot lifecycle on a host."""
from pathlib import Path
import os
import runpy
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
module = root / 'standin/switch2'
with tempfile.TemporaryDirectory(prefix='brerun-native-slot-') as tmp:
    work = Path(tmp)
    tree = runpy.run_path(str(module/'build.py'))['prepare'](work/'kaihen')
    code = (tree/'source/standin.c').read_text()
    start = code.index('static int saveUser(')
    end = code.index('\n}\n', start) + 3
    defines = [line for line in code.splitlines() if line.startswith(('#define SAVE_ACCOUNTS ', '#define SAVE_USERS '))]
    (work/'allocator.inc').write_text('\n'.join(defines) + '\n' +
        code[code.index('static struct {', code.index('} save_slots[')):code.index('static Handle save_sd;')] +
        code[start:end])
    subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-no-pie',
                    '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', '-fsanitize=address,undefined',
                    '-Isrc', '-I'+str(module), '-I'+tmp, 'tests/device_saves.c', 'src/save_backup.c',
                    'src/save_history.c', 'src/settings.c', '-lcrypto', '-o', work/'device'], cwd=root, check=True)
    for base in ('switch/nx2-brerun', 'iz2s/modules/nx2-brerun'):
        content = work/'sdmc:'/base/'contents'
        content.mkdir(parents=True)
        subprocess.run([work/'device'], cwd=work, check=True,
                       env=dict(os.environ, UBSAN_OPTIONS='halt_on_error=1', TEST_ROOT=str(content.relative_to(work))))
    print('Switch 2 shared saves passed for kaiHEN and IZ2S with ASan and UBSan.')
