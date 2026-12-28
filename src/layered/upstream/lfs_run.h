// SPDX-License-Identifier: GPL-2.0-or-later

// A game started by the console itself in place of a title installed on it, through kaiHEN's LayeredFS: what the menu asks of
// it (lfs_run.c, on the console only). The game's code and files are moved into sdmc:/kaihen/contents/<the title's folder>/,
// the system asked to start the title. The embedded save module can serve account saves on SD. The next start of the menu
// restores staged files and any legacy save swap.
// The way it is done is nx2-layered's (lfs_core.h, lfs_donor.h, shared with it; its layered/launcher.c), with the game's
// folders given when it starts rather than built in.
#pragma once

#include "../../external_source.h"
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// What kaiHEN says of its LayeredFS.
#define IZ_PATH_CONFIRMATION_LOST "External paths confirmation expired. Retry with standard paths or confirm the active host."
typedef struct { uint64_t pid; int protocol; } IzPathHost;
typedef struct {
    int answered;      // kaiHEN answered at all (the menu runs under it)
    int protocol;      // its protocol's version; LayeredFS came with 13 (kaiHEN 20261128)
    int phase;         // HenLayeredFsPhase (-1: not asked: a kaiHEN without it)
    int usable;        // games can be started through it now
    uint64_t ready_host_pid;  // Public HEN process ID when both status results indicate success.
    int confirmed_paths;  // user confirmed the active host reads nx2.ini for this BreRun session
    char why[240];     // when not usable: why, in words
} LfsSupport;
void lfs_support(LfsSupport* out);
static inline IzPathHost iz_path_host(const LfsSupport *live) {
    return live->answered && live->usable && live->protocol > 0 && live->ready_host_pid ?
        (IzPathHost){live->ready_host_pid, live->protocol} : (IzPathHost){0, 0};
}
static inline int iz_path_same_host(IzPathHost a, IzPathHost b) {
    return a.pid && a.pid == b.pid && a.protocol == b.protocol;
}
/* Returning to a formerly seen PID cannot restore an invalidated grant. */
static inline LfsSupport iz_path_observe(IzPathHost *grant) {
    LfsSupport live;
    lfs_support(&live);
    live.confirmed_paths = grant && iz_path_same_host(*grant, iz_path_host(&live));
    if (!live.confirmed_paths && grant) *grant = (IzPathHost){0, 0};
    return live;
}
void lfs_hooks(void *context, void (*said)(void *, const char *), void (*copied)(void *, const char *));

typedef enum { LFS_HANDOFF_READY, LFS_HANDOFF_DECLINED } LfsHandoffEvent;
typedef void (*LfsHandoffObserver)(void *context, LfsHandoffEvent event);
typedef uint32_t (*LfsUserSelector)(void *context, uint64_t uid[2]);

// A Switch 1 archive can carry Edition metadata. Keep its original route.
static inline int lfs_native_switch2(uint64_t title, int kind) {
    return (title >> 56) == 4 && (kind == 2 || kind == 3);
}

/// A game to start.
typedef struct {
    LfsHandoffObserver handoff;
    void *handoff_context;
    LfsUserSelector select_user;
    int require_user;         // Guest route only. Donor policy is diagnostic information.
    int prefer_running;       // Resolve a compatible active host in the preview only.
    const char* home;       // the game's own folder: exefs/ (or exefs.nsp) and romfs.bin (or romfs/), as the C library takes it
    uint64_t content_bytes; // RomFS size observed when the game was selected; rechecked after recovery at launch
    unsigned content_parts; // Number of split RomFS files observed with that size
    int standard_whole;     // active host reports a known standard whole-image protocol
    int confirmed_paths;    // enable external RomFS paths only for an explicitly confirmed host
    IzPathHost *paths_grant; // transient launcher consent, checked before publishing external paths
    const IzExternalGame *external; // Selected read-only source owned by the session.
    const char *external_endpoint;  // Pinned PC endpoint; NULL for USB.
    const char* romfs_source; // a whole RomFS in a verified Switch import, or NULL to use home
    const char* data;       // Per-game data folder for the active installation
    const char* saves;      // the folder of its saves on the card, one folder per user in it
    const struct IzAddonCatalog *addons; // Verified local DLC, borrowed during launch
    int overlay32;          // optional ARMv7 display module, independent of the save route
    int standin;            // use the embedded save module for the session
    int sdsaves;            // direct account saves requested when the module is active
    uint64_t fallback_donor; // permission for this attempt to use this donor's system saves
    int skip_user_mods;    // one launcher request, independent of donor and save routing
    const char* mods;       // a folder of files laid over the game's (moved in as romfs/), or NULL
    const char* name;       // as shown
    uint64_t title;         // the game's title id
    uint64_t attempt;       // shared with the preparation and resize logs
    uint64_t recovery_nonce; // unique for each actual launch, including retries in the same session
    int kind;               // 1 a compatibility-mode game, 2 a native game, 3 an enhanced edition, 4 a 32-bit compatibility-mode
                            // game (lfs_donor.h)
    int aspace;             // a 32-bit game's address space (its main.npdm's flags, bits 1-3); -1 not known
    uint64_t save, journal; // the size of a user's save, and of its journal, the game asks for (0 0: not known)
    int mode;               // 0 automatic, 1 the title the homebrew menu was opened over, 2 at random, 3 the title in `chosen`
    uint64_t chosen;
    int self;               // it may run in place of its own installed copy
    int require_known_bits; // Require a verified matching 32-bit process layout for installed Switch archive donors.
    int bits_ok;            // the user accepted a donor whose 32-bit compatibility could not be verified
    int native_resources;    // Reported active host supports loose same-policy resource descriptors.
    unsigned gpu_mib;         // Exact per-game graphics allowance in MiB, or zero for automatic.
    IzPathHost launch_host;   // Ready HEN process and protocol observed for this launch.
    int whole;              // Serve the full RomFS image, using romfs.replace and the legacy romfs.whole marker.
    const char* self_saves; // when it runs in place of itself (its installed copy): a slot's folder swapped in as with any other
                            // title; NULL: the console's own saves, as they are (nothing swapped)
    uint64_t card_save;     // the game's saves on the card, the largest user's of any slot (bytes; 0: none): what its save size is
                            // taken from when nothing else tells it
    int ngc;                // the name filter's stand-in (the game folder's ngc-sdk.nso, nx2-layered's) put in as its sdk
    uint64_t language;      // Guest language for this session. Zero leaves the SDK unchanged.
    int require_language;   // Switch 2: report staging failures before requesting launch.
    int svc_ok;             // the user was told the title doesn't allow services the game uses, and goes on
} LfsGame;

