"""Exercise the real FTP protocol, restricted VFS and upload recovery over TCP."""
from pathlib import Path
import ftplib, io, os, socket, struct, subprocess, tempfile, time
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
 root=Path(work); data=root/'game'; atmosphere=root/'contents/0100000000001000/romfs'
 data.mkdir(); (data/'saves/slot-1').mkdir(parents=True); (data/'saves/slot-1/secret').write_bytes(b'save')
 subprocess.run(['cc','-std=gnu17','-Wall','-Werror','-I'+str(repo/'src'),'-I'+str(root),str(repo/'tests/ips_controls.c'),'-o',str(root/'controls')],check=True)
 subprocess.run([root/'controls'],check=True)
 exe=root/'server'
 subprocess.run(['cc','-std=gnu17','-O1','-g','-pthread','-I'+str(repo/'src'),str(repo/'tests/mod_ftp_server.c'),*[str(repo/'src'/f) for f in ['mod_ftp.c','mod_ftp_vfs.c','mod_ftp_protocol.c']],'-o',str(exe)],check=True)
 def start(ips=False):
  with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
  process=subprocess.Popen([exe,data,'--ips' if ips else atmosphere,str(port)],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
  assert process.stdout.readline().strip()=='ready'
  return process,port
 def connect(port):
  f=ftplib.FTP();f.connect('127.0.0.1',port,timeout=4);f.login();return f
 def denied(fn):
  try:fn()
  except ftplib.error_perm:return
  raise AssertionError('Forbidden operation was accepted')
 def stop(p):p.communicate('\n',timeout=5);assert p.returncode==0
 p,port=start();f=connect(port)
 try:
  # The mod endpoint works immediately, with no USER/PASS exchange.
  raw=ftplib.FTP();raw.connect('127.0.0.1',port,timeout=4)
  assert raw.pwd()=='/'
  raw.storbinary('STOR /downloads/no-login.zip',io.BytesIO(b'public'))
  assert (data/'downloads/no-login.zip').read_bytes()==b'public'
  # Clients that still send their own USER/PASS also connect without credentials.
  assert raw.sendcmd('USER client-default').startswith('230')
  assert raw.sendcmd('PASS unused').startswith('230')
  raw.delete('/downloads/no-login.zip');raw.quit()
  assert {x.strip('/') for x in f.nlst('/')}=={'mods','downloads','atmosphere'}
  assert list(f.mlsd('/atmosphere'))==[]
  f.mkd('/mods/Translation');f.mkd('/mods/Translation/romfs')
  for name in ['/mods/Translation/romfs/text.txt','/downloads/pack.zip','/atmosphere/text.txt']:
   f.storbinary('STOR '+name,io.BytesIO(b'resources'));buf=io.BytesIO();f.retrbinary('RETR '+name,buf.write);assert buf.getvalue()==b'resources'
  f.storbinary('STOR /atmosphere/text.txt',io.BytesIO(b'replaced'))
  assert (atmosphere/'text.txt').read_bytes()==b'replaced'
  denied(lambda:f.retrbinary('RETR /saves/slot-1/secret',lambda x:None))
  denied(lambda:f.retrbinary('RETR /mods/../saves/slot-1/secret',lambda x:None))
  os.symlink(data/'saves/slot-1',data/'mods/link')
  denied(lambda:f.storbinary('STOR /mods/link/secret',io.BytesIO(b'bad')))
  denied(lambda:f.rename('/atmosphere/text.txt','/mods/Translation/romfs/text.txt'))
  # Disconnect the control session while a replacement is incomplete.
  f.voidcmd('TYPE I');stream=f.transfercmd('STOR /atmosphere/text.txt');stream.sendall(b'partial')
  g=connect(port)
  denied(lambda:g.storbinary('STOR /atmosphere/text.txt',io.BytesIO(b'collision')))
  denied(lambda:g.storbinary('STOR /atmosphere/TEXT.TXT',io.BytesIO(b'collision')))
  denied(lambda:g.delete('/atmosphere/text.txt'))
  f.close();time.sleep(.2);stream.close();g.quit()
  assert (atmosphere/'text.txt').read_bytes()==b'replaced'
  f=connect(port)
  f.storbinary('STOR /atmosphere/text.txt',io.BytesIO(b'complete'))
  assert (atmosphere/'text.txt').read_bytes()==b'complete'
  # Stop while transfer is open: worker exit must roll back, not publish partial bytes.
  stream=f.transfercmd('STOR /atmosphere/text.txt');stream.sendall(b'partial-again')
  stop(p);stream.close();f.close()
  assert (atmosphere/'text.txt').read_bytes()==b'complete'
  assert not list((data/'.brerun-mod-upload-v1').iterdir())
  # Simulate loss after moving the original aside; reopening restores it.
  txn=data/'.brerun-mod-upload-v1/u000000aa';txn.mkdir();(txn/'target').write_text('/atmosphere/text.txt')
  (atmosphere/'text.txt').rename(txn/'backup');(txn/'payload').write_bytes(b'pending')
  p,port=start();assert (atmosphere/'text.txt').read_bytes()==b'complete';stop(p)
  # Simulate loss after publication but before cleanup.
  txn.mkdir();(txn/'target').write_text('/atmosphere/text.txt');(txn/'backup').write_bytes(b'old')
  p,port=start();assert (atmosphere/'text.txt').read_bytes()==b'complete';stop(p)
  p,port=start(ips=True);f=connect(port)
  assert {x.strip('/') for x in f.nlst('/')}=={'ips'}
  f.mkd('/ips/Test')
  inbox=data/'downloads/ips'
  paths=['/ips/Test/1122aabb.ips','/ips/AA22.IPS32','/ips/Test.pchtxt']
  for path in paths:
   f.storbinary('STOR '+path,io.BytesIO(b'patch'))
  os.symlink(data/'saves/slot-1',inbox/'link')
  for path in ['/ips/bad.zip','/ips/0000.ips','/ips/no.ips32','/ips/link/1122.ips',
               '/saves/1100.ips','/mods/1122.ips','/downloads/1122.ips','/atmosphere/1122.ips',paths[0]]:
   denied(lambda:f.storbinary('STOR '+path,io.BytesIO(b'bad')))
  denied(lambda:f.delete(paths[0]))
  denied(lambda:f.rename(paths[0],'/ips/1122.ips'))
  f.voidcmd('TYPE I');stream=f.transfercmd('STOR /ips/EEFF.ips');stream.sendall(b'partial')
  out,_=p.communicate('\n',timeout=5);stream.close();f.close()
  assert p.returncode==0 and out.splitlines()==[str(data/'downloads')+name for name in paths]
  assert not (inbox/'EEFF.ips').exists() and (inbox/'Test/1122aabb.ips').read_bytes()==b'patch'
  assert (data/'saves/slot-1/secret').read_bytes()==b'save'
 finally:
  f.close()
  if p.poll() is None:stop(p)
print('FTP: no-login access and legacy client commands, real transfers, listing, overwrite, collision, restricted roots, symlinks, interrupted upload, stop and restart recovery passed.')
