"""Measure bytes delivered by fread for nominal, failed and interrupted cache reads."""
import hashlib
import os
import struct
import subprocess

def check_reads(tmp,exe,synthetic,read_image):
    home=tmp/'ordered-input'
    data=tmp/'ordered-cache'
    home.mkdir()
    data.mkdir()
    def run(action='build',expect=0,**faults):
        done=subprocess.run([exe,action,home,data],env={**os.environ,'TRACE_ORDERED':'1',**faults},
                            capture_output=True,text=True,cwd=tmp,timeout=12)
        assert done.returncode==expect,(action,faults,done.returncode,done.stdout,done.stderr)
        return tuple(int(n) for n in done.stderr.split('romfs-read ')[-1].split())
    base=home/'romfs.bin'
    layer=home/'romfs.layer.bin'
    base.mkdir()
    # Overridden, disjoint and cross-part content plus empty files. Keep
    # individual sections small enough to exercise all 64 test-sized parts.
    stock={'a':b'A'*144339,'b':b'B'*27928,'c':b'C'*217170,'e':b'E'*91637,'z':b''}
    patch={'b':b'F'*111615,'d':b'D'*176273}
    raw=synthetic(stock)
    update=synthetic(patch)
    for i,chunk in enumerate([raw[:7],raw[7:175933],raw[175933:]]):
        (base/f'{i:02}').write_bytes(chunk)
    layer.write_bytes(update)
    size=len(raw)+len(update)
    root=data/'.brerun-resource-cache-v1'/'active'
    made=run()
    used=run('use')
    unchanged=run()
    print('Ordered RomFS source bytes',size,'fresh, launch, reuse (source bytes, output readback, source seeks)',
          made,used,unchanged,flush=True)
    assert read_image(root/'romfs.bin')=={**stock,**patch}
    receipt=(root/'ready').read_text().splitlines()
    def key(*fields):
        sha=hashlib.sha256()
        for field in fields:
            v=str(field).encode()
            sha.update(struct.pack('<Q',len(v)))
            sha.update(v)
        return sha.hexdigest()
    assert receipt[0]==key('brerun-romfs-cache-1',base,hashlib.sha256(raw).hexdigest(),
                           layer,hashlib.sha256(update).hexdigest())
    # One full pass per snapshot, plus header and file tables, never guess
    # from a file timestamp. Read the resulting image independently.
    assert size*2<=made[0]<=size*2+4096, made
    assert size<=used[0]<=size+2048 and unchanged==used,used
    assert made[1]==used[1] and used[1]>=sum(map(len,{**stock,**patch}.values()))
    assert used[2]<20 and made[2]<40
    original=(root/'ready').read_bytes()
    # A changed byte that never appears in the output must also invalidate the key.
    part=base/'01'
    content=part.read_bytes()
    stale=part.stat()
    changed=bytearray(content)
    changed[512+len(stock['a'])+19]^=1
    part.write_bytes(changed)
    os.utime(part,ns=(stale.st_atime_ns,stale.st_mtime_ns))
    run('use',1)
    part.write_bytes(content)
    run('use')
    for fault in ('input','output'):
        run('use',1,FAIL_ORDERED=fault)
        assert original==(root/'ready').read_bytes()
    # Nonmonotone file locations must not reorder the virtual output.
    unsorted={k:stock[k] for k in ('e','a','c','b','z')}
    (base/'00').write_bytes(synthetic(unsorted))
    (base/'01').unlink()
    (base/'02').unlink()
    run()
    run('use')
    assert read_image(root/'romfs.bin')=={**stock,**patch}
    print('PASS exact v1 receipt, overridden data, split reads, reordered extents and failed I/O')
    # Existing v1 signatures retain their byte order, including a large list
    # of loose metadata that must explicitly flush the bounded suffix buffer.
    loose=home/'romfs'
    loose.mkdir()
    fields=['brerun-romfs-cache-1',base,hashlib.sha256(synthetic(unsorted)).hexdigest(),
            layer,hashlib.sha256(update).hexdigest(),'loose',loose]
    for i in range(1400):
        name=f'overlay-{i:04}.txt'
        payload=bytes([i%255])
        (loose/name).write_bytes(payload)
        fields.extend(('file',name,hashlib.sha256(payload).hexdigest()))
        if i in (0,1399):
            run()
            run('use')
            assert (root/'ready').read_text().splitlines()[0]==key(*fields)
            assert read_image(root/'romfs.bin')[name]==payload
    print('PASS v1 source hashes with one loose file and with a metadata list over 128 KiB')
