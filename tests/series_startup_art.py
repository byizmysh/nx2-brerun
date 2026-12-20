"""Check the real bounded image reader, timer and shortcut/recovery exclusion."""
from pathlib import Path
import tempfile, os, subprocess, struct, zlib
repo=Path(__file__).resolve().parents[1]
def chunk(kind,body):
    return struct.pack('>I',len(body))+kind+body+struct.pack('>I',zlib.crc32(kind+body))
def sample(w,h):
    return b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+chunk(b'IDAT',zlib.compress(bytes((3*w+1)*h)))+chunk(b'IEND',b'')
test=r'''
#include "startup_art.h"
#include <assert.h>
int main(void) {
    BrStartupArt art={0};
    assert(!br_art_allowed(true,false,false) && !br_art_allowed(false,true,false));
    assert(!br_art_allowed(false,false,true) && br_art_allowed(false,false,false));
    assert(!br_read_startup_art(&art.image,"absent") && !br_read_startup_art(&art.image,"partial"));
    assert(!br_read_startup_art(&art.image,"huge") && !br_read_startup_art(&art.image,"square"));
    for (int i=0;i<3;i++) {
        art.until=0;
        assert(br_read_startup_art(&art.image,"screen") && art.image.width==1280);
        assert(!br_advance_art(&art,100,false,false));
        assert(!br_advance_art(&art,900000099,false,false));
        assert(br_advance_art(&art,i ? 900000099 : 900000100,i==1,i==2));
        assert(!art.image.pixels && !br_advance_art(&art,900000101,true,false));
    }
    assert(cover_read_file(&art.image,"screen") && art.image.width==512);
    cover_clear(&art.image);
}
'''
with tempfile.TemporaryDirectory() as work:
    tmp=Path(work)
    png=sample(1280,720)
    (tmp/'screen').write_bytes(png)
    (tmp/'partial').write_bytes(png[:40])
    (tmp/'huge').write_bytes(png+bytes(1048576))
    (tmp/'square').write_bytes(sample(512,512))
    stb=os.environ.get('IZ2S_STB_INCLUDE',repo.parents[2]/'modules/kaihen-sd-loader/vendor/seedswap/seedswap/source/vendor')
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-Isrc','-isystem',str(stb),'-x','c','-', 'src/cover.c','src/startup_art.c','-o',tmp/'check'],input=test,text=True,cwd=repo,check=True)
    subprocess.run([tmp/'check'],cwd=tmp,check=True)
print('Startup artwork, skip and timeout, recovery and shortcut exclusions passed.')
