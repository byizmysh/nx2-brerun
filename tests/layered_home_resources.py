#!/usr/bin/env python3
from pathlib import Path
import tempfile, os, subprocess
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    card=Path(tmp); exe=card/'test'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DIZ_HOME_TEST',str(repo/'src/layered/home_resources.cpp'),str(repo/'tests/layered_home_resources.cpp'),'-lcrypto','-o',exe],check=True)
    data=card/'data/modsets/Tex/romfs'
    data.mkdir(parents=True)
    def write(path, value):
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_text(value)
    status=card/'sdmc:/kaihen/layeredfs/status.txt'
    target=card/'sdmc:/kaihen/contents/040013c00e930000/romfs'
    status_line='LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/040013c00e930000/ (0 loose RomFS files)\n'
    write(status,status_line)
    write(target/'shared/manual','manual')
    write(data/'shared/text','translation')
    write(data/'tex/image','texture')
    def run(action='review',code=0,cut=None,installed=True):
        env=os.environ.copy()
        if cut: env['BRERUN_HOME_CUT']=cut
        if not installed: env['BRERUN_NOT_INSTALLED']='1'
        r=subprocess.run([exe,action],cwd=card,capture_output=True,text=True,env=env)
        assert r.returncode==code,(action,cut,r.stdout,r.stderr)
        return r.stdout
    run(code=1,installed=False)
    write(status, status_line.replace('040013','040014')); run(code=1)
    write(status,status_line)
    write(target/'shared/TEXT','foreign'); run(code=1); (target/'shared/TEXT').unlink()
    write(target/'shared/text','foreign'); run(code=1)
    assert (target/'shared/text').read_text()=='foreign'
    (target/'shared/text').unlink()
    state=card/'sdmc:/nx2-flow/.layered'; write(state,'pending');run(code=1);state.unlink()
    for cut in ['pending','file','committed']:
        run('apply',77,cut)
        run('recover'); active=run().startswith('1 ')
        assert active==(cut=='committed')
        assert (target/'shared/text').exists()==active
        assert (target/'shared/manual').read_text()=='manual'
    write(target/'shared/text','user edit')
    run('apply',1); assert (target/'shared/text').read_text()=='user edit'
    write(target/'shared/text','translation')
    for cut in ['pending','file','committed']:
        run('apply',77,cut)
        run('recover'); active=run().startswith('1 ')
        assert active==(cut!='committed')
        assert (target/'shared/text').exists()==active
        assert (target/'shared/manual').read_text()=='manual'
    assert not (target/'tex').exists() and not (target/'shared/text').exists()
print('Installed HOME resources, 01/04 identity, ownership, edited files and six interrupted changes passed.')
