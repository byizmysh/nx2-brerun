"""Recover a stream launch using only its durable SD records."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess


def check_external_recovery(tmp, executable):
    title = 0x0100000000010000
    npdm = bytearray(192)
    npdm[:4] = b'META'
    npdm[12] = 1
    struct.pack_into('<II', npdm, 112, 128, 64)
    npdm[128:132] = b'ACI0'
    struct.pack_into('<Q', npdm, 144, title)
    files = {'exefs/main': b'original program', 'exefs/main.npdm': npdm}
    digest = hashlib.sha256()
    for name, value in sorted(files.items()):
        digest.update(name.encode() + bytes(1) + hashlib.sha256(value).digest())
    sd = Path('sdmc:')
    home = sd / 'switch/nx2-brerun/.brerun-external-v1' / f'{title:016X}' / digest.hexdigest()
    data = sd / 'switch/nx2-brerun/contents' / f'{title:016X}'
    donor = sd / 'kaihen/contents/0000000000001000'
    journal = sd / 'switch/nx2-brerun/.layered'
    for mode, cut, expected in [('usb', '', 0), ('pc', '', 0), ('early', 'journal-replaced', 91),
                                ('config', 'stream-ini-staged', 86), ('code', 'stream-code-staged', 85)]:
        card = tmp / ('stream-' + mode)
        def put(path, content):
            dest = card / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(content)
        def run(action, expected_rc=0, **env):
            result = subprocess.run([executable, action, str(home), str(data)], cwd=card,
                                    env={**os.environ, **env}, capture_output=True, text=True)
            assert result.returncode == expected_rc, (action, mode, result.returncode, result.stderr)
        for name, value in files.items():
            put(home / name, value)
        put(data / 'saves/slot-1/progress', b'player save')
        put(donor / 'romfs/original', b'donor file')
        run('stage', expected, EXTERNAL='1', CUT=cut, **({'ENDPOINT':'192.168.10.2:40000'} if mode == 'pc' else {}))
        original = (card / journal).read_bytes()
        assert b'romfs_source\texternal-image-v1\n' in original
        if mode in ('usb', 'pc'):
            config = card / donor / 'nx2.ini'
            body = config.read_bytes()
            assert (b'net:' if mode == 'pc' else b'usb:') + b'/My Game/romfs.bin' in body
            assert not (card / donor / 'romfs.bin').exists()
            for edit in (original.replace(b'external-image-v1', b'wrong'),
                         original.replace(b'external_title\t0100000000010000', b'external_title\t0100000000020000'),
                         original.replace(str(home).encode(), str(home.parent / '../elsewhere').encode())):
                put(journal, edit)
                run('restore', 1)
                assert (card / journal).read_bytes() == edit and config.read_bytes() == body
            put(journal, original)
            config.write_bytes(b'owner changed')
            run('restore', 1)
            assert config.read_bytes() == b'owner changed' and (card / journal).exists()
            config.write_bytes(body)
        run('restore')
        run('restore')
        assert not (card / journal).exists()
        assert (card / donor / 'romfs/original').read_bytes() == b'donor file'
        assert (card / data / 'saves/slot-1/progress').read_bytes() == b'player save'
        for name, value in files.items():
            assert (card / home / name).read_bytes() == value
    print('External recovery: USB and PC, offline replay, three process cutoffs, changed journal and foreign INI passed.')
