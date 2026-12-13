// Exercise the real UI / worker handshake with a host system-applet stub.
#include <assert.h>
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include "user_state.inc"

typedef uint32_t Result;
#define R_SUCCEEDED(rc) ((rc)==0)
typedef struct { uint64_t uid[2]; } AccountUid;
typedef struct { struct { bool is_skip_enabled, show_skip_button; } settings; } PselUiSettings;
typedef struct { atomic_int user_state; uint64_t launch_uid[2]; uint32_t user_result; } LayeredWork;
typedef struct { LayeredWork layered_work; bool profile_picker_returned; } Browser;
static pthread_t ui;
static Browser menu;
static unsigned calls;
static enum { PselUiMode_UserSelector } mode;
static enum { CHOOSE, CANCEL, CREATE_FAILED, SHOW_FAILED, EXIT_MENU, NO_UI } scenario;
static void svcSleepThread(int64_t ns) {
    assert(ns > 0);
    if (scenario != NO_UI) usleep(1000);
}
static Result pselUiCreate(PselUiSettings *p, int value) {
    assert(pthread_equal(ui, pthread_self()) && value == (int)mode);
    p->settings.is_skip_enabled = p->settings.show_skip_button = true;
    return scenario == CREATE_FAILED ? 12 : 0;
}
static void pselUiSetSkipButtonEnabled(PselUiSettings *p, bool on) { p->settings.show_skip_button = on; }
static Result pselUiShow(PselUiSettings *p, AccountUid *out) {
    assert(pthread_equal(ui, pthread_self()) && !p->settings.is_skip_enabled && !p->settings.show_skip_button);
    assert(atomic_load(&menu.layered_work.user_state) == LFS_USER_OPEN);
    ++calls;
    if (scenario != CANCEL) *out = (AccountUid){{7,calls}};
    return scenario == SHOW_FAILED ? 13 : 0;
}
static bool accountUidIsValid(const AccountUid *u) { return u->uid[0] || u->uid[1]; }
#include "layered/launch_user.inc"
static void *launch(void *arg) {
    uint64_t uid[2] = {0};
    Result rc = layered_select_user(arg,uid);
    assert(rc == (scenario == CREATE_FAILED ? 12u : scenario == SHOW_FAILED ? 13u :
                  scenario >= EXIT_MENU ? UINT32_MAX : 0u));
    if (scenario == CHOOSE) assert(uid[0]==7 && uid[1]==calls);
    else assert(!uid[0] && !uid[1]);
    assert(layered_select_user(arg,uid) == UINT32_MAX);
    return NULL;
}
int main(void) {
    ui = pthread_self();
    for (int repeat=0; repeat<3; ++repeat) for (scenario=CHOOSE;scenario<=NO_UI;++scenario) {
        LayeredWork *w = &menu.layered_work;
        atomic_init(&w->user_state,LFS_USER_IDLE);
        menu.profile_picker_returned = false;
        const unsigned before = calls;
        pthread_t thread;
        assert(!layered_user_dialog(&menu) && !pthread_create(&thread,NULL,launch,&menu));
        if (scenario != NO_UI) {
            while (atomic_load(&w->user_state)==LFS_USER_IDLE) usleep(100);
            if (scenario == EXIT_MENU) atomic_store(&w->user_state,LFS_USER_CLOSED);
            else assert(layered_user_dialog(&menu));
        }
        assert(!pthread_join(thread,NULL) && !layered_user_dialog(&menu));
        assert(!w->launch_uid[0] && !w->launch_uid[1]);
        const bool shown = scenario < EXIT_MENU && scenario != CREATE_FAILED;
        assert(menu.profile_picker_returned == shown && calls == before + shown);
    }
}
