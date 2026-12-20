"""Exercise the actual foreground, confirmation, worker and log-viewer actions."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
browser = (repo / 'src/browser.c').read_text()
layered = (repo / 'src/layered/input.inc').read_text()

def function(source, name):
    start = source.index(name)
    return source[start:source.index('\n}', start) + 2] + '\n'

def case(source, name):
    start = source.index('        case ' + name + ':')
    return source[start:source.index('            break;', start) + len('            break;')] + '\n'

run = layered[layered.index('static void run_layered_work('):layered.index('static void start_layered_work(')]
finish = layered[layered.index('static bool update_layered_work('):]
log_entry = browser[browser.index('static bool update_diagnostics('):]
log_entry = log_entry[log_entry.index('        if ((keys & HidNpadButton_Y)'):log_entry.index('        if (keys & HidNpadButton_X)')]
report = browser[browser.index('static void open_diagnostic_log('):browser.index('static bool check_switch_image(')]
assert 'iz_return_snapshot_offer(path, game->title_id, &offer)' in report
assert 'iz_commit_return_snapshot' not in report
assert 'b->return_snapshot = (IzReturnSnapshot){0};' in report
assert 'iz_commit_return_snapshot' not in browser and layered.count('iz_commit_return_snapshot(') == 1

code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "display_text.h"
#include "layered/return_snapshot.h"
typedef uint64_t u64;
enum { HidNpadButton_A=1, HidNpadButton_B=2, HidNpadButton_Y=4,
       LAYERED_RESTORE=20, LAYERED_RETURN_SNAPSHOT, DIAG_LAST_GAME=30,
       DIALOG_NONE=40,DIALOG_GAME_LOG,DIALOG_RETURN_SNAPSHOT,DIALOG_LAYERED_WAIT,DIALOG_DIAGNOSTICS };
typedef struct { uint64_t title_id; const char *name; } Entry;
typedef struct { int result,previous; } Work;
typedef struct { int dialog,return_snapshot_parent,diagnostic; size_t count;
    Entry options_game,*items; bool return_snapshot_finished,return_snapshot_automatic,transfer_refresh,recovery_retry,diagnostic_ok;
    char return_snapshot_name[192],return_snapshot_message[512];
    const char *diagnostic_status; IzReturnSnapshot return_snapshot; } Browser;
static const char *display_name(const Entry *e) {return e->name;}
static const char *ui_label(const char *s) {return s;}
static int starts, writes, reads;
static bool available;
static IzSaveBackupResult result;
static IzReturnSnapshot ticket = {.report="sdmc:/switch/nx2-brerun-test/fixture",.game=84,.attempt=21,.nonce=22,.slot=6};
bool iz_take_return_snapshot_offer(IzReturnSnapshot *out) {reads++; if (!available) return false; *out=ticket;available=false;return true;}
IzSaveBackupResult iz_commit_return_snapshot(const IzReturnSnapshot *request,char *message,size_t limit) {
    assert(request->game==84 && request->slot==6 && request->nonce==22);
    ++writes;snprintf(message,limit,"%s", result==IZ_SAVE_BACKUP_ERROR ? "Not enough space" :
             result==IZ_SAVE_BACKUP_EMPTY ? "Empty slot" : "Verified"); return result;
}
static void start_layered_work(Browser *b,const char *self,int action) {
    assert(!strcmp(self,"app") && b->dialog==DIALOG_RETURN_SNAPSHOT && action==LAYERED_RETURN_SNAPSHOT);
    ++starts; b->dialog=DIALOG_LAYERED_WAIT;
}
static void recovery_interrupted(Browser *b,const char *self,const char *msg) {
    (void)self;(void)msg;b->recovery_retry=true;
}
'''
code += function(browser, 'static void open_return_snapshot(')
code += function(browser, 'static bool update_return_snapshot(')
code += 'static bool report_key(Browser *b, u64 keys) {\n' + log_entry + 'return false;\n}\n'
code += 'static void worker(Browser *b, Work *work) { switch(LAYERED_RETURN_SNAPSHOT) {\n' + case(run, 'LAYERED_RETURN_SNAPSHOT') + '} }\n'
code += '''static void finished(Browser *b,Work *work,int action) {
    struct {char message[2];} session={.message="x"},*l=&session;
    const char *self="app";
    switch(action) {
''' + case(finish, 'LAYERED_RESTORE') + case(finish, 'LAYERED_RETURN_SNAPSHOT') + '} }\n'
code += r'''
int main(void) {
    Entry games[]={{72,"Unrelated"},{84,"Odyssey"}};
    Browser b={.options_game={72,"Unrelated"},.items=games,.count=2};
    Work w={.result=-1,.previous=DIALOG_NONE};
    available=true;
    finished(&b,&w,LAYERED_RESTORE);
    assert(b.dialog==DIALOG_NONE && b.recovery_retry && !reads && !writes);
    available=false; w.result=0;
    finished(&b,&w,LAYERED_RESTORE); assert(b.dialog==DIALOG_NONE && !b.recovery_retry && reads==1 && !writes);
    available=true;
    finished(&b,&w,LAYERED_RESTORE);
    assert(b.dialog==DIALOG_LAYERED_WAIT && b.return_snapshot.slot==6 && !strcmp(b.return_snapshot_name,"Odyssey"));
    assert(!writes && starts==1 && b.return_snapshot_automatic && !b.return_snapshot_message[0]);
    result=IZ_SAVE_BACKUP_DONE;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(writes==1 && b.dialog==DIALOG_NONE && !b.return_snapshot.game && !b.return_snapshot_automatic);
    finished(&b,&w,LAYERED_RESTORE);assert(starts==1 && writes==1); // consumed once
    starts=writes=0;
    b.return_snapshot=ticket;b.dialog=DIALOG_GAME_LOG; b.diagnostic=99;
    assert(!report_key(&b,HidNpadButton_Y));
    b.diagnostic=DIAG_LAST_GAME;b.options_game=(Entry){84,"Game from report"};
    assert(report_key(&b,HidNpadButton_Y) && !strcmp(b.return_snapshot_name,"Game from report"));
    assert(!writes && !starts);
    assert(update_return_snapshot(&b,"app",HidNpadButton_A) && b.dialog==DIALOG_LAYERED_WAIT && starts==1);
    result=IZ_SAVE_BACKUP_ERROR;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(!b.return_snapshot_finished && strstr(b.return_snapshot_message,"space") && b.dialog==DIALOG_RETURN_SNAPSHOT);
    assert(update_return_snapshot(&b,"app",HidNpadButton_A));
    result=IZ_SAVE_BACKUP_DONE;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(starts==2 && writes==2 && b.return_snapshot_finished && strstr(b.return_snapshot_message,"Verified"));
    assert(update_return_snapshot(&b,"app",HidNpadButton_A) && b.dialog==DIALOG_GAME_LOG && starts==2 && !b.return_snapshot.game);
    assert(!report_key(&b,HidNpadButton_Y));
    b.count=0;b.options_game=(Entry){72,"Unrelated"};
    available=true;w.result=0;
    finished(&b,&w,LAYERED_RESTORE); assert(!b.return_snapshot_name[0] && b.return_snapshot.game==84);
    assert(b.dialog==DIALOG_LAYERED_WAIT && starts==3);
    result=IZ_SAVE_BACKUP_EMPTY;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(b.dialog==DIALOG_NONE && !b.return_snapshot.game && writes==3);
    available=true;w.result=0;finished(&b,&w,LAYERED_RESTORE);
    result=IZ_SAVE_BACKUP_ERROR;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(b.dialog==DIALOG_RETURN_SNAPSHOT && b.return_snapshot_automatic && starts==4 && writes==4);
    assert(!update_return_snapshot(&b,"app",0) && starts==4); // no retry loop
    assert(update_return_snapshot(&b,"app",HidNpadButton_A));
    result=IZ_SAVE_BACKUP_DONE;worker(&b,&w);finished(&b,&w,LAYERED_RETURN_SNAPSHOT);
    assert(b.dialog==DIALOG_NONE && !b.return_snapshot.game && starts==5 && writes==5);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as work:
    c, exe = Path(work)/'ui.c', Path(work)/'ui'
    c.write_text(code)
    subprocess.run(['cc','-Wall','-Wextra','-Werror','-std=c11','-I'+str(repo/'src'),str(c),'-o',str(exe)],check=True)
    subprocess.run([exe],check=True)
print('Automatic post-recovery copy, once-only dispatch, silent success/empty, failed-copy retry, exact slot and manual Last Launch actions passed.')
