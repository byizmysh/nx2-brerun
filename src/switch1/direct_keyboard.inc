// SPDX-License-Identifier: MIT
// Switch 1 Direct. The game calls Calc on its own UI thread. Only the
// application worker uses the system keyboard. No game callback runs there.
#include <stddef.h>
#ifndef BR_KB_TEST
#include "direct_workers.h"
#endif

enum { BK_MAX=500, BK_BYTES=BK_MAX*3+1, BK_CHANGE=1, BK_MOVE=2, BK_ENTER=4, BK_CANCEL=8 };
typedef struct {
    u16 text[502];
    u32 count;
    s32 first, last, cursor;
} BrKeyboardText;
_Static_assert(offsetof(BrKeyboardText,count)==0x3ec,"keyboard callback layout");
_Static_assert(sizeof(SwkbdAppearArg)==0x48,"keyboard options");
typedef struct {
    u32 ticket, edits, positions;
    SwkbdAppearArg options;
    u16 initial[BK_MAX+1];
    s32 cursor;
    bool visible;
} BrKeyboardRequest;
typedef struct {
    u32 events;
    BrKeyboardText text;
} BrKeyboardReply;

static BrKeyboardRequest bk_want;
static BrKeyboardReply bk_reply;
static u32 bk_guard, bk_next, bk_started;
static void bk_lock(void) {
    while (__atomic_exchange_n(&bk_guard,1,__ATOMIC_ACQUIRE)) svcSleepThread(10000);
}
static void bk_unlock(void) { __atomic_store_n(&bk_guard,0,__ATOMIC_RELEASE); }

// Coalesce cursor and edit notifications. A terminal event is sticky.
// Retired keyboards can never complete a subsequent request.
static BrKeyboardRequest bk_active;
static void bk_emit(u32 event,const char *utf8,int first,int last,int cursor) {
    BrKeyboardText arg={0};
    if (utf8) {
        const ssize_t len=utf8_to_utf16(arg.text,(const u8*)utf8,BK_MAX);
        if (len<0 || len>BK_MAX || len>bk_active.options.stringLenMax ||
            ((event&BK_ENTER) && len<bk_active.options.stringLenMin)) event=BK_CANCEL;
        else {
            arg.count=(u32)len;
            arg.first=first;
            arg.last=last;
            arg.cursor=(cursor<0 || cursor>len)?(s32)len:cursor;
        }
    } else event=BK_CANCEL;
    bk_lock();
    if (bk_active.ticket==bk_want.ticket && bk_want.visible &&
        !(bk_reply.events&(BK_CANCEL|BK_ENTER))) {
        if (event==BK_CANCEL) bk_reply.events=BK_CANCEL;
        else {
            bk_reply.text=arg;
            if (event&BK_ENTER) bk_reply.events=BK_CHANGE|BK_ENTER;
            else bk_reply.events|=event;
        }
    }
    bk_unlock();
}

#ifndef BR_KB_TEST
static u32 bk_quit;
static void bk_cancel(void) { bk_emit(BK_CANCEL,NULL,0,0,0); }
static void bk_change(const char *s,SwkbdChangedStringArg *a) {
    bk_emit(BK_CHANGE,s,a->dicStartCursorPos,a->dicEndCursorPos,a->cursorPos);
}
static void bk_move(const char *s,SwkbdMovedCursorArg *a) {
    bk_emit(BK_MOVE,s,-1,-1,a->cursorPos);
}
static void bk_commit(const char *s,SwkbdDecidedEnterArg *a) {
    (void)a;
    bk_emit(BK_ENTER,s,-1,-1,-1);
}

static void bk_full(const char *initial) {
    SwkbdConfig config;
    const SwkbdAppearArg *o=&bk_active.options;
    if (R_FAILED(swkbdCreate(&config,0))) { bk_cancel(); return; }
    swkbdConfigMakePresetDefault(&config);
    swkbdConfigSetType(&config,o->type);
    swkbdConfigSetStringLenMin(&config,o->stringLenMin);
    swkbdConfigSetStringLenMax(&config,o->stringLenMax);
    swkbdConfigSetReturnButtonFlag(&config,o->returnButtonFlag);
    swkbdConfigSetKeySetDisableBitmask(&config,o->keySetDisableBitmask);
    swkbdConfigSetInitialText(&config,initial);
    char answer[BK_BYTES]={0};
    Result rc=swkbdShow(&config,answer,sizeof answer);
    swkbdClose(&config);
    if (R_SUCCEEDED(rc) && !answer[BK_BYTES-1]) bk_commit(answer,NULL);
    else bk_cancel();
}

