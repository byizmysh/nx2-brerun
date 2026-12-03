"""TitleID data routes and direct-runtime cross-game read paths."""
from pathlib import Path
import subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='brerun-title-data-') as tmp:
    root=Path(tmp);exe=root/'layout'
    flags=['-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
           '-ffunction-sections','-fdata-sections','-I'+str(repo/'src')]
    subprocess.run(['cc',*flags,'-DIZ_HAS_SWITCH1','-DIZ_BRERUN_TEST_INSTALL',repo/'tests/title_data_layout.c',
                    repo/'src/settings.c',repo/'src/save_backup.c','-Wl,--gc-sections','-o',exe],check=True)
    subprocess.run([exe],cwd=root,check=True)
    source=(repo/'src/save_storage.inc').read_text()
    start=source.index('static bool foreign_save_path(');end=source.index('\nstatic bool foreign_save_exists(',start)
    driver=root/'foreign.c'
    driver.write_text('''#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <string.h>
typedef uint64_t u64;
#define FS_MAX_PATH 769
static const char *SAVE_UP;
'''+source[start:end]+'''
int main(void) {
    char path[FS_MAX_PATH];
    SAVE_UP="/iz2s/modules/nx2-brerun-test/contents/0400000000001000";
    assert(foreign_save_path(UINT64_C(0x0400abcd00002000),path));
    assert(!strcmp(path,"/iz2s/modules/nx2-brerun-test/contents/0400ABCD00002000/save"));
    SAVE_UP="/iz2s/modules/nx2-brerun-test/nup-0400000000001000";
    assert(foreign_save_path(UINT64_C(0x0400abcd00002000),path));
    assert(!strcmp(path,"/iz2s/modules/nx2-brerun-test/nup-0400abcd00002000/save"));
    assert(!foreign_save_path(0,path));
}
''')
    subprocess.run(['cc',*flags,driver,'-o',root/'foreign'],check=True)
    subprocess.run([root/'foreign'],check=True)
print('Direct-runtime foreign save paths preserve both canonical and legacy game folders.')
