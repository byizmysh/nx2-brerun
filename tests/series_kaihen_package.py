"""Check the single-layout release ZIP and external licence tree."""
from pathlib import Path
import hashlib,sys,tempfile,zipfile
repo=Path(__file__).resolve().parents[1];sys.path.insert(0,str(repo/'tools'))
from package_kaihen import PREFIX,package
with tempfile.TemporaryDirectory(prefix='brerun-kaihen-package-') as tmp:
 root=Path(tmp);nro=root/'app.nro';licences=root/'licenses';target=root/'release.zip'
 nro.write_bytes(bytes(16)+b'NRO0'+bytes(64))
 fixtures={'LICENSE':b'GPL\n','THIRD_PARTY_NOTICES.md':b'Notices\n','THIRD_PARTY_LICENSES.txt':b'Components\n','standin/LICENSE':b'GPL module\n','common/example.txt':b'Original licence bytes\n'}
 for name,data in fixtures.items():
  p=licences/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(data)
 records=package(nro,licences,target)
 with zipfile.ZipFile(target) as z:
  assert set(z.namelist())=={PREFIX+'nx2-brerun.nro',*(PREFIX+'licenses/'+n for n in fixtures)}
  assert z.read(PREFIX+'nx2-brerun.nro')==nro.read_bytes()
  assert not any('iz2s/' in n or n.endswith('standin.nso') for n in z.namelist())
  for name,data in fixtures.items():
   path=PREFIX+'licenses/'+name
   assert z.read(path)==data and records[path]['sha256']==hashlib.sha256(data).hexdigest()
 old=target.read_bytes()
 def rejected():
  try:package(nro,licences,target)
  except ValueError:pass
  else:raise AssertionError('Malformed input was accepted')
  assert target.read_bytes()==old
 (licences/'bad').symlink_to(nro);rejected();(licences/'bad').unlink()
 (licences/'license').write_text('case collision');rejected();(licences/'license').unlink()
 (licences/'bad:name').write_text('nonportable');rejected();(licences/'bad:name').unlink()
 (licences/'LICENSE').unlink();rejected();(licences/'LICENSE').write_bytes(fixtures['LICENSE'])
 nro.write_bytes(b'bad executable');rejected()
print('kaiHEN ZIP: one NRO, exact external notices, portable paths, no extra layout/module, collisions and malformed inputs rejected before replacing output.')
