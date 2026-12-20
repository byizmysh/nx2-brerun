// Test only on a temporary filesystem.
#include "release_check.h"
#include "checked_file_io.h"
#include <assert.h>

static int moves;
static const char *fault;
static bool mode(const char *s) { return !strcmp(fault,s); }
static bool move(const char *a,const char *b,bool directory) {
    ++moves;
    if (moves==1 && mode("stage-replaced")) {
        FILE *f=fopen(BR_ACTIVE_NRO ".installing-0","wb");
        assert(f && fwrite("external",1,8,f)==8 && !fclose(f));
        return false;
    }
    if ((moves==1 && mode("backup-fail")) || (moves==2 && mode("install-fail"))) return false;
    bool ok=publish(a,b,directory);
    if (!ok) return false;
    if (moves==1 && mode("journal-after")) {
        FILE *f=fopen(KAIHEN_APP_ROOT "/.layered","wb");
        assert(f && !fclose(f));
    }
    if (moves==1 && mode("power")) _Exit(77);
    if (moves==2 && mode("power2")) _Exit(78);
    if (moves==2 && mode("damage")) assert(!truncate(b,128));
    return !(moves==1 && mode("lost-commit")) && !(moves==2 && mode("lost-commit2"));
}
static int mock_space(const char *path,struct statvfs *s) {
    int rc=statvfs(path,s);
    if (mode("full")) s->f_bavail=0;
    return rc;
}
static bool flush(FILE *f) { return durable_file(f) && !mode("sync"); }
#define statvfs(p,s) mock_space(p,s)
#define publish move
#define durable_file flush
#include "../src/app_update.c"
int main(int argc,char **argv) {
    assert(argc==2);
    fault=argv[1];
    assert(br_release_newer("1.2","1.1-88") && br_release_newer("1.1-100","1.1-99"));
    assert(!br_release_newer("1.1-01","1.1") && !br_release_newer("1.1.0","1.1-23"));
    assert(!br_release_newer("1.1-","1.1") && !br_release_newer("1.1.0","1.1"));
    assert(!br_release_newer("1.1.15x","1.1") && !br_release_newer("1.2.3.4","1.1"));
    BrReleaseRequest r={.task=BR_INSPECT};
    br_update_local(&r);
    assert(atomic_load(&r.finished) && !moves);
    if (mode("refuse")) { assert(r.failure); puts(r.failure); return 0; }
    if (r.failure) fprintf(stderr,"Inspect error: %s\n",r.failure);
    assert(!r.failure);
    if (mode("changed")) r.offer.sha[0]^=1;
    if (mode("source")) {
        char file[144];
        snprintf(file,sizeof file,BR_UPDATE_ROOT "/" PACKAGE "%s.nro",r.offer.version);
        FILE *f=fopen(file,"r+b");
        assert(f && !fseek(f,789,SEEK_SET) && fputc(123,f)==123 && !fclose(f));
    }
    if (mode("cancel")) atomic_store(&r.cancel,true);
    atomic_store(&r.finished,false);
    r.task=BR_INSTALL;
    br_update_local(&r);
    assert(atomic_load(&r.finished));
    if (mode("ok")) {
        if (r.failure) fprintf(stderr,"Install error: %s\n",r.failure);
        assert(!r.failure && moves==2 && atomic_load(&r.phase)==BR_COMMITTED);
    } else {
        assert(r.failure && atomic_load(&r.phase)!=BR_COMMITTED);
        if (mode("changed")||mode("source")||mode("cancel")||mode("full")||mode("sync")) assert(!moves);
    }
    puts(r.failure?r.failure:"Installed");
}
