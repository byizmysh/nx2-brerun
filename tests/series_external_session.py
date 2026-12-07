"""Exercise the prepared-folder metadata reader and external session controller."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
session = (repo / "src/layered/session.c").read_text()

def section(start, end):
    return session[session.index(start):session.index(end, session.index(start))]

with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    generated = (section("static void data_path(", "static void read_folder(")
                 + section("static LfsGame make_request(", "static const char save_folder_error")
                 + section("static void reset_layered_session(", "bool iz_layered_save_game_settings("))
    (root / "external_session_functions.inc").write_text(generated)
    common = ["-O1", "-g", "-ffunction-sections", "-fdata-sections", "-fno-omit-frame-pointer",
              "-fsanitize=address,undefined", "-no-pie", "-Wl,--gc-sections", "-Isrc"]
    objects = []
    for source in ["external_source", "nup"]:
        obj = root / (source + ".o")
        subprocess.run(["cc", "-std=gnu17", *common, "-c", "src/" + source + ".c", "-o", obj], check=True, cwd=repo)
        objects.append(str(obj))
    for args, name in ((["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
                        "-I" + work, "tests/external_session.c"], "session"),
                       (["c++", "-std=gnu++20", "tests/external_folder_metadata.cpp", "src/layered/bridge.cpp",
                         "src/layered/direct_metadata.c", *objects], "metadata")):
        executable = root / name
        subprocess.run([*args, *common, "-o", executable], check=True, cwd=repo)
        subprocess.run([executable], check=True, cwd=root)
