"""Exercise the language part of lfs_launch and interrupted publication on a synthetic card."""
import hashlib
import os
from pathlib import Path
import struct
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
flow = (repo / 'src/layered/upstream/lfs_run.c').read_text()
first = flow.index('    if (g->language) {', flow.index('int lfs_launch('))
stage = flow[first:flow.index('    if (standin_planned(donor)) {', first)]
probe = r'''
#include "layered/upstream/lfs_run.h"
#include "layered/language.h"
#include <assert.h>
static void br_stage(const char *label) { assert(label && *label); }
#include <fcntl.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define CONTENTS "contents"
#define EXEFS CONTENTS "/0400ddb020648000/exefs"
#define say(...) ((void)0)
static const char *fault;
static bool journal;
static int restored;
typedef struct { uint64_t folder; int locale_sdk; } BrLaunchState;
void sha256CalculateHash(void *h,const void *p, size_t n) { SHA256(p,n,h); }
static int state_write(const BrLaunchState *s) {
    assert(s->locale_sdk && !journal);
    if (!strcmp(fault,"journal")) return -1;
    journal = true;
    return 0;
}
static int br_lfs_put_back(bool rollback) {
    assert(rollback && !restored++);
    return journal && !iz_layered_restore_game_sdk(EXEFS) ? -1 : 0;
}
int __real_fsync(int);
int __wrap_fsync(int fd) {
    assert(journal);
    if (!strcmp(fault,"sync")) return -1;
    if (!strcmp(fault,"corrupt")) assert(pwrite(fd,"!",1,0)==1);
    return __real_fsync(fd);
}
int __real_renameat2(int,const char*,int,const char*,unsigned);
int __wrap_renameat2(int a,const char *src,int b,const char *dest,unsigned flags) {
    if (strstr(src,".brerun-pending") && !strcmp(fault,"rename")) return -1;
    const int rc=__real_renameat2(a,src,b,dest,flags);
    if (!rc && ((!strcmp(fault,"cut1") && strstr(dest,".brerun-original")) ||
                (!strcmp(fault,"cut2") && strstr(src,".brerun-pending")))) _exit(80);
    return rc;
}
static bool launch(const LfsGame *g) {
    BrLaunchState s={.folder=UINT64_C(0x0400ddb020648000)};
    const char *report_step=NULL;
    char msg[512]={0};
    size_t size=sizeof msg;
''' + stage + r'''
    return true;
end:
    assert(*msg && report_step && restored==1);
    return false;
}
int main(int argc,char **argv) {
    assert(argc==2);
    fault=argv[1];
    if (!strcmp(fault,"restore")) return !iz_layered_restore_game_sdk(EXEFS);
    const bool system=!strcmp(fault,"system"), legacy=!strcmp(fault,"legacy"), ok=!strcmp(fault,"ok");
    LfsGame game={.language=system?0:0x7572,.require_language=!legacy && !system,
                  .title=legacy?UINT64_C(0x0100000000011000):UINT64_C(0x0400486024dec000)};
    assert(launch(&game)==(system || legacy || ok));
    assert(journal==(!system && strcmp(fault,"journal") && strcmp(fault,"conflict")));
    if (ok) assert(!iz_layered_language_stage_clear(EXEFS));
}
'''

def module():
    b = bytearray(464)
    b[:4] = b'NSO0'
    struct.pack_into('<I', b, 12, 0x38)
    struct.pack_into('<IIII', b, 0x90, 0, 64, 64, 24)
    name = b'_ZN2nn2oe18GetDesiredLanguageEv\0'
    b[321:321+len(name)] = name
    struct.pack_into('<IBBHQQ', b, 384, 1, 2, 0, 1, 0, 32)
    for i, (offset, size) in enumerate(((256,64),(320,128),(448,16))):
        struct.pack_into('<III', b, 16+i*16, offset, i*4096, size)
        struct.pack_into('<I', b, 96+i*4, size)
        b[160+i*32:192+i*32] = hashlib.sha256(b[offset:offset+size]).digest()
    return bytes(b)

with tempfile.TemporaryDirectory() as temp:
    w = Path(temp)
    (w/'switch.h').write_text('#include <stddef.h>\nvoid sha256CalculateHash(void *, const void *, size_t);\n')
    (w/'nx2.h').write_text('#include <stdint.h>\ntypedef struct { uint64_t end; } Nx2Module;\ntypedef struct { uint64_t image_size, prefix; } Nx2Image;\n')
    (w/'check.c').write_text(probe)
    subprocess.run(['cc','-D_GNU_SOURCE','-std=gnu17','-Wall','-Wextra','-Werror','-O1',
                    '-fsanitize=address,undefined','-no-pie','-ffunction-sections','-fdata-sections',
                    '-I'+temp,'-Isrc',w/'check.c','src/layered/game_language.c','src/nup.c','src/nup_lz4b.c',
                    'src/layered/file_return.c','-Wl,--gc-sections,--wrap=fsync,--wrap=renameat2',
                    '-lzstd','-lcrypto','-o',w/'test'],cwd=repo,check=True)
    folder = w/'contents/0400ddb020648000/exefs'
    folder.mkdir(parents=True)
    sdk = folder/'sdk'
    original = module()
    def run(case):
        ret = subprocess.run([w/'test',case],cwd=w,timeout=5,
            env=dict(os.environ,ASAN_OPTIONS="halt_on_error=1",UBSAN_OPTIONS="halt_on_error=1"))
        assert ret.returncode == (80 if case.startswith('cut') else 0), case

    for case in ('system','ok','sync','corrupt','rename','journal','cut1','cut2','header','hash','legacy','missing'):
        data = original
        if case in ('header','legacy'):
            data = original[:192]
        if case == 'hash':
            data = original[:256]+b'!'+original[257:]
        if case == 'missing':
            data = bytearray(original)
            data[321] = 0
            data[192:224] = hashlib.sha256(data[320:448]).digest()
        sdk.write_bytes(data)
        run(case)
        if case in ('ok','cut1','cut2'):
            assert (folder/'sdk.brerun-original').read_bytes() == original
            if case != 'cut1':
                modified = sdk.read_bytes()
                assert modified[160:192] == hashlib.sha256(modified[256:320]).digest()
                assert (struct.unpack_from('<I',modified,256)[0]>>5)&0xffff == 0x7572
                assert modified[320:] == original[320:]
            run('restore')
        assert sorted(folder.iterdir()) == [sdk] and sdk.read_bytes() == data, case
    for suffix in ('original','pending'):
        conflict = folder/('sdk.brerun-'+suffix)
        conflict.write_bytes(b'keep')
        run('conflict')
        assert conflict.read_bytes()==b'keep' and sdk.read_bytes()==data
        conflict.unlink()
print('Switch 2 language request, System, rejected SDKs, readback faults, journal, collisions, process cuts and Switch 1 fallback passed.')
