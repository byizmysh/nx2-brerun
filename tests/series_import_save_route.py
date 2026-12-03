"""Exercise the production direct-save import dialog with both-layout slot guards."""
from pathlib import Path
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / "src/layered/session.c").read_text()
handler = source[source.index("void iz_layered_import("):]

runner = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int Result;
typedef int s32;
typedef struct { uint64_t uid[2]; } AccountUid;
enum { AccountServiceType_Application, IZ_HISTORY_ROOTS=6, IZ_HISTORY_PATH=512 };
enum { IZ_SLOT_UNAVAILABLE, IZ_SLOT_NEW, IZ_SLOT_PRESENT };
typedef int IzLayeredSlotPath;
enum { IZ_SAVE_BACKUP_DONE, IZ_SAVE_BACKUP_EMPTY, IZ_SAVE_BACKUP_ERROR,
       IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED, IZ_SAVE_BACKUP_INVALID_SNAPSHOT };
typedef int IzSaveBackupResult;
#define R_SUCCEEDED(v) ((v) == 0)
#define R_FAILED(v) ((v) != 0)
typedef struct {
    char data[256], message[640];
    uint64_t id;
    bool nsz;
    struct { bool sdsaves, self; } preview;
    struct { unsigned slot, self_slot; } settings;
} IzLayeredSession;

