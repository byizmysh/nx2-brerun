"""Exercise both SDK lookup ABIs and the real unresolved-function error path."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

repo = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(repo / "tools"))
from runtime_safety import remove_fault_test
upstream = Path(os.environ.get("NX2_RELINK_SOURCE", Path.home() / ".local/opt/nx2-relink-0.1.12"))
with tempfile.TemporaryDirectory(prefix="brerun-lookup-") as temporary:
    work = Path(temporary)
    subprocess.run(["python3", repo / "adapt_runtime.py", upstream, work / "runtime"], check=True)
    loader = (work / "runtime/loader.c").read_text()
    assert 'faulttest' not in loader and 'nx2_net_watch();' in loader
    assert '__libnx_exception_handler' in loader
    probe=work/"drift.c"
    probe.write_text(loader)
    remove_fault_test(probe)
    assert probe.read_text()==loader
    for changed in ("faulttest", '        FILE *test = fopen(NX2_F("faulttest"), "rb");\n        }\n'):
        probe.write_text(changed)
        try:
            remove_fault_test(probe)
        except ValueError:
            pass
        else:
            raise AssertionError("Unexpected self-test was accepted")
        assert probe.read_text()==changed
    start = loader.index("    manual_lookup_two_args =")
    selection = loader[start:loader.index(";", start) + 1]
    start = loader.index("    if (plt[i].target == (void *)unresolved)")
    binding = loader[start:loader.index("    if (nx2_tracein_count", start)]
    source = r'''
#include <assert.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint64_t u64;
typedef uint32_t u32;
static void unresolved(void) {}
static void resolved(void) {}
static void *manual_lookup;
static int manual_lookup_two_args;
static struct { void *target; const char *name; } plt[1];
static u32 nx2_module_count, first_word;
static int nx2_modules[1];
static unsigned calls, crashes;
static bool modern_symbol, legacy_symbol, direct_symbol, lookup_success;
static jmp_buf failed;
static void *nx2_host(const int *module, u64 offset) {
    assert(module == nx2_modules && !offset && nx2_module_count);
    return &first_word;
}
static void *nx2_symbol(const char *name) {
    if (!strcmp(name, "_ZN2nn2ro6detail18LookupGlobalManualEPKNS1_8RoModuleEPKc")) return modern_symbol ? (void *)resolved : NULL;
    if (!strcmp(name, "_ZN2nn2ro6detail18LookupGlobalManualEPKc")) return legacy_symbol ? (void *)resolved : NULL;
    assert(!strcmp(name, "test_function"));
    return direct_symbol ? (void *)resolved : NULL;
}
#define nx2_log(...) ((void)0)
static void nx2_crash(const char *reason) {
    assert(strstr(reason, "none of its modules"));
    ++crashes;
}
static _Noreturn void nx2_exit(void) { longjmp(failed, 1); }
static u64 old_lookup(const char *name) {
    assert(!strcmp(name, "test_function"));
    ++calls;
    return lookup_success ? (u64)resolved : 0;
}
static u64 new_lookup(const void *caller, const char *name) {
    assert(!caller);
    return old_lookup(name);
}
static void select_abi(void) {
''' + selection + r'''
}
static void *bind(unsigned i) {
''' + binding + r'''
    return plt[i].target;
}
int main(void) {
    for (unsigned mode = 0; mode < 16; ++mode) {
        modern_symbol = !!(mode & 1);
        legacy_symbol = !!(mode & 2);
        nx2_module_count = !!(mode & 4);
        first_word = !!(mode & 8);
        select_abi();
        if (modern_symbol) assert(manual_lookup_two_args);
        else if (legacy_symbol || !nx2_module_count || !first_word) assert(!manual_lookup_two_args);
        else assert(manual_lookup_two_args);
        manual_lookup = manual_lookup_two_args ? (void *)new_lookup : (void *)old_lookup;
        plt[0].name = "test_function";
        plt[0].target = (void *)unresolved;
        lookup_success = true;
        unsigned before = calls;
        assert(bind(0) == (void *)resolved && calls == before + 1);
        assert(bind(0) == (void *)resolved && calls == before + 1);
        direct_symbol = true;
        plt[0].target = (void *)unresolved;
        assert(bind(0) == (void *)resolved && calls == before + 1);
        direct_symbol = false;
        lookup_success = false;
        plt[0].target = (void *)unresolved;
        if (!setjmp(failed)) { bind(0); assert(!"missing function must stop launch"); }
        assert(crashes == mode * 2 + 1);
        manual_lookup = NULL;
        if (!setjmp(failed)) { bind(0); assert(!"absent lookup must stop launch"); }
        assert(crashes == mode * 2 + 2);
    }
    puts("Runtime lookup: both ABIs, automatic detection, no modules, cached/direct result, missing function and missing callback passed.");
}
'''
    (work / "check.c").write_text(source)
    subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                    "-fno-omit-frame-pointer", "-no-pie", work / "check.c", "-o", work / "check"], check=True)
    subprocess.run([work / "check"], check=True,
                   env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1"))
