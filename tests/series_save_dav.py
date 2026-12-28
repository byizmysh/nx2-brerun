"""HTTPS loopback WebDAV with real ZIP, card, digest, selection and slot commit."""
import base64
import hashlib
import http.server
from pathlib import Path
import ssl
import subprocess as sp
import tempfile
import threading
import io
import zipfile

root=Path(__file__).resolve().parents[1]
files={}
calls=[]
mode=''
refreshes=0
class WebDAV(http.server.BaseHTTPRequestHandler):
    def log_message(self,*args):
        pass
    def reply(self,status,data=b''):
        self.send_response(status)
        self.send_header('Content-Length',str(len(data)))
        self.end_headers()
        if self.command!='HEAD':
            self.wfile.write(data)
    def permitted(self):
        calls.append(self.command)
        if self.headers.get('Authorization')!='Basic '+base64.b64encode(b'test:secret').decode():
            self.reply(401)
            return False
        assert self.path.startswith('/backup/')
        return True
    def do_HEAD(self):
        if not self.permitted(): return
        if mode=='redirect':
            self.send_response(302)
            self.send_header('Location','/other/')
            self.end_headers()
        else:
            self.reply(200 if self.path in files else 404)
    def do_PUT(self):
        if not self.permitted(): return
        assert self.headers.get('If-None-Match')=='*'
        data=self.rfile.read(int(self.headers['Content-Length']))
        assert self.path.endswith('-'+hashlib.sha256(data).hexdigest()+'.zip')
        if mode=='race': files[self.path]=b'unrelated'
        if self.path in files: self.reply(412);return
        files[self.path]=data
        self.reply(201)
    def do_GET(self):
        if not self.permitted(): return
        data=files[self.path]
        if mode=='corrupt': data=data[:-1]+bytes([data[-1]^1])
        if mode=='short': data=data[:-1]
        self.reply(200,data)
    def do_PROPFIND(self):
        if not self.permitted(): return
        assert self.headers['Depth']=='1'
        rows=['/backup/','https://wrong.invalid/'+next(iter(files)).split('/')[-1],
              '/backup/not-a-save.zip',*files]
        if mode=='refresh':
            global refreshes
            refreshes+=1
            src=next(iter(files))
            # Same game, different dated exports. Test stable selection when
            # the server reorders, duplicates or removes an existing result.
            dated=lambda y: src[:src.index('-slot-')+8]+y+src[src.index('-slot-')+12:]
            entries=[dated('2024'),dated('2025')]
            if refreshes>=2: entries+=[dated('2026'),dated('2025')]
            if refreshes==4: entries=[dated('2025')]
            if refreshes==5: entries=[]
            rows=entries
        payload='<D:multistatus xmlns:D="DAV:">'+''.join(
            '<D:response><D:href>'+p+'</D:href></D:response>' for p in rows)+'</D:multistatus>'
        if mode=='refresh' and refreshes==3: payload=payload[:-20]
        if mode=='badxml': payload='<!DOCTYPE test>'+payload
        self.reply(207,payload.encode())

