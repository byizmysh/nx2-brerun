#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t s64;
static bool sd = true;
static int fail, calls;
static bool iz_has_sd_cache_storage(void) { return sd; }
static u32 fake(u64 *got, u64 file, s64 at, void *dest, u64 size) {
    assert(file == 7 && at >= 0 && at <= 6);
    ++calls;
    if (fail == 1 && at >= 2) return 123;
    if (fail == 2) { *got = size + 1; return 0; }
    *got = size < 2 ? size : 2;
    if (*got > (u64)(6 - at)) *got = 6 - at;
    memcpy(dest, "abcdef" + at, *got);
    return 0;
}
static void *nx2_symbol(const char *name) { (void)name; return fake; }
#include "direct_read.inc"
int main(void) {
    char buf[10] = {0};
    u64 got = 99;
    assert(!iz_direct_read_binding("Other"));
    IzSdkRead read_file = iz_direct_read_binding("_ZN2nn2fs8ReadFileEPmNS0_10FileHandleElPvm");
    assert(read_file && !read_file(&got, 7, 1, buf, 5) && got == 5 && !strcmp(buf,"bcdef") && calls == 3);
    assert(!read_file(&got, 7, 0, buf, 10) && got == 6 && !strcmp(buf,"abcdef"));
    assert(!read_file(&got, 7, 0, buf, 0) && !got);
    assert(read_file(&got, 7, INT64_MAX, buf, 2) && !got);
    fail = 1;
    assert(read_file(&got, 7, 0, buf, 5) == 123 && got == 2);
    fail = 2;
    assert(read_file(&got, 7, 0, buf, 5) && !got);
    sd = false; fail = 0;
    assert(!read_file(&got, 7, 0, buf, 5) && got == 2);
}
