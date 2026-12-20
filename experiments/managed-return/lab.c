// SPDX-License-Identifier: GPL-2.0-only
// This NRO owns the entire session. It does not start or control another game.
#include <switch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "menu.h"
#include "overlay_design.h"
#include "direct_hud.h"
#include "paint.inc"
#include "check_nro.inc"

static const char library[]="sdmc:/switch/nx2-brerun/nx2-brerun.nro";
// Main thread only. No per-frame writes, persistent handles or game files.
static void record(const char *event,unsigned detail) {
    static const char path[]="sdmc:/switch/brerun-return-test/return-test.log";
    static unsigned entries;
    struct stat st;
    if (entries>=48 || (!lstat(path,&st) && (!S_ISREG(st.st_mode) || st.st_size>65536-96))) return;
    ++entries;
    FILE *f=fopen(path,"ab");
    if (!f) return;
    fprintf(f,"%02u %s %08x\n",entries,event,detail);
    fclose(f);
}

typedef struct {
    Thread worker;
    atomic_bool stop;
    atomic_uint tick;
    unsigned *history;
    bool system_exit;
    bool render_open;
} Lab;

static void run(void *ctx) {
    Lab *lab=ctx;
    for (unsigned tick=0;!atomic_load(&lab->stop);++tick) {
        lab->history[tick%256]=tick;
        atomic_store(&lab->tick,tick);
        svcSleepThread(16000000);
    }
}

static BrProgress writes(void *ctx) {
    // This session has no pending save writes. File commit is exercised by the host test.
    (void)ctx;
    return BR_DONE;
}
static BrProgress join(void *ctx) {
    Lab *lab=ctx;
    atomic_store(&lab->stop,true);
    const Result rc=waitSingle(waiterForThread(&lab->worker),0);
    if (rc==KERNELRESULT(TimedOut)) return BR_WAIT;
    if (R_FAILED(rc) || R_FAILED(threadWaitForExit(&lab->worker))) return BR_FAILED;
    return R_SUCCEEDED(threadClose(&lab->worker))?BR_DONE:BR_FAILED;
}
static BrProgress drain(void *ctx) {
    // All rendering is synchronous CPU work. No guest GPU or audio queue.
    return ((Lab *)ctx)->render_open?BR_WAIT:BR_DONE;
}
static BrProgress release(void *ctx) {
    Lab *lab=ctx;
    free(lab->history);
    lab->history=NULL;
    return BR_DONE;
}
static BrProgress schedule(void *ctx) {
    if (((Lab *)ctx)->system_exit) return BR_DONE;
    if (!envHasNextLoad() || !launcher_nro(library)) {
        record("library unavailable",0);
        return BR_FAILED;
    }
    const Result rc=envSetNextLoad(library,library);
    record("envSetNextLoad",rc);
    return R_SUCCEEDED(rc)?BR_DONE:BR_FAILED;
}

static void draw(BrPanel *panel, BrExitMenu menu, BrOwner *owner, unsigned tick) {
    BrPaint p={panel,1024,0,0,br_span,br_caption,br_text_width};
    const int phase=atomic_load(&owner->phase);
    bv_fill(&p,0,0,1280,720,BR_BG);
    const int open=phase==BR_PLAYING && menu.choice!=BR_GAME;
    const int x=open?500:280;
    bv_box(&p,x,192,720,336,22,BR_PANEL,BR_BG);
    bv_text(&p,x+42,242,630,19,"NX2 BRERUN     /     RETURN TEST",BR_TEAL,BR_PANEL,0);
    bv_text(&p,x+42,300,630,37,"Managed session",BR_WHITE,BR_PANEL,0);
    bv_text(&p,x+42,348,630,20,"One CPU worker   /   No game saves",BR_DIM,BR_PANEL,0);
    if (phase==BR_PLAYING) {
        bv_box(&p,x+42,396,636,12,6,BR_CARD,BR_PANEL);
        bv_box(&p,x+42+(tick%139)*4,396,84,12,6,BR_TEAL,BR_CARD);
        bv_text(&p,x+42,464,630,20,open?"The worker keeps running while the menu is open.":
                "Press + and - together to open the overlay.",BR_WHITE,BR_PANEL,0);
        if (open) {
            bv_fill(&p,BR_SIDE_W-1,0,1,720,BR_LINE);
            bv_text(&p,24,70,394,26,"Session",BR_TEAL,BR_BG,0);
            bv_row(&p,1,0,"Resume","",-1,menu.choice==BR_RESUME_ROW,0,0);
            bv_row(&p,1,1,"Return to BreRun","",-1,menu.choice!=BR_RESUME_ROW,0,0);
            if (menu.choice==BR_CONFIRM)
                bv_text(&p,24,258,390,19,"End the test and open the library?",BR_WHITE,BR_BG,0);
            bv_fill(&p,24,627,396,1,BR_LINE);
            bv_text(&p,24,670,390,19,menu.choice==BR_CONFIRM?"A  End session      B  Cancel":"A  Select      B  Back",
                    menu.choice==BR_CONFIRM?BR_GOLD:BR_WHITE,BR_BG,0);
        }
    } else {
        static const char *const text[]={"Unavailable","Running","Request received","Finishing writes",
            "Waiting for the worker","Finishing the last frame","Releasing memory","Opening BreRun"};
        bv_text(&p,x+42,407,630,24,text[phase],BR_TEAL,BR_PANEL,0);
        if (owner->failed) bv_text(&p,x+42,468,630,19,
            phase==BR_HANDOFF?"Cannot open BreRun. A  Retry      B  Back to loader":"Cannot finish this step. A  Retry",
            BR_GOLD,BR_PANEL,0);
    }
}

