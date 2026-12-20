"""Build and parse disposable, synthetic RomFS images independently of the launcher."""
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time
from romfs_sequential import check_reads
from stock_image_stage import compile_stock_harness, check_stock_launch
from external_journal_cases import check_external_recovery
from launch_recovery_receipt import check_launch_receipts
from return_snapshot_offer import check_return_snapshot_offer
from br_lfs_folder_recovery_audit import audit_folder_recovery

ROOT = Path(__file__).resolve().parents[1]
NONE = 2 ** 32 - 1
S = struct.Struct
D, F, H = S('<6I'), S('<IIQQII'), S('<10Q')


def synthetic(files):
    """Single root, standard RomFS hash chains and independently calculated data offsets."""
    ftable, data = bytearray(), bytearray()
    last, chain = NONE, NONE
    for name, value in files.items():
        name = name.encode()
        entry = F.pack(0, last, len(data), len(value), chain, len(name)) + name
        last = chain = len(ftable)
        ftable += entry + bytes(-len(entry) % 4)
        data += value
    dirhash = struct.pack('<I', 0)
    dirs = D.pack(0, NONE, NONE, last, NONE, 0)
    fhash = struct.pack('<I', chain)  # one bucket accepts any name hash
    first = 512 + len(data)
    header = H.pack(80,first,4,first+4,len(dirs),first+4+len(dirs),4,first+8+len(dirs),len(ftable),512)
    return header + bytes(512-len(header)) + data + dirhash + dirs + fhash + ftable


def read_image(path):
    raw = b''.join(p.read_bytes() for p in sorted(path.iterdir())) if path.is_dir() else path.read_bytes()
    _, _, _, dm, _, _, _, fm, _, base = H.unpack_from(raw)
    seen, out = set(), {}

    def walk(at, parent):
        assert at not in seen
        seen.add(at)
        _, _, child, f, _, _ = D.unpack_from(raw, dm+at)
        while f != NONE:
            _, nxt, off, size, _, n = F.unpack_from(raw, fm+f)
            name = raw[fm+f+32:fm+f+32+n].decode()
            key = parent+name
            assert key not in out
            out[key] = raw[base+off:base+off+size]
            f = nxt
        while child != NONE:
            _, nxt, _, _, _, n = D.unpack_from(raw,dm+child)
            walk(child, parent+raw[dm+child+24:dm+child+24+n].decode()+'/')
            child = nxt
    walk(0, '')
    return out


