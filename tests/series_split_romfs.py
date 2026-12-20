"""Run the real split conversion, Direct loader input and generated runtime over a synthetic SD."""
from pathlib import Path
import os
import subprocess
import tempfile
from series_prepared_romfs import synthetic

repo = Path(__file__).resolve().parents[1]
boot = (repo / 'src/boot.c').read_text()

def section(s, start, end):
    a = s.index(start)
    return s[a:s.index(end, a)]

def function(s, name):
    return section(s, name, '\n}') + '\n}\n'

def compile_test(tmp):
    upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home()/".local/opt/nx2-relink-0.1.12"))
    subprocess.run(['python3', 'adapt_runtime.py', upstream, tmp/'runtime'], cwd=repo, check=True)
    rom = (tmp/'runtime/rom.c').read_text()
    c = r'''
#define _GNU_SOURCE
#include "boot.h"
#include "nup_parts.h"
#include "layered/split_romfs.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
typedef int FsFile,FsFileSystem,Result;
typedef uint64_t u64;
typedef int64_t s64;
typedef unsigned char u8;
typedef unsigned u32;
#define R_FAILED(rc) ((rc)!=0)
#define FsOpenMode_Read 0
#define FsReadOption_None 0
#define fsdevGetDeviceFileSystem(name) ((FsFileSystem*)1)
static int fsFsOpenFile(FsFileSystem *sd,const char *name,int mode,FsFile *file) {
    (void)sd;(void)mode; char p[550]; snprintf(p,sizeof p,"sdmc:%s",name);
    struct stat st;
    return lstat(p,&st) || !S_ISREG(st.st_mode) || (*file=open(p,O_RDONLY))<0;
}
static void fsFileClose(FsFile *file){assert(!close(*file));}
static int fsFileGetSize(FsFile *file,s64 *n){*n=lseek(*file,0,SEEK_END);return *n<0;}
static int iz_read_rom_file(const FsFile *file,s64 off,void *buf,size_t n,u64 *got){
    ssize_t m=pread(*file,buf,n,off); *got=m<0?0:(u64)m;return m<0;
}
#define fsFileRead(f,off,buf,n,opt,got) iz_read_rom_file(f,off,buf,n,got)
#define TITLE UINT64_C(0x0400486024dec000)
uint64_t iz_probe_exefs_title(const char *p){(void)p;return getenv("OTHER")?0x1000:TITLE;}
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __wrap_renameat2(int a,const char *p,int b,const char *q,unsigned flags) {
    static unsigned i; ++i;
    if(getenv("FAIL") && i==atoi(getenv("FAIL")))return -1;
    int rc=__real_renameat2(a,p,b,q,flags);
    if(!rc && getenv("CUT") && i==atoi(getenv("CUT"))) _Exit(87);
    return rc;
}
'''
    c += section(boot, 'typedef struct {\n    NupParts parts;', 'static IzExternalSource external_input;')
    c += section(boot, 'static bool read_part_bytes(', 'static bool open_nup(')
    for name in ('static bool open_romfs(', 'bool iz_probe_loose(', 'const FsFile *iz_directory_image('):
        c += function(boot, name)
    c += r'''
#define svcSleepThread(t) ((void)0)
static bool nx2_bounce;
uint64_t iz_rom_size(unsigned i) { (void)i;return 0; }
bool iz_rom_read(unsigned i,uint64_t o,void *buf,uint64_t n){(void)i;(void)o;(void)buf;(void)n;abort();}
'''
    c += section(rom,'#define ROM_PARTS ', 'static u32 image_count')
    c += function(rom,'static u32 rom_read(Image *im, u64 offset, u8 *to, u64 size, u64 *got) {')
    c += r'''
int main(int argc,char **argv){
    assert(argc==2);
    const char *path="sdmc:/nx2-relink/zelda";
    char error[512]={0};uint64_t n;unsigned count;
    if(!strcmp(argv[1],"restore")) return !iz_split_restore(error,sizeof error);
    if(!strcmp(argv[1],"stage")){
        if(!iz_split_probe(path,TITLE,&n,&count))return 1;
        if(!iz_split_stage(path,TITLE,n,count,error,sizeof error)){puts(error);return 1;}
        assert(!iz_split_pending());
        return 0;
    }
    if(!open_romfs(&input,path,NULL))return 1;
    if(!input.directory_image){close_nup(&input);return 1;}
    Image *im=images;
    directory_image=iz_directory_image(&im->size,&im->part_size,&im->parts);
    assert(directory_image && im->parts==input.parts.count && im->size>0);
    unsigned char *buf=malloc(im->size),*expected=malloc(im->size);
    assert(buf && expected && nup_parts_read(&input.parts,0,expected,im->size));
    for(unsigned i=0;i<2;++i){
        nx2_bounce=i;
        u64 got=0;
        assert(!rom_read(im,0,buf,im->size,&got) && got==(u64)im->size && !memcmp(buf,expected,got));
        for(unsigned j=1;j<im->parts;j++){
            const size_t at=im->part_size*j-8;
            assert(!rom_read(im,at,buf,16,&got) && got==16 && !memcmp(buf,expected+at,16));
        }
    }
    free(buf);free(expected);close_nup(&input); return 0;
}
'''
    (tmp/'driver.c').write_text(c)
    subprocess.run(['cc','-std=gnu17','-O1','-g','-ffunction-sections','-fdata-sections','-Isrc',
                    '-fsanitize=address,undefined','-no-pie',tmp/'driver.c','src/layered/split_romfs.c','src/layered/loose_exefs.c',
                    'src/nup.c','src/nup_parts.c','src/virtual_romfs.c','src/library_cache.c',
                    '-Wl,--gc-sections,--wrap=renameat2','-lcrypto','-lzstd','-o',tmp/'driver'],cwd=repo,check=True)

