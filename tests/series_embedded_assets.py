"""Verify the standalone NRO's real embedded resources without any SD companion."""
from pathlib import Path
import hashlib,json,os,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
module=(repo/'standin/standin.nso').read_bytes()
addon=(repo/'standin/addons/provider.nso').read_bytes()
device=(repo/'standin/switch2/device.nso').read_bytes()
upstream=json.loads((repo/'standin/upstream.json').read_text())['binary']
assert len(module)==upstream['bytes'] and hashlib.sha256(module).hexdigest()==upstream['sha256']
source=r'''
#include "embedded_assets.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
FILE *__wrap_fopen(const char *p,const char *m) {(void)p;(void)m;assert(!"No companion file may be opened");return NULL;}
int __wrap_lstat(const char *p,struct stat *s) {(void)p;(void)s;assert(!"No SD lookup is needed");return -1;}
int main(int argc, char **argv) {
 (void)argv;
 size_t n;const void *bytes=argc==1?iz_embedded_standin(&n):argc==2?iz_embedded_device_standin(&n):iz_embedded_addon_standin(&n);
 assert(n>0x100 && !memcmp(bytes,"NSO0",4));
 assert(fwrite(bytes,1,n,stdout)==n);
 return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='brerun-embedded-') as tmp:
 out=Path(tmp);(out/'test.c').write_text(source)
 for full in (False,True):
  assets=out/str(full);args=['python3',repo/'tools/embed_assets.py',assets]
  if full:args+=['--switch1-source',os.environ.get('IZ_SWITCH1_SOURCE',repo.parent/'nx-brerun-baseline-0.1.92/candidate-r129/source')]
  subprocess.run(args,check=True)
  assert (assets/'brerun-ovl32.bin').read_bytes()==(repo/'standin/arm32/overlay.nso').read_bytes()
  assert (assets/'brerun-standin.bin').read_bytes()==module
  assert (assets/'brerun-device.bin').read_bytes()==device and device!=module
  groups=('common','switch1') if full else ('common',)
  for p in [repo/'LICENSE',repo/'THIRD_PARTY_NOTICES.md',repo/'THIRD_PARTY_LICENSES.txt',repo/'standin/LICENSE',repo/'standin/upstream.json',repo/'assets/menu-icons/LICENSE',*[p for g in groups for p in (repo/'licenses'/g).iterdir() if p.is_file()]]:
   name=p.relative_to(repo).as_posix()
   if name.startswith('licenses/'):name=name[len('licenses/'):]
   elif name.startswith('assets/menu-icons/'):name='menu-icons/'+p.name
   assert (assets/'licenses'/name).read_bytes()==p.read_bytes(),p
  # Use the actual arm64 assets when testing a build. Host-only tests have no SDK.
  for leaf in ('br-hb.nro','nx2-brerun-icon.jpg'):
   if os.environ.get('BR_HB_ASSETS'):
    (assets/leaf).write_bytes((Path(os.environ['BR_HB_ASSETS'])/leaf).read_bytes())
   else:
    (assets/leaf).touch()
  exe=assets/'read'
  subprocess.run(['cc','-std=c11','-O1','-Wall','-Wextra','-Werror','-Isrc',out/'test.c',repo/'src/embedded_assets.c',repo/'src/embedded_assets.s','-Wa,-I'+str(assets),'-Wl,--wrap=fopen,--wrap=lstat','-o',exe],cwd=repo,check=True)
  assert subprocess.check_output([exe],cwd=out)==module
  assert subprocess.check_output([exe,'device'],cwd=out)==device
  assert subprocess.check_output([exe,'addon','test'],cwd=out)==addon
  # Files from old installations cannot replace the built-in verified module.
  for prefix in ('switch/nx2-brerun','iz2s/modules/nx2-brerun','switch/nx2-brerun-test','iz2s/modules/nx2-brerun-test'):
   path=out/'sdmc:'/prefix/'standin.nso';path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(b'unrelated existing companion')
   assert subprocess.check_output([exe],cwd=out)==module
   assert subprocess.check_output([exe,'device'],cwd=out)==device
   assert path.read_bytes()==b'unrelated existing companion'
print('Embedded resources passed both configurations: exact upstream module, external licence files, no SD lookup, existing companion files unchanged.')
