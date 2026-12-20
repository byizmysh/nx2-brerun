"""Read-only source notes for inert text fixtures, using the actual catalog and SD path resolver."""
import hashlib
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
test_program = r'''
#include "layered/patch_catalog.h"
extern "C" {
#include "settings.h"
}
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char **argv) {
    if (argc < 4) return 1;
    char data[512];
    const uint64_t id = std::strtoull(argv[2], nullptr, 16);
    if (!iz_title_data_path(argv[1], id, "nsz-", "-layeredfs", true, data, sizeof data)) return 2;
    iz_patch_catalog_scan(data, "");
    int row = 0;
    while (row < iz_patch_catalog_count() && std::strcmp(iz_patch_catalog_name(row), argv[3])) ++row;
    if (row == iz_patch_catalog_count()) return 3;
    auto read = [&]() {
        iz_patch_source_open(row, data);
        const char *states[] = {"unreadable", "absent", "invalid", "unknown", "match"};
        std::printf("%s|%s\n", states[iz_patch_source_state()], iz_patch_source_digest());
        for (int i = 0; i < iz_patch_source_count(); ++i)
            std::printf("%s\t%s\n", iz_patch_source_package(i), iz_patch_source_location(i));
    };
    read();
    if (argc > 4) {
        std::puts("--"); std::fflush(stdout);
        if (std::getchar() == EOF) return 4;
        read();
    }
}
'''

