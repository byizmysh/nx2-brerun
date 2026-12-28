"""Host tests for Direct boost, APM profiles and SDK startup records."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tarfile
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    exe = Path(work)/'perf'
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-fsanitize=address,undefined','-no-pie','-fno-sanitize-recover=all',
                    'tests/direct_performance.c','-o',exe],check=True,cwd=repo)
    subprocess.run([exe],check=True)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-fsanitize=address,undefined','-no-pie','-fno-sanitize-recover=all',
                    'tests/direct_power.c','-o',exe],check=True,cwd=repo)
    subprocess.run([exe],check=True)

# Compile the generated loader's real lookup and startup record against host
# APM/SDK doubles. Match the same pinned runtime revisions as the NRO build.
sys.path.insert(0, str(repo/'tools'))
from direct_compat import configure_direct_compat


def change(path, anchor, replacement, end=None):
    text = path.read_text()
    assert text.count(anchor) == 1, (path, anchor)
    start = text.index(anchor)
    stop = text.index(end, start) if end else start + len(anchor)
    path.write_text(text[:start] + replacement + text[stop:])


with tempfile.TemporaryDirectory() as work:
    runtime = Path(work)
    pins = json.loads((repo/'tools/runtime-sources.json').read_text())
    for component, names in [('game', ['loader.c','merge.c','gl2.c','hhboost.c','nx2.h','rom.c','nup_toc.h']),
                             ('graphics', ['game.c'])]:
        pin = pins[component]
        cache = Path.home()/'.cache/nx2-brerun'/(pin['archive'] + '.tar.gz')
        archive = Path(os.environ.get('NXBR_' + component.upper() + '_SOURCE', cache))
        assert hashlib.sha256(archive.read_bytes()).hexdigest() == pin['sha256']
        with tarfile.open(archive) as tar:
            for name in names:
                code = tar.extractfile(pin['archive'] + '/loader/runtime/' + name).read()
                (runtime/name).write_bytes(code)
    configure_direct_compat(runtime, change)
    loader = (runtime/'loader.c').read_text()
    start = loader.index('static u64 lookup(const char *name) {')
    end = loader.index('\n#endif', loader.index('static u64 compat_start_made(void) {'))
    gl = (runtime/'gl2.c').read_text()
    binding = gl.index('#include "direct_performance.inc"')
    stop = gl.index('\n    }', gl.index('if (profile) return profile;',binding)) + len('\n    }')
    (runtime/'profile_test.inc').write_text(gl[binding:stop] + '\n    return NULL;\n}\n' +
                                            loader[start:end] + '\n#endif\n')
    exe = runtime/'compat'
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-I',runtime,
                    '-fsanitize=address,undefined','-no-pie','-fno-sanitize-recover=all',
                    repo/'tests/direct_compat.c','-o',exe],check=True)
    subprocess.run([exe],check=True,timeout=10)
