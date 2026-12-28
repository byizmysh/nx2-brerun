from pathlib import Path
import subprocess as sp
import tempfile

root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as d:
    for name in ('session_report','session_report_ui','activity'):
        exe=Path(d)/name
        sp.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-O1','-Isrc','-fsanitize=address,undefined',
                '-no-pie','-fno-sanitize-recover=all',f'tests/{name}.c','-o',exe],check=True,cwd=root)
        sp.run([exe],check=True,cwd=d)
