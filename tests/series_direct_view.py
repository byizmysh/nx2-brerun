"""Read the actual Direct view with a synthetic base and independent RomFS decoder."""
from series_prepared_romfs import synthetic, read_image, ROOT
import subprocess, tempfile
from pathlib import Path

with tempfile.TemporaryDirectory() as work:
    tmp = Path(work)
    code = tmp/'test.cpp'
    code.write_text(r'''
#include "direct_view.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include <unistd.h>
static bool read_at(void *, const char *path, uint64_t pos, void *to, size_t n) {
    FILE *f = fopen(path ? path : "base.bin", "rb");
    if (!f) return false;
    bool ok = !fseek(f,pos,SEEK_SET) && fread(to,1,n,f)==n;
    return !fclose(f) && ok;
}
int main(int argc, char **args) {
    char error[256];
    uint64_t size = 0;
    FILE *base=fopen("base.bin","rb"); assert(base && !fseek(base,0,SEEK_END));
    auto bytes=ftell(base); fclose(base);
    IzDirectView *v=iz_direct_view_open(argc>2 ? args[2] : "data/",bytes,read_at,nullptr,&size,error,sizeof error);
    if (argc>1 && !strcmp(args[1],"off")) { assert(!v && !*error); return 0; }
    if (!v) { fprintf(stderr,"%s\n",error); return 1; }
    std::vector<unsigned char> data(size), check(size);
    if (argc>1 && !strcmp(args[1],"missing")) {
        assert(!unlink("data/mods/B/common"));
        assert(!iz_direct_view_read(v,0,data.data(),size));
    } else {
        assert(iz_direct_view_read(v,0,data.data(),size));
        for (size_t pos=0; pos<size; pos+=17)
            assert(iz_direct_view_read(v,pos,check.data()+pos,std::min<size_t>(17,size-pos)));
        assert(data==check && !iz_direct_view_read(v,size-1,check.data(),2));
        FILE *out=fopen("out.bin","wb");
        assert(out && fwrite(data.data(),1,size,out)==size && !fclose(out));
    }
    iz_direct_view_close(v);
}
''')
    flags=['-ffunction-sections','-fdata-sections','-Isrc','-O1']
    objects=[]
    for src in ['settings','nup','nup_lz4b','virtual_romfs']:
        obj=tmp/(src+'.o')
        subprocess.run(['cc',*flags,'-c','src/'+src+'.c','-o',obj],check=True,cwd=ROOT)
        objects.append(obj)
    exe=tmp/'reader'
    subprocess.run(['g++','-std=c++17',*flags,code,'src/layered/prepared_romfs.cpp',
                    'src/layered/modsets.cpp',*objects,'-Wl,--gc-sections','-lzstd','-lcrypto','-o',exe],check=True,cwd=ROOT)
    def put(path,blob):
        p=tmp/path
        p.parent.mkdir(parents=True,exist_ok=True)
        p.write_bytes(blob)
    base=synthetic({'base':b'base','common':b'old','empty':b''})
    put('base.bin',base)
    put('data/mods/A/romfs/common',b'A')
    put('data/mods/A/romfs/extra/text',b'new file')
    put('data/mods/B/common',b'winning version')
    put('data/mods/B/about.txt',b'metadata')
    put('data/mods/B/exefs/main',b'ignored')
    put('data/mods/C/romfs/common',b'disabled')
    for selection, expected in [(b'A\nB\n',b'winning version'), (b'B\nA\n',b'A')]:
        put('data/profiles/selection.txt',selection)
        subprocess.run([exe],check=True,cwd=tmp)
        assert read_image(tmp/'out.bin')=={'base':b'base','empty':b'','common':expected,'extra/text':b'new file'}
    put('data/profiles/selection.txt',b'')
    subprocess.run([exe,'off'],check=True,cwd=tmp)
    put('data/profiles/selection.txt',b'B\n')
    subprocess.run([exe,'missing'],check=True,cwd=tmp)
    assert (tmp/'base.bin').read_bytes()==base and not (tmp/'data/.brerun-resource-cache-v1').exists()
    print('Direct mod order, nested additions, metadata, disabled sets, disappearing files and cross-boundary reads passed.')

    for title in ['0100AAA000001000','0400BBB000001000']:
        game='sdmc:/switch/nx2-brerun/contents/'+title+'/'
        root='sdmc:/atmosphere/contents/'+title.lower()+'/'
        def check(expected):
            subprocess.run([exe,'check',game],check=True,cwd=tmp)
            assert read_image(tmp/'out.bin')==dict(base=b'base',empty=b'',**expected)
        put(game+'profiles/selection.txt',b'')
        put(root+'romfs/common',b'external')
        put(root+'romfs/sub/new',b'added')
        put(root+'exefs/main',b'ignored')
        put(root+'romfs.bin',b'ignored')
        check({'common':b'external','sub/new':b'added'})
        put(root+'flags/fsmitm_disable.flag',b'')
        subprocess.run([exe,'off',game],check=True,cwd=tmp)
        (tmp/root/'flags/fsmitm_disable.flag').unlink()
        put(game+'romfs/common',b'loose')
        check({'common':b'loose','sub/new':b'added'})
        put(game+'mods/P/romfs/common',b'pack')
        put(game+'profiles/selection.txt',b'P\n')
        check({'common':b'pack','sub/new':b'added'})
        put(game+'atmosphere.cfg',b'BreRun Atmosphere resources v1\nEnabled: 0\n')
        check({'common':b'pack'})
        assert (tmp/root/'romfs/common').read_bytes()==b'external'
    print('Direct RomFS: both title families, external only, nested file, disabled flag, local priority and user toggle passed.')
