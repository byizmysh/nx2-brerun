"""Count actual write calls into the image, never metadata or journals."""
import os
import subprocess

def check_writes(tmp,exe,synthetic,read_image):
    home=tmp/'write-input'
    data=tmp/'write-data'
    home.mkdir()
    data.mkdir()
    root=data/'.brerun-resource-cache-v1'
    active=root/'active'/'romfs.bin'
    files={f'part{i:04}':bytes([i%255])*(i%61+1) for i in range(1200)}
    (home/'romfs.bin').write_bytes(synthetic(files))
    def run(mode='count',expect=0):
        proc=subprocess.run([exe,'build',home,data],env={**os.environ,'TRACE_CACHE_WRITES':mode},
                            capture_output=True,text=True,cwd=tmp,timeout=12)
        assert proc.returncode==expect,(mode,proc.returncode,proc.stdout,proc.stderr[-144:])
        return proc.stderr.count('output-write')
    made=run()
    parts=len(list(active.iterdir()))
    print('RomFS write calls for',len(files),'files across',parts,'parts:',made,flush=True)
    assert parts>=4 and made==parts
    assert read_image(active)==files
    assert not run()
    # Failure after a successful part and an incomplete final part. Never
    # accept shortened files or make the previous working image unavailable.
    old=files.copy()
    files['part0001']=b'changed'
    (home/'romfs.bin').write_bytes(synthetic(files))
    for mode in ('zero','full','interrupted','partial-then-error'):
        assert run(mode,1)
        assert read_image(active)==old and not (root/'pending').exists()
    assert run('short')>parts and read_image(active)==files
    files['part0001']=b'newest'
    (home/'romfs.bin').write_bytes(synthetic(files))
    assert run('retry')>=parts+1 and read_image(active)==files
    assert not run()
    print('PASS short and interrupted writes, bounded retries, ENOSPC, EIO and verified publication')
