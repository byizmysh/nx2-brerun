"""Generate and run both release exit reporters on a local mock terminal service."""
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tarfile
import tempfile

repo=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(repo/'tools'))
from runtime_safety import guard_exit_report

relink=Path(os.environ.get("NX2_RELINK_SOURCE",Path.home()/'.local/opt/nx2-relink-0.1.12'))
game=json.loads((repo/'tools/runtime-sources.json').read_text())['game']
archive=Path(os.environ.get('NXBR_GAME_SOURCE',Path.home()/'.cache/nx2-brerun'/(game['archive']+'.tar.gz')))
assert hashlib.sha256(archive.read_bytes()).hexdigest()==game['sha256']
with tempfile.TemporaryDirectory() as work:
    w=Path(work)
    for name in ('Switch1','Switch2'):
        engine=w/name
        if name=='Switch1':
            engine.mkdir()
            with tarfile.open(archive) as source:
                code=source.extractfile(game['archive']+'/loader/runtime/hostend.c').read()
            (engine/'hostend.c').write_bytes(code)
            guard_exit_report(engine)
            assert 'guard_exit_report(runtime)' in (repo/'tools/build_game_engine.py').read_text()
        else:
            sp.run([sys.executable,'-B',repo/'adapt_runtime.py',relink,engine],check=True)
        text=(engine/'hostend.c').read_text()
        assert '__builtin_frame_address(1)' not in text and '*(const u32 *)address' not in text
        (engine/'exit_generated.inc').write_text(text[text.index('#include "direct_exit_report.inc"'):])
        exe=engine/'test'
        sp.run(['cc','-g','-O1','-std=gnu11','-Wall','-Werror','-ffunction-sections','-fdata-sections',
                '-Wl,--gc-sections','-Wframe-address','-no-pie','-fno-sanitize-recover=all',
                '-fsanitize=address,undefined','-I',engine,repo/'tests/direct_exit_report.c','-o',exe],check=True)
        sp.run([exe],check=True,timeout=10)
        print(name,'reporter verified')
