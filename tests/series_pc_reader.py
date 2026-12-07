"""NXN1 client over a private socketpair, including optional upstream server interoperability."""
from pathlib import Path
import hashlib
import importlib.util
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

repo = Path(__file__).resolve().parents[1]
head = struct.Struct('<4sIQII')
reply = struct.Struct('<4sIQ')
payload = bytes(i % 251 for i in range(300012))

def take(conn, n):
    parts = bytearray()
    while len(parts) < n:
        piece = conn.recv(n-len(parts))
        if not piece:
            if not parts: return None
            raise EOFError('partial request')
        parts.extend(piece)
    return bytes(parts)

def serve(conn, mode):
    opened = None
    listing = b'D world\nF 300012 romfs.bin\nF 0 zero\n'
    with conn:
        while raw := take(conn, head.size):
            magic, op, at, n, zero = head.unpack(raw)
            assert magic == b'NXN1' and op in (1, 2, 3) and not zero
            path = take(conn, n) if op != 2 else None
            if mode != 'ok':
                assert op == 3 and path == b'/'
                if mode == 'cancel':
                    assert not conn.recv(1); return
                if mode == 'timeout': time.sleep(0.65); return
                if mode == 'long': conn.sendall(reply.pack(magic, 0, (4 << 20) + 1)); return
                if mode == 'short': conn.sendall(reply.pack(magic, 0, 3)[:10]); return
                if mode == 'body': conn.sendall(reply.pack(magic, 0, 30) + b'D x\n'); return
                if mode == 'baderror': conn.sendall(reply.pack(magic, 2, 200)); return
                if mode == 'size': text = listing + b'F 9223372036854775808 too big\n'
                else: text = listing + b'D ../outside\n'
                conn.sendall(reply.pack(magic, 0, len(text)) + text); return
            if op == 3:
                assert path == b'/' and not at
                response = reply.pack(magic, 0, len(listing)) + listing
            elif op == 1:
                assert not at
                opened = {b'/romfs.bin': payload, b'/zero': b''}.get(path)
                response = reply.pack(magic, 2 if opened is None else 0, len(opened or b''))
            else:
                assert opened is not None and 0 < n <= 256 * 1024 and at + n <= len(opened)
                response = reply.pack(magic, 0, n) + opened[at:at+n]
            # Split the header and body, as TCP may do in practice.
            conn.sendall(response[:3]); conn.sendall(response[3:12]); conn.sendall(response[12:])

with tempfile.TemporaryDirectory(prefix='brerun-nxn1-') as temporary:
    work = Path(temporary)
    exe = work / 'client'
    subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    '-no-pie','-Wl,--wrap=poll','-DIZ_PC_TIMEOUT_MS=400','-Isrc','tests/pc_reader_client.c','src/pc_reader.c','-o',exe],cwd=repo,check=True)
    def run(handler, mode):
        left, right = socket.socketpair()
        left.settimeout(4)
        failures = []
        def server():
            try: handler(left)
            except BaseException as e: failures.append(e)
        thread = threading.Thread(target=server,daemon=True); thread.start()
        try:
            subprocess.run([exe,str(right.fileno()),mode],pass_fds=(right.fileno(),),timeout=7,check=True,
                           env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'})
        finally:
            right.close(); thread.join(5); left.close()
        assert not thread.is_alive() and not failures, failures
    for mode in ('ok','short','body','bad','long','baderror','size','timeout','cancel','ok'):
        run(lambda stream: serve(stream,mode),mode)
    if len(sys.argv)>1:
        server_file = Path(sys.argv[1]).resolve()
        spec = importlib.util.spec_from_file_location('reference_nxn1',server_file)
        reference = importlib.util.module_from_spec(spec); spec.loader.exec_module(reference)
        reference.say = lambda text: None
        root = work/'library'; root.mkdir(); (root/'world').mkdir(); (root/'zero').touch()
        image = root/'romfs.bin'; image.mkdir()
        (image/'00').write_bytes(payload[:159932]); (image/'01').write_bytes(payload[159932:])
        run(lambda stream: reference.serve(stream,str(root),'local test'),'ok')
        print('Upstream NXN1 server interoperability, including split files, passed:',hashlib.sha256(server_file.read_bytes()).hexdigest())
    print('NXN1 client host tests passed (ASan/UBSan).')