static const char *selected_root = "sdmc:/switch/nx2-brerun/nup-0400000000010000";
static const char *save_folder_error = "The selected save folder is unavailable.";
static unsigned free_mask = 1u << 1, alternate_free_mask = 1u << 1;
static bool wrong_root, pending_import, vanish_at_confirm;
static int slot_state = IZ_SLOT_NEW, alternate_slot_state = IZ_SLOT_NEW;
static int import_result = IZ_SAVE_BACKUP_DONE, confirm_result = IZ_SAVE_BACKUP_DONE;
static unsigned imports, confirmations, previews, pending_checks, account_reads, alternate_checks;
static unsigned iz_layered_effective_slot(const IzLayeredSession *l) { return l->settings.slot; }
static bool iz_game_save_path(const char *self, uint64_t title, char *out, size_t capacity) {
    (void)self; (void)title;
    return snprintf(out, capacity, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save") < (int)capacity;
}
static int iz_layered_slot_path(const char *data, unsigned slot, char *out, size_t capacity) {
    snprintf(out, capacity, "%s/save-lfs-%u", data, slot);
    return !strcmp(data, selected_root) ? slot_state : alternate_slot_state;
}
static bool iz_save_history_roots(const char *self, uint64_t title, bool switch1,
                                  char roots[IZ_HISTORY_ROOTS][IZ_HISTORY_PATH], size_t *count) {
    (void)self; (void)title; (void)switch1;
    snprintf(roots[0], IZ_HISTORY_PATH, "%s", wrong_root ? "sdmc:/other" : selected_root);
    snprintf(roots[1], IZ_HISTORY_PATH, "sdmc:/iz2s/modules/nx2-brerun/nup-0400000000010000");
    *count = 2;
    return true;
}
static bool iz_save_free_slots(const char roots[][IZ_HISTORY_PATH], size_t count, unsigned *available) {
    assert((count == 2 && !strcmp(roots[0], selected_root) &&
            !strcmp(roots[1], "sdmc:/iz2s/modules/nx2-brerun/nup-0400000000010000")) ||
           (count == 1 && !strcmp(roots[0], "sdmc:/iz2s/modules/nx2-brerun/nup-0400000000010000")));
    if (count == 1) ++alternate_checks;
    *available = count == 1 ? alternate_free_mask : free_mask;
    return true;
}
static Result accountInitialize(int service) { assert(service == AccountServiceType_Application); return 0; }
static Result accountListAllUsers(AccountUid *users, int maximum, s32 *count) {
    assert(maximum == 8);
    ++account_reads;
    users[0] = (AccountUid){{1, 2}};
    users[1] = (AccountUid){{3, 4}};
    *count = 2;
    return 0;
}
static void accountExit(void) {}
static bool iz_import_save_pending(const char *source, const char *slot) {
    assert(!strcmp(source, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save"));
    assert(!strcmp(slot, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save-lfs-1"));
    ++pending_checks;
    return pending_import;
}
static IzSaveBackupResult iz_import_save_slot(const char *source, const char *slot,
                                              const char (*users)[33], size_t count) {
    assert(!strcmp(source, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save"));
    assert(!strcmp(slot, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save-lfs-1"));
    assert(count == 2 && !strcmp(users[0], "00000000000000020000000000000001"));
    assert(!strcmp(users[1], "00000000000000040000000000000003"));
    ++imports;
    return import_result;
}
static IzSaveBackupResult iz_confirm_import_save(const char *source, const char *slot,
                                                 const char (*users)[33], size_t count) {
    assert(!strcmp(source, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save"));
    assert(!strcmp(slot, "sdmc:/switch/nx2-brerun/nup-0400000000010000/save-lfs-1"));
    assert(count == 2 && !strcmp(users[0], "00000000000000020000000000000001"));
    assert(!strcmp(users[1], "00000000000000040000000000000003"));
    ++confirmations;
    if (vanish_at_confirm) {
        slot_state = IZ_SLOT_NEW; // The card changed after the initial occupied check.
        return IZ_SAVE_BACKUP_ERROR;
    }
    return confirm_result;
}
static void iz_layered_preview(IzLayeredSession *l) { (void)l; ++previews; }
''' + handler + r'''
int main(void) {
    IzLayeredSession l = {.id=UINT64_C(0x0400000000010000), .settings={.slot=1}};
    strcpy(l.data, selected_root);
    iz_layered_import(&l, "sdmc:/switch/nx2-brerun/nx2-brerun.nro");
    assert(imports == 1 && previews == 1 && strstr(l.message, "copied"));

    free_mask = 0; // The other installation has a slot or history there.
    iz_layered_import(&l, "self");
    assert(imports == 1 && strstr(l.message, "already exists"));

    free_mask = 1u << 1; wrong_root = true;
    iz_layered_import(&l, "self");
    assert(imports == 1 && strstr(l.message, "both installations"));

    wrong_root = false; slot_state = IZ_SLOT_PRESENT;
    iz_layered_import(&l, "self");
    assert(imports == 1 && strstr(l.message, "already exists"));

    slot_state = IZ_SLOT_NEW; import_result = IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    iz_layered_import(&l, "self");
    assert(imports == 2 && previews == 2 && strstr(l.message, "could not confirm"));

    // The slot published on the previous call is visible, but still carries
    // its owned import receipt. A retry invokes confirmation for that exact
    // slot and current local AccountUid set; the fresh-copy API is not called.
    slot_state = IZ_SLOT_PRESENT; free_mask = 0; pending_import = true;
    unsigned reads_before = account_reads;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 1 && previews == 3 && account_reads == reads_before + 1);
    assert(strstr(l.message, "Card write confirmed for the imported save."));

    confirm_result = IZ_SAVE_BACKUP_PUBLISHED_UNCONFIRMED;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 2 && previews == 4 && strstr(l.message, "could not confirm"));

    // An occupied slot without the exact pending receipt remains unavailable.
    pending_import = false;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 2 && strstr(l.message, "already exists"));

    // An occupied slot or backup in the other layout also blocks confirmation.
    pending_import = true; alternate_free_mask = 0;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 2 && strstr(l.message, "already exists"));
    alternate_free_mask = 1u << 1;

    // A changed canonical root cannot authorize a retry into an occupied slot.
    wrong_root = true;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 2 && strstr(l.message, "both installations"));

    wrong_root = false;
    confirm_result = IZ_SAVE_BACKUP_ERROR;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 3 && previews == 4 &&
           strstr(l.message, "Could not verify the imported save in this slot."));
    vanish_at_confirm = true;
    iz_layered_import(&l, "self");
    assert(imports == 2 && confirmations == 4 && previews == 4 &&
           strstr(l.message, "Could not verify the imported save in this slot."));
    free_mask = 1u << 1; import_result = IZ_SAVE_BACKUP_ERROR;
    iz_layered_import(&l, "self");
    assert(imports == 3 && confirmations == 4 && previews == 4 &&
           strstr(l.message, "could not be copied"));
    assert(pending_checks >= 5 && alternate_checks >= 3);
    puts("Direct save import: both-layout guards, pending confirmation and local user recheck passed");
}
'''

with tempfile.TemporaryDirectory(prefix="brerun-import-route-") as temp:
    src = Path(temp) / "route.c"
    exe = Path(temp) / "route"
    src.write_text(runner)
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Werror", str(src), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
