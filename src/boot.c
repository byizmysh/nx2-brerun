#include <switch.h>
#include <malloc.h>
#include "direct_hud.h"
#include "direct_ips.h"
#include <dirent.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "boot.h"
#include "save_dav.h"
#include "direct_room.h"
#include "loader_memory.h"
#include "layered/patch_catalog.h"
#include "shortcut_catalog.h"
#include "layered/upstream/lfs_run.h"
#include "layered/split_romfs.h"
#include "library_cache.h"
#include "nso.h"
#include "nup_parts.h"
#include "nup_check.h"
#include "rom_io.h"
#include "launch_language.h"
#include "direct_power.h"
#include "switch_archive.h"
#include "virtual_romfs.h"
#include "usb_import.h"
#include "usb_source.h"
#include "external_pc.h"
#include "mod_ftp.h"

static const char *const module_names[] = {
    "main", "subsdk0", "subsdk1", "subsdk2", "subsdk3", "subsdk4", "subsdk5",
    "subsdk6", "subsdk7", "subsdk8", "subsdk9", "sdk"
};

Nx2Module nx2_modules[IZ_WHOLE_CAPACITY];
Nx2Image nx2_images[IZ_WHOLE_CAPACITY];
unsigned nx2_module_count;
int nx2_whole;
IzGameMemory iz_memory;
unsigned iz_direct_reported_mib;
uint64_t iz_requested_profile[2];
uint64_t iz_game_language_override;
uint64_t iz_game_title_id;
uint8_t iz_rom_program_index;
char iz_game_display_version[NUP_DISPLAY_VERSION_SIZE], iz_game_update_label[16];
char iz_game_code_mods[FS_MAX_PATH];
int iz_game_language_index = -1;
bool iz_game_nvn_native;
bool iz_direct_boost, iz_direct_unlock;
unsigned iz_game_hud_mode;
unsigned iz_hud_keys, iz_hud_initial_cap, iz_hud_dynamic, iz_hud_target, iz_hud_display_mode;
bool iz_hud_no_memory, iz_hud_menu, iz_hud_sidebar, iz_hud_visible;
void *iz_hud_storage, *iz_hud_blend;
unsigned iz_hud_display_w, iz_hud_display_h;

char iz_game_name[sizeof("nup-0000000000000000")];
/* Reserve room for the SD prefix and runtime filenames appended to the folder. */
char iz_home[FS_MAX_PATH - 64];
char iz_dir[FS_MAX_PATH];
char iz_save_dir[FS_MAX_PATH];
char iz_content_home[512];

#include "direct_crash_paths.h"

static BrPowerState br_power;
static void br_publish_limit(void) {
    unsigned cap=br_power_cap(&br_power);
    unsigned choice=cap==120 ? 5 : cap==60 ? 3 : cap==40 ? 2 : cap==30 ? 1 : iz_hud_initial_cap;
    // Zero means no policy. Encode the no-limit choice explicitly.
    __atomic_store_n(&iz_hud_target,iz_hud_dynamic ? choice+1 : 0,__ATOMIC_RELEASE);
}
bool br_power_poll(uint64_t ms) {
    if (iz_game_nvn_native || !iz_game_hud_mode ||
        !br_power_update(&br_power,__atomic_load_n(&iz_hud_display_mode,__ATOMIC_ACQUIRE),ms)) return false;
    br_publish_limit();
    return true;
}
static uint64_t br_program_revision, br_module_peak;
#ifdef BR_HEAP_METRICS
BrLoaderHeap br_loader_heap;
static bool br_auto_room, br_fitted_room, br_heap_live;
static uint64_t br_biggest_copy;

// The existing checkpoint writer samples the live allocator once at a save
// point, after normal startup. Never inspect the allocator in a fault path.
void br_loader_checkpoint(BrRun *r, int terminal) {
    if (!br_auto_room || !iz_room_representative(r) || !iz_map_allows_trim()) return;
    if (!terminal) {
        const unsigned before = br_loader_heap.samples;
        br_loader_sample();
        if (br_loader_heap.samples == before) return;
    }
    if (terminal && !br_heap_live) return;
    if (br_loader_heap.samples >= 5 && br_biggest_copy <= ((uint64_t)(IZ_EXEFS_MIN_MIB - IZ_ROOM_STEP) << 20))
        r->room_hint = iz_measured_hint(r, br_loader_heap.least_free, iz_loader_room_mib(), br_fitted_room);
    if (!br_heap_live) {
        nx2_log("[loader] in play: minimum free %u KiB, largest module copy %u KiB, overhead %u MiB, next credit %u MiB\n",
                br_loader_heap.least_free >> 10, (br_biggest_copy + 1023) >> 10,
                (uint64_t)(IZ_ROOM_OVERHEAD_MIB - (br_fitted_room ? IZ_ROOM_STEP : 0)),
                (uint64_t)((r->room_hint & 0xffff0000u) == IZ_ROOM_FIT ? IZ_ROOM_STEP : 0));
        br_heap_live = true;
    }
}
#endif
const char *br_run_config(BrRun *r) {
    static char data[FS_MAX_PATH];
    r->title=iz_game_title_id;
    r->revision=br_program_revision;
    r->room_hint=iz_room_hint(br_module_peak);
    br_power_report(&br_power,r);
    if (iz_game_nvn_native) r->display=iz_hud_display_mode;
    snprintf(data,sizeof data,"sdmc:%s",iz_home);
    return data;
}

static const char *const known_paths[] = {
    ".unsupported-library-path", IZ_CRASH_PENDING, IZ_CRASH_RETIRED, IZ_CRASH_WRITING,
    "astc", "bounce", "control", IZ_CRASH_CURRENT, IZ_CRASH_PREVIOUS, "debug", "erpt",
    "farthunks", "font.ttf", "hold", "ipcbytes", "ipclog", "log.prev.hold", "log.prev.hold.owner", "log.prev.txt",
    "log.txt", "native", "netwatch", "nfptry", "nogpu", "noplt",
    "nowatch", "nvnlock", "onecore", "ownapplet", "pactest", "pause", "peek", "pin",
    "refuse", "reports", "reports/list.bin", "rocount", "running",
    "said", "settings.cfg", "shaders.bin", "shaders.spv", "silentaudio",
    "skip", "slow", "stackwatch", "stderr.txt", "told", "trace", "traceat", "tracebt",
    "tracein", "try", "vulkan", "vam", "hooks.off"
};
static char paths[sizeof(known_paths) / sizeof(*known_paths)][FS_MAX_PATH];
static Nup container;
typedef struct {
    NupParts parts;
    FsFile files[NUP_PART_LIMIT];
    bool directory_image;
} SdNup;
static SdNup input;
static IzExternalSource external_input;
static IzUsbDumpReader *external_reader;
static NupRomSet rom;
static unsigned rom_busy;
#include "pc_stream.inc"

