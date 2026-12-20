#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <sys/types.h>
#include <string.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef struct { int type,stringLenMin,stringLenMax;char pad[60]; } SwkbdAppearArg;
enum { SwkbdType_All=9 };
static u64 ticks;
static u64 armGetSystemTick(void){ return ticks; }
static u64 armTicksToNs(u64 t){return t;}
static void svcSleepThread(int n){(void)n;}
static ssize_t utf8_to_utf16(u16 *out,const u8 *in,size_t max) {
    if (*in==0xff) return -1;
    size_t i=0;
    while (*in && i<max) out[i++]=*in++;
    return *in?(ssize_t)(max+1):(ssize_t)i;
}
#define BR_KB_TEST 1
#include "switch1/direct_keyboard.inc"

static int a,b,start,stop,changed,confirmed,cancelled;
static void init(void){++start;}
static void finish(void){++stop;}
static void cancel(void){++cancelled;}
static void change(const void *p){ const BrKeyboardText *r=p; assert(r->count==3 && r->text[2]=='d'); ++changed; }
static void enter(const void *p){assert(changed>confirmed);assert(((BrKeyboardText*)p)->text[0]=='R');++confirmed;}
static void abort_change(const void *p,bool flag){ (void)p;(void)flag;bk_finish(&a);}
int main(void){
    const char *calc="_ZN2nn5swkbd14InlineKeyboard4CalcEv";
    assert(br_keyboard_binding(calc,1)==bk_calc && !br_keyboard_binding(calc,0));
    assert(!br_keyboard_binding("foo",1) && !br_keyboard_binding(NULL,1));
    bk_new(&a); bk_init(&a,NULL); bk_set_initialized(&a,init);bk_set_finished(&a,finish);
    bk_set_changed(&a,change);bk_set_enter(&a,enter);bk_set_cancel(&a,cancel);
    assert(bk_calc(&a)==1 && start==1);
    assert(!bk_calc(&b) && bk_calc(&a)==1 && start==1);
    SwkbdAppearArg options={.stringLenMin=1,.stringLenMax=3};
    u16 initial[]={0x041d,0x044f,0}; bk_input(&a,initial);bk_position(&a,-4);
    assert(bk_want.initial[1]==0x044f && !bk_want.cursor);
    bk_show(&a,&options);bk_active=bk_want;
    assert(bk_calc(&a)==3 && bk_started==1);
    bk_started=2;
    bk_emit(BK_ENTER,"Red",-1,-1,3);
    bk_emit(BK_CANCEL,NULL,0,0,0);
    assert(bk_calc(&a)==4 && confirmed==1 && changed==1 && !cancelled && !bk_want.initial[0]);
    bk_hide(&a);bk_show(&a,&options);
    bk_emit(BK_ENTER,"Red",0,0,0);
    assert(bk_calc(&a)==3 && confirmed==1);
    bk_active=bk_want;bk_emit(BK_ENTER,"",0,0,0);
    assert(bk_calc(&a)==4 && cancelled==1);
    const char *invalid[]={"abcd","\xff",NULL};
    for (int i=0;i<3;i++) {
        bk_show(&a,&options);bk_active=bk_want;bk_emit(BK_ENTER,invalid[i],0,0,0);
        assert(bk_calc(&a)==4 && cancelled==2+i && confirmed==1);
    }
    bk_show(&a,NULL);assert(bk_calc(&a)==4 && cancelled==5);
    bk_started=1;bk_show(&a,&options);ticks+=6000000000ULL;
    assert(bk_calc(&a)==4 && cancelled==6);
    bk_started=3;bk_show(&a,&options);assert(bk_calc(&a)==4 && cancelled==7);
    bk_started=2;bk_set_changed2(&a,abort_change);
    bk_show(&a,&options);bk_active=bk_want;bk_emit(BK_ENTER,"Red",0,0,0);
    assert(bk_calc(&a)==0 && confirmed==1);
    assert(!bk_calc(&a) && stop==1);
    assert(!bk_calc(&a) && stop==1);
    return 0;
}
