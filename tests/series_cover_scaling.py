"""Compare the library's cover renderer with nearest-neighbour RGBA at every pixel."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo/'src/browser.c').read_text()
cover = source[source.index('static void cover_pixels('):source.index('static unsigned blend_color(')]
with tempfile.TemporaryDirectory() as work:
    build = Path(work)
    (build/'cover_pixels.inc').write_text(cover)
    exe = build/'render'
    subprocess.run(['cc','-std=c17','-O2','-Wall','-Wextra','-Werror','-I'+str(repo/'src'),'-I'+str(build),
                    str(repo/'tests/cover_scaling.c'),'-o',exe], check=True)
    subprocess.run([exe],check=True)