const char *iz_path(const char *name) {
    for (size_t i = 0; i < sizeof(known_paths) / sizeof(*known_paths); ++i)
        if (!strcmp(name, known_paths[i])) return paths[i];
    return paths[0];
}

static bool game_paths(const char *self, uint64_t id, uint32_t languages, const char **error) {
    const char *filename = self && !strncmp(self, "sdmc:/", 6) ? strrchr(self, '/') : NULL;
    if (!filename || !filename[1]) {
        *error = "Could not find the folder containing the " IZ_NUP_TITLE " NRO.";
        return false;
    }
    if (!iz_game_data_path(self, id, iz_dir, sizeof(iz_home) + 5)) {
        *error = "The folder containing the " IZ_NUP_TITLE " NRO is too long.";
        return false;
    }
    strcpy(iz_home, iz_dir + 5);
    strcpy(iz_game_name, strrchr(iz_dir, '/') + 1);
    struct stat status;
    if (!iz_app_data_prepare(self) ||
        (mkdir(iz_dir, 0777) && (errno != EEXIST || stat(iz_dir, &status) || !S_ISDIR(status.st_mode)))) {
        *error = "Could not create the game's data folder in the selected installation.";
        return false;
    }
    if (!iz_game_layout_prepare(iz_dir)) {
        *error = "Could not prepare the game data folders.";
        return false;
    }
    strcat(iz_dir, "/");
    char save[FS_MAX_PATH];
    if (!iz_game_save_path(self, id, save, sizeof save)) {
        *error = "Could not open the direct save slot. Check numbered slots and the saved slot setting.";
        return false;
    }
    snprintf(iz_save_dir, sizeof iz_save_dir, "%s", save + 5);
    iz_game_title_id = id & ~UINT64_C(0xfff);
    const int code_path = snprintf(iz_game_code_mods, sizeof(iz_game_code_mods), "%smods/Code", iz_dir);
    char hooks_off[FS_MAX_PATH];
    if (code_path < 0 || code_path >= (int)sizeof(iz_game_code_mods) || snprintf(hooks_off, sizeof(hooks_off), "%shooks.off", iz_dir) >= (int)sizeof(hooks_off) ||
        !access(hooks_off, F_OK)) iz_game_code_mods[0] = 0;
    iz_rom_program_index = (uint8_t)id;
    for (size_t i = 0; i < sizeof(known_paths) / sizeof(*known_paths); ++i)
        snprintf(paths[i], sizeof(paths[i]), "sdmc:%s/%s", iz_home, known_paths[i]);
    const IzGameLanguage language = iz_direct_language(iz_game_language(self, id), languages);
    iz_game_language_override = iz_game_language_code(language);
    iz_game_language_index = iz_game_application_language(language);
    iz_game_nvn_native = iz_game_native_nvn(self, id);
    iz_hud_display_mode=0;
    if (serviceIsActive(appletGetServiceSession_CommonStateGetter())) {
        unsigned physical=(unsigned)appletGetOperationMode();
        if (physical<2) iz_hud_display_mode=physical+1;
    }
    BrPerformance saved=iz_game_performance(self,id);
    BrPerformance launch=br_power_begin(&br_power,saved,false,iz_game_nvn_native ? 0 : iz_hud_display_mode);
    const BrPerformance perf=br_launch_effective(launch,false);
    iz_direct_boost=perf.value[BR_BOOST]!=0;
    iz_direct_unlock=!iz_game_nvn_native && perf.value[BR_PACING]==1;
    iz_hud_no_memory=false;
    const IzOverlayStartup start=iz_game_nvn_native ? (IzOverlayStartup){0} : iz_overlay_startup(self,id);
    iz_game_hud_mode = start.menu || start.panel ? start.mode : 0;
    iz_hud_dynamic=saved.value[BR_PROFILE]==BR_CUSTOM &&
        (saved.value[BR_PORTABLE_CAP] || saved.value[BR_TV_CAP] || saved.value[BR_CHARGE_CAP]);
    iz_hud_visible = start.panel;
    iz_hud_keys=start.keys;
    iz_hud_initial_cap=iz_game_hud_mode && perf.value[BR_PACING]==2 ? 1 : 0;
    br_publish_limit();
    iz_hud_sidebar = iz_game_hud_mode && iz_overlay_start(self,id,iz_game_hud_mode,start);
    // Capture the system default before Direct closes the applet sessions.
    // The game can use a larger presentation buffer. Neither value is EDID.
    iz_hud_display_w=iz_hud_display_h=0;
    if (iz_game_hud_mode && serviceIsActive(appletGetServiceSession_CommonStateGetter())) {
        s32 width=0,height=0;
        if (R_SUCCEEDED(appletGetDefaultDisplayResolution(&width,&height)) &&
            width>0 && height>0 && width<=16384 && height<=16384) {
            iz_hud_display_w=width;
            iz_hud_display_h=height;
        }
    }
    if (iz_game_hud_mode && !iz_hud_storage) {
        // A HUD without a menu needs only the small pages. If the full
        // allocation fails, never make a hidden panel visible as a fallback.
        if (start.menu) iz_hud_storage=memalign(4096,BR_SCREEN_POOL);
        iz_hud_menu=start.menu && iz_hud_storage!=NULL;
        if (!iz_hud_menu && start.panel) iz_hud_storage=memalign(4096,BR_HUD_POOL);
        if (iz_hud_storage) iz_hud_blend=memalign(4096,BR_BLEND_POOL+BR_BLEND_PAGE);
        else { iz_game_hud_mode=0; iz_hud_no_memory=true; }
    }
    iz_direct_reported_mib = iz_learn_begin(self, id);
    return true;
}

static bool read_part_bytes(void *context, unsigned part, uint64_t offset, void *buffer, size_t bytes, bool game) {
    SdNup *source = context;
    FsFile *file = &source->files[part];
    unsigned char *out = buffer;
    while (bytes) {
        const size_t step = bytes < (2u << 20) ? bytes : (2u << 20);
        u64 actual = 0;
        if (offset > INT64_MAX) return false;
        const Result result = game ? iz_read_rom_file(file, (s64)offset, out, step, &actual) :
            fsFileRead(file, (s64)offset, out, step, FsReadOption_None, &actual);
        if (R_FAILED(result) || actual != step) return false;
        offset += step;
        out += step;
        bytes -= step;
    }
    return true;
}

static bool read_part(void *context, unsigned part, uint64_t offset, void *buffer, size_t bytes) {
    return read_part_bytes(context, part, offset, buffer, bytes, false);
}

