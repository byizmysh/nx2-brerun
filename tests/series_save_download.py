"""Serve one verified save on loopback, reopen with Python and import from USB staging."""
from pathlib import Path
import io
import socket
import subprocess as sp
import tempfile
import zipfile

root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='br-zip-') as directory:
    tmp=Path(directory)
    exe=tmp/'zipper'
    sp.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer','-no-pie','-Wall','-Werror',
        '-DBR_SAVE_ZIP','-fsanitize=address,undefined','-fno-sanitize-recover=all','-ffunction-sections',
        '-fdata-sections','-Isrc','tests/save_download.c','src/save_backup.c',
        '-Wl,--gc-sections','-Wl,--wrap=fsync','-lminizip','-lz','-lcrypto','-pthread','-o',exe],cwd=root,check=True)
    title='0400001234567000'
    sd=tmp/'sdmc:'
    game=sd/'contents'/title/'saves'/'slot-6'
    uid='0'*31+'1'
    (game/uid/'empty').mkdir(parents=True)
    (game/uid/'save.bin').write_bytes(b'abcd'*40000)
    (game/'device').mkdir()
    (game/'device'/'世界').write_bytes(b'hello')
    (game/'private.txt').write_text('skip')
    with socket.socket() as sock:
        sock.bind(('127.0.0.1',0))
        port=sock.getsockname()[1]
    def start(mode):
        proc=sp.Popen([exe,mode,str(port)],cwd=tmp,stdout=sp.PIPE)
        url=proc.stdout.readline().decode().strip()
        assert url==f'http://127.0.0.1:{port}/123456789abcdef0'
        return proc
    proc=start('send')
    for request in (b'GET / HTTP/1.1',b'GET /123456789abcdef0/etc HTTP/1.1',b'POST /123456789abcdef0 HTTP/1.1'):
        with socket.create_connection(('127.0.0.1',port),timeout=5) as peer:
            peer.sendall(request+b'\r\n\r\n')
            assert not peer.recv(32)
    with socket.create_connection(('127.0.0.1',port),timeout=5) as peer:
        peer.sendall(b'GET /123456789')
        peer.sendall(b'abcdef0 HTTP/1.1\r\nHost: local\r\n\r\n')
        raw=peer.makefile('rb').read()
    assert proc.wait(timeout=10)==0
    headers,body=raw.split(b'\r\n\r\n',1)
    assert b'Content-Length: '+str(len(body)).encode() in headers
    with socket.socket() as blocked:
        assert blocked.connect_ex(('127.0.0.1',port))
    with zipfile.ZipFile(io.BytesIO(body)) as z:
        assert z.testzip() is None
        entry=z.namelist()[0].split('/')[0]
        assert z.read(entry+'/'+uid+'/save.bin')==b'abcd'*40000 and z.read(entry+'/device/世界')==b'hello'
        assert entry+'/'+uid+'/empty/' in z.namelist()
        assert not any('private' in p for p in z.namelist())
        documents={p:z.read(p) for p in z.namelist()}
    assert start('cancel').wait(timeout=3)==0
    sp.run([exe,'usb','0'],cwd=tmp,check=True,timeout=5)
    assert (tmp/'received.zip').read_bytes()==body
    assert not list(sd.rglob('.usb-out-*'))
    export=sd/'BreRun'/'exports'/title/entry
    export.rename(tmp/'original')
    incoming=sd/'BreRun'/'in.zip'
    def receive(expected):
        assert sp.run([exe,'receive','sdmc:/BreRun/in.zip'],cwd=tmp,timeout=10).returncode==expected
        assert not list(sd.rglob('.zip-in-*'))
    for item in [entry+'/../../escape',entry+'//absolute',entry+'/device/世界',entry+'/BreRun-slot.txt']:
        with zipfile.ZipFile(incoming,'w') as z:
            for name,data in {**documents,item:b'changed'}.items():
                z.writestr(name,data)
        receive(2)
        assert not export.exists() and not list(sd.rglob('escape'))
    # An unsupported deep tree must not leave a partially extracted stage.
    with zipfile.ZipFile(incoming,'w') as z:
        for depth in range(1,67):
            z.writestr(entry+'/'+'a/'*depth,b'')
    receive(2)
    assert not export.exists()
    incoming.write_bytes(body)
    receive(0)
    assert (export/'device'/'世界').read_bytes()==b'hello'
    receive(2)
    print('PASS one-use ZIP link, identical MTP export, canceled and failed flush, unplug cleanup, fragmented GET, round trip, depth limit, tamper, collision')
