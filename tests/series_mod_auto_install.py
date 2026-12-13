"""Real automatic importer + shared HTTP receiver, with crash/cancel/error queues."""
from pathlib import Path
import http.client, io, json, os, shutil, subprocess, tempfile, threading, time, zipfile

repo = Path(__file__).resolve().parents[1]
game = '0100000000010000'
with tempfile.TemporaryDirectory(prefix='brerun-auto-mods-') as tmp:
    root = Path(tmp)
    flags = ['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']
    importer = root/'import'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror',*flags,'-DIZ_MODIMPORT_TEST',
        repo/'src/layered/modimport.cpp',repo/'tests/layered_mod_import.cpp',repo/'tests/resource_faults.cpp',
        '-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write','-lminizip','-larchive','-lz','-o',importer],check=True)
    def payload(body=b'model', title=game):
        buf=io.BytesIO()
        with zipfile.ZipFile(buf,'w',compression=zipfile.ZIP_STORED) as z:
            z.writestr(zipfile.ZipInfo('atmosphere/contents/'+title+'/romfs/ObjectData/Mario.szs'),body)
        return buf.getvalue()
    def put(folder,name='Tex.zip',body=None):
        path=folder/'downloads'/name;path.parent.mkdir(parents=True,exist_ok=True)
        path.write_bytes(payload() if body is None else body);return path
    def run(folder,action='auto',name='Tex.zip',code=0,cut=None,fault=None):
        env=os.environ.copy()
        if cut:env['BRERUN_IMPORT_CUT']=cut
        if fault:env.update(fault)
        result=subprocess.run([importer,folder,action,game,name],capture_output=True,text=True,env=env)
        assert result.returncode==code,(action,name,result.returncode,result.stdout,result.stderr)
        return result.stdout
    data=root/'offline'; archive=put(data)
    before=archive.read_bytes()
    protected={data/'saves/direct/slot-1/slot_02':b'save',data/'profiles/selection.txt':b'Other\n',data/'modprofiles/Choice':b'profile'}
    for p,b in protected.items():p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b)
    assert 'result 1' in run(data)
    pack=data/'mods/Tex'; receipt=(pack/'.brerun-resource-id').read_bytes()
    assert 'result 0' in run(data,fault={'BRERUN_CARD_FULL':'1'})
    assert (pack/'.brerun-resource-id').read_bytes()==receipt and archive.read_bytes()==before
    # Deleting a mod does not cause its retained ZIP to reinstall it.
    shutil.rmtree(pack);assert 'result 0' in run(data) and not pack.exists()
    run(data,'install');assert pack.exists()
    assert all(p.read_bytes()==b for p,b in protected.items())
    # Changed archives and manual packs never authorize an automatic replacement.
    archive.write_bytes(payload(b'changed'))
    assert 'already exists' in run(data,code=1)
    assert (pack/'romfs/ObjectData/Mario.szs').read_bytes()==b'model'
    run(data,'install');assert 'result 0' in run(data)
    # The old ZIP has a historical receipt, but a different version now owns Tex.
    archive.write_bytes(before)
    assert 'already exists' in run(data,'upload',code=1)
    assert (pack/'romfs/ObjectData/Mario.szs').read_bytes()==b'changed'
    assert 'result 0' in run(data)
    shutil.rmtree(pack)
    assert 'result 1' in run(data,'upload')
    assert 'result 0' in run(data,'upload')
    assert (pack/'romfs/ObjectData/Mario.szs').read_bytes()==b'model'
    manual=root/'manual';put(manual);(manual/'mods/Tex/romfs').mkdir(parents=True)
    (manual/'mods/Tex/romfs/own').write_bytes(b'user')
    assert 'already exists' in run(manual,code=1)
    assert (manual/'mods/Tex/romfs/own').read_bytes()==b'user'
    # Upgrade from 191: recognize a complete owned pack without the new source
    # receipt. Refuse modified resources, extra files and symlinks; never overwrite.
    case=root/'legacy';put(case);run(case,'install')
    legacy=case/'mods/Tex';(legacy/'.brerun-source-zip').unlink()
    shutil.rmtree(case/'downloads/.brerun-installed')
    resource=legacy/'romfs/ObjectData/Mario.szs';ownership=(legacy/'.brerun-resource-id').read_bytes()
    resource.write_bytes(b'edited');run(case,code=1);assert resource.read_bytes()==b'edited'
    resource.write_bytes(b'model');(legacy/'romfs/extra').write_bytes(b'keep')
    run(case,code=1);assert (legacy/'romfs/extra').read_bytes()==b'keep';(legacy/'romfs/extra').unlink()
    resource.unlink();resource.symlink_to(manual/'mods/Tex/romfs/own')
    run(case,code=1);resource.unlink();resource.write_bytes(b'model')
    assert 'result 0' in run(case) and (legacy/'.brerun-resource-id').read_bytes()==ownership
    assert not (legacy/'.brerun-source-zip').exists() and resource.read_bytes()==b'model'
    assert 'result 0' in run(case,fault={'BRERUN_CARD_FULL':'1'})
    # Every importer publication boundary is recoverable without duplicate installs.
    for cut in ['stage','file','before-publish','published','before-remember','remembered']:
        case=root/cut;source=put(case)
        run(case,code=77,cut=cut)
        run(case)
        target=case/'mods/Tex/romfs/ObjectData/Mario.szs'
        assert target.read_bytes()==b'model' and source.read_bytes()==payload()
        assert not (case/'.brerun-mod-import').exists()
        assert 'result 0' in run(case)
    # A partial owned completion marker is finished after verifying the published receipt.
    case=root/'partial-marker';put(case);run(case,code=77,cut='before-remember')
    record=(case/'mods/Tex/.brerun-source-zip').read_bytes()
    h=14695981039346656037
    for byte in record:h=((h^byte)*1099511628211)&((1<<64)-1)
    h=((h^255)*1099511628211)&((1<<64)-1)
    marker=case/'downloads/.brerun-installed'/f'{h:016x}'/'owner';marker.parent.mkdir()
    marker.write_bytes(record[:13]);assert 'result 0' in run(case);assert marker.read_bytes()==record
    case=root/'record-full';put(case)
    run(case,code=1,fault={'BRERUN_WRITE_FULL':'.brerun-installed/'})
    assert not (case/'mods/Tex').exists();run(case)
    # Cancellation rolls back a staged extraction; the complete original ZIP stays resumable.
    case=root/'cancel';source=put(case,body=payload(b'x'*(2*1024*1024)))
    run(case,'auto-stop',code=1);assert not (case/'mods/Tex').exists()
    assert not (case/'.brerun-mod-import').exists();run(case)
    # One broken ZIP cannot block later ZIPs, and neither partial uploads nor saves are imported.
    case=root/'batch';put(case,'a.zip');put(case,'b.zip',payload(title='01006BB00C6F0000'))
    put(case,'c.zip',payload(b'CRC-model').replace(b'CRC-model',b'BAD-model',1));put(case,'d.zip')
    put(case,'partial.zip.part',b'PK\3\4incomplete')
    report=run(case,'auto-all');assert '2 installed; 2 need attention' in report,report
    assert 'TitleID' in report and 'CRC' in report
    assert sorted(p.name for p in (case/'mods').iterdir())==['a','d']
    report=run(case,'auto-all');assert '0 installed; 2 need attention' in report
    case=root/'foreign';put(case);ledger=case/'downloads/.brerun-installed';ledger.mkdir()
    (ledger/'owner').write_text('foreign')
    run(case,code=1);assert (ledger/'owner').read_text()=='foreign' and not (case/'mods/Tex').exists()
    print('Automatic inbox import: unchanged ZIPs, deletion, explicit replacement, mixed errors, cancellation, full card and crash recovery passed.',flush=True)

    objects=[]
    for source in ['tests/transfer_server.c',*[f'src/{f}.c' for f in
        ['transfer','switch_archive','nup_parts','nup','nup_lz4b','mod_ftp','mod_ftp_protocol','mod_ftp_vfs']]]:
        obj=root/(Path(source).stem+'.o');objects.append(obj)
        subprocess.run(['cc','-std=gnu17',*flags,'-pthread','-DIZ_TEST_AUTO_MODS','-I'+str(repo/'src'),'-c',repo/source,'-o',obj],check=True)
    exe=root/'server'
    subprocess.run(['g++','-std=c++17',*flags,'-pthread',*objects,repo/'src/layered/modimport.cpp',
        '-lminizip','-larchive','-lz','-lzstd','-o',exe],check=True)
    server_root=root/'http';server_root.mkdir()
    p=subprocess.Popen([exe,server_root],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,
                       env={**os.environ,'BRERUN_SLOW_INSTALL':'1'})
    def command(text):
        p.stdin.write(text+'\n');p.stdin.flush();return p.stdout.readline().strip()
    def start(mode='mods1'):
        global port,code
        _,port,code=command(mode+' 42').split();port=int(port)
    def request(method,path,body=None,headers=None):
        c=http.client.HTTPConnection('127.0.0.1',port,timeout=30)
        try:
            c.request(method,path,body,headers or {});r=c.getresponse();return r.status,r.read()
        finally:c.close()
    def upload(name,body,pin=None):
        return request('POST','/upload',body,{'X-BrewRun-Code':pin or code,'X-BrewRun-Name':name,
            'X-BrewRun-Size':str(len(body)),'X-BrewRun-Key':'0123456789abcdef01234567','X-BrewRun-Offset':'0'})
    try:
        start();body=payload();good=server_root/'mods1/mods/good/romfs/ObjectData/Mario.szs'
        assert upload('denied.zip',body,'0000')[0]==403 and not good.exists()
        queue=''.join(f'{len(body)}\t{name}\n' for name in ['good.zip','wrong.zip','next.zip'])
        assert request('POST','/queue',queue.encode(),{'X-BrewRun-Code':code})[0]==200
        status,message=upload('good.zip',body);assert status==201 and b'Mod installed' in message
        assert good.read_bytes()==b'model'
        assert (server_root/'mods1/downloads/good.zip').read_bytes()==body
        assert not (server_root/'mods1/profiles/selection.txt').exists()
        status,message=upload('wrong.zip',payload(title='01006BB00C6F0000'));assert status==422 and b'TitleID' in message
        assert upload('next.zip',body)[0]==201
        assert [item['state'] for item in json.loads(command('queue 0'))['items']]==[7,4,7]
        saved=(good.parents[2]/'.brerun-resource-id').read_bytes()
        assert upload('good.zip',body)[0]==409
        # Explicitly uploading again reinstalls a deleted mod, while ordinary
        # inbox refreshes above preserve the user's decision to delete it.
        shutil.rmtree(good.parents[2])
        (server_root/'mods1/downloads/good.zip').unlink()
        assert upload('good.zip',body)[0]==201 and good.read_bytes()==b'model'
        saved=(good.parents[2]/'.brerun-resource-id').read_bytes()
        start();assert (good.parents[2]/'.brerun-resource-id').read_bytes()==saved
        assert upload('restart.zip',body)[0]==201
        # Stop the actual receiver while its importer is extracting, then recover
        # the complete ZIP on the next Mods visit. No success reply is invented.
        buf=io.BytesIO()
        with zipfile.ZipFile(buf,'w') as z:
            for i in range(20):z.writestr(f'romfs/file{i}',b'v'*65536)
        stopped_result=[]
        def sending():
            try:stopped_result.append(upload('stop.zip',buf.getvalue()))
            except (OSError,http.client.HTTPException) as error:stopped_result.append(type(error).__name__)
        sender=threading.Thread(target=sending);sender.start()
        for attempt in range(100):
            state=json.loads(command('queue 0'))
            if any(item['name']=='stop.zip' and item['state']==6 for item in state['items']) and \
                (server_root/'mods1/.brerun-mod-import/new/romfs/file0').exists():break
            time.sleep(.01)
        else:raise AssertionError('Importer did not enter Installing')
        start();sender.join(timeout=10);assert not sender.is_alive() and stopped_result
        folder=server_root/'mods1'
        assert not (folder/'mods/stop').exists() and not (folder/'.brerun-mod-import').exists()
        assert (folder/'downloads/stop.zip').read_bytes()==buf.getvalue()
        assert not any(isinstance(r,tuple) and r[0]==201 for r in stopped_result)
        run(folder,'auto-all')
        assert len(list((folder/'mods/stop/romfs').iterdir()))==20
        assert upload('after-stop.zip',body)[0]==201
        print('Shared HTTP: PIN gate, automatic verified publication, accurate installed/failed queue, collision, subsequent uploads and restart passed.',flush=True)
    finally:
        if p.poll() is None:command('quit 0')
        assert p.wait(timeout=10)==0
print('Automatic mod installation passed under ASan/UBSan.')
