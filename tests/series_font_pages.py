"""Round trip every mask through the production decoder, including cache churn."""
import argparse
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / "tools"))
from pack_font import pack, tables, RECORD

args = argparse.ArgumentParser()
args.add_argument("--font-dir", type=Path)
opt = args.parse_args()
if opt.font_dir:
    header = (opt.font_dir / "font.h").read_text()
    raw = (opt.font_dir / "nx2-brerun-atlas.bin").read_bytes()
else:
    # Include page 0, more than one cache cycle, spaces and raw ASCII.
    header = """enum { FONT_RECORD = 16, FONT_SMALL_COUNT = 1024, FONT_BIG_COUNT = 0,
FONT_FOOTER_COUNT = 0, FONT_DETAIL_COUNT = 0, FONT_BIG_OFFSET = 16384,
FONT_FOOTER_OFFSET = 16384, FONT_DETAIL_OFFSET = 16384 };
#define BR_GALLERY_OFFSETS {16384}
#define BR_GALLERY_COUNTS {1}
extern const unsigned char iz_font[];
"""
    raw = bytearray(16400)
    for i in range(1025):
        w, h = (0, 0) if not i else (60, 60)
        RECORD.pack_into(raw, i*16, i+32, len(raw), -1, -2, w, h, 10)
        raw.extend(bytes([i % 251]) * (w*h//2))

layout = tables(header)
packed_header, packed = pack(header, raw)
# Preserve the raw order of all entries in a reference table.
records = b''.join(raw[at:at+count*16] for at, count in layout)
with TemporaryDirectory() as folder:
    d = Path(folder)
    (d/'raw').write_bytes(raw)
    (d/'records').write_bytes(records)
    (d/'packed').write_bytes(packed)
    (d/'font.h').write_text(packed_header)
    (d/'data.s').write_text("""
.section .rodata
.globl iz_font, records, original
iz_font: .incbin "packed"
records: .incbin "records"
original: .incbin "raw"
.section .note.GNU-stack,"",%progbits
""")
    (d/'check.c').write_text(r"""
#include <assert.h>
#include <string.h>
#include <stdint.h>
#include "font_pages.c"
extern const unsigned char records[], original[];
int main(void) {
    for (int pass=0; pass<2; pass++) for (int j=0; j<COUNT; j++) {
        int i=pass ? COUNT-1-j : j;
        const unsigned char *a=records+i*16, *b=iz_font+i*16;
        assert(!memcmp(a,b,4) && !memcmp(a+8,b+8,8));
        uint32_t offset, code;
        memcpy(&offset,a+4,4); memcpy(&code,a,4);
        if (code<128) assert(!(b[7]&128));
        const unsigned char *pixels=br_font_pixels(b);
        assert(pixels && !memcmp(original+offset,pixels,(a[10]*a[11]+1)/2));
    }
    unsigned char bad[16]={0};
    bad[10]=1; bad[11]=1;
    memset(bad+4,255,4); assert(!br_font_pixels(bad));
    bad[7]=128; bad[6]=0; assert(!br_font_pixels(bad));
    bad[7]=127; assert(!br_font_pixels(bad));
    return 0;
}
""")
    subprocess.run(['cc','-O1','-no-pie','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I.','-I'+str(root/'src'), '-DCOUNT='+str(len(records)//16),'data.s','check.c',
                    '-lz','-o','test'],cwd=d,check=True)
    subprocess.run(['./test'],cwd=d,check=True)
    print('PASS', len(records)//16, 'glyphs, forward and reverse; ASCII resident; invalid offsets rejected')
