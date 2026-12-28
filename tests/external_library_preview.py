"""Render external library screens at both console output sizes with the production drawing code."""
from pathlib import Path
import argparse
import os
import subprocess
import sys
import tempfile

from PIL import Image

repo = Path(__file__).resolve().parents[1]
src = repo / "src"
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("output", type=Path)
parser.add_argument("--font-dir", type=Path, help="Reuse font.h, the atlas and its two icons from mods_preview.py")
args = parser.parse_args()
out = args.output.resolve()
out.mkdir(parents=True, exist_ok=True)

def section(source, start, end):
    index = source.index(start)
    return source[index:source.index(end, index)]

with tempfile.TemporaryDirectory() as work:
    build = Path(work)
    assets = args.font_dir.resolve() if args.font_dir else build
    if not args.font_dir:
        subprocess.run([sys.executable, repo / "font.py", "/usr/share/fonts/noto/NotoSans-Bold.ttf",
                        "/usr/share/fonts/noto-cjk/NotoSansCJK-Bold.ttc", "/usr/share/fonts/noto/NotoSans-Regular.ttf",
                        build / "font.h", build / "nx2-brerun-atlas.bin"], check=True)
        subprocess.run([sys.executable, repo / "icon.py", repo / "assets/icon.png", build / "icon.jpg",
                        build / "nx2-brerun-icon-70.png", build / "nx2-brerun-icon-47.png"], check=True)
    ui = (src / "external_library_ui.inc").read_text()
    browser = (src / "browser.c").read_text()
    footer = section(browser, '    const int launcher = 1856 - shortcut_width("+", "Launcher");',
                     "    if (b->dialog == DIALOG_IPS)")
    footer = footer.replace("#ifndef IZ_PREVIEW", "").replace("#endif", "")
    helpers = (section(ui, "static const char *external_name", "static void open_external_prepared")
               + section(ui, "static const char *external_folder_action", "static void external_clear_list")
               + section(ui, "static void draw_usb_files", "static void usb_file_action")
               + "static void collect_external_footer(const Browser *b) {\n" + footer + "}\n")
    (build / "external_preview_functions.inc").write_text(helpers)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-O2", "-DIZ_PREVIEW", "-DIZ_DIRECT_ENGINE", '-DIZ_NUP_TITLE="NX2 BreRun"',
                    '-DIZ_NUP_VERSION=""', "-I"+str(src), "-I"+str(assets), "-I"+work,
                    "-ffunction-sections", "-fdata-sections", repo / "tests/external_library_preview.c",
                    src / "font_atlas.s", src / "usb_import.c", src / "external_source.c",
                    src / "nup_parts.c", src / "switch_archive.c", "-Wa,-I"+str(assets), "-Wl,--gc-sections", "-lm",
                    "-o", build / "preview"], check=True)
    subprocess.run([build / "preview"], check=True, cwd=build)
    for raw in sorted(build.glob("*.rgba")):
        size = (1280,720) if raw.stem.endswith("-720p") else (1920,1080)
        im = Image.frombytes("RGBA",size,raw.read_bytes()).convert("RGB")
        im.save(out / (raw.stem + ".png"))
print(out)
