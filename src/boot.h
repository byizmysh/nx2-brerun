#ifndef IZ_NUP_BOOT_H
#define IZ_NUP_BOOT_H

#include <stdbool.h>
#include <stdint.h>

#include "game_memory.h"
#include "nup_check.h"
#include "game_account.h"
#include "memory_learning.h"
#include "launch_error.h"
#include "virtual_romfs.h"

typedef enum { IZ_HOST_UNKNOWN, IZ_HOST_SWITCH1, IZ_HOST_SWITCH2 } IzHostPlatform;

static inline IzHostPlatform iz_program_platform(uint64_t program_id) {
    /* System programs and applets use IDs below the game range. */
    if ((program_id & UINT64_C(0x00ffffffffffffff)) < UINT64_C(0x10000)) return IZ_HOST_UNKNOWN;
    switch (program_id >> 56) {
        case 0x01: return IZ_HOST_SWITCH1;
        case 0x04: return IZ_HOST_SWITCH2;
        default: return IZ_HOST_UNKNOWN;
    }
}

#define IZ_SWITCH2_HOST_INSTRUCTIONS "Open IZ2S or Homebrew Menu from a game running in Switch 2 mode."

extern char iz_game_name[], iz_home[], iz_dir[], iz_save_dir[];
extern char iz_content_home[512];
extern IzGameMemory iz_memory;
extern unsigned iz_direct_reported_mib;
extern uint64_t iz_requested_profile[2];
extern uint64_t iz_game_language_override;
extern uint64_t iz_game_title_id;
extern uint8_t iz_rom_program_index;
extern char iz_game_display_version[NUP_DISPLAY_VERSION_SIZE], iz_game_update_label[16], iz_game_code_mods[];
extern int iz_game_language_index;
extern bool iz_game_nvn_native;
extern bool iz_direct_boost, iz_direct_unlock;
extern unsigned iz_game_hud_mode;
extern unsigned iz_hud_keys, iz_hud_initial_cap, iz_hud_dynamic, iz_hud_target, iz_hud_display_mode;
extern bool iz_hud_no_memory, iz_hud_menu, iz_hud_sidebar, iz_hud_visible;
extern void *iz_hud_storage, *iz_hud_blend;
extern unsigned iz_hud_display_w, iz_hud_display_h;
const char *iz_path(const char *);
uint64_t iz_rom_size(unsigned image);
bool iz_rom_read(unsigned image, uint64_t offset, void *, uint64_t);
unsigned iz_rom_addon_count(void);
unsigned iz_rom_addon_index(unsigned addon);
bool iz_rom_addons_disabled(void);
bool iz_probe_nup(const char *, NupPreview *);
bool iz_probe_nup_parts(const char *, NupPreview *, unsigned *parts);
bool iz_read_nup_cover(const char *, uint64_t, void *, size_t);
uint64_t iz_probe_exefs_title(const char *folder);
bool iz_probe_loose(const char *, uint64_t *, uint64_t *);
bool iz_check_game_image(const char *path, bool loose, uint64_t expected_title, BrImageCheck *report, const char **error);
bool iz_delete_game_image(const char *, bool loose, uint64_t size, uint64_t title, unsigned *removed);
bool iz_delete_switch_archive(const char *, uint64_t size, bool incomplete, unsigned *removed);
bool iz_decode_path(const char *, char *, unsigned);
bool iz_queue_game(const char *, const char *, uint64_t, const uint64_t profile[2], IzLaunchError *);
bool iz_confirm_launch_profile(const uint64_t profile[2]);
bool iz_cached_launch_profile(uint64_t profile[2]);
bool iz_switch1_source(const char *path);
bool iz_switch1_import_member(const char *path, uint64_t member, char folder[512], uint64_t *title, unsigned char *flags);
bool iz_switch1_import_flags(const char *path, char folder[512], uint64_t *title, unsigned char *flags);
bool iz_switch1_import(const char *path, char folder[512], uint64_t *title);
bool iz_queue_switch1(const char *self, const char *path, IzLaunchError *);
unsigned iz_loader_room_mib(void);
void iz_restore_host_heap(void);
int iz_browser(const char *, const IzLaunchError *, const char *shortcut_id);

#endif
