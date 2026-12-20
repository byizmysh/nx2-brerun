"""Verify prepared RomFS labels from real folder metadata and old library indexes."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
src = (root / 'src/browser.c').read_text()

def portion(start, end):
    pos = src.index(start)
    return src[pos:src.index(end, pos)]

test = r'''
#include "library_cache.h"
#include "layered/bridge.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <string.h>
typedef IzLibraryEntry Entry;
static const char sd_root[]="sdmc:/";
''' + portion('static void read_game_text(', 'static const char *const loose_art') + \
    portion('static void prepared_dlc_hint(', 'static void scan_entry(') + \
    portion('static const char *display_name(', '#ifndef IZ_PREVIEW') + r'''
int main(int argc, char **argv) {
    assert(argc==4);
    IzLayeredMetadata meta;
    assert(iz_layered_folder(argv[1], &meta));
    Entry folder;
    assert(prepared_romfs_card(&folder,argv[1],meta.title,meta.bytes,&meta));
    assert(!strcmp(display_name(&folder),argv[2]));
    assert(folder.loose && !folder.layered_only && !folder.nup && !folder.nup_index[0]);
    assert(!strcmp(folder.name,argv[1]+6) && !strcmp(folder.display_version,"1.1.0"));
    Entry *rows=NULL;
    size_t count=0;
    uint64_t gen=0;
    if (!strcmp(argv[3],"existing")) {
        assert(iz_library_cache_read("cache",&rows,&count,&gen));
        unsigned matched=0;
        for(size_t i=0;i<count;i++) if (!strcmp(rows[i].name,folder.name)) {
            assert(rows[i].loose && !rows[i].nup && !rows[i].nup_index[0]);
            assert(!strcmp(display_name(rows+i),argv[2]) && !strcmp(rows[i].display_version,"1.1.0"));
            ++matched;
        }
        assert(matched==1);
        printf("Cached and rescanned RomFS card matched %s, version %s.\n",folder.title,folder.display_version);
        free(rows);
        return 0;
    }
    assert((folder.nup_addons==NUP_ADDONS_PRESENT)==!strcmp(argv[3],"addons"));
    // A rescan after removing DLC must supersede the cache with DLC.
    if (iz_library_cache_read("cache",&rows,&count,&gen)) {
        assert(rows[0].nup_addons==NUP_ADDONS_PRESENT && folder.nup_addons!=NUP_ADDONS_PRESENT);
        free(rows); rows=NULL;
    }
    Entry other;
    assert(!prepared_romfs_card(&other,argv[1],meta.title+0x1000,meta.bytes,&meta));
    assert(!prepared_romfs_card(&other,argv[1],meta.title,meta.bytes+1,&meta));
    meta.nup_index[1]='f';
    assert(!prepared_romfs_card(&other,argv[1],meta.title,meta.bytes,&meta));
    assert(!iz_library_prepared_revision(folder.name,0x0100000000010000ULL,meta.nup_index));
    Entry items[3]={folder,{.name="Games/old.nup",.title="Other edition",.bytes=100,.nup=true},
                    {.name="Games/original.nup.001",.title="Original",.bytes=1024,.nup=true,.split=true}};
    items[0].title[0]=items[0].display_version[0]=0;
    items[1].title_id=items[2].title_id=meta.title;
    strcpy(items[1].nup_index,meta.nup_index);
    meta.nup_index[1]='a';
    strcpy(items[2].nup_index,meta.nup_index);
    strcpy(items[2].display_version,"1.1.0");
    for (unsigned i=0;i<4;i++) {
        items[2].incomplete=i==1;
        items[2].title_id=meta.title+(i==2?0x1000:0);
        if(i==3) strcpy(items[0].title,"Custom");
        assert(iz_library_cache_write("cache",items,3,&gen));
        assert(iz_library_cache_read("cache",&rows,&count,&gen) && count==3);
        assert(!strcmp(rows[0].title,i==0?"Original":i==3?"Custom":""));
        assert(rows[0].nup_addons==folder.nup_addons);
        assert(!strcmp(items[0].name,rows[0].name) && !rows[0].nup_index[0]);
        free(rows);
    }
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work/'test.c').write_text(test)
    flags = ['-Isrc','-O1','-ffunction-sections','-fdata-sections','-fsanitize=address,undefined']
    subprocess.run(['g++','-std=gnu++20',*flags,'-c','src/layered/bridge.cpp','-o',work/'bridge.o'],
                   cwd=root,check=True)
    subprocess.run(['cc','-std=gnu11',*flags,'-Wall','-Wextra','-Werror','-no-pie',work/'test.c',
                    'src/library_cache.c','src/switch_archive.c','src/layered/direct_metadata.c',
                    work/'bridge.o','-Wl,--gc-sections',
                    '-lstdc++','-o',work/'test'],cwd=root,check=True)
    (work/'cache').mkdir()
    digest='a'*64
    title='04008e001f098000'
    relative=Path('sdmc:/nx2-brerun/games')/(title+'-'+digest)
    dest=work/relative
    (dest/'exefs').mkdir(parents=True)
    (dest/'exefs/main').touch()
    (dest/'romfs.bin').write_bytes(b'1234')
    (dest/'info.txt').write_text(f'title_id={title}\nkind=2\ntitle=Sample Sports\nversion=1.1.0\nromfs_size=4\nnup_index={digest}\n')
    subprocess.run([work/'test',relative,'Sample Sports','fixture'],cwd=work,check=True)
    (work/'cache').rename(work/'sample-cache')
    (work/'cache').mkdir()
    (dest/'title.txt').write_text('Custom title\n')
    (dest/'aoc').mkdir()
    subprocess.run([work/'test',relative,'Custom title','addons'],cwd=work,check=True)
    (dest/'aoc').rmdir()
    subprocess.run([work/'test',relative,'Custom title','fixture'],cwd=work,check=True)
    if 'BRERUN_CARD_CAPTURE' in os.environ:
        (work/'cache').rename(work/'custom-cache')
        (work/'cache').mkdir()
        capture=Path(os.environ['BRERUN_CARD_CAPTURE']).resolve()
        info,=capture.glob('nx2-brerun/games/*/info.txt')
        data=dict(line.split('=',1) for line in info.read_text().splitlines() if '=' in line)
        relative=Path('sdmc:')/info.parent.relative_to(capture)
        dest=work/relative
        (dest/'exefs').mkdir(parents=True)
        (dest/'exefs/main').touch()
        shutil.copyfile(info,dest/'info.txt')
        with (dest/'romfs.bin').open('wb') as sparse:
            sparse.truncate(int(data['romfs_size']))
        for file in (capture/'iz2s/modules/nx2-brerun/.library-cache').glob('index.[01]'):
            shutil.copyfile(file,work/'cache'/file.name)
        subprocess.run([work/'test',relative,data['title'],'existing'],cwd=work,check=True)
    print('Prepared RomFS labels, title.txt priority, missing NUP, exact revision and old cache passed.')