static bool read_game_part(void *context, unsigned part, uint64_t offset, void *buffer, size_t bytes) {
    return read_part_bytes(context, part, offset, buffer, bytes, true);
}

static void close_nup(SdNup *source) {
    while (source->parts.count) fsFileClose(&source->files[--source->parts.count]);
}

static bool open_source(SdNup *source, const char *path, unsigned limit) {
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    char part_path[512];
    const size_t length = strlen(path);
    if (!sd || strncmp(path, "sdmc:/", 6) || length >= sizeof(part_path)) return false;
    NupPartName split;
    if (limit > 1 && !nup_part_start(path, &split)) return false;
    memcpy(part_path, path, length + 1);
    source->parts = (NupParts){.read = read_part, .user = source};
    source->directory_image = false;
    for (unsigned i = 0; i < limit; ++i) {
        if (i && !nup_part_path(path, &split, i, part_path, sizeof(part_path))) break;
        FsFile *file = &source->files[i];
        if (R_FAILED(fsFsOpenFile(sd, part_path + 5, FsOpenMode_Read, file))) break;
        s64 size;
        if (R_FAILED(fsFileGetSize(file, &size)) || size <= 0) {
            fsFileClose(file);
            break;
        }
        if (!nup_parts_append(&source->parts, (uint64_t)size)) {
            fsFileClose(file);
            close_nup(source);
            return false;
        }
    }
    return source->parts.count != 0;
}

static bool open_nup(SdNup *source, const char *path) {
    if (!open_source(source, path, 1)) return false;
    NupPartName split;
    if (!nup_part_start(path, &split)) return true;
    unsigned char header[128];
    const uint64_t size = nup_parts_size(&source->parts);
    const size_t head = size < sizeof(header) ? (size_t)size : sizeof(header);
    if (!nup_parts_read(&source->parts, 0, header, head) ||
        memcmp(header, "NUP\1", head < 4 ? head : 4) ||
        (head == sizeof(header) && iz_le64(header + 64) <= size)) return true;
    close_nup(source);
    return open_source(source, path, NUP_PART_LIMIT);
}

static bool sha256_matches(const void *bytes, size_t size, const unsigned char *expected);

#include "patch_headers.inc"

bool iz_probe_nup_parts(const char *path, NupPreview *preview, unsigned *parts) {
    SdNup source;
    if (!open_nup(&source, path)) return false;
    const NupSource archive = {nup_parts_read, sha256_matches, &source.parts, nup_parts_size(&source.parts)};
    const bool valid = nup_preview(archive, preview);
    if (valid) {
        if (parts) *parts = source.parts.count;
        preview->split = source.parts.count > 1;
    }
    close_nup(&source);
    return valid;
}

bool iz_probe_nup(const char *path, NupPreview *preview) {
    return iz_probe_nup_parts(path, preview, NULL);
}

bool iz_read_nup_cover(const char *path, uint64_t offset, void *buffer, size_t bytes) {
    SdNup source;
    if (!open_nup(&source, path)) return false;
    const bool read = nup_parts_read(&source.parts, offset, buffer, bytes);
    close_nup(&source);
    return read;
}

static bool open_romfs(SdNup *source, const char *folder, char (*first)[512]) {
    char path[512];
    const size_t n = strlen(folder);
    const int length = snprintf(path, sizeof(path), "%s%sromfs.bin", folder,
                                n && folder[n - 1] == '/' ? "" : "/");
    if (length < 0 || (size_t)length + sizeof(".00") > sizeof(path)) return false;
    uint64_t expected = 0;
    if (!open_source(source, path, 1)) {
        struct stat st;
        if (!lstat(path, &st)) {
            unsigned count = 0;
            if (!S_ISDIR(st.st_mode) || iz_probe_exefs_title(folder) >> 56 != 4 ||
                !iz_split_directory(path, &expected, &count)) return false;
            memcpy(path + length, "/00", sizeof("/00"));
            if (!open_source(source, path, 64)) return false;
            if (source->parts.count != count) { close_nup(source); return false; }
            source->directory_image = true;
        } else {
            if (errno != ENOENT) return false;
            memcpy(path + length, ".00", sizeof(".00"));
            if (!open_source(source, path, 16)) return false;
        }
    }
    const uint64_t total = nup_parts_size(&source->parts);
    unsigned char header[80];
    bool valid = (!expected || expected == total) && nup_parts_read(&source->parts, 0, header, sizeof(header)) &&
        romfs_image_fits(header, total);
    const uint64_t width = source->parts.ends[0];
    for (unsigned i = 1; valid && i < source->parts.count; ++i) {
        const uint64_t part = source->parts.ends[i] - source->parts.ends[i - 1];
        valid = part <= width && (i + 1 == source->parts.count || part == width);
    }
    if (!valid) close_nup(source);
    else if (first) strcpy(*first, path);
    return valid;
}

static bool open_exefs(SdNup *source, const char *folder, const char *name) {
    char path[512];
    const size_t n = strlen(folder);
    const int length = snprintf(path, sizeof(path), "%s%sexefs/%s", folder,
                                n && folder[n - 1] == '/' ? "" : "/", name);
    return length > 0 && (size_t)length < sizeof(path) && open_source(source, path, 1);
}

static uint64_t read_npdm(const char *folder, unsigned char header[128]) {
    SdNup source;
    if (!open_exefs(&source, folder, "main.npdm")) return 0;
    unsigned char aci[24];
    const bool valid = nup_parts_read(&source.parts, 0, header, 128) &&
        !memcmp(header, "META", 4) &&
        nup_parts_read(&source.parts, iz_le32(header + 0x70), aci, sizeof(aci)) &&
        !memcmp(aci, "ACI0", 4);
    close_nup(&source);
    return valid ? iz_le64(aci + 16) & ~UINT64_C(0xfff) : 0;
}

uint64_t iz_probe_exefs_title(const char *folder) {
    SdNup source;
    unsigned char header[128], nso[4];
    const uint64_t id = read_npdm(folder, header);
    if (id && open_exefs(&source, folder, "main")) {
        const bool valid = nup_parts_read(&source.parts, 0, nso, sizeof(nso)) && !memcmp(nso, "NSO0", 4);
        close_nup(&source);
        if (valid) return id;
    }
    return 0;
}

bool iz_probe_loose(const char *folder, uint64_t *size, uint64_t *title_id) {
    SdNup source;
    if (!open_romfs(&source, folder, NULL)) return false;
    *size = nup_parts_size(&source.parts);
    close_nup(&source);
    *title_id = iz_probe_exefs_title(folder);
    return true;
}

