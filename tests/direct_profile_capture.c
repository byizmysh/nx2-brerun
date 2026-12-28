#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "preselected.h"

typedef uint64_t u64;
typedef int Result;
typedef struct { u64 uid[2]; } AccountUid;
typedef struct { unsigned handle; } Service;
typedef struct { bool in_send_pid; unsigned out_num_objects; Service *out_objects; } Params;
static const AccountUid *context;
static uint64_t iz_requested_profile[2];
static int deny_service, deny_init, deny_profile, empty_profile;
static unsigned sm_calls, init_calls, profile_calls, open_sessions;
static int iz_game_startup_account = -1;
enum { AccountServiceType_Application };
static unsigned account_open, account_reads, account_closes;
static int account_failure, account_read_failure;
static Result accountInitialize(unsigned type) {
    assert(type == AccountServiceType_Application);
    if (account_failure) return 1;
    ++account_open;
    return 0;
}
static Result accountGetPreselectedUser(AccountUid *uid) {
    assert(account_open == 1);
    ++account_reads;
    *uid = (AccountUid){{7, 42}};
    return account_read_failure;
}
static void accountExit(void) { assert(account_open == 1); --account_open; ++account_closes; }

#define R_FAILED(rc) ((rc) != 0)
#define R_SUCCEEDED(rc) ((rc) == 0)
#define serviceDispatchIn(service, command, input, ...) \
    fake_dispatch((service), (command), &(input), sizeof(input), (Params){__VA_ARGS__})

static const AccountUid *envGetUserIdStorage(void) { return context; }
static bool accountUidIsValid(const AccountUid *uid) { return uid->uid[0] || uid->uid[1]; }
static Result smGetService(Service *out, const char *name) {
    assert(!strcmp(name, "acc:u0"));
    ++sm_calls;
    if (deny_service) return 1;
    out->handle = 1;
    ++open_sessions;
    return 0;
}
static bool serviceIsActive(Service *service) { return service->handle != 0; }
static void serviceClose(Service *service) {
    if (!service->handle) return;
    assert(open_sessions);
    --open_sessions;
    service->handle = 0;
}
static Result fake_dispatch(Service *s, unsigned command, const void *input, size_t size, Params params) {
    assert(s->handle == 1);
    if (command == 140) {
        ++init_calls;
        assert(size == sizeof(u64) && params.in_send_pid && !params.out_num_objects);
        assert(!*(const u64 *)input);
        return deny_init;
    }
    assert(command == 5 && size == sizeof(AccountUid) && params.out_num_objects == 1);
    ++profile_calls;
    assert(!memcmp(context, input, sizeof(AccountUid)));
    if (deny_profile) return 1;
    if (!empty_profile) {
        params.out_objects->handle = 2;
        ++open_sessions;
    }
    return 0;
}

static uint64_t activity_uid[2];
void br_activity_select(uint64_t a,uint64_t b) { activity_uid[0]=a; activity_uid[1]=b; }
#include "preselected_host.inc"

int main(void) {
    const AccountUid zero = {0}, verified = {{0x12, 0x34}};
    nx2_preselected_set(1, 2);
    capture_preselected_user();
    assert(!nx2_preselected_has() && !sm_calls);
    context = &zero;
    capture_preselected_user();
    assert(!nx2_preselected_has() && !sm_calls);
    context = &verified;
    deny_service = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && sm_calls == 1 && !init_calls && !profile_calls && !open_sessions);
    deny_service = 0;
    deny_init = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && init_calls == 1 && !profile_calls && !open_sessions);
    deny_init = 0;
    deny_profile = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && profile_calls == 1 && !open_sessions);
    deny_profile = 0;
    empty_profile = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && profile_calls == 2 && !open_sessions);
    empty_profile = 0;
    capture_preselected_user();
    assert(nx2_preselected_has() && profile_calls == 3 && !open_sessions);
    assert(!memcmp(activity_uid,verified.uid,sizeof activity_uid));
    iz_requested_profile[0] = 9;
    iz_requested_profile[1] = 3;
    context = NULL;
    capture_preselected_user();
    assert(nx2_preselected_has() && profile_calls == 3 && !open_sessions);
    assert(activity_uid[0]==9 && activity_uid[1]==3);
    assert(!iz_requested_profile[0] && !iz_requested_profile[1]);
    capture_preselected_user();
    assert(!nx2_preselected_has() && profile_calls == 3);
    assert(!activity_uid[0] && !activity_uid[1]);
    uint64_t forwarded[2] = {9, 3};
    assert(!iz_cached_launch_profile(forwarded) && !forwarded[0] && !forwarded[1]);
    context = &verified;
    assert(iz_cached_launch_profile(forwarded));
    assert(forwarded[0] == verified.uid[0] && forwarded[1] == verified.uid[1] && !open_sessions);
    deny_profile = 1;
    assert(!iz_cached_launch_profile(forwarded) && !forwarded[0] && !forwarded[1] && !open_sessions);
    iz_game_startup_account = 0;
    iz_requested_profile[0] = 9;
    nx2_preselected_set(3, 5);
    capture_preselected_user();
    assert(!nx2_preselected_has() && !iz_requested_profile[0] && account_reads == 1 && account_closes == 1 && !account_open);
    account_read_failure = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && account_reads == 2 && account_closes == 2 && !account_open);
    account_failure = 1;
    capture_preselected_user();
    assert(!nx2_preselected_has() && account_reads == 2 && account_closes == 2 && !account_open);
    puts("Passed verified/absent profiles, self-selecting game, failed account/service/profile calls and closed sessions");
}
