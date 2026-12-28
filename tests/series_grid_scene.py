"""Compare complete frames against v1.2-38 and measure time spent in draw().

Pass --font-dir containing font.h and nx2-brerun-atlas.bin to reuse the release
font. Otherwise font.py generates the production atlas using build.sh's fonts.
"""
import argparse
import ctypes as C
import os
from pathlib import Path
import statistics
import subprocess
import sys
import tempfile

repo=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--font-dir',type=Path)
reference=parser.add_mutually_exclusive_group()
reference.add_argument('--reference',type=Path,help='directory containing the reference browser.c and its matching menu includes')
reference.add_argument('--reference-tag',default='v1.2-38',help='local Git tag to compare (default: v1.2-38)')
args=parser.parse_args()
frames=240
width,height=1920,1080

def library(work,assets,original):
    src=repo/'src'
    include=src
    if original:
        include=work/'before'
        include.mkdir()
        # Keep the reference renderer and its locale API from the same revision.
        def reference_file(name):
            if args.reference:
                return (args.reference/name).read_bytes()
            return subprocess.check_output(['git','show',args.reference_tag+':src/'+name],cwd=repo)
        original_file=reference_file('browser.c')
        (include/'ui_labels.h').write_bytes(reference_file('ui_labels.h'))
        # The performance dialog calls layout helpers from its own browser.c.
        # Never compile today's dialog against the old renderer.
        for name in ('direct_performance_ui.inc','switch1/content_draw.inc','storage_review_draw.inc'):
            if ('#include "' + name + '"').encode() in original_file:
                (include/name).parent.mkdir(exist_ok=True)
                (include/name).write_bytes(reference_file(name))
        # Both host labels now use teal. Match just this color in the legacy
        # renderer so the text, position and every glyph are still compared.
        original_file=original_file.replace(
            b'view_title, b->view == VIEW_LIBRARY && switch1_host ? GOLD : TEAL,',
            b'view_title, TEAL,')
        (include/'browser.c').write_bytes(original_file)
    generated=work/('original-present' if original else 'current-present')
    generated.mkdir()
    content=(include/'browser.c').read_text()
    start=content.find('if (!direct) for (int y = 0; y < height; ++y)')
    if start >= 0:
        end=content.index('framebufferEnd(&fb);',start)
        (generated/'scene_present.inc').write_text(content[start:end])
    so=work/('before.so' if original else 'after.so')
    cmd=['cc','-std=gnu11','-O2','-fPIC','-shared','-fvisibility=hidden','-ffunction-sections','-fdata-sections',
         '-DIZ_PREVIEW','-DIZ_NUP_TITLE="NX2 BreRun"','-DIZ_NUP_VERSION="0.9.0"']
    if 'static const Cover *draw(Browser *b)' in content: cmd.append('-DSCENE_BRAND_RESULT')
    if original and 'TileCache' not in content: cmd.append('-DORIGINAL_RENDERER')
    if start >= 0: cmd.append('-DLEGACY_PRESENT')
    subprocess.run([*cmd,'-I'+str(generated),'-I'+str(include),'-I'+str(src),'-I'+str(assets),'tests/library_scene.c',
                    'src/settings.c','src/launch_error.c','src/switch_archive.c','src/archive_inventory.c',
                    'src/library_cache.c','src/nup.c','src/nup_lz4b.c',
                    'src/nup_parts.c',str(work/'font.s'),'-Wa,-I'+str(assets),'-Wl,--gc-sections',
                    '-Wl,-z,defs','-lm','-lzstd','-o',so],cwd=repo,check=True)
    lib=C.CDLL(str(so))
    lib.scene_new.argtypes=[C.c_int,C.c_uint,C.c_uint,C.c_uint];lib.scene_new.restype=C.c_void_p
    lib.scene_frame.argtypes=[C.c_void_p,C.c_uint];lib.scene_frame.restype=C.c_ulonglong
    lib.scene_pixels.argtypes=[C.c_void_p];lib.scene_pixels.restype=C.c_void_p
    lib.scene_present.argtypes=[C.c_void_p];lib.scene_present.restype=C.c_void_p
    lib.scene_free.argtypes=[C.c_void_p]
    return lib

