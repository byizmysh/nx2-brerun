"""Exclude the upstream crash reporter's self-test from installed builds."""
from hashlib import sha256
from pathlib import Path


def remove_fault_test(loader):
    """Edit a generated source copy only. Keep the actual fault handler."""
    text = loader.read_text()
    if "faulttest" not in text:
        return
    start = text.index('        FILE *test = fopen(NX2_F("faulttest")')
    end = text.index('\n        }\n', start) + len('\n        }\n')
    digest = sha256(text[start:end].encode()).hexdigest()
    clean = text[:start] + text[end:]
    if digest != '31b1e88dceeefe47466aab148b9066bdd0278b68eeb8d8150c82f68c23fb2441' or 'faulttest' in clean:
        raise ValueError(f"{loader}: unexpected runtime self-test, check before packaging")
    loader.write_text(clean)


def protect_host_thumbnail(runtime):
    path = runtime / "svc.c"
    text = path.read_text()
    keep = "static int session_kept(const char *n) {"
    dispatch = "    const char *who = session_name(h);"
    if text.count(keep) != 1 or text.count(dispatch) != 1:
        raise ValueError(f"{path}: review host thumbnail protection before packaging")
    header = Path(__file__).resolve().parents[1] / "src/host_thumbnail.h"
    (runtime / header.name).write_bytes(header.read_bytes())
    text = text.replace(keep, '#include "host_thumbnail.h"\n' + keep +
                        '\n    if (br_picture_service(n)) return 1;')
    path.write_text(text.replace(dispatch, dispatch + '\n    if (br_keep_host_picture(who, m, 256)) { r[0] = 0; return; }'))


def add_startup_detail(runtime):
    """Same opt-in, bounded startup timeline for both Direct loaders."""
    for name in ("direct_detail.h", "direct_detail.inc"):
        (runtime/name).write_bytes((Path(__file__).resolve().parents[1]/"src"/name).read_bytes())
    main = runtime / "main.c"
    text = main.read_text()
    for anchor, insert in (
        ('#include "nx2.h"', '#include "direct_detail.inc"'),
        ('    nx2_log_start();', '''    br_detail_on = br_detail_consume(NX2_F(BR_DETAIL_NAME));
    if (br_detail_on) br_detail_begin = armGetSystemTick();
    br_detail_sample("Loader", heap_host, heap_given);'''),
        ('    nx2_log("[nx2] the game\'s heap is ready\\n");', '    br_detail_sample("Heap ready", heap_host, heap_given);'),
        ('    if (nx2_ownapplet) {', None),
        ('    nx2_host_capture();', '    br_detail_sample("Display handoff", heap_host, heap_given);'),
    ):
        if anchor not in text:
            raise ValueError(f"Missing startup phase in {main}: {anchor}")
        if insert is None:
            text = text.replace(anchor, '    br_detail_sample("Modules ready", heap_host, heap_given);\n' + anchor, 1)
        else:
            text = text.replace(anchor, anchor + '\n' + insert, 1)
    main.write_text(text)
    add_graphics_trace(runtime)


def guard_exit_report(runtime):
    """Use only the current frame and keep the original termination calls."""
    path = runtime / "hostend.c"
    header = Path(__file__).resolve().parents[1] / "src/direct_exit_report.inc"
    text = path.read_text()
    begin = text.index("static void said(")
    end = text.index("Result __real_svcBreak(", begin)
    argument = "size == 4 && address ? *(const u32 *)address : address"
    if text.count(argument) != 1 or text.count('__builtin_frame_address(1)') != 1:
        raise ValueError(f"{path}: review host exit reporting before packaging")
    (runtime / header.name).write_bytes(header.read_bytes())
    text = text[:begin] + '#include "direct_exit_report.inc"\n\n' + text[end:]
    path.write_text(text.replace(argument, "address"))


