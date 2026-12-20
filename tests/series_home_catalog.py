"""Exercise installed title and revision selection without an imported game."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as temp:
    exe = Path(temp) / "catalog-test"
    subprocess.run(["cc", "-std=c17", "-Wall", "-Wextra", "-Werror",
                    "-Itests/home_catalog_host", "tests/home_catalog.c",
                    "src/layered/home_catalog.c", "-lz", "-o", str(exe)], cwd=repo, check=True)
    subprocess.run([exe], check=True)
print("HOME catalog pagination, missing metadata, editions, revision selection and revalidation passed.")
