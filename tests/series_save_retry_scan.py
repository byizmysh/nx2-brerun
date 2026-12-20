"""Refuse incomplete save searches, retain interrupted copies and retry without rewriting."""
from pathlib import Path
import subprocess as sp
import tempfile

repo=Path(__file__).resolve().parents[1]
title=Path('sdmc:/switch/nx2-brerun/contents/0100000000010000')
user='0123456789abcdef0123456789abcdef'
failed=[]
with tempfile.TemporaryDirectory() as work:
    folder=Path(work)
    exe=folder/'scan'
    sp.run(['cc','-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-Isrc','-ffunction-sections',
            '-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined','-no-pie',
            '-fno-sanitize-recover=all','tests/save_retry_scan.c','src/save_backup.c','-lcrypto',
            '-Wl,--wrap=opendir,--wrap=readdir,--wrap=closedir,--wrap=renameat2','-o',exe],cwd=repo,check=True)
    for mode in ('import','restore'):
        for prepared in (False,True):
            for fault in ('open','short','read','end','close'):
                card=folder/f'{mode}-{prepared}-{fault}'
                root=card/title
                saves=root/'saves'
                source=saves/('direct/slot-1' if mode=='import' else 'slot-1/'+user)/'progress.bin'
                source.parent.mkdir(parents=True)
                source.write_bytes(b'progress'*4097)
                for leaf in ('backups','saves/direct','mods','downloads','profiles'):
                    (root/leaf).mkdir(exist_ok=True)
                (root/'backups'/'keep').write_bytes(b'unrelated backup')
                target=saves/'slot-2'
                def run(option):
                    return sp.run([exe,mode,option],cwd=card,timeout=10).returncode
                def inventory():
                    return {str(p.relative_to(root)):(p.stat().st_ino,p.read_bytes() if p.is_file() else None)
                            for p in root.rglob('*')}
                if prepared:
                    assert run('prepare')==0
                    payload,=(p for p in root.rglob('progress.bin') if p!=source)
                    inode=payload.stat().st_ino
                before=inventory()
                status=run(fault)
                if status or target.exists() or before!=inventory():
                    failed.append(card.name)
                    continue
                assert run('retry')==0
                progress=target/user/'progress.bin'
                assert progress.read_bytes()==source.read_bytes()==b'progress'*4097
                if prepared:
                    assert progress.stat().st_ino==inode
                assert (root/'backups'/'keep').read_bytes()==b'unrelated backup'
assert not failed, failed
print("20 import and restore faults passed with and without a ready copy. Original and backup preserved, same payload reused.")