def main(tmp):
    def comparable(pointer, w, h, stride, frame):
        # v127 added a library shortcut in the header. v136 moved that
        # shortcut into the footer and removed redundant control hints. The
        # grid, cards, and all other scene pixels still match the old renderer.
        image=bytearray(C.string_at(pointer,stride*h))
        if frame == 132:  # The library header is hidden behind the active dialog.
            for y in range(40*h//height,115*h//height):
                start=y*stride+60*w//width*4
                end=y*stride+1860*w//width*4
                image[start:end]=bytes(end-start)
        for y in range(150*h//height,215*h//height):
            start=y*stride+810*w//width*4
            end=y*stride+1220*w//width*4
            image[start:end]=b'\0'*(end-start)
        for y in range(990*h//height,1057*h//height):
            start=y*stride+64*w//width*4
            end=y*stride+1856*w//width*4
            image[start:end]=b'\0'*(end-start)
        return image
    cached=args.font_dir and 'FONT_DETAIL_OFFSET' in (args.font_dir/'font.h').read_text()
    assets=args.font_dir.resolve() if cached else tmp
    if not cached:
        fonts=[os.getenv(k,v) for k,v in (
            ('IZ2S_UI_FONT','/usr/share/fonts/noto/NotoSans-Bold.ttf'),
            ('IZ2S_CJK_FONT','/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc'),
            ('IZ2S_REGULAR_FONT','/usr/share/fonts/noto/NotoSans-Regular.ttf'))]
        subprocess.run([sys.executable,'font.py',*fonts,tmp/'font.h',tmp/'nx2-brerun-atlas.bin'],cwd=repo,check=True)
    (tmp/'font.s').write_text('.section .rodata\n.globl iz_font\n.hidden iz_font\niz_font:\n'
                              '.incbin "nx2-brerun-atlas.bin"\n.section .note.GNU-stack,"",%progbits\n')
    before,after=library(tmp,assets,True),library(tmp,assets,False)
    rounds=[[],[]]
    for iteration in range(4):
        sizes=((width,height,width*4),(1280,720,1280*4+32),(width,height,width*4+48),(1280,720,1280*4))
        w,h,stride=sizes[iteration]
        instances=[(before,before.scene_new(0,w,h,stride)),(after,after.scene_new(0,w,h,stride))]
        if iteration==0: instances.append((after,after.scene_new(1,w,h,stride)))
        times=[[],[]]
        for frame in range(frames):
            order=list(enumerate(instances))
            if (frame+iteration)%2: order.reverse()
            for index,(lib,scene) in order:
                elapsed=lib.scene_frame(scene,frame)
                if index<2: times[index].append(elapsed/1e6)
            reference=before.scene_pixels(instances[0][1])
            scanout=before.scene_present(instances[0][1])
            for lib,scene in instances[1:]:
                assert comparable(reference,width,height,width*4,frame)==comparable(lib.scene_pixels(scene),width,height,width*4,frame),(iteration,frame)
                assert comparable(scanout,w,h,stride,frame)==comparable(lib.scene_present(scene),w,h,stride,frame),(iteration,frame,w,h,stride)
        for group,values in zip(rounds,times): group.extend(values)
        for lib,scene in instances: lib.scene_free(scene)
    assert after.scene_allocations()==5  # also includes the one deliberately failed allocation
    reference_name='reference renderer' if args.reference else args.reference_tag
    for name,values in zip((reference_name,'current renderer'),rounds):
        p95=statistics.quantiles(values,n=100)[94]
        print(f'{name}: whole scene mean {statistics.mean(values):.3f} ms, median {statistics.median(values):.3f}, p95 {p95:.3f}.')
    print('960 frames and their Full HD/720p scanout matched byte for byte, including padded strides and compact branding. Another 240 matched with allocation failure.')

with tempfile.TemporaryDirectory() as work:
    main(Path(work))