def test(tmp):
    cc = ['cc','-std=gnu11','-O2','-Isrc','-ffunction-sections','-fdata-sections']
    objects = []
    for src in ('external_cache','external_source','layered/external_image','pc_reader','nup','nup_lz4b','virtual_romfs','settings','layered/romfs_paths','layered/launch_recovery','layered/launch_observation','diagnostic_log','save_backup','layered/file_return','library_cache','layered/native_resources'):
        obj = tmp/(Path(src).name+'.o')
        subprocess.run(cc+['-c','src/'+src+'.c','-o',obj],cwd=ROOT,check=True)
        objects.append(obj)
    objects.append(compile_stock_harness(tmp,cc))
    exe=tmp/'tool'
    subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Isrc',
                    '-DIZ_ROMFS_TEST','-ffunction-sections','-fdata-sections',
                    'tests/romfs_cache.cpp','tests/resource_faults.cpp','src/layered/prepared_romfs.cpp','src/layered/modsets.cpp',
                    'src/layered/modimport.cpp','src/layered/patch_catalog.cpp',*objects,'-Wl,--gc-sections,--wrap=readdir,--wrap=closedir','-lminizip','-larchive','-lz','-lzstd',
                    '-Wl,--wrap=fread,--wrap=fseeko,--wrap=fsync,--wrap=write,--wrap=statvfs,--wrap=statvfs64,--wrap=rename,--wrap=remove,--wrap=lstat,--wrap=fwrite',
                    '-lcrypto','-o',exe],cwd=ROOT,check=True)

    check_reads(tmp,exe,synthetic,read_image)
    check_stock_launch(tmp,exe,synthetic,read_image)
    check_external_recovery(tmp, exe)
    check_launch_receipts(tmp,exe,synthetic)
    from romfs_write_batch import check_writes
    check_writes(tmp,exe,synthetic,read_image)
    check_return_snapshot_offer(tmp,exe,synthetic)
    audit_folder_recovery(tmp,exe,synthetic)
    home, data = tmp/'home', tmp/'data'
    home.mkdir(); data.mkdir()
    def run(action='build',result=0,**env):
        done=subprocess.run([exe,action,home,data],env={**os.environ,**env},capture_output=True,text=True,cwd=tmp)
        assert done.returncode == result, (action,env,done.returncode,done.stdout,done.stderr)
        return done.stdout.strip()
    def put(path,value):
        path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(value)
    def digest(p):
        return hashlib.sha256(p.read_bytes()).digest()
    base=home/'romfs.bin'
    base_bytes=synthetic({'base':b'base','common':b'original','empty':b''})
    for i,chunk in enumerate([base_bytes[:40],base_bytes[40:300],base_bytes[300:]]):
        put(base/f'{i:02}',chunk)
    update=home/'romfs.layer.bin'
    put(update,synthetic({'common':b'update','updated':b'revision'}))
    put(home/'romfs'/'common',b'loose')
    a=data/'mods'/'A'/'romfs'; b=data/'mods'/'B'
    put(a/'common',b'first'); put(b/'common',b'last')
    put(b/'about.txt',b'metadata'); put(b/'exefs'/'main',b'code ignored')
    put(a/'texts'/'line.txt',b'dialogue')
    save=data/'saves/slot-1'/'slot'; put(save,b'original save')
    sel=data/'profiles/selection.txt'; put(sel,b'A\nB\n')
    root=data/'.brerun-resource-cache-v1'
    owner=root/'pending'/'owner'
    run(result=86,CUT='owner-directory'); assert not list(owner.parent.iterdir())
    run(result=1,BRERUN_WRITE_FULL='/pending/owner'); assert owner.read_bytes()==b''
    put(owner,b'NX2 BreRun resource')
    run()
    assert (root/'active'/'owner').read_bytes()==b'NX2 BreRun resource image 1\n'
    assert not owner.parent.exists()
    cached=Path(run('use'))
    assert read_image(cached)=={'base':b'base','common':b'last','empty':b'','updated':b'revision','texts/line.txt':b'dialogue'}
    for flag in ('UNCONFIRMED','OVERLAY','CLEAN'):
        run('use',1,**{flag:'1'})
    old=digest(cached)
    for fault in ('OMIT_MOD_ENTRY','MOD_DIR_CLOSE'):
        run(result=1, **{fault:'1'})
        assert old==digest(cached) and not (root/'pending').exists()
        assert digest(Path(run('use')))==old
    print('Interrupted mod directory scans preserved the active RomFS and retry succeeded.')
    # Same size and timestamps, reordered winners, editing a base or output byte.
    st=(b/'common').stat()
    put(b/'common',b'xxxx'); os.utime(b/'common',ns=(st.st_atime_ns,st.st_mtime_ns)); run('use',1)
    put(b/'common',b'last'); run('use'); put(sel,b'B\nA\n'); run('use',1)
    run(result=1,NO_ROOM='1'); assert old==digest(cached)
    run(result=1,CANCEL='Writing the combined RomFS'); assert old==digest(cached)
    run(result=1,EDIT=str(a/'common')); assert old==digest(cached)
    put(a/'common',b'first')
    run(result=86,CUT='old-parked')
    put(sel,b'A\nB\n'); assert 'previous' in run('use')
    put(sel,b'B\nA\n'); run(result=86,CUT='published',NO_ROOM='1')
    assert read_image(Path(run('use')))['common']==b'first'
    previous=root/'previous'/'romfs.bin'
    assert digest(previous)==old
    damaged=bytearray(cached.read_bytes()); damaged[512]^=1; put(cached,damaged)
    put(sel,b'A\nB\n')
    assert Path(run('use'))==previous
    run(NO_ROOM='1'); assert digest(previous)==old
    put(sel,b'B\nA\n')
    run(result=1,NO_ROOM='1'); assert digest(previous)==old
    assert 'Could not commit the prepared resource image' in run(result=1,FAIL_PUBLISH_SYNC='1')
    assert digest(previous)==old and read_image(cached)['common']==b'first'
    run(NO_ROOM='1'); assert not (root/'previous').exists() and not (root/'pending').exists()
    print('Interrupted RomFS publication reused its completed candidate with no room, kept a matching previous image through corruption and commit failure, and recovered on retry.')
    checked=cached.read_bytes()
    damaged=bytearray(checked); damaged[513]^=1; put(cached,damaged); run('use',1)
    # Both cache and its receipt are editable on SD; a forged checksum still must not validate.
    ready=cached.parent/'ready'
    source_key=ready.read_text().splitlines()[0]
    ready.write_text(source_key+'\n'+hashlib.sha256(damaged).hexdigest()+'\n')
    run('use',1)
    run(); assert cached.read_bytes()==checked
    # Incomplete part list, truncated last part, cyclic sibling, invalid hash chain and foreign output files.
    (base/'01').rename(home/'held'); run(result=1); run('use',1); (home/'held').rename(base/'01')
    put(base/'02',base_bytes[300:-5]); run(result=1); put(base/'02',base_bytes[300:])
    up=update.read_bytes(); hdr=H.unpack_from(up)
    for pos,value in ((hdr[7]+4,0),(hdr[5],123456),(hdr[7]+8,len(up)+100)):
        bad=bytearray(up); struct.pack_into('<I',bad,pos,value); put(update,bad); run(result=1)
    put(update,up)
    (b/'bad-link').symlink_to(save); run(result=1); (b/'bad-link').unlink()
    put(b/'Common',b'collides'); run(result=1); (b/'Common').unlink()
    put(b/'innocent.bin',b'\x7fELF'+bytes(22)); run(result=1); (b/'innocent.bin').unlink()
    put(owner,b'NX2 BreRun resource'); put(root/'pending'/'private',b'user')
    run(result=1); assert (root/'pending'/'private').read_bytes()==b'user' and owner.read_bytes()==b'NX2 BreRun resource'
    shutil.rmtree(root/'pending')
    print('RomFS cache ownership resumed after interruption and ENOSPC. Foreign contents and marker prefixes were preserved.')
    # No named sets: leave every library pack disabled. Borrowed image paths invalidate the cache.
    sel.unlink(); put(data/'mods'/'common',b'fallback'); run()
    assert read_image(Path(run('use')))['common']==b'loose'
    borrowed=tmp/'borrowed'; shutil.copytree(base,borrowed)
    run('use',1,BORROW=str(borrowed)); run(BORROW=str(borrowed)); run('use',BORROW=str(borrowed))
    assert save.read_bytes()==b'original save' and update.read_bytes()==up
    assert b''.join(x.read_bytes() for x in sorted(base.iterdir()))==base_bytes
    # When devkitPro is available, also read a real host-tool-built image.
    maker=os.environ.get('BUILD_ROMFS') or shutil.which('build_romfs')
    if maker:
        other=tmp/'tool-romfs.bin'; source=tmp/'tool-input'
        put(source/'one'/'nested.txt',b'known')
        subprocess.run([maker,source,other],check=True,capture_output=True)
        run(BORROW=str(other))
        assert read_image(Path(run('use',BORROW=str(other))))['one/nested.txt']==b'known'
    # Synthetic many-file workload. Size threshold is lowered only in this test build.
    for i in range(1200):
        put(data/'romfs'/'benchmark'/f'{i:04}.txt',b'data'*4)
    start=time.monotonic(); run(); build=time.monotonic()-start
    start=time.monotonic(); combined=Path(run('use')); lookup=time.monotonic()-start
    contents=read_image(combined)
    assert combined.is_dir() and len(list(combined.iterdir()))>1 and len(contents)==1204
    assert contents['benchmark/1199.txt']==b'data'*4
    print(f'Synthetic host filesystem, 1,200 loose files: build {build:.3f}s, input/output verification {lookup:.3f}s')
    # The real image builder and cache lookup must see the external source and toggle.
    data=tmp/'contents/0100ABCD00001000'; data.mkdir(parents=True)
    external=tmp/'sdmc:/atmosphere/contents/0100abcd00001000/romfs'
    put(external/'common',b'atmosphere')
    put(external/'added.txt',b'new file')
    run()
    contents=read_image(Path(run('use')))
    assert contents['common']==b'atmosphere' and contents['added.txt']==b'new file'
    before=(external/'added.txt').stat()
    put(external/'added.txt',b'changed!')
    os.utime(external/'added.txt',ns=(before.st_atime_ns,before.st_mtime_ns))
    run('use',1); run()
    assert read_image(Path(run('use')))['added.txt']==b'changed!'
    put(data/'atmosphere.cfg',b'BreRun Atmosphere resources v1\nEnabled: 0\n')
    run('use',1); run()
    contents=read_image(Path(run('use')))
    assert contents['common']==b'loose' and 'added.txt' not in contents
    put(data/'atmosphere.cfg',b'BreRun Atmosphere resources v1\nEnabled: 1\n')
    put(data/'mods/Translation/romfs/common',b'local winner')
    put(data/'profiles/selection.txt',b'Translation\n')
    run('use',1); run()
    contents=read_image(Path(run('use')))
    assert contents['common']==b'local winner' and contents['added.txt']==b'changed!'
    assert (external/'common').read_bytes()==b'atmosphere'
    run('use',1,CLEAN='1')
    print('Atmosphere replacement, added files, same-size source changes, disabling and local-set priority reached the real prepared RomFS image and invalidated old caches.')


if __name__=='__main__':
    with tempfile.TemporaryDirectory() as testdir:
        test(Path(testdir))
