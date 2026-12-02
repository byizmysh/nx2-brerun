"""Verify a disposable, mounted microSD with mixed and intact system libraries."""
from pathlib import Path
import hashlib
import json
import subprocess
import sys
import tempfile

checker = Path(__file__).resolve().parents[1]/'tools/sd_update.py'
with tempfile.TemporaryDirectory() as work:
    scratch = Path(work)
    card = scratch/'card'
    lib = card/'kaihen/lib'
    lib.mkdir(parents=True)
    path = card/'kaihen/system.json'
    def run(status, text):
        p=subprocess.run([sys.executable,checker,'verify-system',card],capture_output=True,text=True)
        assert p.returncode==status and text in p.stdout+p.stderr,(p.stdout,p.stderr)
        assert not (card/'.nx2-brerun-update').exists()
    run(1,'system.json')
    sample=b'public test library'
    entry={'path':'kaihen/lib/libtest.so.1','size':len(sample),'sha256':hashlib.sha256(sample).hexdigest()}
    component={'name':'test','version':'1.0','files':[entry]}
    doc={'version':'20261201.1','components':[component]}
    def write(): path.write_text(json.dumps(doc))
    write();run(1,'missing')
    target=card/entry['path'];target.write_bytes(sample);run(0,'verified against system.json: 1')
    target.write_bytes(sample.upper());run(1,'SHA-256 mismatch');target.write_bytes(b'');run(1,'size mismatch')
    original=scratch/'outside';original.write_bytes(sample);target.unlink();target.symlink_to(original);run(1,'Unexpected file type');target.unlink()
    lib.rmdir();lib.symlink_to(scratch);run(1,'Unexpected file type');lib.unlink();lib.mkdir();target.write_bytes(sample)
    for wrong in ('kaihen/lib/../system.json','/etc/passwd','kaihen/lib/sub/file.so','kaihen/lib/C:\\x'):
        entry['path']=wrong;write();run(1,'Invalid or duplicate library entry')
    entry['path']='kaihen/lib/libtest.so.1';component['files'].append(dict(entry,path='kaihen/lib/LIBTEST.SO.1'));write();run(1,'Invalid or duplicate library entry');component['files'].pop()
    doc['components'].append(component);write();run(1,'Duplicate component');doc['components'].pop()
    path.write_text(' '*550000);run(1,'exceeds');path.write_text('{');run(1,'Expecting');assert original.read_bytes()==sample and target.read_bytes()==sample
print('Read-only kaiHEN library verification: missing, wrong bytes and size, duplicate, malformed manifest, path escape and symlink cases passed.')
