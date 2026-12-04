"""Real deletion backend: exact scope, HOME ownership, links and crash recovery."""
from pathlib import Path
import os, subprocess, tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-delete-') as tmp:
    root = Path(tmp); data = root/'game'; exe = root/'test'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-g','-O1',
        '-fsanitize=address,undefined','-fno-omit-frame-pointer','-DIZ_MODIMPORT_TEST',
        repo/'src/layered/modimport.cpp',repo/'tests/mod_delete.cpp','-lminizip','-larchive','-lz','-o',exe],check=True)
    pack = data/'mods/Pack'; work = data/'.brerun-mod-delete'
    def write(path, content=b'keep'):
        path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(content)
    protected = [data/'saves/slot-1/user/progress',data/'mods/Other/romfs/file',
                 root/'atmosphere/contents/game/romfs/file',data/'downloads/Pack.zip']
    for p in protected:write(p)
    def fresh():
        write(pack/'romfs/a',b'abcd');write(pack/'romfs/b',b'12345')
    def run(name='Pack',mode='delete',expected=0,cut=None):
        env=os.environ.copy()
        if cut:env['BRERUN_IMPORT_CUT']=cut
        p=subprocess.run([exe,data,name,mode],env=env,capture_output=True,text=True)
        assert p.returncode==expected,(p.returncode,p.stdout,p.stderr,name,mode,cut)
        return p.stdout
    def intact():
        assert all(p.read_bytes()==b'keep' for p in protected)
    fresh();assert '2 files, 9 bytes' in run(mode='review')
    assert (pack/'romfs/a').read_bytes()==b'abcd'
    run(mode='changed',expected=1);assert pack.is_dir();intact()
    for name in ['../saves/slot-1','Pack/romfs','.', '..','PACK']:
        run(name=name,mode='review',expected=1)
    # A pending/active HOME copy must be removed through HOME's owned manifest first.
    home=data/'home-resources/0100000000001000/Pack'
    for marker in ['active','enabling','disabling','plan.tmp','stage']:
        write(home/marker)
        assert 'HOME first' in run(mode='review',expected=1)
        (home/marker).unlink()
    # A link inside a pack, at its root, or in an ancestor is never traversed.
    (pack/'romfs/link').symlink_to(data/'saves/slot-1',target_is_directory=True)
    run(expected=1);intact();(pack/'romfs/link').unlink()
    (data/'mods/Linked').symlink_to(data/'saves/slot-1',target_is_directory=True)
    run(name='Linked',expected=1);intact();(data/'mods/Linked').unlink()
    alias=root/'alias';alias.symlink_to(data,target_is_directory=True)
    p=subprocess.run([exe,alias,'Pack','delete'],capture_output=True);assert p.returncode==1
    intact()
    run();assert not pack.exists() and not work.exists();intact()
    # The confirmation record is written before the original folder moves.
    for cut in ['delete-record','delete-staged','delete-finished']:
        fresh();run(expected=77,cut=cut);run(mode='recover')
        assert pack.exists()==(cut=='delete-record')
        assert not work.exists();intact()
        if pack.exists():run()
    # An interrupted deletion with a later unsafe entry is preserved for inspection.
    fresh();run(expected=77,cut='delete-staged')
    (work/'payload/romfs/link').symlink_to(data/'saves/slot-1',target_is_directory=True)
    run(mode='recover',expected=1);intact();assert (work/'payload/romfs/a').exists()
    (work/'payload/romfs/link').unlink();run(mode='recover');intact()
    # Foreign records must never authorise removing the payload.
    write(work/'owner',b'foreign');write(work/'payload/valuable',b'preserve')
    run(mode='recover',expected=1);assert (work/'payload/valuable').read_bytes()==b'preserve'
    (work/'payload/valuable').unlink();(work/'payload').rmdir();(work/'owner').unlink();work.rmdir()
    # ZIP deletion is independent of an installed copy of the same name.
    fresh();run(name='Pack.zip',mode='zip');assert not protected[-1].exists()
    assert (pack/'romfs/a').read_bytes()==b'abcd'
    for p in protected[:-1]:assert p.read_bytes()==b'keep'
print('Mod deletion: reviewed scope, ZIP/pack separation, protected saves and Atmosphere, changed review, HOME ownership, aliases/links, interrupted publication and recovery passed under ASan/UBSan.')
