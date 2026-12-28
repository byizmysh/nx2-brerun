"""Exercise actual donor menu caching and elapsed-time thresholds."""
import subprocess, tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
code=r'''
#include <assert.h>
#include <stdbool.h>
#include "layered/upstream/lfs_run.h"
#include "layered/work_clock.h"
typedef struct { uint64_t application_id,last_updated; unsigned last_event,attributes; } NsApplicationRecord;
typedef int s32, Result, FsDeviceOperator;
typedef struct { unsigned value; } FsGameCardHandle;
#define R_FAILED(v) ((v)!=0)
static int lfs_n=1,builds,fail;
static uint64_t lfs_ids[1]={77},host=11,stamp;
static unsigned card;
static int nsInitialize(void){return 0;}
static void nsExit(void){}
uint64_t lfs_host_title(void){return host;}
static int nsIsGameCardInserted(bool *out){*out=card!=0;return fail;}
static int fsOpenDeviceOperator(int *op){*op=1;return 0;}
static int fsDeviceOperatorGetGameCardHandle(int *op,FsGameCardHandle *out){out->value=card;return !*op;}
static void fsDeviceOperatorClose(int *op){assert(*op);}
static int nsListApplicationRecord(NsApplicationRecord *rec,int cap,unsigned offset,int *n){
    assert(cap==64);*n=!offset;rec[0]=(NsApplicationRecord){lfs_ids[0],stamp,0,0};return 0;
}
int lfs_titles(int k,int a,uint64_t g,int s,int v,int r,uint64_t e,uint64_t *ids,char (*names)[80],LfsStartupUser *u,int m,const LfsPreview *p) {
    ++builds;ids[0]=lfs_ids[0];strcpy(names[0],"Example");if(u) u[0]=(LfsStartupUser){.read=1};return 1;
}
#include "layered/donor_menu.inc"
static LfsPreview req;
static int open_list(void){
    uint64_t id;char name[1][80];LfsStartupUser u;
    assert(lfs_menu_titles(2,1,40,0,0,0,0,&id,name,&u,1,&req)==1);
    assert(id==lfs_ids[0] && u.read && !strcmp(*name,"Example"));return builds;
}
int main(void) {
    assert(open_list()==1 && open_list()==1);
    host++;assert(open_list()==2);card=7;assert(open_list()==3 && open_list()==3);
    card++;assert(open_list()==4);stamp++;assert(open_list()==5);lfs_ids[0]++;assert(open_list()==6);
    req.requested_stack=77;assert(open_list()==7);fail=1;assert(open_list()==8 && open_list()==9);
    fail=0;assert(open_list()==10 && open_list()==10);
    BrWorkClock c={0};char text[96];
    br_work_stage(&c,"Reading",0);br_work_stage(&c,"Reading",70);
    br_work_line(&c,499,text,sizeof text);assert(!*text && c.count==1);
    br_work_line(&c,500,text,sizeof text);assert(strstr(text,"0.5 s"));
    br_work_stage(&c,"Moving",800);br_work_line(&c,1500,text,sizeof text);
    assert(strstr(text,"Moving") && strstr(text,"0.7 s"));
    for (unsigned i=0;i<50;i++)br_work_stage(&c,i&1?"Saving":"Verifying",2000+i);
    assert(c.count==24 && c.stage[23].start==2049);
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/"donors"
    subprocess.run(["cc","-I",root/"src","-fsanitize=address,undefined","-no-pie","-x","c","-","-o",exe],input=code,text=True,check=True)
    subprocess.run([exe],check=True)
print("Donor menu invalidation and slow-stage diagnostics passed.")
