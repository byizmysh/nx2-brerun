"""Reproduce the optional ARMv7 overlay from the pinned GPL-2.0-or-later graphics component."""
from pathlib import Path
import tempfile, hashlib, subprocess, sys, os, shutil
root = Path(__file__).resolve().parent
src = Path(sys.argv[1]) / 'loader'
gcc = shutil.which(os.environ.get('ARM32_GCC', 'arm-none-eabi-gcc'))
if not gcc:
    sys.exit('Set ARM32_GCC to arm-none-eabi-gcc (tested with GCC 16.2.0).')
with tempfile.TemporaryDirectory() as d:
    dest = Path(d)
    for line in (root/'sources.sha256').read_text().splitlines():
        sha, name = line.split()
        data = (src/name).read_bytes()
        if hashlib.sha256(data).hexdigest() != sha:
            sys.exit('Source digest mismatch: '+name)
        p = dest/name
        p.parent.mkdir(parents=True, exist_ok=True)
        if p.name == 'ovl32.c':
            data = data.replace(b'"nx2-flow overlay"', b'"BreRun overlay"').replace(b'overlay of nx2-flow', b'overlay of BreRun')
        if p.name == 'build.py':
            data = data.replace(b'FLAGS = [', b'GCC = '+repr(gcc).encode()+b'\nFLAGS = [')
        p.write_bytes(data)
    subprocess.run([sys.executable,dest/'ovl32/build.py'],check=True)
    data = (dest/'ovl32/out/ovl32.nso').read_bytes()
    if data[:4] != b'NSO0' or data.count(b'OVL32CFG') != 1 or len(data)>393216:
        sys.exit('Unexpected overlay format.')
    print('SHA-256', hashlib.sha256(data).hexdigest())
    (root/'overlay.nso').write_bytes(data)
