"""Real 7z codecs, solid streams, resource checks, recovery and HTTP auto-install."""
from pathlib import Path
import hashlib, http.client, json, os, shutil, subprocess, tempfile, urllib.parse, struct, zlib

repo = Path(__file__).resolve().parents[1]
game = '0100000000010000'
archive_library = os.environ.get('BRERUN_TEST_LIBARCHIVE', '-larchive')
flags = ['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']
with tempfile.TemporaryDirectory(prefix='brerun-7z-') as tmp:
    root = Path(tmp); serial = 0
    importer = root/'import'
    subprocess.run(['g++','-std=c++17','-Wall','-Wextra','-Werror',*flags,'-DIZ_MODIMPORT_TEST',
        repo/'src/layered/modimport.cpp',repo/'tests/layered_mod_import.cpp',repo/'tests/resource_faults.cpp',
        '-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write','-lminizip',archive_library,'-llzma','-lbz2','-lz','-o',importer],check=True)
    def make(entries=None,method='LZMA2',solid=True,extra=()):
        global serial
        serial += 1; folder=root/('source'+str(serial)); folder.mkdir()
        entries = entries if entries is not None else {'atmosphere/contents/'+game+'/romfs/ObjectData/Mario.szs':b'model'}
        for name,value in entries.items():
            path=folder/name; path.parent.mkdir(parents=True,exist_ok=True)
            if isinstance(value,tuple): path.symlink_to(value[0])
            else: path.write_bytes(value)
        archive=root/(str(serial)+'.7z')
        subprocess.run(['7z','a','-t7z','-m0='+method,'-ms='+('on' if solid else 'off'),'-snl',*extra,str(archive),'.'],
                       cwd=folder,check=True,stdout=subprocess.DEVNULL,stderr=subprocess.PIPE)
        return archive.read_bytes()
    def put(folder,body,name='Tex.7z'):
        p=folder/'downloads'/name;p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(body);return p
    def run(folder,action='auto',name='Tex.7z',code=0,**env):
        p=subprocess.run([importer,folder,action,game,name],env={**os.environ,**env},capture_output=True,text=True)
        assert p.returncode==code,(action,name,p.returncode,p.stdout,p.stderr)
        return p.stdout
    bodies={}
    for method,solid in [('LZMA2',True),('LZMA2',False),('LZMA',True),('Copy',False),('BZip2',True),('Deflate',True),('PPMd',True)]:
        case=root/(method+str(solid));files={'Pack/romfs/UI/text':b'model'*30000,'Pack/romfs/Text-Ω.dat':b'UTF-8',
                                          'Pack/romfs/empty':b'','README.md':b'Author notes','Pack/about.txt':b'Example'}
        body=make(files,method,solid);bodies[method]=body;original=put(case,body,'Tex.7Z')
        protected={case/'saves/slot-1/progress':b'save',case/'profiles/selection.txt':b'Other\n'}
        for p,b in protected.items():p.parent.mkdir(parents=True,exist_ok=True);p.write_bytes(b)
        assert 'result 1' in run(case,name='Tex.7Z')
        assert original.read_bytes()==body
        assert (case/'mods/Tex/romfs/UI/text').read_bytes()==files['Pack/romfs/UI/text']
        assert (case/'mods/Tex/romfs/Text-Ω.dat').read_bytes()==b'UTF-8'
        assert (case/'mods/Tex/romfs/empty').stat().st_size==0
        assert all(p.read_bytes()==b for p,b in protected.items())
        receipt=(case/'mods/Tex/.brerun-resource-id').read_bytes()
        assert 'result 0' in run(case,name='Tex.7Z',BRERUN_CARD_FULL='1')
        assert (case/'mods/Tex/.brerun-resource-id').read_bytes()==receipt
        shutil.rmtree(case/'mods/Tex');run(case,name='Tex.7Z');assert not (case/'mods/Tex').exists()
    run(case,'delete-archive',name='Tex.7Z');assert not original.exists()
    print('7z: LZMA/LZMA2 solid/non-solid, Copy, BZip2, Deflate, PPMd, Unicode, empty files and unchanged archives passed.',flush=True)

    good=make({'romfs/UI/text':b'original'})
    case=root/'faults';put(case,good);run(case)
    original=case/'mods/Tex/romfs/UI/text'
    bad_cases=[make({'romfs/UI/x':b'a','romfs/ui/y':b'b'}),make({'romfs/../outside':b'x'}),
               make({'romfs/link':('/etc/passwd',)}),make({'romfs/code/main':b'code'}),
               make({'romfs/texture':b'\x7fELFexecutable'}),make({'contents/01006BB00C6F0000/romfs/file':b'x'}),
               make({'romfs/file':b'x','another/romfs/file':b'y'}),make({'romfs/file':b'x','exefs/main':b'code'}),
               make(extra=['-psecret','-mhe=on']),make(extra=['-psecret','-mhe=off']),good[:-8],b'not a 7z file']
    # Keep a valid plain 7z header/CRC but inject a real traversal entry.
    traversal=bytearray(make({'romfs/ok/xx':b'x'},'Copy',False,extra=['-mhc=off']))
    old='romfs/ok/xx'.encode('utf-16le');new='romfs/../xx'.encode('utf-16le')
    at=traversal.index(old);traversal[at:at+len(old)]=new
    header_at=32+struct.unpack_from('<Q',traversal,12)[0]
    struct.pack_into('<I',traversal,28,zlib.crc32(traversal[header_at:]))
    struct.pack_into('<I',traversal,8,zlib.crc32(traversal[12:32]));bad_cases.append(bytes(traversal))
    crc=bytearray(make({'romfs/file':b'CRC-test-payload'},'Copy',False,extra=['-mhc=off']))
    at=crc.index(b'CRC-test-payload');crc[at]^=1;bad_cases.append(bytes(crc))
    for body in bad_cases:
        put(case,body);run(case,'install',code=1);run(case,'recover')
        assert original.read_bytes()==b'original' and not (case/'.brerun-mod-import').exists()
    replacement=make({'romfs/UI/text':b'replacement'})
    put(case,replacement);run(case,'changed',code=1);run(case,'game-changed',code=1)
    run(case,'install',code=1,BRERUN_CARD_FULL='1')
    run(case,'install',code=1,BRERUN_WRITE_FULL='/new/romfs/UI/text')
    assert original.read_bytes()==b'original'
    for cut in ['stage','file','before-publish','published','before-remember','remembered']:
        case=root/('cut-'+cut);put(case,good)
        run(case,code=77,BRERUN_IMPORT_CUT=cut);run(case)
        assert (case/'mods/Tex/romfs/UI/text').read_bytes()==b'original'
        assert not (case/'.brerun-mod-import').exists()
    case=root/'cancel';put(case,bodies['LZMA2']);run(case,'auto-stop',code=1);run(case)
    print('7z: CRC, truncation, encryption, unsafe resources, case collisions, wrong game, full card, cancellation and all publication cuts passed.',flush=True)

    objects=[]
    for source in ['tests/transfer_server.c',*[f'src/{f}.c' for f in
        ['transfer','switch_archive','nup_parts','nup','nup_lz4b','mod_ftp','mod_ftp_protocol','mod_ftp_vfs']]]:
        obj=root/(Path(source).stem+'.o');objects.append(obj)
        subprocess.run(['cc','-std=gnu17',*flags,'-pthread','-DIZ_TEST_AUTO_MODS','-I'+str(repo/'src'),'-c',repo/source,'-o',obj],check=True)
    exe=root/'server'
    subprocess.run(['g++','-std=c++17',*flags,'-pthread',*objects,repo/'src/layered/modimport.cpp',
        '-lminizip',archive_library,'-llzma','-lbz2','-lz','-lzstd','-o',exe],check=True)
    server_root=root/'http';server_root.mkdir()
    p=subprocess.Popen([exe,server_root],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    def command(text):
        p.stdin.write(text+'\n');p.stdin.flush();return p.stdout.readline().strip()
    def start(mode='mods1'):
        global port,code
        _,port,code=command(mode+' 42').split();port=int(port)
    def request(method,path,body=None,headers=None):
        c=http.client.HTTPConnection('127.0.0.1',port,timeout=30)
        try:c.request(method,path,body,headers or {});r=c.getresponse();return r.status,r.read()
        finally:c.close()
    def fields(name,body,offset=None):
        h={'X-BrewRun-Code':code,'X-BrewRun-Name':urllib.parse.quote(name),'X-BrewRun-Size':str(len(body)),
           'X-BrewRun-Key':hashlib.sha256(body).hexdigest()[:24]}
        if offset is not None:h['X-BrewRun-Offset']=str(offset)
        return h
    def upload(name,body,offset=0):return request('POST','/upload',body[offset:],fields(name,body,offset))
    try:
        start();status,html=request('GET','/');assert status==200 and b".zip,.7z" in html and b'(?:zip|7z)' in html
        queue=''.join(f'{len(body)}\t{name}\n' for name,body in [('good.7z',good),('wrong.7z',bad_cases[5]),('next.7Z',bodies['LZMA2'])])
        assert request('POST','/queue',queue.encode(),{'X-BrewRun-Code':code})[0]==200
        assert upload('good.7z',good)[0]==201
        assert upload('wrong.7z',bad_cases[5])[0]==422
        assert upload('next.7Z',bodies['LZMA2'])[0]==201
        assert [x['state'] for x in json.loads(command('queue 0'))['items']]==[7,4,7]
        for name,body in [('crc.7z',bad_cases[-1]),('truncated.7z',good[:-1]),('fake.zip',good)]:
            assert upload(name,body)[0]==422 and not (server_root/'mods1/mods'/name.rsplit('.',1)[0]).exists()
        # Header CRC and offset overflow must be rejected before publication.
        for index in (8,12,20,28):
            bad=bytearray(good);bad[index]^=0x80
            assert upload('header'+str(index)+'.7z',bytes(bad))[0]==422
        body=make({'romfs/random':os.urandom(2*1024*1024)},'Copy',False)
        name='resume.7z'; c=http.client.HTTPConnection('127.0.0.1',port,timeout=30)
        c.putrequest('POST','/upload')
        for k,v in {**fields(name,body,0),'Content-Length':str(len(body))}.items():c.putheader(k,v)
        c.endheaders();c.send(body[:700000]);c.close()
        status,result=request('POST','/resume',headers=fields(name,body));assert status==200
        offset=json.loads(result)['offset'];assert 0<offset<len(body)
        assert upload(name,body,offset)[0]==201
        assert (server_root/'mods1/downloads'/name).read_bytes()==body
        assert (server_root/'mods1/mods/resume/romfs/random').stat().st_size==2*1024*1024
        start('rom');assert upload('denied.7z',good)[0]==400
        start();assert upload('after-restart.7z',good)[0]==201
    finally:
        if p.poll() is None:command('quit 0')
        assert p.wait(timeout=10)==0
    print('7z HTTP: form, mixed queue, auto-install, header/data CRCs, resumed upload, ROM separation and restart passed under ASan/UBSan.')
