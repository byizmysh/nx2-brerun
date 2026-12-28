#include "play_history.h"
#include <assert.h>

int __real_fsync(int);
FILE *__real_fopen(const char *,const char *);
static const char app[]="sdmc:/switch/nx2-brerun/nx2-brerun.nro";
static const char *concurrent_row;
static bool no_space,fail_read,fail_after_sync;
FILE *__wrap_fopen(const char *path,const char *mode) {
    const char *slash=strrchr(path,'/');
    if (fail_read && !strcmp(mode,"rb") && !strcmp(slash ? slash+1 : path,BR_TEST_FILE)) {
        errno=EIO;
        return NULL;
    }
    return __real_fopen(path,mode);
}
int __wrap_fsync(int fd) {
    if(no_space){errno=ENOSPC;return -1;}
    if (concurrent_row) {
        const char *row=concurrent_row;
        concurrent_row=NULL;
        assert(br_test_store(app,row));
    }
    if (fail_after_sync) fail_read=true;
    return __real_fsync(fd);
}

static void check_export(const IzDiagnosticLog *view,const char *title) {
    char name[IZ_LOG_EXPORT_NAME_CAP]={0},path[512];
    assert(iz_export_diagnostic_view(view,"exports",title,"Compatibility history",name));
    assert(!strncmp(name,title,strlen(title)));
    snprintf(path,sizeof path,"exports/%s",name);
    no_space=true;
    char failed[IZ_LOG_EXPORT_NAME_CAP]={0};
    assert(!iz_export_diagnostic_view(view,"exports",title,"Compatibility history",failed) && !*failed);
    no_space=false;
    FILE *f=fopen(path,"rb");
    const size_t n=strlen(view->text);
    char *bytes=malloc(n+1);
    assert(f && bytes && fread(bytes,1,n+1,f)==n && !ferror(f) && !fclose(f));
    assert(!memcmp(bytes,view->text,n));
    free(bytes);
}

static void check_history_updates(IzDiagnosticLog *log,uint64_t game,const char *row) {
    // A second observation of the original title used a different build,
    // revision, mode and host. It must not inherit the other game's result.
    static const char later[]="0400000001234000|game  ·  Direct  ·  Black screen|Switch 2  ·  NUP  ·  Library 1.3 (rev 12)"
                              "|Host 000000000000002C  ·  BreRun 1.1-45  ·  Time unknown\n";
    assert(strstr(log->text,"0400000001234000  ·  Switch 2  ·  NUP  ·  Library 1.1 (rev 2)\n"
                           "Host 000000000000002A  ·  BreRun 1.1-43") && !strstr(log->text,"Reloaded save"));
    check_export(log,"game");
    concurrent_row=later;
    assert(!br_test_store(app,row));
    assert(br_test_view(app,game,log) && strstr(log->text,"Direct  ·  Black screen\n"
        "0400000001234000  ·  Switch 2  ·  NUP  ·  Library 1.3 (rev 12)\nHost 000000000000002C  ·  BreRun 1.1-45"));
    assert(strstr(log->text,"LayeredFS  ·  Reached gameplay") && !strstr(log->text,"Reloaded save"));
    check_export(log,"game");
    assert(br_test_view(app,0,log));
    char *before=strdup(log->text);
    assert(before);
    fail_after_sync=true;
    assert(!br_test_store(app,row));
    assert(fail_read && !br_test_view(app,game,log) && !strcmp(before,log->text));
    fail_after_sync=fail_read=false;
    assert(br_test_view(app,0,log) && !strcmp(before,log->text));
    free(before);
    check_export(log,"NX2 BreRun");
    assert(br_test_view(app,game+1,log) && strstr(log->text,"other  ·  Direct  ·  Reloaded save\n"
        "0400000001234001  ·  Switch 2  ·  NSP  ·  Library 1.2 (rev 9)\nHost 000000000000002B  ·  BreRun 1.1-44"));
    assert(!strstr(log->text,"Black screen") && !strstr(log->text,"Reached gameplay"));
    check_export(log,"other");
    puts("PASS separate game, revision, build and host in exports, concurrent result, failed read and export");
}

