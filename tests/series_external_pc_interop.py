"""Run with nx2-usb-romfs/tools/net_image_server.py as the sole positional argument."""
from pathlib import Path
import hashlib, importlib.util, os, socket, struct, subprocess, sys, tempfile, threading

repo = Path(__file__).resolve().parents[1]
if len(sys.argv) != 2:
    raise SystemExit('Pass the local path of the upstream net_image_server.py reference implementation.')
reference = Path(sys.argv[1]).resolve()
spec = importlib.util.spec_from_file_location('reference_nxn1', reference)
server = importlib.util.module_from_spec(spec); spec.loader.exec_module(server)
server.say = lambda text: None
with tempfile.TemporaryDirectory(prefix='brerun-external-pc-') as name:
    work=Path(name); share=work/'share'; game=share/'set/prepared'; (game/'exefs').mkdir(parents=True)
    cache=work/'cache';cache.mkdir()
    meta=bytearray(192);meta[:4]=b'META';meta[12]=1;struct.pack_into('<II',meta,0x70,128,64)
    meta[128:132]=b'ACI0';struct.pack_into('<Q',meta,144,0x0400000000001000)
    (game/'exefs/main.npdm').write_bytes(meta)
    (game/'exefs/main').write_bytes(bytes(i%251 for i in range(500111)))
    (game/'info.txt').write_bytes(b'test game\n')
    image=game/'romfs.bin';image.mkdir();part=bytearray(b'a'*500);part[:80]=bytes(80)
    for at in (0,8,24,40,56,72):struct.pack_into('<Q',part,at,80)
    (image/'00').write_bytes(part);(image/'01').write_bytes(b'b'*500)
    exe=work/'interop'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-omit-frame-pointer','-fsanitize=address,undefined',
                    '-no-pie','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Isrc',
                    'tests/external_pc_interop.c','src/external_pc.c','src/pc_reader.c','src/external_cache.c',
                    'src/external_source.c','src/nup.c','src/virtual_romfs.c',
                    '-Wl,--gc-sections,--wrap=connect','-lcrypto','-lzstd','-o',exe],cwd=repo,check=True)
    errors=[]
    with socket.socket() as listener:
        listener.bind(('127.0.0.1',0));listener.listen(2);listener.settimeout(8)
        port=listener.getsockname()[1]
        def serve():
            try:
                for _ in range(2):
                    conn,_=listener.accept();conn.settimeout(5);server.serve(conn,str(share),'test')
            except BaseException as e: errors.append(e)
        thread=threading.Thread(target=serve,daemon=True);thread.start()
        dest=Path(subprocess.check_output([exe,f'192.168.2.7:{port}',cache],text=True,timeout=12,
                  env={**os.environ,'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'}).strip())
        thread.join(6);assert not thread.is_alive() and not errors,errors
    assert dest.parent == cache/'0400000000001000' and not (dest/'romfs.bin').exists()
    for leaf in ('exefs/main','exefs/main.npdm','info.txt'):
        assert (dest/leaf).read_bytes() == (game/leaf).read_bytes()
    print('PC reference server to scan and verified cache, split image reads, reconnection and cleanup passed.')
    print('Reference SHA-256:',hashlib.sha256(reference.read_bytes()).hexdigest())
