// Host harness for the Switch 1 SDK startup record and APM profile bridge.
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
typedef uint8_t u8;
typedef uint32_t u32, Result;
typedef int32_t s32;
typedef uint64_t u64;
typedef int ApmPerformanceMode;
#define R_FAILED(r) ((r)!=0)
#define R_SUCCEEDED(r) ((r)==0)
#define NX2_LOADER 1
static int nx2_compat, blocked, unavailable, missing, logs, starts, stops, requests, sends;
static int active[2]={0x30000,0x30001};
static const char set_name[]="_ZN2nn2oe27SetPerformanceConfigurationENS0_15PerformanceModeEi";
static const char get_name[]="_ZN2nn2oe27GetPerformanceConfigurationENS0_15PerformanceModeE";
static Result apmInitialize(void) { ++starts; return unavailable; }
static void apmExit(void) { ++stops; }
static Result apmSetPerformanceConfiguration(int mode, u32 profile) {
    assert(!unavailable && (unsigned)mode<2);
    ++requests;
    if (blocked) return 0x160a;
    active[mode]=profile;
    return 0;
}
static void sdk_set(int mode, int profile) {
    ++sends;
    if ((unsigned)mode<2) active[mode]=profile;
}
static int sdk_get(int mode) { return (unsigned)mode<2 ? active[mode] : -1; }
static void *nx2_symbol(const char *s) {
    if (missing) return NULL;
    if (!strcmp(s,set_name)) return sdk_set;
    if (!strcmp(s,get_name)) return sdk_get;
    return NULL;
}
static void nx2_log(const char *fmt, ...) {
    if (strstr(fmt,"host kept current profile")) ++logs;
}
static unsigned nx2_module_count=15;
static struct Module { const char *name; } nx2_modules[15];
static u64 nx2_api_info[15][2];
static void *nx2_host(struct Module *m, u64 offset) {
    assert(m->name);
    return (void *)offset;
}
#include "profile_test.inc"

int main(void) {
    assert(!compat_start_made() && lookup(set_name)==(u64)sdk_set && lookup(get_name)==(u64)sdk_get);
    nx2_compat=1;
    missing=1;
    assert(!lookup(set_name) && !lookup(get_name));
    missing=0;
    BrPerfSet set=(BrPerfSet)lookup(set_name);
    BrPerfGet get=(BrPerfGet)lookup(get_name);
    assert(set && get && set!=sdk_set && get!=sdk_get && !lookup("other"));
    missing=1;
    assert(!lookup(set_name) && !lookup(get_name));
    missing=0;
    blocked=1;
    for (int n=1;n<=12;++n) {
        set(0,0x10000+n);
        assert(get(0)==0x10000+n && active[0]==0x30000 && get(1)==0x30001);
    }
    assert(requests==12 && starts==12 && stops==12 && logs==4 && !sends);
    unavailable=1;
    set(1,0x20002);
    assert(get(1)==0x20002 && active[1]==0x30001 && starts==13 && stops==12 && requests==12);
    unavailable=blocked=0;
    set(0,0x10003);
    assert(active[0]==0x10003 && get(0)==0x10003 && get(1)==0x20002);
    active[0]=0x30005;
    assert(get(0)==0x30005);
    set(1,0x30006);
    assert(get(1)==0x30006 && sends==1 && requests==13 && stops==13);
    set(-1,0x10000);
    set(2,0x20000);
    assert(sends==3 && get(-1)==-1 && get(2)==-1);
    for (unsigned i=0;i<nx2_module_count;++i) {
        nx2_modules[i].name=i?"main":"compat1";
        nx2_api_info[i][0]=(u64)&nx2_modules[i];
        nx2_api_info[i][1]=i==1?0:32;
    }
    assert(compat_start_made()==(u64)&compat_start && compat_start.settings==&compat_settings);
    assert(compat_start.allocated==4096 && compat_start.arguments==4);
    assert(!memcmp(compat_start.arguments_and_argv,"main",5));
    assert(compat_settings.count==11 && compat_settings.movie==(1ull<<13));
    assert(compat_settings.sdk_names[0].at==&nx2_modules[2]);
    compat_start.arguments_and_argv[5]=42;
    compat_settings.graphics=7;
    nx2_module_count=3;
    assert(compat_start_made()==(u64)&compat_start && compat_settings.count==1);
    assert(!compat_settings.sdk_names[1].at && !compat_settings.graphics && !compat_start.arguments_and_argv[5]);
    assert(compat_settings.movie==(1ull<<13) && !memcmp(compat_start.arguments_and_argv,"main",5));
    puts("PASS APM refusal, SDK fallback, profile changes, late binding, argv and movie startup flags");
}
