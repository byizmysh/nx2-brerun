"""The compatibility renderer must never share bytes with the allocator or guest."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    test = Path(tmp)/'tables.c'
    test.write_text(r"""
#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
typedef struct { uint64_t data[25]; } Tex;
typedef struct { uint64_t data[14]; } Prog;
#define TEXS 65536
#define PROGS 16384
#include "legacy_tables.inc"
int main(int argc, char **argv) {
    uint64_t n = 64ull<<20;
    uint8_t *p = NULL;
    assert(!br_legacy_tables_ready() && !br_claim_legacy_tables(&p,&n));
    const uint64_t bytes = 14942208;
    assert(sizeof(texs)+sizeof(progs)==bytes);
    uint8_t *buf=malloc(n+16);
    assert(buf);
    memset(buf,0xa5,n+16);
    p=buf+atoi(argv[1]);
    uint8_t *before=p;
    uint64_t short_size=bytes+(32ull<<20)-1;
    assert(!br_claim_legacy_tables(&p,&short_size) && p==before);
    assert(!br_legacy_tables_ready() && *p==0xa5);
    uint8_t *end=p+n;
    assert(br_claim_legacy_tables(&p,&n) && br_legacy_tables_ready());
    assert(p+n==end && (uint64_t)(p-before)>=bytes && (uint64_t)(p-before)<bytes+8);
    assert(!br_claim_legacy_tables(&p,&n) && p+n==end);
    assert(*(before-1)==0xa5 && *p==0xa5 && p[-1]==0);
    assert(texs[0].data[0]==0 && progs[0].data[0]==0);
    texs[TEXS-1].data[24]=1;
    progs[PROGS-1].data[13]=2;
    assert(progs[0].data[0]==0 && *p==0xa5);
    free(buf);
}
""")
    exe = Path(tmp)/'tables'
    subprocess.run(['cc','-std=c11','-O1','-no-pie','-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all','-I'+str(root/'src/switch1'),test,'-o',exe],check=True)
    for offset in (8, 9):
        subprocess.run([exe,str(offset)],check=True)
    print('PASS legacy tables, exact size, alignment, zeroing, low memory, no overlap or second claim')
