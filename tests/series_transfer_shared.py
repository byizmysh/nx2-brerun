"""Real shared HTTP receiver: PIN, ZIP destinations, abort/resume, collisions and restart."""
from pathlib import Path
import ftplib, http.client, io, json, re, socket, struct, subprocess, tempfile, time, zipfile
from urllib.parse import quote
repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-http-') as work:
    root = Path(work); exe = root/'server'
    subprocess.run(['cc','-std=gnu17','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer',
        '-pthread','-I'+str(repo/'src'),str(repo/'tests/transfer_server.c'),
        *[str(repo/'src'/f) for f in ['transfer.c','switch_archive.c','nup_parts.c','nup.c','nup_lz4b.c','mod_ftp.c','mod_ftp_protocol.c','mod_ftp_vfs.c']],
        '-lzstd','-lz','-o',exe],check=True)
    p = subprocess.Popen([exe,root],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    def command(text):
        p.stdin.write(text+'\n'); p.stdin.flush()
        return p.stdout.readline().strip()
    def start(mode, random):
        line = command(f'{mode} {random}'); assert line.startswith('ready '),line
        _,port,pin = line.split(); return int(port),pin
    def request(method, path, body=None, headers=None):
        c=http.client.HTTPConnection('127.0.0.1',port,timeout=8)
        try:
            c.request(method,path,body=body,headers=headers or {})
            response=c.getresponse(); data=response.read(); return response.status,data
        finally:c.close()
    def fields(name='pack.zip',pin=None,size=None,key=None,offset=None):
        h={'X-BrewRun-Code':code if pin is None else pin,'X-BrewRun-Name':name,
           'X-BrewRun-Size':str(len(payload) if size is None else size),'X-BrewRun-Key':key or '0123456789abcdef01234567'}
        if offset is not None:h['X-BrewRun-Offset']=str(offset)
        return h
    def resume(**kw):return request('POST','/resume',headers=fields(**kw))
    def upload(name, data, pin=None, offset=0):
        return request('POST','/upload',body=data[offset:],headers=fields(name,pin,len(data),offset=offset))
    buf=io.BytesIO()
    with zipfile.ZipFile(buf,'w',compression=zipfile.ZIP_STORED) as z:
        z.writestr('romfs/text.bin',bytes(range(256))*4096)
        z.comment=b'comment PK\x05\x06 embedded'
    payload=buf.getvalue()
    try:
        # Exercise actual generation, including padding, modulo and uint64 boundaries.
        for random,expected in [(0,'0000'),(7,'0007'),(42,'0042'),(9999,'9999'),(10000,'0000'),(2**64-1,'1615')]:
            port,code=start('mods1',random); assert code==expected
        port,code=start('mods1',42)
        status,html=request('GET','/'); assert status==200
        text=html.decode(); assert '512 MiB' not in text
        assert 'maxlength=4' in text and "pattern='[0-9]{4}'" in text
        assert len(code)==4 and re.fullmatch('[0-9]{4}',code)
        status,body=request('GET','/config'); config=json.loads(body)
        assert status==200 and config=={'mods':True,'destination':'Игра <test> "quoted"','directory':str(root/'mods1/mods')}
        # Exact string comparison preserves leading zeroes. Success resets mistakes.
        for wrong in ['42','00000042','0043','abcd']:
            assert resume(pin=wrong)[0]==403
        h=fields(); del h['X-BrewRun-Code']
        assert request('POST','/resume',headers=h)[0]==403
        assert request('POST','/discard',headers=fields(pin='0043'))[0]==403
        assert upload('rejected.zip',b'PK\3\4'+bytes(32),pin='0043')[0]==403
        assert resume()[0]==200
        for i in range(7):assert resume(pin='9999')[0]==403
        assert resume()[0]==200
        for i in range(8):assert resume(pin='9999')[0]==403
        status,body=resume(); assert status==403 and b'Stop and reopen' in body
        assert upload('locked.zip',b'PK\3\4'+bytes(32))[0]==403
        assert request('POST','/discard',headers=fields())[0]==403
        port,code=start('mods1',7); assert resume()[0]==200
        assert command('totals 0')=='0 0'
        def queue_state():return json.loads(command('queue 0'))
        def announce(files,pin=None):
            body=''.join(str(size)+'\t'+quote(name,safe='')+'\n' for name,size in files)
            return request('POST','/queue',body=body.encode(),headers={'X-BrewRun-Code':code if pin is None else pin})
        plan=[('queue-a.zip',len(payload)),('queue-b.zip',len(payload)),('queue-c.zip',len(payload))]
        assert announce(plan,pin='9999')[0]==403
        assert queue_state()['items']==[]
        assert announce(plan)[0]==200
        # The announcement can arrive over multiple receives, including a split line.
        qbody=''.join(str(size)+'\t'+quote(name,safe='')+'\n' for name,size in plan).encode()
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        qhead=f'POST /queue HTTP/1.1\r\nHost: localhost\r\nX-BrewRun-Code: {code}\r\nContent-Length: {len(qbody)}\r\n\r\n'
        sock.sendall(qhead.encode()+qbody[:2]);time.sleep(.02)
        for offset in range(2,len(qbody),7):sock.sendall(qbody[offset:offset+7])
        sock.shutdown(socket.SHUT_WR);answer=bytearray()
        while chunk:=sock.recv(8192):answer.extend(chunk)
        sock.close();assert answer.startswith(b'HTTP/1.1 200'),answer
        planned=queue_state()['items'];assert [i['name'] for i in planned]==[n for n,_ in plan]
        assert all(i['state']==0 for i in planned)
        for bad in [[('../save.zip',4)],[('same.zip',4),('SAME.ZIP',4)],[('game.nsp',32)],
                    [('bad..zip',32)],[('x'+str(i)+'.zip',32) for i in range(65)]]:
            assert announce(bad)[0]==400,bad
            assert queue_state()['items']==planned
        for body in [b'4\tbad%00.zip\n',b'4\tbroken.zip',b'4\tbad.zip\n\0',b'\n',b'18446744073709551616\tbig.zip\n']:
            assert request('POST','/queue',body=body,headers={'X-BrewRun-Code':code})[0]==400
            assert queue_state()['items']==planned
        assert announce([('x'+str(i)+'.zip',32) for i in range(64)])[0]==200
        assert len(queue_state()['items'])==64
        assert announce([('big.zip',536870913),('zip64.zip',5368709120)])[0]==200
        assert announce(plan)[0]==200
        assert upload('queue-a.zip',payload)[0]==201
        assert command('totals 0')==f'1 {len(payload)}'
        assert queue_state()['items'][0]['state']==2
        # Measure actual received bytes after a slow first chunk; a resumed offset is not throughput.
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        h=fields('queue-b.zip',offset=0)
        header='POST /upload HTTP/1.1\r\nHost: localhost\r\nContent-Length: '+str(len(payload))+'\r\n'+''.join(f'{k}: {v}\r\n' for k,v in h.items())+'\r\n'
        sock.sendall(header.encode()+payload[:4]);time.sleep(.65);sock.sendall(payload[4:512*1024])
        deadline=time.monotonic()+5
        while True:
            snapshot=queue_state()
            if snapshot['speed']>0:break
            assert time.monotonic()<deadline
            time.sleep(.01)
        assert snapshot['items'][1]['state']==1 and 0<snapshot['eta']<100
        sock.sendall(payload[512*1024:]);sock.shutdown(socket.SHUT_WR)
        response=bytearray()
        while chunk:=sock.recv(8192):response.extend(chunk)
        sock.close();assert response.startswith(b'HTTP/1.1 201'),response[:100]
        assert queue_state()['items'][1]['state']==2
        # A disconnect and a console-side cancellation update the same queue.
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        h=fields('queue-c.zip',offset=0)
        header='POST /upload HTTP/1.1\r\nHost: localhost\r\nContent-Length: '+str(len(payload))+'\r\n'+''.join(f'{k}: {v}\r\n' for k,v in h.items())+'\r\n'
        sock.sendall(header.encode()+payload[:100000]);sock.shutdown(socket.SHUT_WR)
        while sock.recv(8192):pass
        sock.close();assert queue_state()['items'][2]['state']==3
        assert command('totals 0')==f'2 {2*len(payload)}'
        assert command('cancel 0')=='cancel requested'
        deadline=time.monotonic()+5
        while queue_state()['items'][2]['state']!=5:
            assert time.monotonic()<deadline;time.sleep(.01)
        inbox=root/'mods1/downloads'
        (root/'mods1/saves/slot-1').mkdir(parents=True); secret=root/'mods1/saves/slot-1/secret';secret.write_bytes(b'save')
        for name in ['../saves/slot-1/secret.zip','%2e%2e%2fsave-lfs-1%2fsecret.zip','%2Ftmp%2Fevil.zip','bad%00.zip','game.nsp','x'*96+'.zip','bad..zip']:
            assert resume(name=name)[0]==400,name
        status,body=resume(size=536870913);assert status==200 and json.loads(body)['offset']==0
        assert upload('pack.zip',payload)[0]==201
        assert (inbox/'pack.zip').read_bytes()==payload
        assert upload('pack.zip',payload)[0]==409
        assert upload('PACK.ZIP',payload)[0]==409
        assert upload('bad.zip',b'PK\3\4'+bytes(32))[0]==422 and not (inbox/'bad.zip').exists()
        assert command('totals 0')==f'3 {3*len(payload)}'  # Rejections count once per published file.
        # Disconnect mid-upload and switch the same server to another game's inbox.
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        h=fields('resume.zip',offset=0)
        header='POST /upload HTTP/1.1\r\nHost: localhost\r\nContent-Length: '+str(len(payload))+'\r\n'+''.join(f'{k}: {v}\r\n' for k,v in h.items())+'\r\n'
        sock.sendall(header.encode()+payload[:180000]);sock.shutdown(socket.SHUT_WR)
        while sock.recv(8192):pass
        sock.close()
        status,body=resume(name='resume.zip');saved=json.loads(body)['offset'];assert status==200 and 0<saved<len(payload)
        assert not (inbox/'resume.zip').exists()
        port,code=start('mods2',99)
        assert upload('pack.zip',payload)[0]==201
        assert (root/'mods2/downloads/pack.zip').read_bytes()==payload
        port,code=start('mods1',42)
        status,body=resume(name='resume.zip');assert json.loads(body)['offset']==saved
        assert upload('resume.zip',payload,offset=saved)[0]==201
        assert command('totals 0')==f'1 {len(payload)}'  # Completed file size, including its earlier checkpoint.
        assert (inbox/'resume.zip').read_bytes()==payload and secret.read_bytes()==b'save'
        # Stop the actual receiver while the sender is still connected, then resume.
        sock=socket.create_connection(('127.0.0.1',port),timeout=5)
        h=fields('stop.zip',offset=0)
        header='POST /upload HTTP/1.1\r\nHost: localhost\r\nContent-Length: '+str(len(payload))+'\r\n'+''.join(f'{k}: {v}\r\n' for k,v in h.items())+'\r\n'
        in_flight=512*1024
        sock.sendall(header.encode()+payload[:in_flight])
        deadline=time.monotonic()+5
        while int(command('progress 0').split()[1]) != in_flight:
            assert time.monotonic()<deadline,'upload did not reach the receiver'
            time.sleep(.01)
        port,code=start('mods2',11)
        assert sock.recv(8192)==b''; sock.close()
        assert not (inbox/'stop.zip').exists()
        port,code=start('mods1',12)
        status,body=resume(name='stop.zip'); saved=json.loads(body)['offset']
        assert status==200 and saved==in_flight
        assert upload('stop.zip',payload,offset=saved)[0]==201
        assert (inbox/'stop.zip').read_bytes()==payload
        # Run both real protocol engines. Stopping either must leave the other usable.
        with socket.socket() as reserve:
            reserve.bind(('127.0.0.1',0)); ftp_port=reserve.getsockname()[1]
        assert command(f'ftp {ftp_port}')=='ftp ready'
        f=ftplib.FTP(); f.connect('127.0.0.1',ftp_port,timeout=5)
        try:
            assert f.pwd()=='/' and request('GET','/')[0]==200
            port,code=start('mods2',13)
            assert f.voidcmd('NOOP').startswith('200')
            f.storbinary('STOR /downloads/coexist.zip',io.BytesIO(payload))
            assert (root/'ftp/downloads/coexist.zip').read_bytes()==payload
            assert command('stopftp 0')=='ftp stopped'
            assert request('GET','/')[0]==200
            assert command(f'ftp {ftp_port}')=='ftp ready'
        finally:f.close()
        # ROM mode rejects ZIPs; mod mode rejects ROMs. Ordinary ROM path still accepts a PFS0.
        port,code=start('rom',8)
        assert json.loads(request('GET','/config')[1])=={'mods':False,'destination':'SD:/Games/','directory':str(root/'rom')}
        assert resume()[0]==400
        archive=b'PFS0'+struct.pack('<III',1,9,0)+struct.pack('<QQII',0,4,0,0)+b'main.nca\0NCA0'
        assert upload('game.nsp',archive)[0]==201
        assert (root/'rom/game.nsp').read_bytes()==archive
        assert not (root/'rom/pack.zip').exists()
        # A symlinked inbox must not expose saved data.
        (root/'unsafe').mkdir();(root/'unsafe/downloads').symlink_to(root/'mods1/saves/slot-1',target_is_directory=True)
        p.stdin.write('unsafe 1\n');p.stdin.flush();assert p.stdout.readline().strip()=='failed'
        port,code=start('mods1',9);assert resume()[0]==200
        assert secret.read_bytes()==b'save'
    finally:
        if p.poll() is None:
            p.stdin.write('quit 0\n');p.stdin.flush();p.wait(timeout=10)
        assert p.returncode==0,p.returncode
print('Shared HTTP Transfers: authenticated 64-file queue, malformed/duplicate queue rejection, console states, measured speed/ETA, console cancellation, four-digit PIN/leading zeroes/exact auth/8-attempt lockout/reset, web form, ZIP upload and validation, case collisions, protected saves, interrupted resume, stop during upload, HTTP/FTP coexistence and independent shutdown, game destination switching, ROM regression and same-process restart passed under ASan/UBSan.')