static bool bk_current(BrKeyboardRequest *copy) {
    bk_lock();
    *copy=bk_want;
    bool active=copy->ticket==bk_active.ticket && copy->visible && !(bk_reply.events&(BK_CANCEL|BK_ENTER));
    bk_unlock();
    return active && !__atomic_load_n(&bk_quit,__ATOMIC_ACQUIRE);
}
static bool bk_initial(char out[BK_BYTES]) {
    const ssize_t n=utf16_to_utf8((u8*)out,bk_active.initial,BK_BYTES-1);
    if (n<0 || n>=BK_BYTES) { bk_cancel(); return false; }
    out[n]=0;
    return true;
}
static void bk_run(void) {
    SwkbdInline kb;
    bool ready=false,appeared=false;
    BrKeyboardRequest req;
    char initial[BK_BYTES];
    if (!bk_initial(initial)) return;
    if (R_SUCCEEDED(swkbdInlineCreate(&kb))) {
        if (R_SUCCEEDED(swkbdInlineLaunchForLibraryApplet(&kb,SwkbdInlineMode_AppletDisplay,1))) {
            swkbdInlineSetChangedStringCallback(&kb,bk_change);
            swkbdInlineSetMovedCursorCallback(&kb,bk_move);
            swkbdInlineSetDecidedEnterCallback(&kb,bk_commit);
            swkbdInlineSetDecidedCancelCallback(&kb,bk_cancel);
            const u64 start=armGetSystemTick();
            while (bk_current(&req)) {
                SwkbdState state=SwkbdState_Inactive;
                if (R_FAILED(swkbdInlineUpdate(&kb,&state))) break;
                if (!ready && state==SwkbdState_Initialized) {
                    ready=true;
                    swkbdInlineSetInputText(&kb,initial);
                    if (bk_active.positions) swkbdInlineSetCursorPos(&kb,bk_active.cursor);
                    swkbdInlineAppear(&kb,&bk_active.options);
                } else if (ready && state==SwkbdState_Shown) appeared=true;
                else if (ready && state==SwkbdState_Inactive) break;
                else if (appeared && state==SwkbdState_Initialized) break;
                if (!appeared && armTicksToNs(armGetSystemTick()-start)>5000000000ULL) break;
                if (ready) {
                    bool edit=req.edits!=bk_active.edits,move=req.positions!=bk_active.positions;
                    bk_active=req;
                    if (edit && !bk_initial(initial)) break;
                    if (edit) swkbdInlineSetInputText(&kb,initial);
                    if (move) swkbdInlineSetCursorPos(&kb,req.cursor);
                }
                svcSleepThread(16000000);
            }
        }
        swkbdInlineClose(&kb);
    }
    if (!bk_current(&req)) return;
    // Never open a second dialog after the first one was edited/dismissed.
    if (appeared) bk_cancel();
    else {
        bk_active=req;
        if (bk_initial(initial)) bk_full(initial);
    }
}
static void bk_worker(void *arg) {
    (void)arg;
    u32 handled=0;
    while (!__atomic_load_n(&bk_quit,__ATOMIC_ACQUIRE)) {
        bk_lock();
        bool show=bk_want.visible && bk_want.ticket!=handled;
        if (show) bk_active=bk_want;
        bk_unlock();
        if (show) {
            handled=bk_active.ticket;
            bk_run();
            memset(&bk_active,0,sizeof bk_active);
        } else svcSleepThread(50000000);
    }
}
// Called on the app's writer, which owns lifecycle but never waits for text.
void br_keyboard_tick(int stop) {
    static Thread worker;
    if (stop) {
        __atomic_store_n(&bk_quit,1,__ATOMIC_RELEASE);
        if (__atomic_load_n(&bk_started,__ATOMIC_ACQUIRE)==2 && br_join_worker(&worker))
            __atomic_store_n(&bk_started,3,__ATOMIC_RELEASE);
    } else if (__atomic_load_n(&bk_started,__ATOMIC_ACQUIRE)==1) {
        Result rc=threadCreate(&worker,bk_worker,NULL,NULL,0x20000,0x2c,-2);
        if (R_SUCCEEDED(rc)) {
            rc=threadStart(&worker);
            if (R_FAILED(rc)) threadClose(&worker);
        }
        __atomic_store_n(&bk_started,R_SUCCEEDED(rc)?2:3,__ATOMIC_RELEASE);
    }
}
#endif

