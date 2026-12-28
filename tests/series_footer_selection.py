"""Check the console's primary-action hints for empty, informational and actionable rows."""
from pathlib import Path
import tempfile
import subprocess

root = Path(__file__).resolve().parents[1]
s = (root / "src/browser.c").read_text()


def section(first, end):
    a = s.index(first, s.index("static void collect_footer("))
    return s[a:s.index(end, a)]


c = r"""
#include <assert.h>
#include <stdbool.h>
#include <string.h>
enum { IZ_LFS_HOME_TITLES, IZ_LFS_HOME_VERSIONS, IZ_LFS_HOME_PACKS, IZ_LFS_ATMOSPHERE, IZ_LFS_GAME_ERROR, IZ_LFS_DONOR_ERROR };
typedef struct { bool incomplete, needs_exefs, switch1, directory; } Entry;
typedef struct { int count, selected; Entry items[1]; char notice[16];
    struct { bool gallery,focus; } original_global_settings;
    struct { char name[16]; } layered_entry;
    struct { int cursor; char path[16]; struct { bool program,enabled; } atmosphere; } layered; } Browser;
static int count;
static bool current,blocked,direct_fallback;
static const char *action;
static bool open_log, play_direct;
static bool layered_error_can_play_direct(const Browser *b){(void)b;return direct_fallback;}
static int shortcut(int at,const char *button,const char *label) {
    if (!strcmp(button,"A")) { assert(!action); action=label; }
    if (!strcmp(button,"R") && !strcmp(label,"Open log")) open_log=true;
    if (!strcmp(button,"Y") && !strcmp(label,"Play once with Direct loader")) play_direct=true;
    return at+1;
}
static bool host_blocks_game(const Browser *b,const Entry *e) { (void)b;(void)e;return blocked; }
static int iz_home_titles_count(void){return count;}
static int iz_home_versions_count(void){return count;}
static int iz_home_packs_count(void){return count;}
static bool iz_home_version_current(int n){assert(n==0);return current;}
static void tools(const Browser *b,int screen){int next=0;action=NULL;open_log=play_direct=false;
"""
i=s.index("static bool library_needs_details(")
c=c.replace("static void tools(",s[i:s.index("\n}",i)+2]+"\nstatic void tools(")
c += section("        if (screen == IZ_LFS_HOME_TITLES", "        if (screen == IZ_LFS_PATCHES)")
c += section("        if (screen == IZ_LFS_ATMOSPHERE)", "        if (screen != IZ_LFS_EXTRACTING")
c += "}\nstatic void shelf(const Browser *b,bool library,bool saves){int next=0;action=NULL;\n"
c += section("    if (b->count && (!saves ||", '    next = shortcut(next, "B", "Back");')
c += r"""
}
int main(void) {
    Browser b={0};
    for(int view=0;view<3;++view){shelf(&b,view==0,view==2);assert(!action);}
    for(int screen=0;screen<=IZ_LFS_ATMOSPHERE;++screen){tools(&b,screen);assert(!action);}
    count=1;
    tools(&b,IZ_LFS_HOME_TITLES);assert(!strcmp(action,"Open"));
    tools(&b,IZ_LFS_HOME_VERSIONS);assert(!strcmp(action,"Details"));current=true;
    tools(&b,IZ_LFS_HOME_VERSIONS);assert(!strcmp(action,"Open"));
    tools(&b,IZ_LFS_HOME_PACKS);assert(!strcmp(action,"Review pack"));
    b.layered.atmosphere.program=true;tools(&b,IZ_LFS_ATMOSPHERE);assert(!strcmp(action,"Enable"));
    b.layered.atmosphere.enabled=true;tools(&b,IZ_LFS_ATMOSPHERE);assert(!strcmp(action,"Disable"));
    tools(&b,IZ_LFS_GAME_ERROR);assert(!action && !open_log && !play_direct);
    strcpy(b.layered_entry.name,"Test");strcpy(b.layered.path,"sdmc:/test");
    tools(&b,IZ_LFS_DONOR_ERROR);assert(!strcmp(action,"Choose donor") && open_log && !play_direct);
    direct_fallback=true;
    tools(&b,IZ_LFS_GAME_ERROR);assert(!action && open_log && play_direct);
    b.count=1;shelf(&b,true,false);assert(!strcmp(action,"Play"));
    b.original_global_settings.gallery=true;
    shelf(&b,true,false);assert(!action);  // Play already appears in Gallery.
    shelf(&b,false,false);assert(!strcmp(action,"Open"));
    strcpy(b.notice,"Status");
    shelf(&b,true,false);assert(!strcmp(action,"Play"));
    b.items[0].incomplete=true;shelf(&b,true,false);assert(!strcmp(action,"Details"));
    b.original_global_settings.focus=true;shelf(&b,true,false);assert(!action);
    b.original_global_settings.focus=false;
    b.notice[0]=0;b.original_global_settings.gallery=false;
    b.items[0].incomplete=true;shelf(&b,true,false);assert(!strcmp(action,"Details"));
    b.items[0].incomplete=false;b.items[0].needs_exefs=true;shelf(&b,true,false);assert(!strcmp(action,"Details"));
    b.items[0].switch1=true;shelf(&b,true,false);assert(!strcmp(action,"Play"));
    blocked=true;shelf(&b,true,false);assert(!strcmp(action,"Details"));
    blocked=false;shelf(&b,false,true);assert(!action);
    b.items[0].directory=true;shelf(&b,false,true);assert(!strcmp(action,"Open"));
}
"""
with tempfile.TemporaryDirectory() as work:
    src, exe = Path(work)/"test.c", Path(work)/"test"
    src.write_text(c)
    subprocess.run(["cc", "-std=c17", "-Wall", "-Wextra", "-Werror", src, "-o", exe], check=True)
    subprocess.run([exe], check=True)
print("Footer actions match empty lists, installed revisions, Atmosphere state and incomplete game entries.")
