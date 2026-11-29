/* Publish the display, surface and context together after the driver binds them.
 * The EGL display is shared with the compute capability probe. */
static bool create_renderer_window(int w, int h, EGLint *major, EGLint *minor, EGLint *count) {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLContext ctx = EGL_NO_CONTEXT;
    EGLSurface s = EGL_NO_SURFACE;
    const char *step = "get display";
    if (d == EGL_NO_DISPLAY) goto egl_error;
    step = "initialize";
    if (!eglInitialize(d, major, minor)) goto egl_error;
    step = "bind ES";
    if (!eglBindAPI(EGL_OPENGL_ES_API)) goto egl_error;

    static const EGLint config_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_NONE
    };
    EGLConfig config = NULL;
    step = "choose window config";
    if (!eglChooseConfig(d, config_attrs, &config, 1, count) || *count < 1 || !config) goto egl_error;

    static const EGLint attrs[][7] = {
        {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, 0x30bf, 1, EGL_NONE},
        {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, 0x31b2, 1, EGL_NONE},
        {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 2, EGL_NONE}
    };
    step = "create ES context";
    unsigned kind;
    for (kind = 0; kind < sizeof attrs / sizeof *attrs; ++kind) {
        ctx = eglCreateContext(d, config, EGL_NO_CONTEXT, attrs[kind]);
        if (ctx != EGL_NO_CONTEXT) break;
    }
    if (ctx == EGL_NO_CONTEXT) goto egl_error;
    nx2_log("[nvn] EGL context ready (variant %u); requesting window %dx%d\n", (u64)kind, (s64)w, (s64)h);

    NWindow *window = nwindowGetDefault();
    if (!window || !nwindowIsValid(window)) {
        nx2_log("[nvn] no valid native window\n");
        goto cleanup;
    }
    Result sized = nwindowSetDimensions(window, (u32)w, (u32)h);
    if (R_FAILED(sized)) {
        u32 width = 0, height = 0;
        Result read = nwindowGetDimensions(window, &width, &height);
        nx2_log("[nvn] native window size result %x; current %ux%u, query %x\n",
                (u64)sized, (u64)width, (u64)height, (u64)read);
        if (R_FAILED(read) || !width || !height) goto cleanup;
    }
    nx2_log("[nvn] native window ready; creating EGL surface\n");
    step = "create window surface";
    s = eglCreateWindowSurface(d, config, window, NULL);
    if (s == EGL_NO_SURFACE) goto egl_error;
    nx2_log("[nvn] EGL surface ready; binding renderer context\n");
    step = "make current";
    if (!eglMakeCurrent(d, s, s, ctx)) goto egl_error;
    display = d;
    surface = s;
    renderer_context = ctx;
    nx2_log("[nvn] EGL window and context current; querying driver capabilities\n");
    return true;

egl_error:
    nx2_log("[nvn] EGL startup failed at %s (error %x)\n", step, (u64)eglGetError());
cleanup:
    if (s != EGL_NO_SURFACE) eglDestroySurface(d, s);
    if (ctx != EGL_NO_CONTEXT) eglDestroyContext(d, ctx);
    return false;
}

static bool start_renderer(int w, int h);
void nx2_on_stack(const u64 *, u32, void (*)(const u64 *, u32), void *);

static void start_renderer_on_stack(const u64 *args, u32 count) {
    (void)count;
    bool *ready = (bool *)(uintptr_t)args[2];
    *ready = start_renderer((int)args[0], (int)args[1]);
}

static u64 h_start(int w, int h) {
    static Mutex lock;
    mutexLock(&lock);
    if (!started) {
        enum { STACK_BYTES = 4 << 20 };
        u8 *stack = malloc(STACK_BYTES);
        if (stack) {
            bool ready = false;
            const u64 args[] = {(u64)w, (u64)h, (uintptr_t)&ready};
            const uintptr_t top = ((uintptr_t)stack + STACK_BYTES - 64) & ~(uintptr_t)15;
            nx2_log("[nvn] starting renderer on a 4 MiB host stack\n");
            nx2_on_stack(args, 3, start_renderer_on_stack, (void *)top);
            started = ready;
            free(stack);
        } else {
            nx2_log("[nvn] could not allocate the renderer startup stack\n");
        }
        nx2_log("[nvn] renderer startup: %s\n", started ? "ready" : "failed");
        nx2_log_flush();
    }
    const u64 ready = started;
    mutexUnlock(&lock);
    return ready;
}