def add_graphics_trace(runtime):
    """Sample existing NVN observers only. Neither loader creates a worker."""
    header = Path(__file__).resolve().parents[1]/'src'/'direct_trace.h'
    (runtime/header.name).write_bytes(header.read_bytes())
    for name in ("direct_sensors.inc","direct_measure.h","direct_io_metrics.h","direct_session_report.h","direct_session_writer.inc","game_activity.h"):
        (runtime/name).write_bytes((header.parent/name).read_bytes())
    writer = runtime/"log.c"
    marker = "static void writer_main(void *arg) {"
    source = writer.read_text()
    if source.count(marker)!=1:
        raise ValueError("Review Direct worker")
    writer.write_text(source.replace(marker,'#ifdef __SWITCH2__\n#include "direct_session_writer.inc"\n#endif\n'+marker))
    def insert(file, anchor, code):
        path = runtime/file
        text = path.read_text()
        if text.count(anchor) != 1:
            raise ValueError(f"Review graphics trace site in {path}: {anchor}")
        path.write_text(text.replace(anchor, anchor+'\n'+code, 1))

    insert('main.c','    br_detail_sample("Display handoff", heap_host, heap_given);',
           '''#ifdef __SWITCH2__
    extern void br_trace_begin(uint64_t,int);
    br_trace_begin(armTicksToNs(armGetSystemTick())/1000000,br_detail_on);
#endif''')
    insert('nvnwatch.c','static int nogpu;', '#include "direct_trace.h"')
    insert('nvnwatch.c','        shown_last = now;', '        if (!nogpu) br_trace_present(armTicksToNs(now)/1000000);')
    # Classify once, outside the hot submission path. Only inspect results
    # from bool-returning initializers, never a void queue submission.
    insert('nvnwatch.c','    char name[56];','    unsigned trace_kind;')
    insert('nvnwatch.c','    watched[k].real = (Fn4)p;',
           """    watched[k].trace_kind=!strcmp(name,"nvnWindowInitialize") ||
        !strcmp(name,"nvnQueueInitialize") || !strcmp(name,"nvnDeviceInitialize") ? 1 :
        !strcmp(name,"nvnMemoryPoolInitialize") ? 2 : !strcmp(name,"nvnQueueSubmitCommands") ? 3 : 0;""")
    insert('nvnwatch.c','    mark(k, n, 1, a, b, r);',
           """    if (watched[k].shows && !nogpu) br_trace_return();
    else if (watched[k].trace_kind==1 || (watched[k].trace_kind==2 && !(r&255)))
        br_trace_note(armTicksToNs(armGetSystemTick())/1000000,watched[k].name,(unsigned)(r&255),!(r&255));
    else if (watched[k].trace_kind==3 && n==1)
        br_trace_note(armTicksToNs(armGetSystemTick())/1000000,"first-submit",1,false);""")
    classic='ring_in' in (runtime/'log.c').read_text() and 'log_queue.inc' not in (runtime/'log.c').read_text()
    # Count one program lookup, including the split-stage fallback. No frame
    # callback, filesystem access or per-read log entry is introduced here.
    insert('nvn2.c','        p->gl = glvk_program(p->key[0], p->key[1], build_packed, p->need, p->tex, p->tex_kind, &units, &storage, &attrs);',
           '        extern void br_stream_shader(int); br_stream_shader(p->gl != 0);')
    insert('nvn2.c','            if (agreed) vtext = agreed, ftext = apart[1] + 1;\n        }\n    }',
           '    extern void br_stream_shader(int); br_stream_shader(vtext && ftext);')
    if classic:
        # Only record values returned by the existing display query. A
        # requested mode does not establish that the display accepted it.
        watch=runtime/'nvnwatch.c'
        data=watch.read_text()
        assignment='        screen_hz = hz, screen_vrr = vrr;'
        if data.count(assignment)!=3:
            raise ValueError("Review display state observations")
        watch.write_text(data.replace(assignment,assignment+'\n        __atomic_store_n(&br_refresh,hz==60 || hz==120 ? hz|((unsigned)!!vrr<<8) : 0,__ATOMIC_RELAXED);'))
        insert('rom.c','        const u64 elapsed = armGetSystemTick() - t0;',
               '        extern void br_stream_read(uint64_t,uint64_t,int); br_stream_read(got,armTicksToNs(elapsed)/1000,rc || got!=size);')
    else:
        insert('rom.c','        const u64 whole = laid ? mods.size : (u64)im->size;', '        const u64 br_read_start=armGetSystemTick();')
        insert('rom.c','        else if (size) rc = laid ? mods_read(im, offset, (u8 *)buf, size, &got) : rom_read(im, offset, (u8 *)buf, size, &got);',
               '        extern void br_stream_read(uint64_t,uint64_t,int); br_stream_read(got,armTicksToNs(armGetSystemTick()-br_read_start)/1000,rc || got!=size);')
    if classic:
        insert('nvnwatch.c','    vis_w = v[2], vis_h = v[3];','    br_trace_size(vis_w,vis_h);')
    enqueue = '''                const u64 head=__atomic_fetch_add(&ring_in,(u64)len,__ATOMIC_SEQ_CST);
                for (size_t i=0;i<len;++i) ring[(head+i)&(RING-1)]=trace[i];''' if classic else '''                size_t begin=0;
                for (size_t i=0;i<len;++i) if (trace[i]=='\\n') {
                    if (i+1-begin<=LOG_SLOT_BYTES) log_push(trace+begin,i+1-begin);
                    begin=i+1;
                }'''
    pressure = """
            extern size_t br_pool_sample(char *,size_t,u64,int);
            len=br_pool_sample(trace,sizeof trace,armTicksToNs(tick)/1000000,q || closing || crash_now);
            if (len) {
""" + enqueue + """
            }""" if classic else """
            extern size_t iz_map_sample(char *,size_t,uint64_t,int);
            len=iz_map_sample(trace,sizeof trace,armTicksToNs(tick)/1000000,q || closing || crash_now);
            if (len && len<=LOG_SLOT_BYTES) log_push(trace,len);"""
    insert('log.c','        if (due) looked = tick, mode_said();',
           '''        if (due || q || (closing && !closed_said) || crash_now) {
            extern size_t br_trace_sample(char *,size_t,uint64_t,int,int);
            br_run_poll(armTicksToNs(tick)/1000000,q || closing,crash_now || (q && crash_why && !closing));
            char trace[1536];
            size_t len=br_trace_sample(trace,sizeof trace,armTicksToNs(tick)/1000000,
                q || closing,crash_now || (q && crash_why && !closing));
            if (len) {
''' + enqueue + '''
            }''' + pressure + '''
        }''')