static bool image_part_index(const char *first, const NupPartName *part, const char *name, unsigned *index) {
    const char *suffix = first + part->offset + part->width;
    const size_t length = strlen(name), tail = strlen(suffix);
    if (length < part->offset + part->width + tail || strncasecmp(first, name, part->offset) ||
        strcasecmp(suffix, name + length - tail)) return false;
    const char *digits = name + part->offset;
    const size_t width = length - part->offset - tail;
    if (width > 4 || (part->alphabetic && width != part->width) ||
        (!part->alphabetic && width > part->width && *digits == '0')) return false;
    unsigned number = 0;
    for (size_t i = 0; i < width; ++i) {
        unsigned char c = (unsigned char)digits[i];
        if (part->alphabetic) {
            c |= 0x20;
            if (c < 'a' || c > 'z') return false;
            number = number * 26 + c - 'a';
        } else {
            if (c < '0' || c > '9') return false;
            number = number * 10 + c - '0';
        }
    }
    if (number < part->first || number >= part->limit) return false;
    *index = number - part->first;
    return true;
}

static bool delete_image_parts(const char *first, bool split, unsigned expected, unsigned *removed) {
    FsFileSystem *sd = fsdevGetDeviceFileSystem("sdmc");
    if (!sd || strncmp(first, "sdmc:/", 6) || strlen(first) >= 512) return false;
    if (!split) {
        if (R_FAILED(fsFsDeleteFile(sd, first + 5))) return false;
        ++*removed;
        return true;
    }

    char folder[512], name[512];
    const char *leaf = strrchr(first, '/') + 1;
    const size_t prefix = (size_t)(leaf - first);
    memcpy(folder, first, prefix);
    folder[prefix] = 0;
    NupPartName family, full;
    if (!nup_part_start(leaf, &family) || !nup_part_start(first, &full)) return false;
    const unsigned limit = family.limit - family.first;
    bool *present = calloc(limit, sizeof *present);
    if (!present) return false;
    DIR *dir = opendir(folder);
    bool ok = dir != NULL;
    unsigned last = 0;
    while (ok) {
        errno = 0;
        const struct dirent *entry = readdir(dir);
        if (!entry) {
            ok = !errno;
            break;
        }
        unsigned index;
        if (!image_part_index(leaf, &family, entry->d_name, &index)) continue;
        FsDirEntryType type;
        if (!nup_part_path(first, &full, index, name, sizeof name) ||
            R_FAILED(fsFsGetEntryType(sd, name + 5, &type)) || type != FsDirEntryType_File) {
            ok = false;
            break;
        }
        if (present[index] || (expected && index >= expected)) { ok = false; break; }
        present[index] = true;
        if (index > last) last = index;
    }
    if (dir && closedir(dir)) ok = false;
    ok = ok && present[0] && (!expected || expected == last+1);
    for (unsigned i=0;ok && i<expected;++i) ok = present[i];
    /* Delete the identifying first part last, so a failed deletion can be retried. */
    for (unsigned i = last + 1; ok && i-- > 0;) {
        if (!present[i]) continue;
        ok = nup_part_path(first, &full, i, name, sizeof name) &&
            R_SUCCEEDED(fsFsDeleteFile(sd, name + 5));
        if (ok) ++*removed;
    }
    free(present);
    return ok;
}

bool iz_delete_switch_archive(const char *path, uint64_t size, bool incomplete, unsigned *removed) {
    *removed = 0;
    size_t length;
    if (strncmp(path, "sdmc:/", 6) || !iz_archive_kind(path, &length) || !iz_archive_first(path)) return false;
    const bool split = path[length] != 0;
    if (!split || incomplete) {
        struct stat st;
        if (lstat(path, &st) || !S_ISREG(st.st_mode) || (uint64_t)st.st_size != size) return false;
    } else {
        IzSwitchArchive *archive = iz_archive_create(path);
        const bool same = archive && iz_archive_size(archive) == size;
        iz_archive_destroy(archive);
        if (!same) return false;
    }
    return delete_image_parts(path, split, 0, removed);
}

bool iz_delete_game_image(const char *path, bool loose, uint64_t size, uint64_t title, unsigned *removed) {
    *removed = 0;
    if (strncmp(path, "sdmc:/", 6) || strlen(path) >= 512) return false;
    SdNup source;
    char first[512];
    if (loose) {
        if (!open_romfs(&source, path, &first)) return false;
    } else {
        if (!open_nup(&source, path)) return false;
        strcpy(first, path);
    }
    const unsigned count = source.parts.count;
    const uint64_t actual = nup_parts_size(&source.parts);
    NupPartName family;
    const bool named_part = nup_part_start(first, &family);
    bool split = count > 1 || (loose && named_part);
    bool valid = actual == size;
    unsigned expected = count;
    if (valid && loose && title) {
        unsigned char header[128];
        valid = read_npdm(path, header) == title;
    } else if (valid && !loose) {
        const NupSource archive = {nup_parts_read, sha256_matches, &source.parts, actual};
        NupPreview preview;
        valid = nup_preview(archive, &preview) && preview.title_id == title;
        if (valid && named_part && preview.incomplete) { split = true; expected = 0; }
    }
    close_nup(&source);
    if (!valid || !delete_image_parts(first, split, expected, removed)) return false;
    if (loose && source.directory_image) {
        *strrchr(first, '/') = 0;
        return !rmdir(first);
    }
    return true;
}

static bool sha256_matches(const void *bytes, size_t size, const unsigned char *expected) {
    unsigned char digest[32];
    sha256CalculateHash(digest, bytes, size);
    return !memcmp(digest, expected, sizeof(digest));
}

bool iz_check_game_image(const char *path, bool loose, uint64_t expected_title, BrImageCheck *report, const char **error) {
    if (loose) {
        uint64_t size, title;
        if (!iz_probe_loose(path, &size, &title)) *error = "RomFS is incomplete or unreadable.";
        else if (!title) *error = "The original ExeFS main or main.npdm is missing, invalid or unreadable.";
        else if (expected_title && title != expected_title) *error = "The game files belong to a different title.";
        else return true;
        return false;
    }

    SdNup source;
    if (!open_nup(&source, path)) {
        *error = "Could not open the NUP or its split parts.";
        return false;
    }
    const NupSource archive = {nup_parts_read, sha256_matches, &source.parts, nup_parts_size(&source.parts)};
    if (report) report->parts = source.parts.count;
    const bool ok = nup_inspect_game(archive, expected_title, report, error);
    close_nup(&source);
    return ok;
}

int iz_game_startup_account = -1;
IzDirectCapacity iz_direct_capacity;