int main(void) {
    assert(!mkdir("sdmc:",0700));
    IzDiagnosticLog log={0};
    assert(br_test_view(app,0,&log) && strstr(log.text,"No results"));
    char row[BR_TEST_ROW],path[704],prev[768];
    const uint64_t game=UINT64_C(0x0400000001234000);
    assert(!br_test_line(row,game,42,"game","1.1",2,true,"NUP","1.1-43",true,0,100));
    assert(!br_test_store(app,"invalid\n"));
    assert(br_test_line(row,game,42,"game\n|test","1.1",2,true,"NUP","1.1-43",true,4,100));
    assert(br_test_store(app,row) && br_test_view(app,game,&log));
    BrPlayBook book={0};
    br_play_read(&book,app);
    assert(book.loaded && book.count==1);
    assert(br_play_latest(&book,game,true,true,"NUP","1.1",2)->host==42);
    assert(!br_play_latest(&book,game,false,true,"NUP","1.1",2));
    assert(!br_play_latest(&book,game,true,true,"NUP","1.2",2));
    assert(!br_play_latest(&book,game,true,true,"NUP","1.1",3));
    assert(!br_play_latest(&book,game,true,false,"NUP","1.1",2));
    assert(!br_play_latest(&book,game,true,true,"RomFS","1.1",2));
    book.rows[1]=book.rows[0]; book.count=2;
    book.rows[0].outcome=2;
    assert(!br_play_latest(&book,game,true,true,"NUP","1.1",2));
    book.rows[0].host++;
    assert(br_play_latest(&book,game,true,true,"NUP","1.1",2)->host==42);
    book.rows[0].outcome=6;
    assert(br_play_latest(&book,game,true,true,"NUP","1.1",2)->host==43);
    assert(!br_play_parse("0123456789ABCDEF|junk|x|Host ?\n",&book.rows[0]));
    fail_read=true;
    br_play_read(&book,app);
    assert(!book.loaded && !book.count);
    fail_read=false;
    assert(strstr(log.text,"game  test") && strstr(log.text,"Reached gameplay") &&
           !strstr(log.text,"Reloaded save") && strstr(log.text,"1.1-43"));
    assert(iz_app_data_path(app,BR_TEST_FILE,path,sizeof path));
    snprintf(prev,sizeof prev,"%s.previous",path);
    assert(!rename(path,prev));
    assert(br_test_view(app,game,&log) && strstr(log.text,"Reached gameplay"));
    assert(br_test_line(row,game+1,43,"other","1.2",9,true,"NSP","1.1-44",false,6,102));
    no_space=true;assert(!br_test_store(app,row));no_space=false;
    assert(br_test_view(app,0,&log) && strstr(log.text,"Reached gameplay") && !strstr(log.text,"other"));
    assert(br_test_store(app,row) && br_test_view(app,0,&log) && strstr(log.text,"other") &&
           strstr(log.text,"game  test") && strstr(log.text,"Reloaded save"));
    assert(br_test_view(app,game,&log) && !strstr(log.text,"other"));
    check_history_updates(&log,game,row);
    for (unsigned i=0;i<BR_TEST_ROWS;++i) assert(br_test_store(app,row));
    assert(br_test_view(app,0,&log) && !strstr(log.text,"Reached gameplay"));
    unsigned count=0;
    for(char *p=log.text;(p=strstr(p,"Reloaded save"));++p) ++count;
    assert(count==BR_TEST_ROWS);
    FILE *f=fopen(path,"ab");assert(f && fwrite("\0bad",1,4,f)==4 && !fclose(f));
    assert(!br_test_view(app,0,&log) && !br_test_store(app,row));
    assert(!unlink(path) && !symlink("unrelated",path) && !br_test_store(app,row));
    free(log.text);
    puts("PASS explicit results, host, edition, update, reload, title filtering, rotation, ENOSPC, interrupted rename and damaged records");
}
