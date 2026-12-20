"""Use the same archive header estimator as the Switch 1 importer."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as work:
    program = Path(work)/'estimate'
    subprocess.run(['cc','-x','c','-Wall','-Werror','-Isrc','-fsanitize=address,undefined',
                    '-', '-o',program], cwd=root,check=True,text=True,input=r'''
#include <assert.h>
#include "switch1/import_estimate.h"
int main(void) {
    uint8_t c[512]={0}, d[512]={0};
    uint64_t payload=UINT64_C(5678168236), pfs=18772320, all=0, code=0;
    memcpy(c+0x48,&pfs,8);
    memcpy(d+8,"IVFC",4);
    for (unsigned n=3;n<=7;n++) {
        d[0x14]=n;
        memcpy(d+0x20+0x18*(n-2),&payload,8);
        assert(iz_import_estimate(c,pfs,d,&all,&code) && all==payload+pfs && code==pfs);
    }
    assert(!iz_import_estimate(c,pfs-1,d,&all,&code));
    d[0x180]=1;
    assert(!iz_import_estimate(c,pfs,d,&all,&code));
    d[0x180]=0;
    d[0x14]=8;
    assert(!iz_import_estimate(c,pfs,d,&all,&code));
    d[0x14]=7;
    memset(d+0x20+0x18*5,255,8);
    assert(!iz_import_estimate(c,pfs,d,&all,&code));
}
''')
    subprocess.run([program],check=True)
print('Switch 1 space estimate: patched sizes over 4 GiB, invalid ranges, inner compression and fallback passed.')
