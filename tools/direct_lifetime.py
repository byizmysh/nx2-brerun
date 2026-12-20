"""Stop only BreRun's workers on a final exit, never on a menu pause."""


def install_worker_shutdown(runtime, change):
    watch, game, log = (runtime / name for name in ('nvnwatch.c', 'game.c', 'log.c'))
    change(watch, 'static void meters_main(void *arg) {', '''#include "direct_workers.h"
static Thread br_meter_thread, br_blend_thread;
static int br_meter_live, br_blend_live, br_panel_stop;

static int br_stopping(void) {
    return __atomic_load_n(&br_panel_stop,__ATOMIC_ACQUIRE);
}
static Result br_start_panel(Thread *t,int *live,void (*entry)(void *),size_t stack,int core) {
    Result rc=threadCreate(t,entry,NULL,NULL,stack,0x3B,core);
    if (R_FAILED(rc)) return rc;
    rc=threadStart(t);
    if (R_FAILED(rc)) threadClose(t);
    else *live=1;
    return rc;
}
int br_stop_panel(void) {
    __atomic_store_n(&br_panel_stop,1,__ATOMIC_RELEASE);
    if (br_meter_live && br_join_worker(&br_meter_thread)) br_meter_live=0;
    if (br_blend_live && br_join_worker(&br_blend_thread)) br_blend_live=0;
    return !br_meter_live && !br_blend_live;
}
static void meters_main(void *arg) {''')
    change(watch, '        svcSleepThread(30000000);\n        if (!menu_open)',
           '        svcSleepThread(30000000);\n        if (br_stopping()) return;\n        if (!menu_open)')
    change(watch, '        svcSleepThread(on ? 2000000 : 50000000);',
           '        svcSleepThread(on ? 2000000 : 50000000);\n        if (br_stopping()) return;')
    change(watch, 'if (made || !nx2_overlay || fps.state != 1)', 'if (made || br_stopping() || !nx2_overlay || fps.state != 1)')
    change(watch, '    made = 1;\n    static Thread t;', '    made = 1;')
    change(watch, '    const Result rc = threadCreate(&t, meters_main,',
           '    const Result rc=br_start_panel(&br_meter_thread,&br_meter_live,meters_main,0x10000,core);\n',
           '    nx2_log("[overlay] the meters')
    change(watch, '        static Thread bt;\n        Result rc2 = threadCreate(&bt,',
           '        const Result rc2=br_start_panel(&br_blend_thread,&br_blend_live,blend_main,0x8000,core);\n',
           '        if (R_FAILED(rc2)) fps.rb_ok=0;')

    change(game, 'static void unpacker_main(void *arg) {', '''#include "direct_workers.h"
int br_stop_unpacker(void) {
    br_stop_reads(&asked_state);
    // unpacker_up is read by the game. Keep it immutable after launch.
    static int joined;
    if (!unpacker_up || joined) return 1;
    joined=br_join_worker(&unpacker);
    return joined;
}
static void unpacker_main(void *arg) {''')
    change(game, '        if (__atomic_load_n(&asked_state, __ATOMIC_ACQUIRE) == 1) {',
           '''        const u32 state=__atomic_load_n(&asked_state,__ATOMIC_ACQUIRE);
        if ((state & ~BR_STOP)==BR_REQUEST) {''')
    change(game, '''            __atomic_store_n(&asked_state, 2, __ATOMIC_RELEASE);
        } else {''', '''            br_finish_read(&asked_state);
        } else if (state & BR_STOP) {
            return;
        } else {''')
    change(game, '            __atomic_store_n(&asked_state, 1, __ATOMIC_RELEASE);',
           '''            if (!br_submit_read(&asked_state)) {
                give(&asking_lock);
                return 0x2EE202;
            }
            while ((__atomic_load_n(&asked_state,__ATOMIC_ACQUIRE) & ~BR_STOP)!=BR_RESULT) svcSleepThread(100000);
            rc=asked_rc;
            br_consume_read(&asked_state);
''', '        }\n        give(&asking_lock);')
    # The writer owns panel startup and teardown. It may never log through a
    # producer that waits for this same writer. Append status to the last sample.
    change(log, '        if (!q) nx2_overlay_thread();', '        if (!q && !closing) nx2_overlay_thread();')
    change(log, '            if (count) {\n                const u64 at = __atomic_fetch_add(&ring_in,', '''            if (q) {
                extern int br_stop_panel(void), br_stop_unpacker(void);
                const int panel=br_stop_panel();
                const int unpacker=br_stop_unpacker();
                if (count+80<sizeof sample) {
                    const char *status=panel?(unpacker?"[shutdown] BreRun workers joined\\n":
                        "[shutdown] reader busy\\n"):(unpacker?"[shutdown] panel busy\\n":
                        "[shutdown] panel and reader busy\\n");
                    while (*status) sample[count++]=*status++;
                }
            }
            if (count) {
                const u64 at = __atomic_fetch_add(&ring_in,''')


