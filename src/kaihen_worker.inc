// SPDX-License-Identifier: GPL-2.0-only
// One independent snapshot. Only the polling thread publishes it to the UI.
static BrHenRequest hen_request;
static Thread hen_thread;

static void start_hen_check(Browser *b,bool verify) {
    if (hen_page.running) return;
    hen_page.failed=false;
    hen_page.published=false;
    hen_page.verifying=verify;
    hen_page.completed=0;
    hen_request.verify=verify;
    hen_request.grant=b->layered.paths_grant;
    atomic_init(&hen_request.done,false);
    atomic_init(&hen_request.cancel,false);
    atomic_init(&hen_request.completed,0);
    Result rc=threadCreate(&hen_thread,br_hen_read,&hen_request,NULL,0x20000,0x32,-2);
    if (R_SUCCEEDED(rc)) {
        rc=threadStart(&hen_thread);
        if (R_FAILED(rc)) threadClose(&hen_thread);
    }
    hen_page.running=R_SUCCEEDED(rc);
    hen_page.failed=!hen_page.running;
}

static void finish_hen_check(void) {
    if (!hen_page.running) return;
    atomic_store(&hen_request.cancel,true);
    threadWaitForExit(&hen_thread);
    threadClose(&hen_thread);
    hen_page.running=false;
}

static bool poll_hen_check(void) {
    if (!hen_page.running) return false;
    if (!atomic_load_explicit(&hen_request.done,memory_order_acquire)) {
        unsigned n=atomic_load(&hen_request.completed);
        if (hen_page.completed==n) return false;
        hen_page.completed=n;
        return true;
    }
    bool canceled=atomic_load(&hen_request.cancel);
    finish_hen_check();
    if (!canceled) {
        hen_page.report=hen_request.report;
        const unsigned pages=hen_pages();
        if (hen_page.page>=pages) hen_page.page=pages-1;
        hen_page.loaded=hen_page.published=true;
    }
    return true;
}

static void open_hen_status(Browser *b) {
    if (hen_page.running) {
        b->diagnostic_status="Finishing the previous check. Try again in a moment.";
        b->diagnostic_ok=false;
        return;
    }
    b->diagnostic_status=NULL;
    b->dialog=DIALOG_KAIHEN;
    memset(&hen_page,0,sizeof hen_page);
    start_hen_check(b,false);
}

static bool hen_input(Browser *b,u64 keys) {
    if (keys & HidNpadButton_B) {
        if (hen_page.running) atomic_store(&hen_request.cancel,true);
        b->dialog=DIALOG_DIAGNOSTICS;
        return true;
    }
    if (hen_page.running) return false;
    if (keys==HidNpadButton_Y || (keys==HidNpadButton_X && hen_page.report.libraries))
        start_hen_check(b,keys==HidNpadButton_X);
    else if ((keys & (HidNpadButton_L|HidNpadButton_Up|HidNpadButton_StickLUp)) && hen_page.page)
        --hen_page.page;
    else if ((keys & (HidNpadButton_R|HidNpadButton_Down|HidNpadButton_StickLDown)) && hen_page.page+1<hen_pages())
        ++hen_page.page;
    else return false;
    return true;
}
