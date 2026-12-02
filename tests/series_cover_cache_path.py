"""Both launches can cache artwork when a menu omits an absolute NRO path."""
from pathlib import Path
import subprocess
import tempfile

project = Path(__file__).resolve().parents[1]
fixture = r'''
#include "library_cache.h"
#include "install_layout.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cover_clear(Cover *cover) {
    free(cover->pixels);
    *cover=(Cover){0};
}

int main(int argc, char **argv) {
    assert(argc==2);
    const char *root = strcmp(argv[1], "kai") ? IZ2S_APP_ROOT : KAIHEN_APP_ROOT;
    const char *nro[] = { NULL, "", "launcher.nro", "/switch/launcher.nro",
                          KAIHEN_APP_ROOT "/launcher.nro", IZ2S_APP_ROOT "/launcher.nro" };
    char expected[512];
    snprintf(expected,sizeof expected,"%s/.library-cache",root);
    unsigned char rgba[] = {11, 77, 125, 255};
    Cover sample={rgba,1,1};
    for (size_t i=0;i<sizeof nro/sizeof *nro;++i) {
        char dir[512];
        assert(iz_library_cache_open(nro[i],dir));
        assert(!strcmp(dir,expected));
        if (!i) assert(iz_library_cover_write(dir,726,&sample));
        Cover recovered={0};
        assert(iz_library_cover_read(dir,726,&recovered));
        assert(recovered.width==1 && recovered.height==1 && !memcmp(recovered.pixels,rgba,sizeof rgba));
        cover_clear(&recovered);
    }
    return 0;
}
'''
with tempfile.TemporaryDirectory() as temporary:
    work = Path(temporary)
    (work / 'check.c').write_text(fixture)
    for candidate in (False, True):
        for layout in ('kai', 'iz'):
            card = work / f'{candidate}-{layout}'
            (card / 'sdmc:/iz2s').mkdir(parents=True)
            if layout == 'iz':
                (card / 'sdmc:/iz2s/iz2sciv-sd-manifest.json').write_text('{"format":"iz2sciv.sd.v1"}')
            binary = card / 'check'
            flags = ['-DIZ_BRERUN_TEST_INSTALL'] if candidate else []
            subprocess.run(['cc','-O2','-Wall','-Wextra','-Werror','-std=gnu11','-ffunction-sections',
                            '-fdata-sections',*flags,'-Isrc',work/'check.c','src/settings.c','src/library_cache.c',
                            '-Wl,--gc-sections','-o',binary], cwd=project, check=True)
            subprocess.run([binary,layout],cwd=card,check=True)
            assert len(list(card.rglob('*.rgba')))==1
print('Cache key round-trips with absent, relative and canonical NRO paths, on both SD layouts and in both installations.')