def exercise(tmp):
    home = Path('sdmc:/nx2-relink/zelda')
    marker = Path('sdmc:/switch/nx2-brerun/.brerun-romfs-parts')
    image = synthetic({'payload': bytes(range(256))*390})
    parts = [image[i:i+8192] for i in range(0,len(image),8192)]
    assert len(parts)==13
    def setup(name):
        nonlocal card
        card=tmp/name
        (card/home/'exefs').mkdir(parents=True)
        (card/marker).parent.mkdir(parents=True)
        for i,p in enumerate(parts): (card/home/f'romfs.bin.{i:02}').write_bytes(p)
        (card/home/'save').mkdir()
        (card/home/'save/direct').write_bytes(b"untouched")
        return card/home
    def run(action,rc=0,**env):
        v=subprocess.run([tmp/'driver',action],cwd=card,capture_output=True,text=True,env={**os.environ,**env})
        assert v.returncode==rc,(action,env,rc,v.returncode,v.stderr,v.stdout)
    def check(folder,nested):
        assert not (card/marker).exists() and not (folder/'.brerun-romfs').exists()
        assert (folder/'save/direct').read_bytes()==b"untouched"
        assert (folder/'romfs.bin').is_dir()==nested
        for i,p in enumerate(parts):
            filename=f'romfs.bin/{i:02}' if nested else f'romfs.bin.{i:02}'
            assert (folder/filename).read_bytes()==p
        if nested: run('read')
    card=None
    for cut in range(1,16):
        d=setup('cut'+str(cut))
        run('stage',87,CUT=str(cut))
        run('restore');run('restore')
        check(d,cut==15)
        d=setup('failure'+str(cut))
        run('stage',1,FAIL=str(cut))
        run('restore');check(d,False)
    for cut in range(1,13):
        d=setup('return'+str(cut))
        run('stage',87,CUT='13')
        run('restore',87,CUT=str(cut))
        run('restore');check(d,False)
    d=setup('bad')
    run('stage',1,OTHER='1')
    (d/'romfs.bin.03').rename(d/'romfs.bin.14')
    run('stage',1)
    (d/'romfs.bin.14').rename(d/'romfs.bin.03')
    (d/'romfs.bin.02').write_bytes(b'x')
    run('stage',1)
    d=setup('collide');run('stage',87,CUT='5')
    m=card/marker
    saved=m.read_bytes();m.write_bytes(saved[:-1])
    run('restore',1);m.write_bytes(saved)
    run('restore',1,OTHER='1')
    foreign=d/'romfs.bin.00';foreign.write_bytes(b'other')
    run('restore',1);assert foreign.read_bytes()==b'other' and m.exists()
    foreign.unlink()
    changed=d/'.brerun-romfs/01';changed.write_bytes(bytes(len(parts[1])))
    run('restore',1);changed.write_bytes(parts[1]);run('restore');check(d,False)
    run('stage');check(d,True)
    run('read',1,OTHER='1')
    (d/'romfs.bin/06').unlink();run('read',1)
    d=setup('large-count')
    for f in d.glob('romfs.bin.*'):f.unlink()
    (d/'romfs.bin').mkdir()
    for i in range(64):
        (d/f'romfs.bin/{i:02}').write_bytes(image[i*1600:(i+1)*1600] if i<62 else bytes(1600))
    run('read')
    (d/'romfs.bin/64').write_bytes(b'overflow');run('read',1)
    print('Split RomFS: 13 parts, 15 cut points, 15 failed moves, 12 interrupted rollbacks, conflicts, identity, 64 parts and real runtime boundary reads passed.')

if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        tmp=Path(work)
        compile_test(tmp)
        exercise(tmp)