// Use one host observation per check; stale capability data must not enable an override.
static inline int iz_gpu_override_available(const LfsSupport *host) {
    return host->protocol == 14 && iz_path_host(host).pid != 0;
}

enum { LFS_FAMILY_UNKNOWN, LFS_FAMILY_NATIVE, LFS_FAMILY_EDITION, LFS_FAMILY_SWITCH1 };
enum { LFS_DONOR_OK, LFS_DONOR_PLATFORM, LFS_DONOR_SELF, LFS_DONOR_MISSING,
       LFS_DONOR_NO_RECORD, LFS_DONOR_REJECTED, LFS_DONOR_EDITION_UNKNOWN, LFS_DONOR_SAME_PROGRAM };
// The installed donor's control data describes its startup policy. It does
// not report whether Horizon displayed a picker or supplied a user.
typedef struct {
    uint8_t read, mode, options, switch_lock, recommended;
    uint8_t family, current, blocked, low_memory, logo;
} LfsStartupUser;

// Zero must remain unknown for incomplete control data and old reports.
enum { BR_LOGO_UNKNOWN, BR_LOGO_AUTO, BR_LOGO_MANUAL };
static inline unsigned br_logo_policy(unsigned value) {
    return value == 0 ? BR_LOGO_AUTO : value == 1 ? BR_LOGO_MANUAL : BR_LOGO_UNKNOWN;
}
static inline const char *br_logo_name(unsigned mode) {
    return mode == BR_LOGO_AUTO ? "automatic" : mode == BR_LOGO_MANUAL ? "manual" : "unknown";
}
static inline int br_logo_risk(unsigned game, unsigned donor) {
    return game == BR_LOGO_AUTO && donor == BR_LOGO_MANUAL;
}
static inline int br_donor_logo_risk(unsigned game, LfsStartupUser donor) {
    return donor.read && !donor.blocked && br_logo_risk(game, donor.logo);
}
#define BR_LOGO_TIP "If the startup logo stays on screen, try a donor with automatic logo handling."

static inline const char *lfs_family_name(unsigned family) {
    switch (family) {
        case LFS_FAMILY_NATIVE: return "Switch 2";
        case LFS_FAMILY_EDITION: return "Switch 2 Edition";
        case LFS_FAMILY_SWITCH1: return "Switch 1";
        default: return "Unknown type";
    }
}

static inline const char *lfs_donor_reason(unsigned blocked, int kind) {
    switch (blocked) {
        case LFS_DONOR_PLATFORM: return kind == 2 ? "Switch 2 donor required" : "Incompatible donor type";
        case LFS_DONOR_SAME_PROGRAM: return "Same program as the selected game";
        case LFS_DONOR_SELF: return "Installed copy disabled";
        case LFS_DONOR_MISSING: return "Insert card or download";
        case LFS_DONOR_NO_RECORD: return "No matching HOME record";
        case LFS_DONOR_REJECTED: return "Failed last check";
        case LFS_DONOR_EDITION_UNKNOWN: return "Edition not verified";
        default: return "";
    }
}

static inline const char *lfs_startup_user_label(LfsStartupUser policy) {
    if (policy.read) switch (policy.mode) {
        case 0: return "No startup user required";
        case 1: return "User required";
        case 2: return "Linked user required";
    }
    return "Startup user unknown";
}

