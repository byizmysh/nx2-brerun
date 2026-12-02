"""Inject process termination at each write, publication and recovery boundary."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time

root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    tmp=Path(work); exe=tmp/'tool'; store=tmp/'db';store.mkdir()
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror','-O2','-DPG_TEST','tests/profile_group.cpp',
                    'experiments/profile-group/group.cpp','-lcrypto','-o',exe],cwd=root,check=True)
    def cmd(action,loc=store,*args,rc=0,**env):
        result=subprocess.run([exe,action,loc,*args],capture_output=True,text=True,env={**os.environ,**env})
        assert result.returncode==rc,(action,args,env,rc,result.returncode,result.stdout,result.stderr)
        return result.stdout.strip()
    def read(loc=store):
        rows=cmd('read',loc).splitlines()
        return tuple(map(int,rows[0].split())),{a:(int(b),int(c)) for a,b,c in map(str.split,rows[1:])}
    def coherent(loc,gen,value):
        (actual,_,_),rows=read(loc)
        assert actual==gen and rows=={'progress/round.bin':(140000,ord(value)),'inventory/tokens.bin':(42,ord(value)),'empty.bin':(0,-1)}
    cmd('write',store,'A'); coherent(store,1,'A')
    for point,calls in [('stage-created',1),('owner-written',1),('before-write',4),('after-write',4),('file-sync',3),
                        ('file-closed',3),('before-manifest',1),('manifest-created',1),('manifest-body',1),('manifest-sealed',1),('manifest-written',1),('ready',1),
                        ('before-publish',1),('published',1),('commit-synced',1)]:
        for i in range(1,calls+1):
            area=tmp/f'{point}-{i}';shutil.copytree(store,area)
            cmd('write',area,'B',rc=70,CUT=point,AT=str(i))
            done=point in ('published','commit-synced')
            coherent(area,2 if done else 1,'B' if done else 'A')
            cmd('compact',area)
            assert not list(area.glob('.pending-*'))
            cmd('write',area,'C');coherent(area,3 if done else 2,'C')
    for mode in ('traverse','duplicate','parent'):
        cmd('write',store,'B',rc=2,MODE=mode)
    for reason,expected in [('no-space',4),('write-error',1),('manifest-sync-error',1),('stage-sync-error',1)]:
        cmd('write',store,'B',rc=expected,FAIL=reason);coherent(store,1,'A')
    cmd('write',store,'B',rc=5,FAIL='sync-error'); coherent(store,2,'B')
    for bad in ('manifest','0000.bin','0001.bin','0002.bin'):
        area=tmp/('bad-'+bad);shutil.copytree(store,area)
        member=area/'gen-0000000000000002'/bad
        member.write_bytes(member.read_bytes()+b'x')
        assert read(area)[0]==(1,1,3)
        for point in ('recover-scan','recover-rejected','recover-selected'):
            cmd('read',area,rc=70,CUT=point,AT='1')
            assert read(area)[0]==(1,1,3)
        cmd('write',area,'D');coherent(area,3,'D')
    # Damage to every published copy must not initialize a new empty profile.
    area=tmp/'damaged';shutil.copytree(store,area)
    for m in area.glob('gen-*/manifest'): m.write_bytes(b'bad')
    cmd('read',area,rc=2);cmd('write',area,'D',rc=2)
    for _ in range(2): cmd('read',store,rc=70,CUT='recover-scan',AT='1')
    coherent(store,2,'B')
    # Two independent processes share the same old generation and publication window.
    barrier=tmp/'publish'
    processes=[subprocess.Popen([exe,'write',store,value],env={**os.environ,'BARRIER':str(barrier)}) for value in ('C','D')]
    for _ in range(600):
        if len(list(tmp.glob('publish.*')))==2: break
        time.sleep(.005)
    assert len(list(tmp.glob('publish.*')))==2
    barrier.touch();assert sorted(p.wait(timeout=5) for p in processes)==[0,3]
    assert read(store)[0]==(3,0,3)
    cmd('compact',store,rc=70,CUT='old-retired',AT='1')
    cmd('compact',store,rc=70,CUT='reclaim-unlink',AT='1')
    cmd('compact',store);assert len(list(store.glob('gen-*')))==2 and not list(store.glob('.retired-*'))
    cmd('write',store,'E',MODE='drop');assert read(store)[0]==(4,0,1)
    cmd('write',store,'F',MODE='empty');assert read(store)==((5,0,0),{})
    (store/'private').write_bytes(b'keep');cmd('compact',store);assert (store/'private').read_bytes()==b'keep'
    foreign=store/'.pending-0101010101010101';foreign.mkdir();(foreign/'0000.bin').write_bytes(b'mine')
    cmd('compact',store,rc=1);assert (foreign/'0000.bin').read_bytes()==b'mine'
print('Profile group: all writes and commit boundaries, fallback, readers, corrupt media, space and concurrent publication passed.')
