"""Verify the Direct-only write guard and both generated call sites."""
from pathlib import Path
import os, subprocess, sys, tempfile

repo=Path(__file__).resolve().parents[1]
builder=repo/'tools/build_game_engine.py'
sdk=Path(os.environ.get("NX2_RELINK_SOURCE",Path.home()/'.local/opt/nx2-relink-0.1.12'))
with tempfile.TemporaryDirectory() as name:
    tmp=Path(name)
    subprocess.run([sys.executable,'-B',repo/'adapt_runtime.py',sdk,tmp/'runtime'],check=True)
    sys.path.insert(0,str(builder.parent))
    sys.argv=[str(builder),name,'test']
    script=builder.read_text().split('subprocess.run([sys.executable,builder,')[0]
    exec(compile(script,str(builder),'exec'),{'__file__':str(builder)})
    for base in (tmp/'runtime',tmp/'direct/loader/runtime'):
        c=(base/'svc.c').read_text()
        assert c.count('br_keep_host_picture(who, m, 256)')==1
        assert 'if (br_picture_service(n)) return 1;' in c
        body=c[c.index('static void send_sync('):]
        assert body.index('br_keep_host_picture')<body.index('svcSendSyncRequest(')
        assert (base/'host_thumbnail.h').read_bytes()==(repo/'src/host_thumbnail.h').read_bytes()
    (tmp/'case.c').write_text(r'''
#include <assert.h>
#include "host_thumbnail.h"
static void store(uint8_t *p,uint32_t v){memcpy(p,&v,4);}
static void exercise(const char *service, int type, int direct, int domain, unsigned cmd, int allowed) {
    uint8_t bytes[258],before[258],*p=bytes+1;
    memset(bytes,0x55,sizeof bytes);
    memset(p,0,256);
    int base=direct ? 8 : 32;
    int pos=direct ? 16 : 32;
    store(p,type|(direct?0:1<<20));
    if(!direct) store(p+8,1);
    if(domain) {store(p+pos,(32<<16)|1); pos+=16;}
    store(p+4,((pos+32-base)/4)|(direct?0:0x80000000u));
    memcpy(p+pos,"SFCI",4);
    store(p+pos+8,cmd);
    memcpy(before,bytes,sizeof before);
    for(int cap=0;cap<pos+32;cap++) {
        assert(!br_keep_host_picture(service,p,cap));
        assert(!memcmp(before,bytes,sizeof before));
    }
    assert(br_keep_host_picture(service,p,256)==allowed);
    if(!allowed) assert(!memcmp(before,bytes,sizeof before));
    else {
        assert(bytes[0]==0x55 && bytes[257]==0x55);
        assert(p[4]==(domain?12:8));
        assert(!memcmp(p+(domain?32:16),"SFCO",4));
        assert(!br_picture_word(p+(domain?40:24)));
    }
}
int main(void){
    const char *names[]={"acc:u0","acc:u1","acc:su","acc:u0.1","acc:u","acc:su2","acc:aa","a","","fs","?"};
    for(size_t n=0;n<sizeof names/sizeof *names;n++)
        for(int d=0;d<2;d++) for(int plain=0;plain<2;plain++)
        for(int t=0;t<=18;t++) for(unsigned c=108;c<142;c++)
            exercise(names[n],t,plain,d,c,n<3 && (t==4||t==6) && (c==110||c==111));
    uint8_t m[256]={4};
    memcpy(m+32,"SFCI",4);store(m+40,110);
    assert(!br_keep_host_picture("acc:u0",m,sizeof m));
    store(m+4,1023);assert(!br_keep_host_picture("acc:u0",m,sizeof m));
    store(m+4,10);store(m+16,1);assert(!br_keep_host_picture("acc:u0",m,sizeof m));
    store(m+4,0x80000004);store(m+8,0xffffffff);store(m,0xffff0004);
    assert(!br_keep_host_picture("acc:u0",m,sizeof m));
}
''')
    subprocess.run(['cc','-g','-O1','-Wall','-Werror','-no-pie','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I',repo/'src',tmp/'case.c','-o',tmp/'case'],check=True)
    subprocess.run([tmp/'case'],check=True)
    print("Both Direct runtimes protect only host picture changes. Domain, normal, control, malformed, truncated and stale requests passed.")