with tempfile.TemporaryDirectory() as work:
    root = Path(work)
    programs = root/'programs'
    programs.mkdir()
    harness = programs/'read.cpp'
    harness.write_text(test_program)
    flags = ['-Isrc','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections']
    subprocess.run(['cc','-std=gnu11',*flags,'-c','src/settings.c','-o',programs/'settings.o'],cwd=repo,check=True)
    exe = programs/'read'
    subprocess.run(['c++','-std=c++17',*flags,harness,'src/layered/patch_catalog.cpp',programs/'settings.o',
                    '-Wl,--gc-sections','-lcrypto','-o',exe],cwd=repo,check=True)
    menu_source=(repo/'src/layered/input.inc').read_text()
    controls=menu_source[menu_source.index('    if (l->screen == IZ_LFS_PATCH_SOURCE)'):
                         menu_source.index('    if (l->screen == IZ_LFS_PATCH_CONFIRM)')]
    menu=programs/'menu.c'
    menu.write_text('''#include <assert.h>
#include <stdbool.h>
enum {IZ_LFS_PATCH_SOURCE,IZ_LFS_PATCH_DETAIL,IZ_LFS_PATCH_CONFIRM,LAYERED_PATCH_SOURCE,
      grid_up=1,grid_down=2,HidNpadButton_Y=4,HidNpadButton_X=8};
typedef struct {int screen,cursor,source_record;} Session;
typedef struct {Session l;int checked;} Browser;
static bool iz_patch_catalog_can_toggle(int i){(void)i;return false;}
static int iz_patch_source_count(void){return 2;}
static void iz_layered_show(Session *l,int s){l->screen=s;}
static void start_layered_work(Browser *b,const char *self,int action){
    (void)self;assert(action==LAYERED_PATCH_SOURCE);++b->checked;b->l.source_record=0;
    b->l.screen=IZ_LFS_PATCH_SOURCE;
}
static bool input(Browser *b,int keys){Session *l=&b->l;const char *self="app";
'''+controls+'''return false;}
int main(void){
    Browser b={{IZ_LFS_PATCH_DETAIL,7,0},0};
    assert(input(&b,HidNpadButton_Y) && b.checked==1 && b.l.screen==IZ_LFS_PATCH_SOURCE);
    assert(input(&b,grid_down) && b.l.source_record==1 && b.l.cursor==7);
    assert(input(&b,grid_down) && b.l.source_record==1);
    assert(input(&b,grid_up) && b.l.source_record==0);
    assert(input(&b,HidNpadButton_X) && b.checked==2 && b.l.cursor==7);
}
''')
    subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',menu,'-o',programs/'menu'],check=True)
    subprocess.run([programs/'menu'],check=True)
    title = '0100000000001000'
    kai = root/'sdmc:/switch/nx2-brerun'
    iz = root/'sdmc:/iz2s/modules/nx2-brerun'
    shared = root/'sdmc:/kaihen/exefs_patches/Fixture'
    text = b'These bytes are plain text.\n'
    digest = hashlib.sha256(text).hexdigest()
    filename = 'sample.ips'  # Deliberately invalid patch filename and body.
    def prepare(base, tid=title):
        data = base/'contents'/tid
        local = data/'exefs_patches'; local.mkdir(parents=True)
        (local/filename).write_bytes(text)
        return data
    a, b = prepare(kai), prepare(iz)
    other = prepare(kai,'0100000000002000')
    shared.mkdir(parents=True)
    (shared/filename).write_bytes(text)
    notes = 'patch-sources.tsv'
    def row(package, source, sha=digest):
        return f'{sha}\t{package}\t{source}\n'
    def scan(name=filename):
        args=[exe,'sdmc:/switch/nx2-brerun/nx2-brerun.nro',title,name]
        return subprocess.check_output(args,cwd=root,text=True).splitlines()
    def eq(state, records=(), sha=digest, name=filename):
        assert scan(name) == [f'{state}|{sha}',*records]
    (other/notes).write_text(row('Adjacent game','not this title'))
    (b/notes).write_text(row('IZ2S','IZ source'))
    legacy = kai/f'nsz-{title}-layeredfs'
    (legacy/'exefs_patches').mkdir(parents=True)
    (legacy/'exefs_patches'/filename).write_bytes(text)
    (legacy/notes).write_text(row('Old alias','must not be used'))
    eq('absent')
    (a/notes).write_text(row('First','A') + row('First','A',digest.upper()) + '\r\n' +
                          row('Pack Ω','https://invalid.example/source').replace('\n','\r\n'))
    records = ['First\tA','Pack Ω\thttps://invalid.example/source']
    eq('match',records)
    eq('match',records,name='Fixture/'+filename)
    # Identical local bytes can have different title-specific records in the other layout.
    marker=root/'sdmc:/iz2s/iz2sciv-sd-manifest.json'
    marker.write_text('{"format":"iz2sciv.sd.v1"}')
    eq('match',['IZ2S\tIZ source'])
    marker.unlink()
    for bad in (b'junk', (row('Good','A')+'oops\n').encode(), row('x','y\tz').encode(),
                row('x','x\0y').encode(), row('x','x'*193).encode(), b'X'*65537,
                row('one','two').encode()*513, digest.encode()+b'\t\xff\tx\n'):
        (a/notes).write_bytes(bad)
        eq('invalid')
    (a/notes).unlink()
    (a/notes).symlink_to(other/notes)
    eq('invalid')
    (a/notes).unlink()
    (a/notes).write_text(row('Local','Paper archive'))
    args=[exe,'sdmc:/switch/nx2-brerun/nx2-brerun.nro',title,filename,'refresh']
    with subprocess.Popen(args,cwd=root,stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True) as proc:
        assert proc.stdout.readline().strip()=='match|'+digest
        assert proc.stdout.readline().strip()=='Local\tPaper archive'
        assert proc.stdout.readline().strip()=='--'
        replacement=b'X'*len(text)
        local=a/'exefs_patches'/filename
        local.write_bytes(replacement)
        after,_=proc.communicate('\n')
        assert proc.returncode==0 and after.strip()=='unknown|'+hashlib.sha256(replacement).hexdigest()
    assert (a/notes).read_text()==row('Local','Paper archive')
    local.unlink()
    local.symlink_to(shared/filename)
    eq('unreadable',sha='')
    local.unlink()
    local.touch()
    eq('unknown',sha=hashlib.sha256(b'').hexdigest())
    with local.open('wb') as f:
        f.truncate(16*1024*1024+1)
    eq('unreadable',sha='')
print('Source notes: live SHA-256, replacement after scan, both SD layouts, adjacent game isolation, shared file, duplicates, malformed notes and unreadable files passed.')
