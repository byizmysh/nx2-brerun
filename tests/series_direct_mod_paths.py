"""Generate and run both release mod lists against a simulated filesystem."""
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
from direct_mod_paths import check_mod_paths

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
                code=source.extractfile(game['archive']+'/loader/runtime/hook.c').read()
            (engine/'hook.c').write_bytes(code)
            check_mod_paths(engine)
            assert 'check_mod_paths(runtime)' in (repo/'tools/build_game_engine.py').read_text()
        else:
            sp.run([sys.executable,'-B',repo/'adapt_runtime.py',relink,engine],check=True)
        text=(engine/'hook.c').read_text()
        assert 'strncpy((char *)nro' not in text
        start=text.index('int nx2_hook_on(')
        marker=text[start:text.index('\n}',start)+2]
        start=text.index('static int by_name(')
        listing=text[start:text.index('\n#else\nstatic void nxh_load_all',start)]
        (engine/'mod_list.inc').write_text(marker+'\n'+listing+'\n')
        exe=engine/'test'
        sp.run(['cc','-g','-O1','-std=gnu11','-Wall','-Werror','-ffunction-sections','-fdata-sections',
                '-Wl,--gc-sections',f'-DMULTIPLE={int(name=="Switch1")}','-no-pie','-fno-sanitize-recover=all',
                '-fsanitize=address,undefined','-I',engine,repo/'tests/direct_mod_paths.c','-o',exe],check=True)
        sp.run([exe],check=True,timeout=10)
        print(name,'mod paths verified')