static IzDirectCapacity folder_capacity(const char *path, uint32_t *languages) {
    *languages = 0;
    char control[544];
    struct stat st;
    if (snprintf(control, sizeof control, "%s/control.nacp", path) >= (int)sizeof control ||
        lstat(control, &st) || !S_ISREG(st.st_mode) || st.st_size < 0x3090 || st.st_size > 0x4000)
        return (IzDirectCapacity){0};
    FILE *f = fopen(control, "rb");
    if (!f) return (IzDirectCapacity){0};
    unsigned char control_data[0x30a0 - 0x302c];
    const size_t bytes = st.st_size >= 0x30a0 ? 32 : 16;
    const size_t span = 0x3080 - 0x302c + bytes;
    const bool ok = !fseek(f, 0x302c, SEEK_SET) && fread(control_data, 1, span, f) == span && !ferror(f);
    if (fclose(f) || !ok) return (IzDirectCapacity){0};
    if (st.st_size == 0x4000) *languages = iz_le32(control_data);
    const unsigned char *sizes = control_data + (0x3080 - 0x302c);
    IzDirectCapacity capacity = iz_nacp_capacity(sizes);
    capacity.device = br_device_sizes(sizes + 16, bytes - 16);
    return capacity;
}

int iz_probe_startup_account(const char *path) {
    struct stat st;
    if (!lstat(path, &st) && S_ISDIR(st.st_mode)) {
        char control[544];
        if (snprintf(control, sizeof control, "%s/control.nacp", path) >= (int)sizeof control) return -1;
        if (lstat(control, &st) || !S_ISREG(st.st_mode) || st.st_size < 0x3070 || st.st_size > 0x4000) return -1;
        FILE *f = fopen(control, "rb");
        if (!f) return -1;
        unsigned char mode = 255;
        const bool ok = !fseek(f, 0x3025, SEEK_SET) && fread(&mode, 1, 1, f) == 1 && !ferror(f);
        fclose(f);
        return ok && mode <= 2 ? mode : -1;
    }
    SdNup file;
    if (!open_nup(&file, path)) return -1;
    const int mode = iz_nup_peek_startup_account((NupSource){nup_parts_read, NULL, &file.parts, nup_parts_size(&file.parts)});
    close_nup(&file);
    return mode;
}

static void close_external_input(void) {
    if (!pc_connected && !external_reader) return;
    if (!stop_pc_reads()) return;
    iz_usb_nup_reader_close(external_reader);
    external_reader = NULL;
    if (pc_connected) {
        iz_pc_source_close(&external_input);
        iz_network_release();
        pc_connected = false;
    } else iz_usb_source_close(&external_input);
}

static void clear_game(void) {
    iz_direct_capacity = (IzDirectCapacity){0};
    iz_game_startup_account = -1;
    iz_rom_program_index = 0;
    memset(iz_game_display_version, 0, sizeof(iz_game_display_version));
    iz_game_update_label[0] = iz_game_code_mods[0] = 0;
    iz_game_language_override = 0;
    iz_game_language_index = -1;
    iz_game_nvn_native = false;
    iz_direct_boost=iz_direct_unlock=false;
    iz_hud_initial_cap=iz_hud_dynamic=iz_hud_target=0;
    br_program_revision=br_module_peak=0;
#ifdef BR_HEAP_METRICS
    br_loader_heap = (BrLoaderHeap){0};
    br_auto_room = br_fitted_room = br_heap_live = false;
    br_biggest_copy = 0;
#endif
    iz_game_hud_mode = 0;
    free(iz_hud_blend);
    iz_hud_blend=NULL;
    free(iz_hud_storage);
    iz_hud_storage = NULL;
    iz_hud_menu = iz_hud_visible = iz_hud_sidebar = false;
    iz_direct_reported_mib = 0;
    iz_learn_stop();
    nup_rom_set_close(&rom);
    for (unsigned i = 0; i < nx2_module_count; ++i) iz_nso_close(&nx2_images[i]);
    nx2_module_count = nx2_whole = 0;
    nup_close(&container);
    close_nup(&input);
    close_external_input();
}

typedef struct {
    uint64_t budget, initialized_limit;
} ExefsLimits;

static ExefsLimits exefs_limits(const char *self, uint64_t id, IzLaunchError *report) {
    unsigned available = iz_loader_room_mib() - IZ_ROOM_OVERHEAD_MIB;
    const unsigned budget = iz_game_exefs_budget(self, id);
    report->stage = "Loader settings";
    report->title = id;
    if (!iz_game_data_path(self, id, iz_dir, sizeof iz_dir)) {
        report->reason = "Could not locate game data for this title.";
        return (ExefsLimits){0};
    }
#ifdef __SWITCH__
    iz_ips_begin(iz_dir);
#endif
    report->room = iz_loader_room_mib();
    report->saved_budget = budget;
    report->room_fitted = report->room_fitted && report->room_auto && !budget &&
                          report->room <= IZ_ROOM_MAX_MIB - IZ_ROOM_STEP;
    if (report->room_fitted) available += IZ_ROOM_STEP;
#ifdef BR_HEAP_METRICS
    br_auto_room = report->room_auto && !budget;
    br_fitted_room = report->room_fitted;
#endif
    if (budget > available) {
        report->reason = "The configured ExeFS budget exceeds the space available in Loader room.";
        report->exefs = (IzExefsFailure){IZ_EXEFS_CHECK_SETTINGS, (uint64_t)budget << 20, (uint64_t)available << 20};
        return (ExefsLimits){0};
    }
    report->total_limit = budget ? budget : available;
    report->initialized_limit = budget ? budget : IZ_EXEFS_AUTO_MAX_MIB;
    return (ExefsLimits){
        .budget = (uint64_t)report->total_limit << 20,
        .initialized_limit = (uint64_t)report->initialized_limit << 20,
    };
}

static bool add_module(const Nup *nup, const NupFile *file, const char *name,
                       ExefsLimits limits, uint64_t *footprint, IzLaunchError *report) {
    report->module = name;
    report->file_bytes = file->size;
    report->stored_bytes = file->stored;
    if (nx2_module_count >= IZ_WHOLE_CAPACITY) {
        report->reason = "The game needs more whole module slots than this build supports.";
        return false;
    }
    const unsigned j = nx2_module_count;
    const bool automatic = iz_room_automatic(report);
    const uint64_t mapping_limit = automatic ? (uint64_t)IZ_EXEFS_MAX_MIB << 20 : limits.budget;
    const IzModuleRoom room = {.previous = *footprint, .available = limits.budget, .peak = &br_module_peak,
                               .fitted = report->room_fitted};
    if (!iz_nso_prepare_sized(nup, file, name, mapping_limit, limits.initialized_limit,
                              &nx2_modules[j], &nx2_images[j], &report->reason, &report->exefs,
                              report->saved_budget ? NULL : &room)) return false;
    ++nx2_module_count;
#ifdef BR_HEAP_METRICS
    const uint64_t copy = file->size > nx2_images[j].image_size ? file->size : nx2_images[j].image_size;
    if (copy > br_biggest_copy) br_biggest_copy = copy;
#endif
    const uint64_t source_peak = *footprint + iz_nso_round_pages(file->size);
    if (source_peak > br_module_peak) br_module_peak = source_peak;
    *footprint += iz_nso_mapping_bytes(&nx2_modules[j], &nx2_images[j]);
    if (*footprint > br_module_peak) br_module_peak = *footprint;
    if (*footprint > mapping_limit) {
        report->reason = IZ_EXEFS_BUDGET_ERROR;
        report->exefs = (IzExefsFailure){IZ_EXEFS_CHECK_TOTAL, *footprint, mapping_limit};
        return false;
    }
    report->module = NULL;
    report->file_bytes = report->stored_bytes = 0;
    return true;
}

