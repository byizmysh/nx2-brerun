#!/usr/bin/env python3
from pathlib import Path
import tempfile, os, subprocess
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    card=Path(tmp); exe=card/'test'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-DIZ_HOME_TEST',str(repo/'src/layered/home_resources.cpp'),str(repo/'tests/layered_home_resources.cpp'),str(repo/'tests/resource_faults.cpp'),'-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write,--wrap=readdir','-lcrypto','-o',exe],check=True)
    data=card/'data/mods/Tex/romfs'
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
    def run(action='review',code=0,cut=None,installed=True, fault=None, *, working=card, root='data', pack='Tex'):
        env=os.environ.copy()
        if cut: env['BRERUN_HOME_CUT']=cut
        if fault: env.update(fault)
        if not installed: env['BRERUN_NOT_INSTALLED']='1'
        r=subprocess.run([exe,action,root,pack],cwd=working,capture_output=True,text=True,env=env)
        assert r.returncode==code,(action,cut,r.stdout,r.stderr)
        return r.stdout
    record=card/'data/home-resources/040013c00e930000/Tex'
    owner=record/'owner'
    receipt=b'BreRun HOME resources 1\n040013c00e930000\nTex\n'
    run(code=77,cut='owner-directory')
    assert record.is_dir() and not list(record.iterdir())
    assert 'Could not create' in run(code=1,fault={'BRERUN_WRITE_FULL':'/Tex/owner'})
    assert owner.read_bytes()==b'' and not (target/'shared/text').exists()
    run('recover'); run()
    assert owner.read_bytes()==receipt

    # Older builds could leave a partially written owner too. Its presence
    # cannot authorize touching any other state or live RomFS contents.
    prefix=receipt[:31]
    live=target/'shared/text'
    owner.write_bytes(prefix); write(live,'hand-installed')
    assert 'Another mod owns' in run(code=1)
    assert owner.read_bytes()==receipt and live.read_text()=='hand-installed'
    live.unlink()
    for name in ('active','enabling','notes'):
        owner.write_bytes(prefix)
        protected=record/name
        write(protected,'protected')
        assert 'foreign or unreadable' in run(code=1)
        assert owner.read_bytes()==prefix and protected.read_text()=='protected'
        protected.unlink()
    owner.write_bytes(b'foreign owner')
    assert 'foreign or unreadable' in run(code=1)
    assert owner.read_bytes()==b'foreign owner'
    owner.unlink()
    foreign=card/'other-owner'
    foreign.write_bytes(prefix)
    owner.symlink_to(foreign)
    assert 'foreign or unreadable' in run(code=1)
    assert owner.is_symlink() and foreign.read_bytes()==prefix
    owner.unlink()
    os.link(foreign,owner)
    assert 'foreign or unreadable' in run(code=1)
    assert owner.read_bytes()==foreign.read_bytes()==prefix
    owner.unlink()

    assert 'revision' in run('versioned',1,fault={'BRERUN_NEW_REVISION':'1'})
    assert not (target/'shared/text').exists() and (target/'shared/manual').read_text()=='manual'
    run('versioned')
    assert (target/'shared/text').read_text()=='translation' and (target/'shared/manual').read_text()=='manual'
    run('versioned')
    assert not (target/'shared/text').exists() and (target/'shared/manual').read_text()=='manual'
    run(code=1,installed=False)
    write(status, status_line.replace('040013','040014')); run(code=1)
    write(status,status_line)
    write(target/'shared/TEXT','foreign'); run(code=1); (target/'shared/TEXT').unlink()
    write(target/'shared/text','foreign'); run(code=1)
    assert (target/'shared/text').read_text()=='foreign'
    (target/'shared/text').unlink()
    state=card/'sdmc:/switch/nx2-brerun/.layered'; write(state,'pending');run(code=1);state.unlink()
    for name in ('.layered.previous','.brerun-file-return'):
        blocked=state.parent/name; write(blocked,'pending'); run(code=1); blocked.unlink()
    assert 'space' in run(code=1, fault={'BRERUN_CARD_FULL':'1'})
    run('apply',1, fault={'BRERUN_WRITE_FULL':'/stage/shared/text'})
    assert not (target/'shared/text').exists() and (target/'shared/manual').read_text()=='manual'
    run('recover'); run()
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

    def check_recovery_scan(layout, program):
        working=card/(layout+'-'+program)
        app='sdmc:/switch/nx2-brerun' if layout=='kaihen' else 'sdmc:/iz2s/modules/nx2-brerun'
        root=Path(app)/('game-'+program)
        data_root=working/root
        records=data_root/'home-resources'/program
        live=working/'sdmc:/kaihen/contents'/program/'romfs'
        write(working/'sdmc:/kaihen/layeredfs/status.txt',status_line.replace('040013c00e930000',program))
        write(live/'common/manual.txt','hand-installed')

        def action(name='recover', *, pack='Cut', fault=None, **options):
            settings={'BRERUN_HOME_TEST_PROGRAM':program, **(fault or {})}
            return run(name,working=working,root=root,pack=pack,fault=settings,**options)

        idle = []
        for index in range(129):
            pack=f'Reviewed-{index:03d}'
            write(data_root/'mods'/pack/'romfs/unused.txt','source only')
            action('review',pack=pack)
            entry=records/pack
            assert sorted(path.name for path in entry.iterdir())==['owner']
            idle.append(entry)
        action()
        assert not (live/'unused.txt').exists()

        write(data_root/'mods/Stable/romfs/common/stable.txt','active pack')
        action('versioned',pack='Stable')
        stable_record=(records/'Stable/active').read_bytes()
        protected = {
            records/'Foreign/owner':'custom record',
            records/'Foreign/stage/preserve.txt':'external staging',
            records/'PartialOwner/owner':'BreRun HOME resources 1\n',
            records/'PartialOwner/enabling':'untrusted plan',
        }
        for path, contents in protected.items():
            write(path,contents)

        resources = ('one/translation.txt','two/texture.bin')
        for resource in resources:
            write(data_root/'mods/Cut/romfs'/resource,resource)
        action('versioned',code=77,cut='file')
        pending=records/'Cut/enabling'
        assert pending.is_file() and sum((live/resource).is_file() for resource in resources)==1
        assert 'previous HOME resource operation' in action(code=1,fault={'BRERUN_HOME_SCAN_EIO':str(records)})
        assert pending.is_file() and sum((live/resource).is_file() for resource in resources)==1
        donor=working/'sdmc:/switch/nx2-brerun/.layered'
        write(donor,'pending donor')
        action(code=1)
        assert donor.read_text()=='pending donor' and pending.is_file()
        donor.unlink()
        action(code=1,installed=False)
        assert pending.is_file()
        action()
        assert not pending.exists() and not (records/'Cut/stage').exists()
        assert all(not (live/resource).exists() for resource in resources)

        malformed=idle[0]/'enabling'
        write(malformed,'truncated journal')
        (idle[0]/'stage').mkdir()
        assert 'journal is unreadable' in action(code=1)
        assert malformed.read_text()=='truncated journal' and (idle[0]/'stage').is_dir()
        malformed.unlink()
        for entry in idle[1:]:
            (entry/'stage').mkdir()
        action(code=1)
        assert sum((entry/'stage').is_dir() for entry in idle)==1
        action()
        assert all(not (entry/'stage').exists() for entry in idle)
        assert all(path.read_text()==contents for path,contents in protected.items())
        assert (records/'Stable/active').read_bytes()==stable_record
        assert (live/'common/stable.txt').read_text()=='active pack'
        assert (live/'common/manual.txt').read_text()=='hand-installed'

    for layout in ('kaihen','iz2s'):
        for program in ('010013c00e930000','040013c00e930000'):
            check_recovery_scan(layout,program)
print('HOME resources passed owner repair, 129 ordinary reviews, bounded recovery, interrupted changes and protected files in both layouts and editions.')
