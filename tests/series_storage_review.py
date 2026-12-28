from pathlib import Path
import subprocess as sp
import tempfile
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as d:
    sp.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-fsanitize=address,undefined','-no-pie','-fno-sanitize-recover=all','tests/storage_review.c','src/storage.c','src/nup_parts.c','src/library_cache.c','src/switch_archive.c','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-o',d+'/report'],check=True,cwd=root)
    sp.run(['./report'],check=True,cwd=d)
