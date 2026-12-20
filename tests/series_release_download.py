"""GitHub metadata fixtures and interrupted downloads. No external network."""
import hashlib, json, subprocess, tempfile
from pathlib import Path
from update_fixture import fake
repo=Path(__file__).resolve().parents[1]
def release(tag,pre=False):
    data=fake(tag)
    name=f'nx2-brerun-v{tag}.nro'
    return dict(tag_name='v'+tag,draft=False,prerelease=pre,assets=[dict(name=name,size=len(data),
        digest='sha256:'+hashlib.sha256(data).hexdigest(),state="uploaded",browser_download_url='https://invalid.invalid/')])
with tempfile.TemporaryDirectory() as work:
    root=Path(work)
    exe=root/'transfer'
    subprocess.run(['cc','-std=gnu11','-O1','-g','-fno-sanitize-recover=all','-fsanitize=address,undefined',
                    '-no-pie','-Wall','-Wextra','-Werror','-DIZ_NUP_VERSION="1.1-57"','-Isrc','tests/release_download.c',
                    'src/app_update.c','-Wl,--wrap=curl_easy_getinfo','-lcrypto','-lcurl','-ljson-c','-o',exe],cwd=repo,check=True)
    def run(case,meta,pre=False):
        with tempfile.TemporaryDirectory(dir=root) as folder:
            cwd=Path(folder)
            app=cwd/'sdmc:/switch/nx2-brerun'
            app.mkdir(parents=True)
            active=app/'nx2-brerun.nro'
            backup=app/'nx2-brerun.nro.previous-1.1-57'
            old=fake('1.1-57')
            active.write_bytes(old)
            new=fake('1.2')
            (cwd/'input.nro').write_bytes(new)
            if case=='recovery': (app/'.layered').write_bytes(b'pending')
            (cwd/'release.json').write_bytes(meta if isinstance(meta,bytes) else json.dumps(meta).encode())
            proc=subprocess.run([exe,case,str(int(pre))],cwd=cwd,capture_output=True,timeout=10)
            assert not proc.returncode,(case,str(meta)[:160],proc.stderr)
            assert not list(app.glob('*.installing-*'))
            if case=='ok':
                assert active.read_bytes()==new and backup.read_bytes()==old
            else:
                assert active.read_bytes()==old and not backup.exists()
    for case in ('ok','short','offline','damage','cancel','oversize','recovery'):
        run(case,release('1.2'))
    run('old',release('1.0.1'))
    run('parse',[release('1.1-99',True),release('1.1-102',True),release('2.5'),
                 dict(release('2.0',True),draft=True)],True)
    base=release('1.2')
    asset=base['assets'][0]
    for wrong in (b'',b'{}{}',b'{"tag_name":', b'\x00', b'['*30+b']'*30,{},[],True,dict(base,prerelease=True),
                  dict(base,draft=True),dict(base,tag_name='v1.2\0x'),dict(base,tag_name='v2.0-rc1'),
                  dict(base,assets=[asset,asset]),dict(base,assets=[]),dict(base,assets=123)):
        run('invalid',wrong)
    for wrong in (dict(size=-1),dict(size=0),dict(size=2**31),dict(digest=None),dict(digest="sha256:"+"z"*64),
                  dict(state='new'),dict(name='../nx2-brerun-v1.2.nro'),dict(name='nx2-brerun-v1.3.nro')):
        run('invalid',dict(base,assets=[dict(asset,**wrong)]))
    run('invalid',[],True)
    run('invalid',[release('1.2')],True)
    print('PASS stable and preview releases, numeric ordering, draft exclusion, invalid metadata, CDN rules, interruptions, independent readback and recovery lock')