def install_audio_cleanup(runtime, change):
    # The Direct SDK owns the normal output. Only handles still owned by
    # BreRun before handoff and the single fallback queue are ours to close.
    main, audio = runtime/'main.c', runtime/'audio2.c'
    change(main, '        static Service audio;', '')
    change(main, '        static Service renderer;', '')
    change(main, 'static void br_finish_startup(void) {', '''static Service audio, renderer;
static void br_close_startup_audio(void) {
    nx2_audio_master=nx2_audren_master=0;
    if (serviceIsActive(&renderer)) serviceClose(&renderer);
    if (serviceIsActive(&audio)) serviceClose(&audio);
}

static void br_finish_startup(void) {
    br_close_startup_audio();''')
    change(audio, '    Buffer *first, *last;', '''    void *owner;
    Buffer *first, *last;''')
    change(audio, '    void *event;  // the game', '', '    u32 appended;')
    change(audio, 'static void (*signal_event)(void *);', '')
    change(audio, 'static u32 open_out(void *o) {', '''static void br_reset_output(void *owner) {
    out.owner=owner;
    out.first=out.last=NULL;
    out.end=0;
    out.started=out.appended=0;
    out.rate=out.channels=0;
}
static u32 br_open_output(void *o,const void *p) {
    lock();
    br_reset_output(o);
    asked(p);
    unlock();
''', '    nx2_log("[audio] the game opens')
    change(audio, '    (void)name;\n    asked(p);', '''    (void)name;
    return br_open_output(o,p);
}
static u32 open_default(void *o, const void *p) { return br_open_output(o,p); }
static u32 open_default_event(void *o, void *event, const void *p) {
''', '    void (*create)')
    change(audio, '    signal_event = ', '    void (*signal_event)(void *) = ')
    change(audio, '    if (create && signal_event)', '''    // A title can destroy this event immediately. Never retain its address.
    if (event && create && signal_event) create(event,1,0);
    return br_open_output(o,p);
}
static u32 start_out(void *o) {
    lock();
    if (o && out.owner==o) out.started=1;
    unlock();
    return 0;
}
static void stop_out(void *o) {
    lock();
    if (out.owner==o) out.started=0;
    unlock();
}
static void close_out(void *o) {
    // Drop borrowed pointers without walking game buffers after close.
    lock();
    if (out.owner==o) br_reset_output(NULL);
    unlock();
}
static int sample_rate(const void *o) {
    lock();
    int rate=out.owner==o && out.rate>0 ? out.rate : 48000;
    unlock();
    return rate;
}
static int channel_count(const void *o) {
    lock();
    int channels=out.owner==o && out.channels>0 ? out.channels : 2;
    unlock();
    return channels;
}
''', 'static int sample_format')
    change(audio, '    (void)o;\n    return out.started ? 0 : 1;', '''    lock();
    int running=out.owner==o && out.started;
    unlock();
    return !running;''')
    change(audio, '    (void)o;\n    lock();\n    const u64 now', '''    lock();
    if (!o || out.owner!=o || !b) { unlock(); return 0; }
    const u64 now''')
    change(audio, '    (void)o;\n    lock();\n    Buffer *b = out.first;', '''    lock();
    Buffer *b = o && out.owner==o ? out.first : NULL;''')
    # No I/O while another thread may be trying to close this output.
    change(audio, '''    if (out.appended++ < 3) nx2_log("[audio] a buffer of %u bytes appended\\n", b->data_size);
    unlock();''', '''    const u64 size=b->data_size;
    const int report=out.appended++<3;
    unlock();
    if (report) nx2_log("[audio] a buffer of %u bytes appended\\n", size);''')