// Game side. The platform supports one keyboard at a time.
typedef void (*BkVoid)(void);
typedef void (*BkData)(const void *);
typedef void (*BkData2)(const void *,bool);
static struct {
    void *owner;
    enum { BK_IDLE,BK_INIT,BK_HIDDEN,BK_SHOWN,BK_DONE,BK_END } state;
    BkVoid initialized,finished,cancel;
    BkData changed,moved,enter;
    BkData2 changed2,moved2;
    u32 ticket;
    u64 since;
} bk_ui;

static void bk_retire(void) {
    bk_lock();
    memset(&bk_want,0,sizeof bk_want);
    memset(&bk_reply,0,sizeof bk_reply);
    bk_unlock();
    bk_ui.ticket=0;
}
static void bk_new(void *obj) {
    bk_retire();
    memset(&bk_ui,0,sizeof bk_ui);
    bk_ui.owner=obj;
}
static u64 bk_size(void) { return 0x1000; }
static void bk_size_image(void *obj,u64 *bytes,u64 *align) {
    (void)obj;
    if (bytes) *bytes=0x400000;
    if (align) *align=0x1000;
}
static u64 bk_init(void *obj,void *work) {
    (void)work;
    if (obj!=bk_ui.owner) bk_new(obj);
    bk_retire();
    bk_ui.state=BK_INIT;
    return 0;
}
static void bk_finish(void *obj) {
    if (obj==bk_ui.owner) { bk_retire(); bk_ui.state=BK_END; }
}
#define BK_SET(field,type) static void bk_set_##field(void *obj,type cb) { if (obj==bk_ui.owner) bk_ui.field=cb; }
BK_SET(initialized,BkVoid)
BK_SET(finished,BkVoid)
BK_SET(cancel,BkVoid)
BK_SET(enter,BkData)
BK_SET(changed,BkData)
BK_SET(moved,BkData)
BK_SET(changed2,BkData2)
BK_SET(moved2,BkData2)
#undef BK_SET
static void bk_input(void *obj,const u16 *s) {
    if (obj!=bk_ui.owner) return;
    bk_lock();
    unsigned n=0;
    while (s && n<BK_MAX && s[n]) { bk_want.initial[n]=s[n]; n++; }
    if (n && (bk_want.initial[n-1]&0xfc00)==0xd800) --n;
    bk_want.initial[n]=0;
    ++bk_want.edits;
    bk_unlock();
}
static void bk_position(void *obj,int pos) {
    if (obj!=bk_ui.owner) return;
    bk_lock();
    bk_want.cursor=pos<0?0:pos>BK_MAX?BK_MAX:pos;
    ++bk_want.positions;
    bk_unlock();
}
static void bk_show(void *obj,const SwkbdAppearArg *arg) {
    if (obj!=bk_ui.owner || bk_ui.state==BK_END || bk_ui.state==BK_IDLE) return;
    bk_ui.state=BK_SHOWN;
    bk_ui.since=armGetSystemTick();
    bk_ui.ticket=++bk_next;
    if (!bk_ui.ticket) bk_ui.ticket=++bk_next;
    bk_lock();
    bk_reply=(BrKeyboardReply){0};
    bk_want.ticket=bk_ui.ticket;
    bk_want.options=arg?*arg:(SwkbdAppearArg){0};
    SwkbdAppearArg *o=&bk_want.options;
    if (o->stringLenMax<=0 || o->stringLenMax>BK_MAX) o->stringLenMax=BK_MAX;
    if (o->stringLenMin<0) o->stringLenMin=0;
    bk_want.visible=arg && o->stringLenMin<=o->stringLenMax && (unsigned)o->type<=SwkbdType_All;
    if (!bk_want.visible) bk_reply.events=BK_CANCEL;
    bk_unlock();
    u32 idle=0;
    __atomic_compare_exchange_n(&bk_started,&idle,1,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
static void bk_hide(void *obj) {
    if (obj==bk_ui.owner && bk_ui.state!=BK_END && bk_ui.state!=BK_IDLE) {
        bk_retire();
        bk_ui.state=BK_HIDDEN;
    }
}
static bool bk_still(u32 ticket) { return bk_ui.ticket==ticket && bk_ui.state==BK_SHOWN; }
static u64 bk_calc(void *obj) {
    if (obj!=bk_ui.owner) return 0;
    if (bk_ui.state==BK_INIT) {
        bk_ui.state=BK_HIDDEN;
        if (bk_ui.initialized) bk_ui.initialized();
    } else if (bk_ui.state==BK_END) {
        bk_ui.state=BK_IDLE;
        if (bk_ui.finished) bk_ui.finished();
    } else if (bk_ui.state==BK_SHOWN) {
        u32 ticket=bk_ui.ticket;
        u32 started=__atomic_load_n(&bk_started,__ATOMIC_ACQUIRE);
        bk_lock();
        BrKeyboardReply msg=bk_reply;
        if (started==3 || (started==1 && armTicksToNs(armGetSystemTick()-bk_ui.since)>5000000000ULL))
            msg.events=BK_CANCEL;
        if (msg.events&(BK_ENTER|BK_CANCEL)) bk_want.visible=false;
        bk_reply.events=0;
        bk_unlock();
        if (msg.events&BK_CHANGE) {
            if (bk_ui.changed2) bk_ui.changed2(&msg.text,false);
            else if (bk_ui.changed) bk_ui.changed(&msg.text);
        }
        if ((msg.events&BK_MOVE) && bk_still(ticket)) {
            msg.text.first=msg.text.cursor;
            if (bk_ui.moved2) bk_ui.moved2(&msg.text,false);
            else if (bk_ui.moved) bk_ui.moved(&msg.text);
        }
        if ((msg.events&(BK_ENTER|BK_CANCEL)) && bk_still(ticket)) {
            bk_retire();
            bk_ui.state=BK_DONE;
            if (msg.events&BK_CANCEL) { if (bk_ui.cancel) bk_ui.cancel(); }
            else if (bk_ui.enter) bk_ui.enter(&msg.text);
        }
    }
    return bk_ui.state==BK_SHOWN?3:bk_ui.state==BK_HIDDEN?1:bk_ui.state==BK_DONE?4:0;
}
static u64 bk_image(void *obj,void *buf,u64 bytes) { (void)obj;(void)buf;(void)bytes;return 0; }

// Public function signatures and layout cross-checked against the MIT v0.9.1 keyboard adapter.
static void *br_keyboard_binding(const char *name,int compat) {
    const char prefix[]="_ZN2nn5swkbd14InlineKeyboard";
    if (!compat || !name || strncmp(name,prefix,sizeof prefix-1)) return NULL;
    name+=sizeof prefix-1;
    static const struct { const char *suffix; void *fn; } map[]={
        {"C1Ev",bk_new},{"C2Ev",bk_new},{"25GetRequiredWorkBufferSizeEv",bk_size},
        {"25GetImageMemoryRequirementEPmS2_",bk_size_image},{"10InitializeEPv",bk_init},
        {"8FinalizeEv",bk_finish},{"6AppearERKNS0_9AppearArgE",bk_show},{"9DisappearEv",bk_hide},
        {"4CalcEv",bk_calc},{"8GetImageEPvm",bk_image},{"12SetCursorPosEi",bk_position},
        {"12SetInputTextERKNS0_9InputTextE",bk_input},
        {"29SetFinishedInitializeCallbackEPFvvE",bk_set_initialized},
        {"27SetFinishedKeyboardCallbackEPFvvE",bk_set_finished},
        {"24SetDecidedCancelCallbackEPFvvE",bk_set_cancel},
        {"23SetDecidedEnterCallbackEPFvPKNS0_15DecidedEnterArgEE",bk_set_enter},
        {"24SetChangedStringCallbackEPFvPKNS0_16ChangedStringArgEE",bk_set_changed},
        {"24SetChangedStringCallbackEPFvPKNS0_16ChangedStringArgEbE",bk_set_changed2},
        {"22SetMovedCursorCallbackEPFvPKNS0_14MovedCursorArgEE",bk_set_moved},
        {"22SetMovedCursorCallbackEPFvPKNS0_14MovedCursorArgEbE",bk_set_moved2},
    };
    for (unsigned i=0;i<sizeof map/sizeof *map;i++) if (!strcmp(name,map[i].suffix)) return map[i].fn;
    return NULL;
}
