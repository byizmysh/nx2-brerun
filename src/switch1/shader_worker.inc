/* The compiler uses C++ thread state. Give it a libnx thread with its own TLS
 * and stack, and leave GLES compilation and linking on the render thread. */
typedef struct {
    const void *code;
    size_t size, constants_at;
    unsigned stage;
    char **source;
    char *error;
    size_t error_size;
    int result;
} ShaderCompileJob;

static Thread shader_compile_thread;
static Mutex shader_submit_lock, shader_job_lock;
static CondVar shader_requested, shader_finished;
static ShaderCompileJob *shader_pending;
static bool shader_thread_ready;

static void shader_compile_loop(void *arg) {
    (void)arg;
    mutexLock(&shader_job_lock);
    for (;;) {
        while (!shader_pending) condvarWait(&shader_requested, &shader_job_lock);
        ShaderCompileJob *job = shader_pending;
        mutexUnlock(&shader_job_lock);

        job->result = nxbr_maxwell_to_gles(job->code, job->size, job->constants_at, job->stage,
                                           job->source, job->error, job->error_size);

        mutexLock(&shader_job_lock);
        shader_pending = NULL;
        condvarWakeOne(&shader_finished);
    }
}

static int compile_draw_on_host(const void *code, size_t size, size_t constants_at, unsigned stage,
                                char **source, char *error, size_t error_size) {
    ShaderCompileJob job = {code, size, constants_at, stage, source, error, error_size, 1};
    mutexLock(&shader_submit_lock);
    if (!shader_thread_ready) {
        Result rc = threadCreate(&shader_compile_thread, shader_compile_loop, NULL, NULL, 8 << 20, 0x2c, -2);
        if (R_SUCCEEDED(rc)) {
            rc = threadStart(&shader_compile_thread);
            if (R_FAILED(rc)) threadClose(&shader_compile_thread);
        }
        if (R_FAILED(rc)) {
            snprintf(error, error_size, "Could not start shader compiler thread (%x)", (unsigned)rc);
            mutexUnlock(&shader_submit_lock);
            return job.result;
        }
        shader_thread_ready = true;
        nx2_log("[nvn] native shader compiler started on a dedicated host thread\n");
    }
    mutexLock(&shader_job_lock);
    shader_pending = &job;
    condvarWakeOne(&shader_requested);
    while (shader_pending) condvarWait(&shader_finished, &shader_job_lock);
    mutexUnlock(&shader_job_lock);
    mutexUnlock(&shader_submit_lock);
    return job.result;
}