static bool modules_fit(uint64_t footprint, ExefsLimits limits, IzLaunchError *report) {
    if (footprint <= limits.budget) return true;
    report->reason = IZ_EXEFS_BUDGET_ERROR;
    report->exefs = (IzExefsFailure){IZ_EXEFS_CHECK_TOTAL, footprint, limits.budget};
    return false;
}

// Borrow the exact directory parts checked by prepare_loose, keeping loose
// games on the same buffered I/O, mods and DLC path.
const FsFile *iz_directory_image(s64 *size, s64 *width, u32 *count) {
    if (!input.directory_image || !input.parts.count) return NULL;
    *size = (s64)nup_parts_size(&input.parts);
    *width = (s64)input.parts.ends[0];
    *count = input.parts.count;
    return input.files;
}

static bool prepare_loose(const char *self, const char *path, IzLaunchError *report) {
    if (iz_split_pending()) {
        report->stage = "RomFS recovery";
        report->reason = "Reopen BreRun to finish the interrupted RomFS conversion before launching.";
        return false;
    }
    uint32_t languages;
    iz_direct_capacity = folder_capacity(path, &languages);
    iz_game_startup_account = iz_probe_startup_account(path);
    unsigned char header[128];
    SdNup source;
    report->stage = "ExeFS metadata";
    const uint64_t id = read_npdm(path, header);
    if (!id) {
        report->module = "main.npdm";
        report->reason = "The original exefs/main.npdm is missing, invalid or unreadable.";
        return false;
    }
    const ExefsLimits limits = exefs_limits(self, id, report);
    if (!limits.budget) return false;
    report->stage = "RomFS";
    if (!open_romfs(&source, path, NULL)) {
        report->reason = "The game's RomFS image is incomplete or unreadable.";
        return false;
    }
    const NupSource image = {nup_parts_read, NULL, &source.parts, nup_parts_size(&source.parts)};
    iz_memory = iz_image_game_memory(image, header, sizeof(header));
    if (source.directory_image) {
        input = source;
        input.parts.user = &input;
        source.parts.count = 0;
    } else close_nup(&source);
    uint64_t footprint = 0;
    report->stage = "ExeFS";
    for (size_t i = 0; i < sizeof(module_names) / sizeof(*module_names); ++i) {
        if (!open_exefs(&source, path, module_names[i])) {
            if (i) continue;
            report->module = module_names[i];
            report->reason = "The original exefs/main is missing or unreadable.";
            return false;
        }
        const uint64_t length = nup_parts_size(&source.parts);
        const Nup view = {.source = {nup_parts_read, sha256_matches, &source.parts, length}};
        const NupFile file = {.size = length, .stored = length};
        const bool loaded = add_module(&view, &file, module_names[i], limits, &footprint, report);
        close_nup(&source);
        if (!loaded) {
            clear_game();
            return false;
        }
    }
    if (!modules_fit(footprint, limits, report)) {
        clear_game();
        return false;
    }
    report->stage = "Game data folder";
    if (!game_paths(self, id, languages, &report->reason)) {
        clear_game();
        return false;
    }
    nx2_whole = (int)nx2_module_count;
    snprintf(iz_content_home, sizeof(iz_content_home), "%.*s", (int)sizeof(iz_content_home) - 1, path + 5);
    if (!strcmp(iz_content_home, "/")) iz_content_home[0] = 0;
    return true;
}

static int digit(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}


static int open_external_game(const char *path, bool pc, uint64_t *expected_title, NupSource *source) {
    char address[IZ_PC_HOST_CAP] = {0};
    if (pc) {
        const char *slash = strchr(path, '/');
        if (!slash || slash == path || (size_t)(slash - path) >= sizeof address) return EINVAL;
        memcpy(address, path, slash - path);
        path = slash + 1;
    }
    // The title recorded by the browser protects the handoff if the user
    // replaces the flash drive with another drive containing the same path.
    if (strlen(path) < 19 || path[16] != '/') return EINVAL;
    uint64_t title = 0;
    for (unsigned i = 0; i < 16; ++i) {
        const int value = digit(path[i]);
        if (value < 0) return EINVAL;
        title = (title << 4) | (unsigned)value;
    }
    if (!title) return EINVAL;
    int error;
    if (pc) {
        if (!iz_network_acquire()) return ENETDOWN;
        pc_connected = true;
        error = iz_pc_source_open(&external_input, address, pc_stopping, NULL, address);
        if (error) close_external_input();
    } else error = iz_usb_source_open(&external_input);
    if (error) return error;
    error = iz_usb_nup_reader_open(&external_input, path + 16, NULL, NULL, &external_reader, source);
    if (error) {
        if (pc) close_external_input();
        else iz_usb_source_close(&external_input);
        return error;
    }
    *expected_title = title;
    return 0;
}

