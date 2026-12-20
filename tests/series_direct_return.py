"""Exercise the actual startup cleanup generated for Switch 1 Direct."""
from pathlib import Path
import subprocess
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
builder=root/'tools/build_game_engine.py'

def section(text,start,end):
    a=text.index(start)
    return text[a:text.index(end,a)]

with tempfile.TemporaryDirectory() as work:
    directory=Path(work)
    sys.argv=[str(builder),work,'test']
    sys.path.insert(0,str(builder.parent))
    source=builder.read_text().split('subprocess.run([sys.executable,builder,')[0]
    exec(compile(source,str(builder),'exec'),{'__file__':str(builder)})
    runtime=directory/'direct/loader/runtime'
    loader=(runtime/'loader.c').read_text()
    assert 'faulttest' not in loader and 'nx2_net_watch();' in loader
    main,archive,remote,game,log=[(runtime/name).read_text() for name in
                                 ('main.c','nsp.c','remote.c','game.c','log.c')]
    before,after=main.split('    br_start_unpacker();')
    assert before.count('br_finish_startup();')==5 and 'br_start_writer();' not in before
    assert 'if (!br_capture_profile(' in before and 'br_finish_startup();' not in after
    assert after.index('br_start_writer();')<after.index('nx2_start(envGetMainThreadHandle())')
    assert 'threadCreate(' not in section(log,'void nx2_log_start(void) {','void nx2_log_end(void) {')
    assert 'threadCreate(' not in game[game.index('int nx2_game_open('):]
    assert 'file_close(&files[1]);\n            if (br_patch)' in archive
    assert remote.index('kind = NET;')>remote.index('socketInitializeDefault()')
    assert 'if (R_SUCCEEDED(create_rc)) threadClose(&worker);' in remote
    code=r'''
#include <stdint.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
#define NUP_PARTS_MAX 4
#define FS_MAX_PATH 32
#define R_FAILED(rc) ((rc)!=0)
enum { NONE_THERE,USB,NET,JOB_END,FsOpenMode_Read };
typedef uint64_t u64;
typedef int64_t s64;
typedef uint32_t u32;
typedef int FsFileSystem;
typedef struct { char path[FS_MAX_PATH]; } NupPart;
typedef struct { int file; u64 size; } Part;
typedef struct { Part parts[4]; u32 nparts; int remote; u64 size; } NspFile;
static NspFile files[5],nup;
static int nfiles_open,sd,opens,live,fail_open,fail_size,empty;
static int nx2_remote_named(const char *p){return !strcmp(p,"usb:/game");}
static int nx2_remote_open(const char *p,u64 *n){(void)p;*n=128;return 0;}
static int nup_parts_find(const char *p,NupPart *s,int n){
    (void)p; assert(n==4);
    for(int i=0;i<3;i++) strcpy(s[i].path,"sdmc:/part");
    return 3;
}
static FsFileSystem *fsdevGetDeviceFileSystem(const char *s){(void)s;return &sd;}
static int fsFsOpenFile(int *s,const char *name,int mode,int *f){
    assert(s==&sd && mode==FsOpenMode_Read && !strcmp(name,"/part"));
    if(++opens==fail_open) return 1;
    *f=++live;
    return 0;
}
static int fsFileGetSize(int *f,s64 *n){
    assert(*f>0); *n=opens==empty?0:128; return opens==fail_size;
}
static void fsFileClose(int *f){assert(*f && live>0);*f=0;--live;}
static int worker_up,worker,job_lock,jobs_given,kind,nrf;
static int joined,unmounted,closed,dropped,network,log_end;
static struct { int op; } job;
static struct { void *image; } rf[3];
static void nx2_spin_lock(int *p){assert(!*p);*p=1;}
static void nx2_spin_unlock(int *p){assert(*p);*p=0;}
static void one_more(int *p){assert(job_lock && job.op==JOB_END);++*p;}
static int threadWaitForExit(int *p){assert(p==&worker && jobs_given); joined=1;return 0;}
static int threadClose(int *p){assert(p==&worker && joined);return 0;}
static void usbms_image_close(void *p){assert(joined && p && !unmounted);closed++;}
static void usbms_close(void){assert(closed==2 && !unmounted);unmounted=1;}
static void net_drop(void){assert(joined);dropped++;}
static void socketExit(void){assert(dropped==1);network++;}
static void br_close_startup_audio(void){}
static void nx2_log_end(void){assert(!live && !worker_up && !nrf && !kind);log_end++;}
''' + section(archive,'static void file_close(NspFile *f);','static u32 file_read(') + \
        section(remote,'void nx2_remote_stop(void) {','int nx2_remote_net(void)') + \
        section(game,'void br_close_inputs(void) {','static int nup_open(') + \
        section(main,'static void br_finish_startup(void) {','int main(int argc,') + r'''
int main(void){
    for(int f=1;f<=3;++f) for(int part=1;part<=3;++part){
        opens=0;fail_open=f==1?part:0;fail_size=f==2?part:0;empty=f==3?part:0;
        assert(file_open(&files[1],"sdmc:/game")<0 && !live && !files[1].nparts);
    }
    empty=opens=0;
    assert(!file_open(&files[0],"sdmc:/base") && !file_open(&files[1],"sdmc:/patch"));
    assert(!file_open(&files[4],"sdmc:/extra") && !file_open(&nup,"sdmc:/nup"));
    assert(!file_open(&files[2],"usb:/game"));
    nfiles_open=2;assert(live==12);
    worker_up=1;kind=USB;nrf=2;rf[0].image=&files[0];rf[1].image=&files[1];
    br_finish_startup();
    assert(joined && unmounted && closed==2 && !nfiles_open && !nup.nparts && !files[2].remote);
    br_finish_startup();
    assert(log_end==2 && jobs_given==1 && !network && !dropped);
    kind=NET;worker_up=1;joined=0;nrf=1;
    br_finish_startup();
    assert(log_end==3 && jobs_given==2 && network==1 && joined);
    puts("PASS Direct startup return, part errors, split files, USB and network ownership");
}
'''
    test=directory/'return.c'
    test.write_text(code)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-no-pie',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',test,'-o',directory/'check'],check=True)
    subprocess.run([directory/'check'],check=True,timeout=10)
    # Feed the exact generated Direct read loop a short header, interrupted
    # packets, EOF and a destination owned by a simulated audio queue.
    source=r'''
#include <stdint.h>
#include <stddef.h>
#include <sys/types.h>
#include <errno.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { u64 size; } NetReply;
enum { OP_READ, PIECE=256*1024 };
static NetReply rf[1]={{PIECE+128}};
static int sock=5,net_file=0,drops,bad_size,interrupts;
static u64 first,position,end;
static unsigned char game[PIECE+130];
static int net_connect(void) { sock=5; return 0; }
static int net_open(int file) { net_file=file;return 0; }
static void net_drop(void) { sock=-1; ++drops; }
static int net_exchange(u32 op,u64 at,u32 bytes,const char *name,NetReply *r) {
    assert(op==OP_READ && !name);
    r->size=bytes+bad_size;
    first=position=at;
    return 0;
}
static ssize_t recv(int fd,void *out,size_t bytes,int flags) {
    assert(fd==5 && !flags && bytes<=PIECE);
    if(position==first) assert(!((uintptr_t)out%4096));
    assert((uintptr_t)out<(uintptr_t)game || (uintptr_t)out>=(uintptr_t)(game+sizeof game));
    if(interrupts>0) { --interrupts; errno=EINTR; return -1; }
    if(position==end) return 0;
    if(bytes>end-position) bytes=end-position;
    if(bytes>317) bytes=317;
    for(size_t i=0;i<bytes;i++) ((u8*)out)[i]=(u8)(position++);
    return bytes;
}
''' + section(remote,'#include "' + str(root/'src/switch1/pc_blocks.h'), '// ---------------------------------------------------------------- the jobs') + r'''
int main(void) {
    memset(game,19,sizeof game);
    end=PIECE+128; interrupts=2;
    assert(!net_read_once(0,0,game+1,end));
    for(unsigned i=0;i<end;i++) assert(game[i+1]==(u8)i);
    assert(game[0]==19 && game[sizeof game-1]==19);
    memset(game,23,sizeof game);
    end=177;
    assert(net_read_once(0,0,game,256)<0 && drops==1);
    bad_size=1;
    assert(net_read_once(0,0,game,16)<0 && drops==2);
    bad_size=0; interrupts=12;
    assert(net_read_once(0,0,game,16)<0 && drops==3);
    assert(net_read_once(0,UINT64_MAX,game,32)<0 && net_read_once(0,1,NULL,3)<0);
    for(unsigned i=0;i<sizeof game;i++) assert(game[i]==23);
    puts("PASS PC block isolation, unaligned output, EINTR, large reads, truncated replies, size mismatch and invalid offsets");
}
'''
    test.write_text(source)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-no-pie',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',test,'-o',directory/'check'],check=True)
    subprocess.run([directory/'check'],check=True,timeout=10)

    # File toggles run on the log worker and must preserve every existing copy.
    assert 'switch1/patch_storage.h' in (runtime/'patches.c').read_text()
    command=['cc','-std=gnu11','-Wall','-Wextra','-Werror','-no-pie','-I'+str(root/'src'),
             '-fsanitize=address,undefined','-fno-sanitize-recover=all','-o',directory/'check']
    subprocess.run(command+[root/'tests/patch_storage.c'],check=True)
    subprocess.run([directory/'check'],cwd=directory,check=True,timeout=10)
    test.write_text(r'''
#include <assert.h>
#include <string.h>
#include <stdlib.h>
#define BESIDE_MAX 256
static int calls;
static struct { char dir[768], (*names)[256]; int n; } beside;
static void beside_one(void) {}
static void list_folder(const char *s, void (*fn)(void), void *ctx) {
    assert(fn==beside_one && s==beside.dir && !ctx);
    ++calls;
}
''' + section(archive,'static void beside_listed(', 'static int find_update(') + r'''
int main(void){
    beside_listed("/games/mario/game.nsp");
    assert(calls==1 && !strcmp(beside.dir,"/games/mario"));
    char path[1024];
    memset(path,'x',sizeof path);
    memcpy(path,"/games/",7);
    strcpy(path+768,"/game.nsp");
    beside.n=9;
    beside_listed(path);
    assert(calls==1 && !beside.n);
    strcpy(path+767,"/game.nsp");
    beside_listed(path);
    assert(calls==2 && strlen(beside.dir)==767);
    beside_listed("no-parent.nsp");
    assert(calls==2);
    free(beside.names);
}
''')
    subprocess.run(command+[test],check=True)
    subprocess.run([directory/'check'],check=True,timeout=10)

    # The embedded Direct reader gets a directory, not the first part's path.
    test.write_text(r'''
#include <assert.h>
#include "nupparts.h"
#include "switch1/direct_romfs.h"
int main(void) {
    char path[512];
    uint64_t expected;
    bool dir;
    NupPart parts[NUP_PARTS_MAX];
    assert(br_direct_romfs("imported",path,sizeof path,&expected,&dir) && dir);
    assert(expected==((UINT64_C(4)<<30)+4096));
    assert(nup_parts_find(path,parts,NUP_PARTS_MAX)==3);
    assert(!strcmp(parts[0].path,"imported/romfs.bin/00"));
    assert(!strcmp(parts[2].path,"imported/romfs.bin/02"));
    puts("PASS Direct enumerated all three shared parts");
}
''')
    chunks=directory/'imported/romfs.bin'
    chunks.mkdir(parents=True)
    for i in range(3):
        with (chunks/f'{i:02}').open('wb') as f: f.truncate(4096 if i==2 else 2<<30)
    subprocess.run(command+['-I'+str(runtime),test],check=True)
    subprocess.run([directory/'check'],cwd=directory,check=True,timeout=10)