int main(void) {
    static Lab lab;
    static Framebuffer fb;
    BrOwner owner;
    BrExitMenu menu={0};
    const BrStopOps ops={writes,join,drain,release,schedule};
    record("BreRun Return Test 0.1.1-exp",0);
    const bool loader=envHasNextLoad(), target=launcher_nro(library);
    if (!br_owner_init(&owner,ops,&lab,loader && target)) {
        record(loader?"invalid library":"no next load",0);
        return 1;
    }
    padConfigureInput(1,HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    Result rc=framebufferCreate(&fb,nwindowGetDefault(),1280,720,PIXEL_FORMAT_RGBA_8888,2);
    record("framebuffer create",rc);
    if (R_FAILED(rc)) return 1;
    rc=framebufferMakeLinear(&fb);
    if (R_FAILED(rc)) { record("framebuffer linear failed",rc); goto fail; }
    lab.history=calloc(256,sizeof *lab.history);
    if (!lab.history) { record("allocation failed",0); goto fail; }
    rc=threadCreate(&lab.worker,run,&lab,NULL,0x8000,0x2c,-2);
    if (R_FAILED(rc)) { record("thread create failed",rc); goto fail; }
    rc=threadStart(&lab.worker);
    if (R_FAILED(rc)) {
        record("thread start failed",rc);
        threadClose(&lab.worker);
        goto fail;
    }
    record("worker started",0);
    bool first=true, overlay_seen=false;
    for (;;) {
        u64 down=0;
        if (!lab.system_exit && !appletMainLoop()) {
            record("system exit",0);
            lab.system_exit=true;
        }
        if (!lab.system_exit) {
            padUpdate(&pad);
            down=padGetButtonsDown(&pad);
            const u64 held=padGetButtons(&pad);
            br_exit_input(&menu,&owner,held&HidNpadButton_Plus,held&HidNpadButton_Minus,
                down&(HidNpadButton_Up|HidNpadButton_Down),down&HidNpadButton_A,down&HidNpadButton_B);
            if (!overlay_seen && menu.choice!=BR_GAME) {
                record("overlay opened",atomic_load(&lab.tick));
                overlay_seen=true;
            }
            if (atomic_load(&owner.phase)==BR_REQUESTED) record("return requested",atomic_load(&lab.tick));
            if (owner.failed && atomic_load(&owner.phase)==BR_HANDOFF && (down&HidNpadButton_B)) {
                record("handoff cancelled",0);
                break;
            }
            u32 stride=0;
            uint32_t *pixels=framebufferBegin(&fb,&stride);
            if (pixels) {
                lab.render_open=true;
                BrPanel p={.pixels=pixels,.width=1280,.height=720,.pitch=stride/4};
                draw(&p,menu,&owner,atomic_load(&lab.tick));
                framebufferEnd(&fb);
                lab.render_open=false;
                if (first) { record("first frame submitted",0); first=false; }
            } else { record("surface lost",0); lab.system_exit=true; }
        }
        if (lab.system_exit) {
            br_request_return(&owner);
            svcSleepThread(1000000);
        }
        const int before=atomic_load(&owner.phase);
        const bool failed=owner.failed;
        const int after=br_owner_step(&owner,lab.system_exit || (down&HidNpadButton_A));
        if (after!=before) record("completed stage",before);
        else if (owner.failed && !failed) record("stage failed",before);
        if (after==BR_RETURNED) break;
    }
    framebufferClose(&fb);
    record("framebuffer closed, leaving main",atomic_load(&owner.phase));
    return 0;
fail:
    free(lab.history);
    framebufferClose(&fb);
    return 1;
}
