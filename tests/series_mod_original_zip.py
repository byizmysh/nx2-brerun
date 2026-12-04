"""Unmodified author ZIPs and standard Atmosphere layout/identity boundaries."""
from pathlib import Path
import argparse, hashlib, os, shutil, subprocess, tempfile, zipfile

repo = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--originals', type=Path, help='Optional folder of the six downloaded author ZIPs')
args = parser.parse_args()
with tempfile.TemporaryDirectory(prefix='brerun-original-zips-') as tmp:
    root=Path(tmp); exe=root/'import'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-O1','-g',
        '-fsanitize=address,undefined','-fno-omit-frame-pointer','-DIZ_MODIMPORT_TEST',
        repo/'src/layered/modimport.cpp',repo/'tests/layered_mod_import.cpp',repo/'tests/resource_faults.cpp',
        '-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write','-lminizip','-lz','-o',exe],check=True)
    game='0100000000010000'; other='01006BB00C6F0000'
    data=root/'contents'/game; inbox=data/'modsets.inbox'; inbox.mkdir(parents=True)
    archive=inbox/'Tex.zip'
    def execute(action, status=0, folder=data, name='Tex.zip', title=game):
        r=subprocess.run([exe,folder,action,title,name],capture_output=True,text=True)
        assert r.returncode==status,(action,title,r.returncode,r.stdout,r.stderr)
        return r.stdout
    def write(entries):
        with zipfile.ZipFile(archive,'w',compression=zipfile.ZIP_STORED) as z:
            for path,body in entries: z.writestr(path,body)
    for prefix in ['', 'Author pack/', game+'/', 'Wrapper/'+game+'/', 'contents/'+game+'/',
                   'atmosphere/contents/'+game+'/', 'atmosphere/titles/'+game+'/',
                   'Original Download/atmosphere/contents/'+game+'/']:
        # Documentation before resources, with ancestor directory entries, must
        # not control wrapper recognition. The archive itself is never rewritten.
        entries=[('README.txt','Author documentation')]
        if prefix: entries += [(prefix,'')]
        entries += [(prefix+'romfs/ObjectData/model.szs',b'original resource'),(prefix+'about.txt','About')]
        write(entries); before=archive.read_bytes()
        execute('install')
        pack=data/'modsets/Tex'
        assert (pack/'romfs/ObjectData/model.szs').read_bytes()==b'original resource'
        assert (pack/'about.txt').read_text()=='About' and not (pack/'README.txt').exists()
        assert archive.read_bytes()==before
        assert not (data/'modsets.enabled').exists()
    write([('Download/Atmosphere/Contents/'+game+'/RomFS/Texture.BFRES',b'case-preserved'),
           ('Download/Atmosphere/Contents/'+game+'/About.txt',b'author')])
    execute('install')
    assert (data/'modsets/Tex/romfs/Texture.BFRES').read_bytes()==b'case-preserved'
    assert (data/'modsets/Tex/about.txt').read_bytes()==b'author'
    good='atmosphere/contents/'+game+'/romfs/file'
    for entries in [
        [('atmosphere/contents/'+other+'/romfs/file',b'wrong game')],
        [(other+'/romfs/file',b'wrong game')],
        [(good,b'ok'),('atmosphere/contents/'+other+'/romfs/file',b'other')],
        [(good,b'ok'),('romfs/file',b'ambiguous')],
        [(good,b'ok'),('atmosphere/contents/'+game+'/exefs/main',b'code')],
        [(good,b'ok'),('README.exe',b'code')],
        [(good,b'ok'),('unrelated/README.txt',b'not an ancestor')],
        [(good,b'ok'),('README.txt',b'x'*(65536+1))],
        [('Wrapper/../romfs/file',b'traversal')],
        [(good,b'ok'),('atmosphere/contents/'+game+'/romfs/File',b'alias')],
    ]:
        write(entries); execute('inspect',1)
    link=zipfile.ZipInfo('README.txt');link.external_attr=0o120777<<16
    write([(good,b'ok'),(link,b'../../elsewhere')]);execute('inspect',1)
    write([(good,b'new'),('README.txt',b'CRC-document')])
    archive.write_bytes(archive.read_bytes().replace(b'CRC-document',b'BAD-document',1))
    execute('install',1)
    assert (data/'modsets/Tex/romfs/Texture.BFRES').read_bytes()==b'case-preserved'
    execute('recover')
    write([(good,b'ok')]);execute('game-changed',1)
    execute('inspect',1,title='0')
    if args.originals:
        fixtures={
            'dream_outfit_switch.zip':game,'it_mario.zip':game,'peteyoutfit_v100.zip':game,
            'no_dof_blur.zip':other,'classic_shield_0b2ed.zip':other,'wolf_link_master_shield__4496e.zip':other}
        if (args.originals/'stevev2.zip').is_file(): fixtures['stevev2.zip']=game
        for filename,title in fixtures.items():
            source=args.originals/filename; payload=source.read_bytes(); before=hashlib.sha256(payload).hexdigest()
            target=root/'authors'/title; (target/'modsets.inbox').mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source,target/'modsets.inbox'/filename)
            execute('inspect',folder=target,name=filename,title=title)
            execute('install',folder=target,name=filename,title=title)
            installed=target/'modsets'/source.stem; expected={}
            with zipfile.ZipFile(source) as z:
                assert z.testzip() is None
                for entry in z.infolist():
                    if entry.is_dir():continue
                    parts=entry.filename.split('/')
                    if 'romfs' not in parts:continue
                    path='/'.join(parts[parts.index('romfs'):]); expected[path]=hashlib.sha256(z.read(entry)).hexdigest()
            actual={str(p.relative_to(installed)):hashlib.sha256(p.read_bytes()).hexdigest()
                    for p in (installed/'romfs').rglob('*') if p.is_file()}
            assert actual==expected,(filename,actual.keys(),expected.keys())
            assert hashlib.sha256(source.read_bytes()).hexdigest()==before
            assert hashlib.sha256((target/'modsets.inbox'/filename).read_bytes()).hexdigest()==before
            assert not (target/'modsets.enabled').exists()
            print(filename+': original ZIP preserved, '+str(len(actual))+' installed resources matched SHA-256',flush=True)
print('Original layouts, exact TitleID, catalog binding, documentation CRC, aliases, traversal, links, code rejection and transactional preservation passed under ASan/UBSan.')