/// What a start would do, told before it: the title it would run in place of and how its save compares. Nothing is moved.
typedef struct {
    uint64_t donor;          // 0: none (`why`)
    LfsStartupUser startup_user;
    unsigned game_logo;
    int user_selected;        // This attempt only. Never persist the account ID.
    char name[256];
    int self;                // the game itself (its installed copy)
    int random;              // taken at random: another may be taken at the start
    int card_out;            // its game card isn't in
    uint64_t return_donor;   // Unrecorded game content awaiting a user-selected destination.
    int choose_again;        // the saved donor can no longer be used
    int native_memory_small; // the selected donor reports less stack or system memory than requested
    uint32_t requested_srs, requested_stack; // guest requirements for the donor list
    int bits_unknown;        // a 32-bit game, and whether the title is 32-bit can't be read
    int bits;                // the title's: 32, 64, or 0 not read (through kaiHEN's fsp-ldr)
    char services[400];      // the services the game uses that the title doesn't allow ("a, b"); empty: none, or not known
    int content_changed;     // prepared files failed the final launch check
    int donor_memory_error;  // the memory check failed after selecting the donor
    int small;               // 1: check against a known size; 2: check against the fallback size
    int save_known;          // the donor's allocation was read successfully
    int standin;             // module usable for this launch
    int sdsaves;             // account saves go directly to the chosen SD slot; donor save allocation is irrelevant
    int note;                // how the game's save size is known: 0 its control data, 1 its saves on the card, 2 not at all
    uint64_t save, journal;  // the title's save (0 0: none yet)
    uint64_t need, need_journal;  // target data and journal sizes
    uint64_t pinned_launch_nonce; // nonzero after this launch reselects its pinned donor
    char why[300];
    char save_reason[300];    // why a requested direct SD route is unavailable
} LfsPreview;
static inline int lfs_needs_save_choice(int requested, const LfsPreview *preview, uint64_t allowed_donor) {
    return requested && preview->donor && !preview->self && !preview->sdsaves && allowed_donor != preview->donor;
}
/// 0, or -1 with `why`. A save found small (or of unknown size) can then be enlarged with lfs_enlarge.
int lfs_preview(const LfsGame* g, LfsPreview* out);

/// Starts a game. 0: the system is starting the title: the menu is to end now, at once (svcExitProcess). 1: set up, and the
/// title can't be started from here (its game card isn't in): `msg` says what to do. 2: not started: the title's save is
/// too small or could not be verified (`preview` receives the actual donor and target sizes). 3: a 32-bit game, and the title's kind
/// can't be read (`msg`; with `bits_ok`, it is started all the same). 4: the title doesn't allow services the game uses (`msg`;
/// with `svc_ok`, it is started all the same). 6: a requested SD route changed; the player must choose.
/// -1: nothing done, `msg` says why.
/// 7: canceled at the user picker, donor restored.
int lfs_launch(const LfsGame* g, LfsPreview *preview, char* msg, size_t size);

/// The save of each user of the title the last start found too small (2 above), made as large as the game asks, each copied
/// to the card first. It can't be undone: asked first, in red. 0: done; -1: not all, `msg` says what.
int lfs_enlarge(const LfsPreview *preview, const char *data, char* msg, size_t size);

/// What an earlier start moved, put back (BreRun and nx2-layered). 0: done, or there was nothing; -1: not all
/// could be: `msg` says what. Its log is layered-restore.txt beside the installed NRO.
int lfs_put_back(char* msg, size_t size);
/// Whether a start's moves are still in place (the menu then puts them back before anything else).
int lfs_in_place(void);
/// Fresh read-only check for the launcher that must finish recovery first.
const char *lfs_external_recovery_notice(void);
bool lfs_recovery_details(char *out, size_t capacity);
int lfs_return_files(uint64_t donor, const char *home, int create, char *message, size_t size);
int lfs_language_pending(void);

// For listing only. Never pass this value to a preview or a launch.
enum { LFS_SWITCH1_CANDIDATES = -1 };
/// With a Switch 2 preview, return the ranked HOME list including disabled
/// rows. Otherwise return filtered donors. At most max titles, -1 on failure.
int lfs_titles(int kind, int aspace, uint64_t game, int self, int available_only, int require_known_bits, uint64_t excluded,
               uint64_t* ids, char (*names)[80], LfsStartupUser *users, int max, const LfsPreview *preview);
int lfs_menu_titles(int kind, int aspace, uint64_t game, int self, int available_only, int require_known_bits, uint64_t excluded,
               uint64_t* ids, char (*names)[80], LfsStartupUser *users, int max, const LfsPreview *preview);
int lfs_donor_available(uint64_t id);
/// Live Program ID. An Edition can have a separate 01 HOME record.
uint64_t lfs_host_title(void);

#ifdef __cplusplus
}
#endif