static bool prepare_game(const char *self, IzLaunchError *report) {
    iz_game_startup_account = -1;
    const char *path = report->path;
    report->stage = "Homebrew session";
    if (smGetServiceOverride(smEncodeName("ldr:ro")) == INVALID_HANDLE) {
        report->reason = "This homebrew session did not provide the module loader (ldr:ro).";
        return false;
    }
    struct stat info;
    if (!strncmp(path, "sdmc:/", 6) && !lstat(path, &info) && S_ISDIR(info.st_mode))
        return prepare_loose(self, path, report);
    report->stage = "Open NUP";
    NupSource source;
    uint64_t expected_title = 0;
    const bool pc = !strncmp(path, "pc:/", 4);
    if (pc || !strncmp(path, "usb:/", 5)) {
        if (open_external_game(path + (pc ? 4 : 5), pc, &expected_title, &source)) {
            report->reason = pc ? "Could not open this NUP on the PC. Check the server and all image parts." :
                "Could not open the NUP on the USB drive. Check the drive and keep all split parts together.";
            return false;
        }
    } else {
        if (!open_nup(&input, path)) {
            report->reason = "Could not open this NUP or its split parts.";
            return false;
        }
        source = (NupSource){.read = nup_parts_read, .user = &input.parts, .size = nup_parts_size(&input.parts)};
    }
    source.hash = sha256_matches;
    report->stage = "Read NUP index";
    if (!nup_open(&container, source, &report->reason)) goto fail;
    const NupPackage *layers[NUP_PACKAGE_LIMIT];
    const size_t layers_count = nup_layers(&container, layers);
    uint64_t title;
    const NupPackage *code = nup_program(&container, layers, layers_count, &title);
    if (!code || !title) {
        report->reason = "No Switch 2 program and title ID were found in this NUP.";
        goto fail;
    }
    if (expected_title && expected_title != title) {
        report->reason = "The external NUP changed. Select the game again.";
        goto fail;
    }
    const ExefsLimits limits = exefs_limits(self, title, report);
    if (!limits.budget) goto fail;
    iz_memory = iz_game_memory(&container, layers, layers_count, code);
    uint32_t languages;
    iz_direct_capacity = iz_nup_control(&container, layers, layers_count, &languages);
    iz_game_startup_account = iz_nup_startup_account(&container, layers, layers_count);
    report->stage = "ExeFS";
    uint64_t footprint = 0;
    for (size_t i = 0; i < sizeof(module_names) / sizeof(*module_names); ++i) {
        const uint32_t index = nup_find_file(&container, code->exefs, module_names[i]);
        if (index == NUP_NONE) continue;
        NupFile file;
        if (!nup_file(&container, index, &file)) {
            report->module = module_names[i];
            report->reason = "The module's ExeFS entry has conflicting metadata.";
            goto fail;
        }
        if (!add_module(&container, &file, module_names[i], limits, &footprint, report)) goto fail;
    }
    if (!nx2_module_count) {
        report->reason = "No supported executable modules were found.";
        goto fail;
    }
    if (!modules_fit(footprint, limits, report)) goto fail;
    report->stage = "RomFS";
    bool dlc_enabled;
    if (!iz_read_game_dlc(self, title, &dlc_enabled)) {
        report->reason = "Could not read add-on settings. Check loader.cfg and the microSD card.";
        goto fail;
    }
    if (!nup_rom_set_open(&rom, &container, layers, layers_count, dlc_enabled, &report->reason)) goto fail;
    report->stage = "Game data folder";
    if (!game_paths(self, report->title, languages, &report->reason)) goto fail;
    /* Update-only NUPs use the base ID for settings, but may carry a nonzero program index. */
    if ((uint8_t)code->id && (code->id & ~UINT64_C(0xfff)) == iz_game_title_id)
        iz_rom_program_index = (uint8_t)code->id;
    nup_display_version(&container, layers, layers_count, iz_game_display_version);
    br_program_revision=(uint64_t)code->version+1;
    if (code->version >> 16)
        snprintf(iz_game_update_label, sizeof(iz_game_update_label), "update %u", code->version >> 16);
    if (pc && !start_pc_reads()) {
        report->reason = "Could not start the PC game reader.";
        goto fail;
    }
    if (!external_reader) input.parts.read = read_game_part;
    nx2_whole = (int)nx2_module_count;
    return true;

fail:
    clear_game();
    return false;
}

unsigned iz_rom_addon_count(void) { return rom.addons; }
unsigned iz_rom_addon_index(unsigned addon) { return addon < rom.addons ? rom.indices[addon] : 0; }
bool iz_rom_addons_disabled(void) { return rom.addons_disabled; }

uint64_t iz_rom_size(unsigned image) {
    return image <= rom.addons ? virtual_romfs_size(rom.images[image]) : 0;
}

bool iz_rom_read(unsigned image, uint64_t offset, void *out, uint64_t bytes) {
    if (image > rom.addons || bytes > SIZE_MAX) return false;
    while (__atomic_exchange_n(&rom_busy, 1u, __ATOMIC_ACQUIRE)) svcSleepThread(20000);
    const bool ok = pc_job ? read_pc_image(image, offset, out, bytes) :
        virtual_romfs_read(rom.images[image], offset, out, (size_t)bytes);
    __atomic_store_n(&rom_busy, 0u, __ATOMIC_RELEASE);
    return ok;
}


bool iz_decode_path(const char *arg, char *path, unsigned capacity) {
    const char prefix[] = "--nup=";
    if (!arg || strncmp(arg, prefix, sizeof(prefix) - 1)) return false;
    arg += sizeof(prefix) - 1;
    const size_t length = strlen(arg);
    if (!length || (length & 1) || length / 2 >= capacity || length < 12) return false;
    for (size_t i = 0; i < length / 2; ++i) {
        const int a = digit(arg[2 * i]), b = digit(arg[2 * i + 1]);
        if (a < 0 || b < 0 || !(a || b)) return false;
        path[i] = (char)(a * 16 + b);
    }
    path[length / 2] = 0;
    return !strncmp(path, "sdmc:/", 6) || !strncmp(path, "usb:/", 5) || !strncmp(path, "pc:/", 4);
}

static bool decode_launch_profile(const char *arg, uint64_t profile[2]) {
    static const char prefix[] = "--profile=";
    if (!arg || strncmp(arg, prefix, sizeof(prefix) - 1)) return false;
    arg += sizeof(prefix) - 1;
    if (strlen(arg) != 32) return false;
    uint64_t decoded[2] = {0};
    for (unsigned i = 0; i < 32; ++i) {
        const int value = digit(arg[i]);
        if (value < 0) return false;
        decoded[i / 16] = (decoded[i / 16] << 4) | (unsigned)value;
    }
    if (!(decoded[0] | decoded[1])) return false;
    memcpy(profile, decoded, sizeof decoded);
    return true;
}

// Sample the monotonic clock before heap resizing. This runs before libc,
// so no allocation, file I/O or services are allowed here.
uint64_t br_heap_tick;

unsigned iz_loader_room_mib(void) {
    // libounce provides the raw argument string before it allocates the libc heap.
    static unsigned room;
    if (!room) {
        br_heap_tick=armGetSystemTick();
        room = iz_room_from_args((const char *)envGetArgv());
    }
    return room;
}

