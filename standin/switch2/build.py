#!/usr/bin/env python3
"""Build a native Switch 2 SD save module without editing the archived upstream tree."""
from pathlib import Path
import argparse, hashlib, json, os, shutil, subprocess, sys, tempfile

here = Path(__file__).resolve().parent
upstream = here.parent / 'upstream'
source = upstream / 'kaihen'

def prepare(dest):
    for item in json.loads((upstream/'source-files.json').read_text()):
        path = source/item['path']
        if hashlib.sha256(path.read_bytes()).hexdigest() != item['sha256']:
            raise ValueError(f'Archived source differs: {path}')
    shutil.copytree(source, dest)
    work = dest/'standin'
    shutil.copyfile(here/'device_save.h', work/'source/device_save.h')
    subprocess.run(['patch','--batch','--fuzz=0','-p0','-i',here/'device.patch'],cwd=work,check=True)
    return work

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    parser.add_argument('--sdk', type=Path, default=Path(os.environ.get('DEVKITPRO','/opt/devkitpro')))
    args = parser.parse_args()
    if args.output.resolve() == (here.parent/'standin.nso').resolve():
        parser.error('The Switch 1 module must remain intact.')
    with tempfile.TemporaryDirectory() as tmp:
        work = prepare(Path(tmp)/'kaihen')
        subprocess.run(['make',f'DEVKITPRO={args.sdk.resolve()}',f'PYTHON={sys.executable}','OUT=build'],
                       env={k:v for k,v in os.environ.items() if k not in ('DIAG','SDPROBE','LIBOUNCE','MAKEFLAGS')},
                       cwd=work,check=True)
        blob = (work/'build/subsdk').read_bytes()
        if blob[:4]!=b'NSO0' or blob.count(b'NX2STANDIN-SAV1\0')!=1 or blob.count(b'NX2STANDIN-SAC1\0')!=1:
            raise ValueError('Missing save module configuration')
        args.output.write_bytes(blob)
        print(len(blob), hashlib.sha256(blob).hexdigest())
