"""Actual >512 MiB HTTP upload/import, ZIP64 bounds and FAT32 single-file failure."""
from pathlib import Path
import hashlib, http.client, os, struct, subprocess, tempfile, zipfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-large-zip-') as tmp:
    root = Path(tmp)
    transfer_sources = [str(repo/'src'/n) for n in
        ['switch_archive.c','nup_parts.c','nup.c','nup_lz4b.c','mod_ftp.c','mod_ftp_protocol.c','mod_ftp_vfs.c']]
    flags = ['-std=gnu17','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-pthread','-I'+str(repo/'src')]
    server = root/'server'
    subprocess.run(['cc',*flags,repo/'tests/transfer_server.c',repo/'src/transfer.c',*transfer_sources,'-lzstd','-lz','-o',server],check=True)
    importer = root/'import'
    subprocess.run(['g++','-std=c++17','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer','-DIZ_MODIMPORT_TEST',
        repo/'src/layered/modimport.cpp',repo/'tests/layered_mod_import.cpp',repo/'tests/resource_faults.cpp',
        '-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write','-lminizip','-larchive','-lz','-o',importer],check=True)
    source = root/'Tex.zip'; block = bytes(1024*1024); expected = hashlib.sha256()
    with zipfile.ZipFile(source,'w',compression=zipfile.ZIP_STORED) as z:
        with z.open('romfs/texture.bin','w',force_zip64=True) as f:
            for _ in range(513): f.write(block); expected.update(block)
    assert source.stat().st_size > 512*1024*1024
    process = subprocess.Popen([server,root],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
    def digest(file):
        with file.open('rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()
    try:
        process.stdin.write('mods1 42\n');process.stdin.flush()
        _,port,pin=process.stdout.readline().split();assert pin=='0042'
        connection=http.client.HTTPConnection('127.0.0.1',int(port),timeout=30)
        with source.open('rb') as body:
            connection.request('POST','/upload',body=body,headers={
                'Content-Length':str(source.stat().st_size),'X-BrewRun-Code':pin,'X-BrewRun-Name':'Tex.zip',
                'X-BrewRun-Key':'0123456789abcdef01234567','X-BrewRun-Size':str(source.stat().st_size),'X-BrewRun-Offset':'0'})
            reply=connection.getresponse();data=reply.read();assert reply.status==201,(reply.status,data)
        connection.close()
    finally:
        process.stdin.write('quit 0\n');process.stdin.flush();process.communicate(timeout=15);assert process.returncode==0
    game=root/'mods1';uploaded=game/'downloads/Tex.zip'
    assert digest(uploaded)==digest(source)
    full=subprocess.run([importer,game,'install'],env={**os.environ,'BRERUN_CARD_FULL':'1'},capture_output=True,text=True)
    assert full.returncode==1 and 'space' in full.stdout
    assert not (game/'mods/Tex').exists()
    subprocess.run([importer,game,'install'],check=True)
    extracted=game/'mods/Tex/romfs/texture.bin'
    assert extracted.stat().st_size==513*1024*1024 and digest(extracted)==expected.hexdigest()

    # The same pack must also pass HOME review/install; there is no hidden
    # 512 MiB limit after a successful upload and import.
    home_tool=root/'home'
    subprocess.run(['g++','-std=c++17','-O1','-g','-fsanitize=address,undefined',
        '-fno-omit-frame-pointer','-DIZ_HOME_TEST',repo/'src/layered/home_resources.cpp',
        repo/'tests/layered_home_resources.cpp',repo/'tests/resource_faults.cpp',
        '-Wl,--wrap=statvfs,--wrap=statvfs64,--wrap=write,--wrap=readdir','-lcrypto','-o',home_tool],check=True)
    status=root/'sdmc:/kaihen/layeredfs/status.txt';status.parent.mkdir(parents=True)
    status.write_text('LayeredFS: on\nLast game: mods read from sdmc:/kaihen/contents/040013c00e930000/ (0 loose RomFS files)\n')
    live=root/'sdmc:/kaihen/contents/040013c00e930000/romfs/texture.bin'
    subprocess.run([home_tool,'review',game,'Tex'],cwd=root,check=True)
    subprocess.run([home_tool,'apply',game,'Tex'],cwd=root,check=True)
    assert digest(live)==expected.hexdigest()
    subprocess.run([home_tool,'apply',game,'Tex'],cwd=root,check=True)
    assert not live.exists() and digest(extracted)==expected.hexdigest()

    # Probe the real envelope validator using a sparse >4 GiB ZIP64 container.
    probe_source=root/'probe.c'
    probe_source.write_text(r'''
#include "transfer.c"
#include <assert.h>
int __real_ftruncate(int, off_t);
int __wrap_ftruncate(int fd, off_t size) {
    if (getenv("FAKE_FAT32") && (uint64_t)size > UINT32_MAX) { errno=EFBIG; return -1; }
    return __real_ftruncate(fd,size);
}
int main(int argc, char **argv) {
    assert(argc==3);
    if (!strcmp(argv[1],"fat")) {
        IzTransfer transfer={.directory=argv[2],.mods=true};
        Upload upload={.size=UINT64_C(5)*1024*1024*1024};
        strcpy(upload.name,"huge.zip");strcpy(upload.key,"0123456789abcdef01234567");
        Output output={0};assert(stage_path(&output,argv[2],upload.name,upload.size,upload.key));
        assert(prepare_job(&transfer,&upload,&output)==IZ_TRANSFER_FILE_LIMIT);
        assert(!output.saved.part_size && path_available(output.staging));
        return 0;
    }
    Output output={0};snprintf(output.staging,sizeof output.staging,"%s",argv[2]);
    char file[PATH_CAP];staged_path(&output,0,file);struct stat st;assert(!stat(file,&st));
    output.saved.size=st.st_size;
    return check_zip(&output) ? 0 : 1;
}
''')
    probe=root/'probe'
    subprocess.run(['cc',*flags,probe_source,*transfer_sources,'-Wl,--wrap=ftruncate','-lzstd','-lz','-o',probe],check=True)
    stage=root/'zip64';(stage/'data').mkdir(parents=True);sparse=stage/'data/original'
    central_at=5*1024*1024*1024;central_size=46;record_at=central_at+central_size
    record=struct.pack('<4sQHHIIQQQQ',b'PK\6\6',44,45,45,0,0,1,1,central_size,central_at)
    locator=struct.pack('<4sIQI',b'PK\6\7',0,record_at,1)
    end=struct.pack('<4sHHHHIIH',b'PK\5\6',0,0,1,1,central_size,0xffffffff,0)
    with sparse.open('wb') as f:
        f.write(b'PK\3\4');f.seek(central_at);f.write(b'PK\1\2'+bytes(42));f.write(record+locator+end)
    subprocess.run([probe,'zip',stage],check=True)
    with sparse.open('r+b') as f:
        for offset,bad in [(record_at+48,struct.pack('<Q',2**64-8)),(record_at+16,struct.pack('<I',1)),
                           (record_at+56+8,struct.pack('<Q',2**64-1)),(record_at+4,struct.pack('<Q',2**64-1))]:
            f.seek(offset);old=f.read(len(bad));f.seek(offset);f.write(bad);f.flush()
            result=subprocess.run([probe,'zip',stage]);assert result.returncode==1
            f.seek(offset);f.write(old);f.flush()
    subprocess.run([probe,'fat',root],env={**os.environ,'FAKE_FAT32':'1'},check=True)
print('Large ZIP: actual 513 MiB upload and per-resource import/HOME application with SHA-256, insufficient-space preservation, >4 GiB ZIP64 footer bounds, malformed ZIP64 rejection and FAT32 no-split failure passed under ASan/UBSan.')
