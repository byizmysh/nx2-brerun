"""Feed synthetic ExeFS metadata through the production archive reader and bitness checks."""
from pathlib import Path
import tempfile, subprocess
root = Path(__file__).resolve().parents[1]
src = (root / 'src/layered/upstream/extract.cpp').read_text()
def section(start, end):
    i = src.index(start)
    return src[i:src.index(end, i)]
code = r'''
#include <cassert>
#include <functional>
#include <cstring>
#include <string>
#include <map>
#include <vector>
#include "nup_title.h"
using u32=uint32_t; using u64=uint64_t; using u8=uint8_t;
#define Rd32 nx2__title_r32
#define Rd64 nx2__title_r64
struct Section {int fs=1;bool has_data=true,patch=false,packed=false,sparse=false;u64 data_size=240;};
constexpr u64 id=0x0100000000100000ULL;
struct Nca {
  u64 program_id=id; int content_type=0;
  std::vector<Section> sections{{}};
  u8 image[240]{};
  bool Read(const Section&,u64 at,u8 *dst,size_t bytes) {
    assert(at<=sizeof image && bytes<=sizeof image-at);
    memcpy(dst,image+at,bytes); return true;
  }
};
''' + section('struct Pfs0Entry {','/// Read an archive') + section('static bool ArchiveArm32','bool Games(') + r'''
int main(){
    Nca p;
    auto b=p.image;
    memcpy(b,"PFS0",4);b[4]=2;b[8]=16;
    b[48]=160;b[56]=5;memcpy(b+64,"main\0main.npdm",15);
    memcpy(b+80,"META",4);b[80+0x70]=128;b[80+0x74]=32;
    memcpy(b+208,"ACI0",4);memcpy(b+224,&id,8);
    assert(ArchiveArm32(p,id) && !ArchiveArm32(p,id+4096));
    p.program_id+=4096;assert(!ArchiveArm32(p,p.program_id));p.program_id=id;
    b[92]=1;assert(!ArchiveArm32(p,id));b[92]=0;
    for (unsigned i=0;i<240;i++) {p.sections[0].data_size=i;assert(!ArchiveArm32(p,id));}
    p.sections[0].data_size=240; b[56]=0;assert(!ArchiveArm32(p,id));
    b[56]=5;memset(b+40,255,8);assert(!ArchiveArm32(p,id));
}
'''
with tempfile.TemporaryDirectory() as d:
    p=Path(d)/'archive.cc'
    p.write_text(code)
    subprocess.run(['c++','-std=c++17','-Wall','-Werror','-fsanitize=address,undefined','-no-pie',
                    '-I'+str(root/'src/layered/upstream'),p,'-o',p.with_suffix('')],check=True)
    subprocess.run([p.with_suffix('')],check=True)
print('ARM32: matched member, wrong ID, 64-bit, every truncated prefix, duplicate and overflowing entries passed.')