with tempfile.TemporaryDirectory(prefix='dav-') as name:
    work=Path(name)
    exe=work/'save'
    objects=[]
    for stem in ('bridge','modsets'):
        objects.append(work/(stem+'.o'))
        sp.run(['g++','-std=gnu++20','-O1','-ffunction-sections','-fdata-sections','-Isrc',
                '-c','src/layered/'+stem+'.cpp','-o',objects[-1]],check=True,cwd=root)
    sp.run(['cc','-std=gnu11','-O1','-g','-Wall','-Werror','-Wno-deprecated-declarations','-no-pie','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-DBR_SAVE_ZIP','-DBR_SAVE_DAV',
            '-Isrc','-Itests/save_audit_host','tests/save_dav.c','src/home_save.c','src/save_backup.c',
            'src/save_history.c','src/settings.c','src/save_history_settings.c','src/layered/save_slot.c',
            *objects,'-Wl,--gc-sections','-Wl,--wrap=fsync','-Wl,--wrap=fwrite','-lstdc++','-lminizip','-lz','-lcurl',
            '-lexpat','-lcrypto','-pthread','-o',exe],cwd=root,check=True)
    sd=work/'sdmc:'
    base=sd/'BreRun'
    base.mkdir(parents=True)
    config=base/'webdav.cfg'
    cert=base/'webdav-ca.pem'
    key=work/'key'
    sp.run(['openssl','req','-x509','-newkey','rsa:2048','-keyout',key,'-out',cert,'-nodes',
            '-subj','/CN=localhost','-addext','subjectAltName=IP:127.0.0.1','-days','1'],
           check=True,stderr=sp.DEVNULL)
    server=http.server.ThreadingHTTPServer(('127.0.0.1',0),WebDAV)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(cert,key)
    server.socket=ctx.wrap_socket(server.socket,server_side=True)
    threading.Thread(target=server.serve_forever,daemon=True).start()
    def run(action,rc=0):
        proc=sp.run([exe,action],cwd=work,timeout=20,capture_output=True)
        assert proc.returncode==rc,(action,proc.stdout,proc.stderr,calls)
        assert not list(sd.rglob('.dav-*')) and not list(sd.rglob('.zip-in-*'))
        assert b'secret' not in proc.stdout+proc.stderr
    try:
        run('init')
        export,=(base/'exports'/'0400001234567000').iterdir()
        settings=f'url=https://127.0.0.1:{server.server_port}/backup/\nuser=test\npassword=secret\n'
        config.write_text(settings.replace('https:','http:'))
        run('invalid')
        config.write_text(settings)
        cert.rename(work/'ca')
        run('send',2)
        (work/'ca').rename(cert)
        run('cancel',2)
        run('flush',2)
        run('alter',2)
        assert not calls
        mode='redirect'
        run('send',2)
        assert calls==['HEAD']
        mode='race'
        run('send',2)
        assert list(files.values())==[b'unrelated']
        files.clear()
        mode='corrupt'
        run('send',2)
        assert calls[-3:]==['HEAD','PUT','GET']
        assert (export/'device/progress').read_bytes()==b'Original save'
        files.clear()
        mode=''
        run('send')
        assert calls[-3:]==['HEAD','PUT','GET']
        run('send')
        assert calls[-2:]==['HEAD','GET']
        run('review')
        assert calls[-2:]==['PROPFIND','GET']
        mode='refresh'
        run('refresh')
        assert refreshes==5 and calls[-5:]==['PROPFIND']*5
        export.rename(work/'original')
        for mode in ('short','corrupt','badxml'):
            run('review',2)
            assert not export.exists()
        mode=''
        run('review')
        assert (export/'device/progress').read_bytes()==b'Original save'
        (export/'device/progress').write_bytes(b'keep')
        run('review',2)
        assert (export/'device/progress').read_bytes()==b'keep'
        export.rename(work/'foreign')
        run('confirm')
        assert next(sd.rglob('slot-3/device/progress')).read_bytes()==b'Original save'
        data=sd/'switch/nx2-brerun/contents/0400001234567000'
        direct=data/'saves/direct/slot-1'
        (direct/'empty').mkdir(parents=True)
        (direct/'device').mkdir()
        (direct/'device/progress').write_bytes(b'shared')
        (direct/'main').write_bytes(b'first')
        calls.clear()
        run('disabled')
        config.write_text(settings+'direct_auto=1\n')
        run('mark')
        run('queue-recover',2)
        run('queue-cancel',2)
        run('queue-full',2)
        assert not list((data/'backups').rglob('main')) and not calls
        run('queue-offline',2)
        first,=(data/'backups').rglob('main')
        assert first.read_bytes()==b'first' and not calls
        pending,=sd.rglob('webdav-*/pending')
        assert len(list(pending.iterdir()))==1
        config.write_text(settings)
        run('disabled')
        config.write_text(settings.replace('user=test','user=another')+'direct_auto=1\n')
        run('queue-other',2)
        assert not calls
        config.write_text(settings+'direct_auto=1\n')
        (direct/'main').write_bytes(b'other')
        first.write_bytes(b'error')
        run('queue',2)
        assert not calls and len(list(pending.iterdir()))==1
        first.write_bytes(b'first')
        run('mark')
        run('queue-offline',2)
        assert len(list(pending.iterdir()))==2 and not calls
        mode='corrupt'
        run('queue',2)
        assert len(list(pending.iterdir()))==2
        assert calls==['HEAD','PUT','GET']*2
        calls.clear()
        mode=''
        run('queue')
        assert calls==['HEAD','GET']*2 and not list(pending.iterdir())
        calls.clear()
        run('mark')
        run('queue')
        assert not calls and len(list((data/'backups').rglob('main')))==2
        direct_files={p:raw for p,raw in files.items() if '-dsav-' in p}
        assert len(direct_files)==2
        latest=max(direct_files)
        with zipfile.ZipFile(io.BytesIO(direct_files[latest])) as z:
            assert z.testzip() is None
            root_name=z.namelist()[0].split('/',1)[0]
            assert z.read(root_name+'/main')==b'other'
            assert z.read(root_name+'/device/progress')==b'shared'
            assert root_name+'/empty/' in z.namelist()
        (data/'backups/direct').rename(work/'original-direct')
        mode='short'
        run('direct',2)
        assert not (data/'saves/direct/slot-4').exists()
        mode=''
        (direct/'main').write_bytes(b'keep live')
        run('direct')
        restored=data/'saves/direct/slot-4'
        assert (restored/'main').read_bytes()==b'other' and (restored/'empty').is_dir()
        assert (restored/'device/progress').read_bytes()==b'shared'
        assert (direct/'main').read_bytes()==b'keep live'
        classic=data.parent/'0100001234567000'/'saves/direct/slot-1'
        classic.mkdir(parents=True)
        (classic/'progress').write_bytes(b'classic save')
        calls.clear()
        run('mark-s1')
        run('queue-offline',2)
        backup,=(classic.parents[2]/'backups').rglob('progress')
        assert backup.read_bytes()==b'classic save' and not calls
        run('queue')
        assert any('0100001234567000-dsav-1' in name for name in files)
        assert calls==['HEAD','PUT','GET']
        print('PASS Switch 1 Direct handoff slot, local copy before network and verified upload')
        print('PASS Direct opt-in, recovery gate, offline queue across restarts, modified slots, readback retry and confirmed free-slot restore')
    finally:
        server.shutdown()
        server.server_close()
print('PASS WebDAV refresh selection, duplicate entries, partial and empty listings')
print('PASS WebDAV HTTPS, trust, conditional PUT, race, readback, list, restore review, occupied and free slots')
