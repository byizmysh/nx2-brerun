#include "group.h"
#include <switch.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static bool directory(const char *path) {
    struct stat s;
    return !lstat(path, &s) && S_ISDIR(s.st_mode);
}
static bool ensure_folder(const char *path) {
    return !mkdir(path, 0777) || (errno == EEXIST && directory(path));
}
static bool memory_read(void *ctx, uint64_t offset, void *out, size_t count) {
    if (offset > 8 || count > 8 - offset) return false;
    memcpy(out, (const unsigned char *)ctx + offset, count);
    return true;
}
static PgResult load(const char *root, PgView **view, uint64_t *round, uint64_t *tokens) {
    *view = NULL;
    *round = *tokens = 0;
    PgResult rc = pg_open(root, view);
    if (rc != PG_OK || !pg_generation(*view)) return rc;
    uint64_t a, b;
    if (pg_count(*view) != 2 || !pg_file_size(*view, "progress/round.bin", &a) ||
        !pg_file_size(*view, "inventory/tokens.bin", &b) || a != 8 || b != 8 ||
        !pg_read(*view, "progress/round.bin", round, 8) ||
        !pg_read(*view, "inventory/tokens.bin", tokens, 8) || *round > UINT64_MAX / 3 ||
        *tokens != *round * 3)
        return PG_INVALID;
    return PG_OK;
}
static const char *profiles = "sdmc:/switch/brerun-profile-lab/profiles";
static bool ensure_root(const char *path) {
    return ensure_folder("sdmc:/switch") && ensure_folder("sdmc:/switch/brerun-profile-lab") &&
           ensure_folder(profiles) && ensure_folder(path);
}
int main(void) {
    consoleInit(NULL);
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    AccountUid ids[ACC_USER_LIST_SIZE] = {0};
    s32 count = 0;
    unsigned selected = 0;
    char names[ACC_USER_LIST_SIZE][64] = {0};
    bool account = R_SUCCEEDED(accountInitialize(AccountServiceType_Application));
    if (account && R_SUCCEEDED(accountListAllUsers(ids, ACC_USER_LIST_SIZE, &count))) {
        if (count > ACC_USER_LIST_SIZE) count = ACC_USER_LIST_SIZE;
        for (int i = 0; i < count; ++i) {
            AccountProfile p;
            AccountProfileBase base;
            if (R_SUCCEEDED(accountGetProfile(&p, ids[i]))) {
                if (R_SUCCEEDED(accountProfileGet(&p, NULL, &base)))
                    snprintf(names[i], sizeof names[i], "%.*s", (int)sizeof base.nickname, base.nickname);
                accountProfileClose(&p);
            }
            if (!names[i][0]) snprintf(names[i], sizeof names[i], "Profile %d", i + 1);
        }
    } else
        count = 0;
    char root[256] = "";
    PgView *view = NULL;
    const char *status = "";
    uint64_t round = 0, tokens = 0;
    bool refresh = true, draw = true;
    PgResult loaded = PG_OK;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 keys = padGetButtonsDown(&pad);
        if (keys & HidNpadButton_Plus) break;
        if (count > 0) {
            if (keys & (HidNpadButton_Left | HidNpadButton_Right)) {
                selected = (selected + count + ((keys & HidNpadButton_Left) ? -1 : 1)) % count;
                status = "";
                refresh = true;
            }
            if (refresh || (keys & HidNpadButton_Y)) {
                pg_close(view);
                view = NULL;
                round = tokens = 0;
                snprintf(root, sizeof root, "%s/%016llx%016llx", profiles,
                         (unsigned long long)ids[selected].uid[1], (unsigned long long)ids[selected].uid[0]);
                struct stat st;
                loaded = lstat(root, &st) && errno == ENOENT ? PG_OK : load(root, &view, &round, &tokens);
                if (loaded != PG_OK) status = pg_result(loaded);
                refresh = false;
                draw = true;
            }
            if (keys & HidNpadButton_A) {
                if (!view && loaded == PG_OK && ensure_root(root))
                    loaded = load(root, &view, &round, &tokens);
                if (loaded != PG_OK || !view || round >= UINT64_MAX / 3)
                    status = pg_result(loaded == PG_OK ? PG_IO : loaded);
                else {
                    uint64_t next = round + 1, awarded = next * 3;
                    PgFile files[] = {{"progress/round.bin", 8, &next, memory_read},
                                      {"inventory/tokens.bin", 8, &awarded, memory_read}};
                    const PgResult written = pg_commit(view, files, 2);
                    status = pg_result(written);
                    pg_close(view);
                    view = NULL;
                    if (written == PG_OK && pg_compact_offline(root) != PG_OK)
                        status = "Group saved. Use X to retry cleanup.";
                    refresh = true;
                }
                draw = true;
            } else if ((keys & HidNpadButton_X) && directory(root)) {
                pg_close(view);
                view = NULL;
                PgResult rc = pg_compact_offline(root);
                status = rc == PG_OK ? "Kept the two newest intact groups." : pg_result(rc);
                refresh = true;
            }
        }
        if (draw) {
            consoleClear();
            printf("BreRun Profile Lab  |  experimental\n\n");
            if (count <= 0)
                printf("No account profiles available.\n");
            else {
                printf("Profile  %s\n", names[selected]);
                printf("Generation  %llu%s\nRound  %llu     Tokens  %llu\n\n",
                       (unsigned long long)pg_generation(view),
                       pg_recovered_previous(view) ? " (previous intact copy)" : "",
                       (unsigned long long)round, (unsigned long long)tokens);
                printf("A writes the next round and its three tokens together.\nLeft / Right selects the "
                       "profile. Y reopens its files.\n");
                printf("X reclaims abandoned writes and older lab generations.\n\n%s\n\n%s\n", root, status);
            }
            printf("\n+ Exit\n");
            draw = false;
        }
        consoleUpdate(NULL);
    }
    pg_close(view);
    if (account) accountExit();
    consoleExit(NULL);
    return 0;
}
