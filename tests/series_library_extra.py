"""Exercise the production optional library root with a disposable SD tree."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
fixture = r'''
#include "library_cache.h"
#include "archive_inventory.h"
#include "settings.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

int main(void) {
    const char *self = "sdmc:/switch/nx2-brerun/nx2-brerun.nro";
    char cfg[768],bak[800],tmp[800];
    assert(iz_app_data_path(self,"library-folder.cfg",cfg,sizeof cfg));
    snprintf(bak,sizeof bak,"%s.previous",cfg);
    snprintf(tmp,sizeof tmp,"%s.tmp",cfg);
    assert(br_library_extra_load(self) && !*br_library_extra_root() && !br_library_extra_missing());
    assert(iz_library_game_path("Games/foo.nup"));
    const char *invalid[] = {"sdmc:/", "/Other", "usb:/Other", "sdmc:/Games","games/Nested","SDMC:/Games",
        "Library/../Games","Library//Collection","Library/Link","Library/Link/Child","Library/Missing",
        "Library/.internal","Library/Foo.nxbrerun","Library/romfs","Library/Mods","Library/saves",
        "Library/file","Nintendo", "Nintendo/Album","switch","atmosphere","iz2s","nx2-brerun",
        "Library/escape\nabc","Library/.. ","Library/broken:dir","Library/a.brerun-pending"};
    for (size_t i=0;i<sizeof invalid/sizeof invalid[0];i++) assert(br_library_extra_save(self,invalid[i]));
    assert(!br_library_extra_save(self,"sdmc:/Library/Collection"));
    assert(!strcmp(br_library_extra_root(),"Library/Collection"));
    assert(!iz_library_game_path("Library/Collection/game.nup"));
    assert(br_library_extra_load(self));
    assert(iz_library_game_path("library/COLLECTION/Game.nup"));
    assert(iz_archive_inventory_root("Library/Collection/Game.nsp") >= 0);
    assert(!iz_library_game_path("Library/CollectionX/Game.nup"));
    assert(!iz_library_game_path("Library/Collection/../Game.nup"));
    assert(!iz_library_game_path("Library/Collection/X.brerun-pending/Game.nsp"));
    assert(!rename(cfg,bak));
    assert(br_library_extra_load(self) && iz_library_game_path("Library/Collection/Game.nup"));
    assert(!rename(bak,cfg));
    assert(!rename("sdmc:/Library/Collection","sdmc:/Library/Absent"));
    assert(!br_library_extra_load(self) && br_library_extra_missing());
    assert(!strcmp(br_library_extra_root(),"Library/Collection"));
    assert(!iz_library_game_path("Library/Collection/Game.nup") && iz_library_game_path("Games/game.nsp"));
    assert(!rename("sdmc:/Library/Absent","sdmc:/Library/Collection"));
    assert(br_library_extra_load(self));
    assert(!mkdir(tmp,0700));
    assert(br_library_extra_save(self,"Library"));
    assert(!rmdir(tmp) && br_library_extra_load(self) && !strcmp(br_library_extra_root(),"Library/Collection"));
    char folder[240]="Library";
    for (int i=0;i<28;i++) strcat(folder,"/Games");
    assert(!br_library_extra_save(self,folder) && br_library_extra_load(self));
    assert(iz_library_game_path(folder) && !strcmp(folder,br_library_extra_root()));
    assert(!br_library_extra_save(self,"") && br_library_extra_load(self));
    assert(!*br_library_extra_root() && !iz_library_game_path(folder));
    FILE *f=fopen(cfg,"wb");
    assert(f && fprintf(f,"BRF1\nLibrary\nGames\n")>0 && !fclose(f));
    assert(!br_library_extra_load(self) && br_library_extra_missing() && !iz_library_game_path("Library/a.xci"));
    assert(!br_library_extra_save(self,"") && br_library_extra_load(self));
    puts("PASS optional library root, nested selection, overlap, pending state, restart, interrupted write and reset");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-library-extra-") as name:
    root = Path(name)
    card = root / "sdmc:"
    for folder in ("Games/Nested", "Nintendo/Album", "Library/Collection/Child", "Library/.internal",
                   "Library/Foo.nxbrerun", "Library/romfs", "Library/Mods", "Library/saves",
                   "Library/a.brerun-pending", "Library" + "/Games"*28):
        (card / folder).mkdir(parents=True)
    (card / "Library/file").touch()
    (card / "Library/Link").symlink_to("Collection")
    (root / "extra.c").write_text(fixture)
    subprocess.run(["cc","-std=gnu17","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-no-pie",
                    "-fno-omit-frame-pointer","-ffunction-sections","-fdata-sections","-Isrc",root/"extra.c",
                    "src/library_cache.c","src/settings.c","src/archive_inventory.c","-Wl,--gc-sections",
                    "-o",root/"extra"],cwd=repo,check=True)
    subprocess.run([root/"extra"],cwd=root,check=True)