static bool queue_game_room(const char *self, const char *path, uint64_t title, const uint64_t profile[2],
                            unsigned room, IzLaunchError *report) {
    static const char alphabet[] = "0123456789abcdef";
    char args[1792];
    report->stage = "Launch request";
    if (!envHasNextLoad() || !self || strncmp(self, "sdmc:/", 6) || strlen(self) >= 512 || strchr(self, '"')) {
        report->reason = "This session cannot start the game. Reopen BreRun from IZ2S or Homebrew Menu.";
        return false;
    }
    if (smGetServiceOverride(smEncodeName("ldr:ro")) == INVALID_HANDLE) {
        report->stage = "Homebrew session";
        report->reason = "This homebrew session did not provide the module loader (ldr:ro).";
        return false;
    }
    const int prefix = snprintf(args, sizeof(args), "\"%s\" --nup=", self);
    const size_t length = strlen(path);
    if (prefix < 0 || (size_t)prefix + 2 * length >= sizeof(args)) {
        report->reason = "The selected path is too long.";
        return false;
    }
    for (size_t i = 0; i < length; ++i) {
        const unsigned char b = (unsigned char)path[i];
        args[prefix + 2 * i] = alphabet[b >> 4];
        args[prefix + 2 * i + 1] = alphabet[b & 15];
    }
    const size_t used = (size_t)prefix + 2 * length;
    if (!title) {
        NupPreview preview;
        if (iz_probe_nup(path, &preview)) title = preview.title_id;
    }
    bool automatic = false, fitted = false;
    if (!room) room = iz_direct_initial_room(self, title, &automatic, lfs_host_title(), &fitted);
    const int suffix = snprintf(args + used, sizeof(args) - used, " room=%s%u",
                                fitted ? "fit" : automatic ? "auto" : "", room);
    if (suffix < 0 || (size_t)suffix >= sizeof(args) - used) {
        report->reason = "The selected path is too long.";
        return false;
    }
    if (profile) {
        const size_t end = used + (size_t)suffix;
        const int added = snprintf(args + end, sizeof(args) - end,
                                   " --profile=%016" PRIx64 "%016" PRIx64, profile[0], profile[1]);
        if (added < 0 || (size_t)added >= sizeof(args) - end) {
            report->reason = "The selected path is too long.";
            return false;
        }
    }
    const Result result = envSetNextLoad(self, args);
    if (R_FAILED(result)) {
        report->reason = "The homebrew loader could not schedule the selected game.";
        report->result = result;
        return false;
    }
    return true;
}

bool iz_queue_game(const char *self, const char *path, uint64_t title, const uint64_t profile[2],
                   IzLaunchError *report) {
    return queue_game_room(self, path, title, profile, 0, report);
}

#include "switch1/launch.inc"

extern int nx2_game_main(int, char **);
#ifdef IZ_HAS_SWITCH1
extern unsigned iz_switch1_active;
extern int r129_br_legacy_tables_ready(void);
extern int r129_main(int argc, char **argv);
#endif

uint64_t br_entry_tick, br_mount_tick;

int main(int argc, char **argv) {
#ifdef __SWITCH__
    br_entry_tick=armGetSystemTick();
#endif
    const char *self = argc > 0 ? argv[0] : NULL;
    if (!fsdevGetDeviceFileSystem("sdmc") && R_FAILED(fsdevMountSdmc())) {
        iz_restore_host_heap();
        return 1;
    }
#ifdef __SWITCH__
    br_mount_tick=armGetSystemTick();
#endif
    // The normal library loads its optional root after the first visible frame.
    if (argc>1) br_library_extra_load(self);
#ifdef IZ_HAS_SWITCH1
    if (iz_switch1_active) {
        if (!r129_br_legacy_tables_ready()) {
            fprintf(stderr, "Not enough memory for the compatibility renderer.\n");
            return 1;
        }
        return r129_main(argc > 1 && !strcmp(argv[1], "--switch1-menu") ? 1 : argc, argv);
    }
#endif
    const bool fitted = argc > 2 && !strncmp(argv[2], "room=fit", 8);
    IzLaunchError report = {.stage = "Launch request", .room_fitted = fitted,
                            .room_auto = fitted || (argc > 2 && !strncmp(argv[2], "room=auto", 9))};
    const char *shortcut_id = NULL;
    if (argc > 1 && !strncmp(argv[1], "--brerun-shortcut-", sizeof "--brerun-shortcut-" - 1)) {
        const size_t prefix = sizeof IZ_SHORTCUT_ARGUMENT - 1;
        if (argc == 2 && !strncmp(argv[1], IZ_SHORTCUT_ARGUMENT, prefix) &&
            (iz_shortcut_id(argv[1] + prefix) ||
             (!strncmp(argv[1]+prefix,BR_HB_REQUEST,sizeof BR_HB_REQUEST-1) &&
              iz_shortcut_id(argv[1]+prefix+sizeof BR_HB_REQUEST-1))))
            shortcut_id = argv[1] + prefix;
        else
            report.reason = "Unsupported or invalid game shortcut. Open the game from the library.";
    } else if (argc > 1) {
        if (!iz_decode_path(argv[1], report.path, sizeof(report.path))) {
            report.path[0] = 0;
            report.reason = "The launch request contains an invalid path.";
        } else if (iz_program_platform(lfs_host_title()) == IZ_HOST_SWITCH1) {
            report.stage = "Switch 2 host required";
            report.reason = IZ_SWITCH2_HOST_INSTRUCTIONS;
        } else if (argc > 3 && (argc != 4 || !decode_launch_profile(argv[3], iz_requested_profile) ||
                              !iz_confirm_launch_profile(iz_requested_profile))) {
            report.reason = "Could not confirm the selected profile. Choose it again from Game options.";
        } else if (prepare_game(self, &report)) {
            const char *slot_leaf=strrchr(iz_save_dir,'/');
            if (slot_leaf) br_dav_mark_direct(self,iz_game_title_id,iz_game_slot_number(slot_leaf+1));
            const int result = argc == 4 ? nx2_game_main(0, NULL) : nx2_game_main(argc, argv);
            if (result) {
                report.stage = "Game runtime";
                report.reason = "The runtime returned an error. See the game's log for details.";
                report.runtime_exit = result;
                iz_log_launch_error(self, &report);
            }
            close_external_input();
            return result;
        }
        const unsigned retry_room = iz_auto_bss_room(&report);
        char initial_room[24];
        snprintf(initial_room, sizeof initial_room, "room=%s%u", fitted ? "fit" : report.room_auto ? "auto" : "", report.room);
        if (retry_room && argc >= 3 && !strcmp(argv[2], initial_room) &&
            queue_game_room(self, report.path, report.title, argc == 4 ? iz_requested_profile : NULL,
                            retry_room, &report)) {
            iz_restore_host_heap();
            return 0;
        }
        memset(iz_requested_profile, 0, sizeof iz_requested_profile);
        iz_log_launch_error(self, &report);
    }
    const int result = iz_browser(self, report.reason ? &report : NULL, shortcut_id);
    iz_restore_host_heap();
    return result;
}
