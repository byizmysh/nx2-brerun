"""Run both generated SDK startup paths with a host stub in place of game code."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
builder = root/'tools/build_game_engine.py'

def section(text, start, end):
    pos = text.index(start)
    return text[pos:text.index(end, pos)]

with tempfile.TemporaryDirectory() as work:
    directory = Path(work)
    sys.argv = [str(builder), work, 'test']
    sys.path.insert(0, str(builder.parent))
    source = builder.read_text().split('subprocess.run([sys.executable,builder,')[0]
    exec(compile(source, str(builder), 'exec'), {'__file__': str(builder)})
    loader = (directory/'direct/loader/runtime/loader.c').read_text()
    settings = section(loader, 'static struct {\n    u32 allocated, arguments;', '\n#endif')
    step = section(loader, 'static void step(const char *name)', '\n// The SDK')
    legacy = section(loader, '    step("__nnDetailInitLibc0");', '    initializers_then_watch();')
    assert 'sdk_start(main_thread, compat_start_made(), handler_ready,' in loader
    code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef void (*Fn)(void);
typedef struct { const char *name; char data[64]; } Module;
static Module nx2_modules[] = {{.name="main"}, {.name="compat0"}, {.name="compat1"},
    {.name="compat2"}, {.name="subsdk0"}, {.name="subsdk1"}, {.name="subsdk2"},
    {.name="subsdk3"}, {.name="sdk"}};
static unsigned nx2_module_count = sizeof nx2_modules / sizeof *nx2_modules;
u64 nx2_api_info[9][2];
int nx2_compat;
static void *nx2_host(Module *m, u64 offset) { return m->data + offset; }
static void nx2_log(const char *fmt, ...) { (void)fmt; }
''' + settings + r'''
static unsigned index_, init_calls;
static int missing_init;
static void accept(u32 thread, void *args) {
    assert(thread == 123 && index_ == 2 && !init_calls++);
    if (!nx2_compat) { assert(args == NULL); return; }
    assert(args == &compat_start && compat_start.settings == &compat_settings);
    assert(compat_start.allocated == 4096 && compat_start.arguments == 4);
    assert(!memcmp(compat_start.arguments_and_argv, "main", 5));
    assert(compat_settings.movie == (1ull << 13));
    assert(compat_settings.count == 5);
    int expected[] = {0, 4, 5, 7, 8};
    for (int i = 0; i < 5; i++) {
        assert(compat_settings.sdk_names[i].at == nx2_modules[expected[i]].data + 4);
        assert(compat_settings.sdk_names[i].size == 16);
    }
}
static void ok(void) {}
static int nx2_where(u64 addr, const char **name, u64 *offset) {
    assert(addr == (u64)ok);
    *name = "sdk"; *offset = 1;
    return 1;
}
static void *nx2_symbol(const char *s) {
    const char *order[] = {"__nnDetailInitLibc0", "nnosInitialize", "__nnDetailInitLibc1",
        "nndiagStartup", "nninitInitializeSdkModule", "nninitStartup", "__nnDetailInitLibc2"};
    assert(index_ < 7 && !strcmp(order[index_++], s));
    if (index_ == 2) return missing_init ? NULL : (void *)accept;
    return index_ == 5 ? NULL : (void *)ok;
}
''' + step + '\nstatic void run(u32 main_thread) {\n' + legacy + r'''
}
int main(void) {
    for (unsigned i = 0; i < nx2_module_count; i++) {
        nx2_api_info[i][0] = 4;
        nx2_api_info[i][1] = i == 6 ? 0 : 16;
    }
    run(123);
    assert(index_ == 7 && init_calls == 1 && !compat_settings.count);
    nx2_compat = missing_init = 1;
    index_ = init_calls = 0;
    run(123);
    assert(index_ == 7 && init_calls == 0 && !compat_settings.count);
    missing_init = 0;
    index_ = 0;
    run(123);
    assert(index_ == 7 && init_calls == 1);
    puts("PASS legacy SDK startup arguments, module selection, missing initializer and native path");
}
'''
    test = directory/'start.c'
    test.write_text(code)
    binary = directory/'start'
    subprocess.run(['cc', '-std=gnu11', '-DNX2_LOADER', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-no-pie',
                    str(test), '-o', str(binary)], check=True)
    subprocess.run([binary], check=True)
