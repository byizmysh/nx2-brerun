"""Own the lifetime of the Switch 1 Direct inputs on a normal NRO return."""


def install_return_cleanup(runtime, change):
    main, game, log, archive, remote = (runtime / (name + '.c') for name in
                                        ('main', 'game', 'log', 'nsp', 'remote'))

    # Startup can still go back to BreRun until profile validation succeeds.
    # Start long-lived workers only after the last such return. All startup
    # reads are synchronous apart from the remote reader, which has a join.
    change(log, '    if (R_SUCCEEDED(threadCreate(&writer, writer_main, NULL, NULL, 0x10000, 0x2C, -2))) threadStart(&writer);\n',
           '')
    change(log, 'static Thread writer;', '''static Thread writer;
static int br_writer_started;''')
    change(log, 'void nx2_log_start(void) {', '''void br_start_writer(void) {
    if (R_FAILED(threadCreate(&writer, writer_main, NULL, NULL, 0x10000, 0x2C, -2))) return;
    if (R_FAILED(threadStart(&writer))) threadClose(&writer);
    else br_writer_started = 1;
}

void nx2_log_start(void) {''')
    # The writer must really leave its entry function when it receives quit.
    # The legacy game exit path still owns process termination.
    change(log, 'static volatile int quit, written;', 'static int quit, written;')
    change(log, 'const int q = quit;', 'const int q = __atomic_load_n(&quit, __ATOMIC_ACQUIRE);')
    change(log, '''            written = 1;
            for (;;) svcSleepThread(1000000000);''', '''            __atomic_store_n(&written, 1, __ATOMIC_RELEASE);
            return;''')
    change(log, '    quit = 1;', '    __atomic_store_n(&quit, 1, __ATOMIC_RELEASE);')
    change(log, 'k < 100 && !written;', 'br_writer_started && k < 100 && !__atomic_load_n(&written, __ATOMIC_ACQUIRE);')
    change(log, '    if (waiting)\n', '    if (waiting && br_writer_started)\n')
    change(log, 'void nx2_log_end(void) {', '''void nx2_log_end(void) {
    if (br_writer_started) {
        __atomic_store_n(&quit, 1, __ATOMIC_RELEASE);
        threadWaitForExit(&writer);
        threadClose(&writer);
        br_writer_started = 0;
        return;
    }''')
    change(log, '    flush();\n    remove(NX2_F("running"));', '''    flush();
    if (crash_why && !closing) crash_file(crash_why, NULL, NX2_F("log.txt"));
    remove(NX2_F("running"));''')

    change(game, 'static int unpacker_up;', 'static int unpacker_up, br_needs_unpacker;')
    change(game, '        if (packed && R_SUCCEEDED(threadCreate(&unpacker,',
           '        br_needs_unpacker = packed != 0;\n', '        if (lz4b_files) {')
    change(game, 'static u32 packed_read(', '''void br_start_unpacker(void) {
    if (!br_needs_unpacker) return;
    if (R_SUCCEEDED(threadCreate(&unpacker, unpacker_main, NULL, NULL, 0x40000, 0x2C, -2))) {
        if (R_SUCCEEDED(threadStart(&unpacker))) unpacker_up = 1;
        else threadClose(&unpacker);
    }
    if (!unpacker_up) nx2_log("[game] could not start the packed file reader\\n");
}

static u32 packed_read(''')
    change(main, '    // The system gives a program one applet session', '''    extern void br_start_unpacker(void), br_start_writer(void);
    br_start_unpacker();
    br_start_writer();
    // The system gives a program one applet session''')

    # A failed open can leave an uncounted handle in the update or last
    # add-on slot. Close owned parts only, including partially opened splits.
    change(archive, 'static int file_open(NspFile *f, const char *path) {',
           'static void file_close(NspFile *f);\nstatic int file_open(NspFile *f, const char *path) {')
    change(archive, '''            fsFsOpenFile(sd, inner, FsOpenMode_Read, &f->parts[k].file))
            return -1;
        fsFileGetSize(&f->parts[k].file, &size);''',
           '''            fsFsOpenFile(sd, inner, FsOpenMode_Read, &f->parts[k].file)) {
            file_close(f);
            return -1;
        }
        if (R_FAILED(fsFileGetSize(&f->parts[k].file, &size)) || size <= 0 ||
            (u64)size > UINT64_MAX - f->size) {
            fsFileClose(&f->parts[k].file);
            file_close(f);
            return -1;
        }''')
    change(archive, '            if (br_patch) return -1;',
           '            file_close(&files[1]);\n            if (br_patch) return -1;')
    change(archive, 'static u32 file_read(NspFile *f,', '''#ifndef NX2_NSP_PC
void br_close_archives(void) {
    for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) file_close(&files[i]);
    nfiles_open = 0;
}
#endif
static u32 file_read(NspFile *f,''')
    change(game, 'static int nup_open(const char *path) {', '''void br_close_inputs(void) {
    extern void br_close_archives(void);
    nx2_remote_stop();
    br_close_archives();
    while (nup.nparts) fsFileClose(&nup.parts[--nup.nparts].file);
}

static int nup_open(const char *path) {''')
    change(game, '        fsFileGetSize(&nup.parts[k].file, &size);',
           '''        if (R_FAILED(fsFileGetSize(&nup.parts[k].file, &size)) || size <= 0 ||
            (u64)size > UINT64_MAX - nup.size) {
            fsFileClose(&nup.parts[k].file);
            return -1;
        }''')
    # Do not release network or USB services unless acquisition succeeded.
    change(remote, '        kind = NET;\n', '')
    change(remote, '        if (net_connect()) {', '        kind = NET;\n        if (net_connect()) {')
    change(remote, '            usbms_close();\n            return -1;',
           '            usbms_close();\n            kind = NONE_THERE;\n            return -1;')
    change(remote, '    if (kind == USB) usbms_close();', '''    if (kind == USB) {
        while (nrf) {
            usbms_image_close(rf[--nrf].image);
            rf[nrf].image = NULL;
        }
        usbms_close();
    }
    nrf = 0;''')
    change(remote, '''    if (R_FAILED(threadCreate(&worker, work, NULL, NULL, 0x10000, 0x2B, -2)) || R_FAILED(threadStart(&worker))) {''',
           '''    Result create_rc = threadCreate(&worker, work, NULL, NULL, 0x10000, 0x2B, -2);
    if (R_FAILED(create_rc) || R_FAILED(threadStart(&worker))) {
        if (R_SUCCEEDED(create_rc)) threadClose(&worker);''')

    # Only the owner on the original stack may take this path. Do not call
    # it from the renderer or mistake a paused frame for game shutdown.
    before, after = main.read_text().split('    br_start_unpacker();')
    if before.count('nx2_log_end();') != 5 or before.count('nx2_remote_stop();') != 2:
        raise ValueError('Direct startup return paths changed')
    before = before.replace('        nx2_remote_stop();\n', '')
    before = before.replace('nx2_log_end();', 'br_finish_startup();')
    main.write_text(before + '    br_start_unpacker();' + after)
    change(main, 'int main(int argc, char **argv) {', '''static void br_finish_startup(void) {
    extern void br_close_inputs(void);
    br_close_inputs();
    nx2_log_end();
}

int main(int argc, char **argv) {''')
