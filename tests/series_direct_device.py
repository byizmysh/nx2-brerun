"""Exercise SD-backed capacities, flags, and grouped commit on both routes."""
import subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as name:
    exe=Path(name)/'device'
    flags=['cc','-no-pie','-g','-O1','-std=gnu11','-Wall','-Werror','-fsanitize=address,undefined',
           '-fno-sanitize-recover=all','-ffunction-sections','-fdata-sections','-Isrc','-Wl,--gc-sections']
    for src in (['tests/direct_capacity.c','src/nup.c','-lzstd'],['tests/direct_save_group.c'],
                ['-DBR_SWITCH1_SAVE=1','tests/direct_save_group.c']):
        subprocess.run(flags+src+['-o',exe],cwd=root,check=True)
        subprocess.run([exe],check=True)
print('PASS Direct device sizes, journal growth, account isolation and damaged control data')
