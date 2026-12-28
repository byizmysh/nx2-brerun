"""Simulate Direct presentation with busy fences and no GPU."""
from pathlib import Path
import tempfile
import subprocess
import argparse
import re
repo = Path(__file__).resolve().parents[1]
# On game render threads newlib has no per-thread state. Even formatting
# one unsigned number with snprintf terminated a real host with 0x1959.
for name in ('direct_measure.h','overlay_design.h','direct_hud_draw.inc','direct_hud.inc'):
    header=(repo/'src'/name).read_text()
    if re.search(r'\b(?:v?sn?printf|v?printf|v?fprintf)\s*\(',header):
        raise AssertionError(f"stdio formatting in game-thread HUD code: {name}")
parser=argparse.ArgumentParser()
parser.add_argument('--preview',type=Path,help='Render with a BreRun atlas from mods_preview.py')
opt=parser.parse_args()
with tempfile.TemporaryDirectory() as work:
    tmp=Path(work)
    exe=tmp/'hud'
    assets=[]
    atlas=opt.preview.resolve() if opt.preview else tmp
    if opt.preview:
        assets=['src/font_atlas.s','-Wa,-I'+str(atlas)]
    else:
        # Exercise the same atlas bounds without depending on installed fonts.
        (tmp/'font.h').write_text('enum { FONT_BIG_OFFSET=0,FONT_DETAIL_OFFSET=0,FONT_FOOTER_OFFSET=0,FONT_RECORD=16 };\n'
            'static const unsigned char iz_font[]={'+','.join(
            f'{ch},0,0,0,0,0,0,0,0,242,8,14,12,0,0,0' for ch in range(32,127))+'};\n')
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-I'+str(atlas),
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    'tests/direct_hud.c',*assets,'-o',exe],check=True,cwd=repo)
    subprocess.run([exe, *(['preview'] if opt.preview else [])],check=True,cwd=atlas)
    subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Isrc','-fsanitize=address,undefined',
                    'tests/direct_sensors.c','-o',exe],check=True,cwd=repo)
    subprocess.run([exe],check=True,cwd=tmp)
