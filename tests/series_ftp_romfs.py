"""Run against a temporary full-SD FTP fixture. Requires pyftpdlib for this test only."""
import ftplib
import logging
from pathlib import Path
import sys
import tempfile
import threading
from pyftpdlib.authorizers import DummyAuthorizer
from pyftpdlib.handlers import FTPHandler
from pyftpdlib.servers import FTPServer
from series_prepared_romfs import synthetic

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from upload_romfs import upload

logging.disable(logging.INFO)
with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    sd = root/'sd'
    sd.mkdir()
    folder = root/'Zelda'
    (folder/'exefs').mkdir(parents=True)
    (folder/'exefs/main').write_bytes(b'main')
    (folder/'exefs/main.npdm').write_bytes(b'meta')
    (folder/'exefs/subsdk0').write_bytes(b'sdk0')
    (folder/'exefs/subsdk1.stub').touch()
    (folder/'save').mkdir()
    (folder/'save/progress').write_bytes(b'local save')
    raw = synthetic({'payload': bytes(range(256))*390})
    (folder/'romfs.bin').write_bytes(raw)
    auth = DummyAuthorizer()
    auth.add_user('fixture','fixture',str(sd),perm='elradfmwMT')
    FTPHandler.authorizer = auth
    server = FTPServer(('127.0.0.1',0),FTPHandler)
    port = server.socket.getsockname()[1]
    thread = threading.Thread(target=lambda:server.serve_forever(timeout=0.05,handle_exit=False),daemon=True)
    thread.start()
    connections = 0

    def connect():
        global connections
        f = ftplib.FTP(timeout=3)
        f.connect('127.0.0.1',port)
        f.login('fixture','fixture')
        connections += 1
        return f

    def denied(name,link=connect):
        try:
            upload(link,folder,name,8192)
        except (ValueError, OSError):
            return
        raise AssertionError('Expected upload to stop')

    try:
        upload(connect,folder,'Zelda',8192)
        assert connections == 3
        target = sd/'Games/Zelda'
        parts = sorted((target/'romfs.bin').iterdir())
        assert len(parts)==13 and parts[0].name=='00' and parts[-1].name=='12'
        assert b''.join(p.read_bytes() for p in parts)==raw
        assert not (target/'save').exists() and (target/'exefs/main').read_bytes()==b'main'
        assert (target/'exefs/subsdk1.stub').read_bytes()==b''
        (folder/'exefs/subsdk0.stub').touch()
        denied('conflict')
        (folder/'exefs/subsdk0.stub').unlink()
        (folder/'exefs/subsdk2.stub').write_bytes(b'bad')
        denied('damaged')
        (folder/'exefs/subsdk2.stub').unlink()
        denied('zelda')
        denied('../Game')
        marker=sd/'switch/nx2-brerun/.brerun-romfs-parts'
        marker.parent.mkdir(parents=True)
        marker.touch();denied('busy');marker.unlink()
        foreign = sd/'nx2-flow/.layered'
        foreign.parent.mkdir()
        foreign.write_bytes(b'partial')
        denied('foreign')
        assert not (sd/'Games/foreign').exists() and foreign.read_bytes() == b'partial'
        foreign.unlink()
        (folder/'romfs.bin').unlink()
        for i,k in enumerate(range(0,len(raw),5000)):
            (folder/f'romfs.bin.{i:02}').write_bytes(raw[k:k+5000])
        upload(connect,folder,'Regrouped',32768)
        assert b''.join(p.read_bytes() for p in sorted((sd/'Games/Regrouped/romfs.bin').iterdir()))==raw

        def disconnect():
            f=connect()
            store=f.storbinary
            def send(command,*args,**kwargs):
                if command.endswith('/02'): raise ConnectionAbortedError()
                return store(command,*args,**kwargs)
            f.storbinary=send
            return f

        def corrupt():
            f=connect()
            read=f.retrbinary
            def receive(command,callback,**kwargs):
                return read(command,lambda data:callback(bytes(len(data))),**kwargs)
            f.retrbinary=receive
            return f

        denied('lost',disconnect)
        denied('wrong',corrupt)
        (folder/'romfs.bin.03').unlink()
        denied('gap')
        assert sorted(p.name for p in (sd/'Games').iterdir() if not p.name.startswith('.'))==['Regrouped','Zelda']
        assert b''.join(p.read_bytes() for p in parts)==raw and (folder/'save/progress').read_bytes()==b'local save'
        print('FTP RomFS: 13 parts, SHA-256, regrouping, existing destination, interruption, corruption, gap and recovery guard passed.')
    finally:
        server.close_all()
        thread.join(timeout=3)
