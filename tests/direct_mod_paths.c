#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <stdint.h>
#include "direct_mod_paths.h"
#define NX2_LOADER 1
#define NXH_FILES 16
typedef uint64_t u64;
static const char *entries[16];
static unsigned pos, closes, loaded, notices, opens;
static int fail_read, fail_close;

static char dir[769];
#if MULTIPLE
static const char *nx2_mods_code[] = {dir};
static const unsigned nx2_mods_codes = 1;
#else
#define nx2_mods_code dir
#endif
static DIR *test_open(const char *p) {
    assert(!strcmp(p,dir));
    pos=0;
    errno=EIO; /* Ignore stale errno even at immediate EOF. */
    return (DIR *)&pos;
}
static struct dirent *test_next(DIR *d) {
    static struct dirent e;
    assert(d==(DIR *)&pos && errno==0);
    if (!entries[pos]) {
        if (fail_read) errno=EIO;
        return NULL;
    }
    strcpy(e.d_name,entries[pos++]);
    return &e;
}
static int test_close(DIR *d) {
    assert(d==(DIR *)&pos);
    closes++;
    return fail_close ? -1 : 0;
}
static FILE *test_find(const char *path,const char *mode) {
    assert(!strcmp(path,"mods/enabled") && !strcmp(mode,"rb"));
    opens++;
    return NULL;
}
static const char *nxh_load(const char *path, const char *name) {
    assert(!strcmp(name,loaded%2 ? "two.nxh" : "one.nxh"));
    const size_t base = strlen(dir);
    assert(!strncmp(path,dir,base) && path[base]=='/' && !strcmp(path+base+1,name));
    loaded++;
    return NULL;
}
#define opendir test_open
#define readdir test_next
#define closedir test_close
#define fopen test_find
#define nx2_log(...) ((void)++notices)
#include "mod_list.inc"

int main(void) {
    char out[8];
    assert(br_mod_path(out,sizeof out,"abc","def") && !strcmp(out,"abc/def"));
    assert(!br_mod_path(out,sizeof out,"abc","defg") && !out[0]);
    assert(!br_mod_path(out,sizeof out,"abcdefghij","t") && !out[0]);
    assert(!br_mod_path(out,0,"a","b"));
    const char *bad[] = {NULL,"",".","..","a/b","a\\b","x:y"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++)
        assert(!br_mod_path(out,sizeof out,"dir",bad[i]) && !out[0]);
    strcpy(dir,"mods");
    assert(!nx2_hook_on("enabled") && opens==1);
    assert(!nx2_hook_on("bad:name") && opens==1);
    nxh_load_all();
    assert(closes==1 && !notices && !loaded);
    entries[0]="one.nxh";
    fail_read=1;
    nxh_load_all();
    assert(closes==2 && notices==1 && !loaded);
    fail_read=0;
    fail_close=1;
    nxh_load_all();
    assert(closes==3 && notices==2 && !loaded);
    fail_close=0;
    entries[0]="two.nxh";
    entries[1]="note.txt";
    entries[2]="one.nxh";
    entries[3]="wrong:name.nxh";
    entries[4]="wrong/name.nxh";
    nxh_load_all();
    assert(closes==4 && loaded==2);
    memset(dir,'d',sizeof dir-1);
    nxh_load_all();
    assert(closes==5 && loaded==(MULTIPLE ? 4 : 2));
    strcpy(dir,"next");
    nxh_load_all();
    assert(closes==6 && loaded==(MULTIPLE ? 6 : 4));
    puts("PASS exact fit, long and invalid names, stale errno, read/close errors, retry and sorting");
}
