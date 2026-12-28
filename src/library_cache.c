#include "install_layout.h"
#include "library_cache.h"
#include "switch_archive.h"
#include "archive_tag.h"
#include "settings.h"
#include "usb_prepare.h"

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

const char *iz_library_roots[] = {"Games", "nx2-relink", "iz2s/modules/" IZ_INSTALL_FOLDER,
    IZ_INSTALL_FOLDER "/games", "nx2", "switch/" IZ_INSTALL_FOLDER, "switch/nx2-relink", NULL, NULL};

#include "library_extra.inc"

enum { NUP = 1, LOOSE = 2, NEEDS_EXEFS = 4, SPLIT = 8, INCOMPLETE = 16, ARCHIVE = 32, LAYERED_ONLY = 64,
       SWITCH1 = 128, SWITCH2_EDITION = 256, LAYERED_PREPARED = 512, NO_ADDONS = 1024, HAS_ADDONS = 2048, COLLECTION = 4096, ARM32 = 8192, FULL_VERSION = 16384, ALL_FLAGS = 32767 };
typedef struct { char magic[8]; uint64_t generation, count; } IndexHeader;
typedef struct {
    char name[512], title[128];
    uint64_t bytes, title_id, cover_offset, source_key, art_key;
    uint32_t cover_size, flags;
    char display_version[NUP_DISPLAY_VERSION_SIZE];
    uint32_t package_version, parts;
    char nup_index[NUP_INDEX_HEX_SIZE];
} Record;
typedef struct { char magic[8]; uint64_t key; uint32_t width, height; } ArtHeader;

bool iz_library_switch1_import_dir(const char *relative_path) {
    const char *name = strrchr(relative_path, '/');
    name = name ? name + 1 : relative_path;
    const char *suffix = strrchr(name, '.');
    return suffix && suffix != name && !strcasecmp(suffix, ".nxbrerun");
}

uint64_t iz_library_archive_tag(const char *name) {
    return iz_archive_title_tag(name);
}

bool iz_library_update_file(const char *path) {
    const char *leaf = strrchr(path, '/');
    leaf = leaf ? leaf + 1 : path;
    size_t length;
    const IzArchiveKind kind = iz_archive_kind(leaf, &length);
    if (kind != IZ_ARCHIVE_NSP && kind != IZ_ARCHIVE_NSZ) return false;
    if (length >= 11 && !strncasecmp(leaf + length - 11, ".update", 7)) return true;
    return (iz_library_archive_tag(leaf) & 0xfff) == 0x800;
}

bool iz_library_addon_file(const char *path) {
    const char *leaf=strrchr(path,'/');
    leaf=leaf ? leaf+1 : path;
    uint64_t id=iz_library_archive_tag(leaf);
    if ((id>>56)!=1 || !(id&0xfff) || (id&0xfff)==0x800) return false;
    IzArchiveKind kind=iz_archive_kind(leaf,NULL);
    return kind==IZ_ARCHIVE_NSP || kind==IZ_ARCHIVE_NSZ;
}

static bool better_switch1_card(const IzLibraryEntry *entries, size_t count, const IzLibraryEntry *current) {
    const uint64_t base = current->title_id & ~UINT64_C(0xfff);
    if (base >> 56 != 1 || (current->loose && iz_usb_sd_romfs_path(current->name))) return false;
    for (size_t i = 0; i < count; ++i) {
        const IzLibraryEntry *entry = &entries[i];
        if (!entry->switch1 || entry->needs_exefs || entry->incomplete ||
            (entry->title_id & ~UINT64_C(0xfff)) != base) continue;
        // An update may repeat its base ID and has no import state of its
        // own. Only launchable sources may replace a card after a rescan.
        if (iz_library_update_file(entry->name) || iz_library_addon_file(entry->name)) continue;
        if (!current->switch1 || current->needs_exefs || current->incomplete) return true;
        const bool candidate_nsz = iz_archive_kind(entry->name, NULL) == IZ_ARCHIVE_NSZ;
        const bool current_nsz = iz_archive_kind(current->name, NULL) == IZ_ARCHIVE_NSZ;
        if (candidate_nsz != current_nsz ? candidate_nsz : strcmp(entry->name, current->name) < 0) return true;
    }
    return false;
}

size_t iz_library_filter_switch1(IzLibraryEntry *entries, size_t count) {
    size_t kept = 0;
    for (size_t i = 0; i < count; ++i) {
        const IzLibraryEntry *entry = &entries[i];
        if (iz_library_update_file(entry->name) || iz_library_addon_file(entry->name)) continue;
        if (entry->loose && iz_library_switch1_import_dir(entry->name)) continue;
        if ((entry->switch1 || entry->archive || entry->loose) && better_switch1_card(entries, count, entry))
            continue;
        if (kept != i) entries[kept] = *entry;
        ++kept;
    }
    return kept;
}

bool iz_library_cache_open(const char *self, char path[512]) {
    path[0] = 0;
    // Some menus omit argv[0] or supply only a filename.
    if (self && strncmp(self, "sdmc:/", 6)) self = NULL;
    if (!iz_app_data_prepare(self) || !iz_app_data_path(self, ".library-cache", path, 512)) return false;
    struct stat st;
    if (!mkdir(path, 0777) ||
        (errno == EEXIST && !stat(path, &st) && S_ISDIR(st.st_mode))) return true;
    path[0] = 0;
    return false;
}

bool iz_library_game_path(const char *name) {
    bool root = false;
    for (size_t i = 0; iz_library_roots[i]; ++i) {
        const size_t n = strlen(iz_library_roots[i]);
        if (!strncasecmp(name, iz_library_roots[i], n) && (!name[n] || name[n] == '/')) {
            root = true;
            break;
        }
    }
    if (!root || strpbrk(name, "\\:\t\r\n")) return false;
    while (*name) {
        const size_t n = strcspn(name, "/");
        static const char pending[] = ".brerun-pending";
        if (!n || name[0] == '.' || (n >= sizeof pending - 1 &&
            !strncasecmp(name+n-(sizeof pending-1),pending,sizeof pending-1))) return false;
        name += n;
        if (*name && !*++name) return false;
    }
    return true;
}

static bool read_index(const char *path, IzLibraryEntry **entries, size_t *count, uint64_t *generation) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    IndexHeader head;
    IzLibraryEntry *list = NULL;
    bool ok = false;
    if (fread(&head, sizeof(head), 1, file) != 1) goto done;
    const bool legacy = !memcmp(head.magic, "BRERIDX1", 8);
    const bool old_archive_routes = legacy || !memcmp(head.magic, "BRERIDX2", 8);
    const bool old_record = !memcmp(head.magic, "BRERIDX3", 8);
    const bool old_addons = old_archive_routes || old_record || !memcmp(head.magic, "BRERIDX4", 8);
    const bool old_index = old_addons || !memcmp(head.magic, "BRERIDX5", 8);
    const bool old_identity = old_index || !memcmp(head.magic, "BRERIDX6", 8) || !memcmp(head.magic, "BRERIDX7", 8);
    const bool old_platform = old_identity || !memcmp(head.magic,"BRERIDX8",8);
    if (!old_platform && memcmp(head.magic,"BRERIDX9",8)) goto done;
    /* v4 stores the part count in the four bytes that padded v3 records. */
    const size_t record_size = legacy ? offsetof(Record, display_version) :
        old_index ? offsetof(Record, nup_index) : sizeof(Record);
    if (head.count > SIZE_MAX / sizeof(*list) || head.count > (LONG_MAX - sizeof(head)) / record_size ||
        !head.generation || fseek(file, 0, SEEK_END) ||
        ftell(file) != (long)(sizeof(head) + head.count * record_size) || fseek(file, sizeof(head), SEEK_SET)) goto done;
    if (head.count && !(list = calloc((size_t)head.count, sizeof(*list)))) goto done;
    size_t kept = 0;
    for (size_t i = 0; i < head.count; ++i) {
        Record record = {0};
        if (fread(&record, record_size, 1, file) != 1) goto done;
        const bool prepared_dlc = (record.flags & LOOSE) && (record.flags & HAS_ADDONS) &&
            !(record.flags & SWITCH2_EDITION) && (record.title_id >> 56) == 4;
        if (!memchr(record.name, 0, sizeof(record.name)) || !memchr(record.title, 0, sizeof(record.title)) ||
            ((memchr(record.display_version, 0, sizeof record.display_version)==NULL) !=
                ((record.flags & FULL_VERSION)!=0)) ||
            !memchr(record.nup_index, 0, sizeof(record.nup_index)) ||
            (record.nup_index[0] && (strlen(record.nup_index) != NUP_INDEX_HEX_SIZE - 1 ||
             strspn(record.nup_index, "0123456789abcdef") != NUP_INDEX_HEX_SIZE - 1)) ||
            !iz_library_game_path(record.name) || (record.flags & ~ALL_FLAGS) ||
            ((record.flags & (NO_ADDONS | HAS_ADDONS)) && (old_addons || (!(record.flags & NUP) && !prepared_dlc))) ||
            ((record.flags & NO_ADDONS) && (record.flags & HAS_ADDONS)) ||
            ((record.flags & NUP) && (record.flags & (LOOSE | ARCHIVE | LAYERED_ONLY))) ||
            ((record.flags & ARCHIVE) && (record.flags & LOOSE)) ||
            ((record.flags & SWITCH1) && (record.flags & (NUP | LOOSE | ARCHIVE | LAYERED_ONLY))) ||
            !(record.flags & (NUP | LOOSE | ARCHIVE | SWITCH1)) || (!record.bytes && !(record.flags & LAYERED_ONLY))) goto done;
        // Old scans guessed native routing for unreadable XCI/NSP outside
        // Games/Switch1. Their program ID was not cached: let the automatic
        // startup scan reclassify these rows, preserving positive Switch 2 IDs.
        const IzArchiveKind kind = iz_archive_kind(record.name, NULL);
        if ((record.flags & ARM32) && ((record.title_id >> 56) != 1 || (record.title_id & 0xfff) ||
            (record.flags & (NUP | SWITCH2_EDITION)) || !(record.flags & (SWITCH1 | LOOSE)))) goto done;
        if ((record.flags & COLLECTION) && (!(record.flags & SWITCH1) || kind != IZ_ARCHIVE_XCI ||
            (record.title_id >> 56) != 1 || (record.title_id & 0xfff))) goto done;
        if (old_archive_routes && (record.flags & ARCHIVE) &&
            (kind == IZ_ARCHIVE_XCI || kind == IZ_ARCHIVE_NSP) &&
            (record.title_id >> 56) != 4 && (iz_library_archive_tag(record.name) >> 56) != 4) continue;
        if (old_archive_routes || old_record) record.parts = 0;
        if (record.parts > 10000) goto done;
        list[kept] = (IzLibraryEntry){.bytes = record.bytes, .title_id = record.title_id, .cover_offset = record.cover_offset,
            /* Show legacy cards immediately and refresh their metadata during the next scan. */
            .source_key = old_platform && (record.flags & NUP) ? 0 : record.source_key,
            .art_key = record.art_key, .cover_size = record.cover_size,
            .package_version = record.package_version, .parts = record.parts,
            .nup = record.flags & NUP, .loose = record.flags & LOOSE, .needs_exefs = record.flags & NEEDS_EXEFS,
            .split = record.flags & SPLIT, .incomplete = record.flags & INCOMPLETE,
            .archive = record.flags & ARCHIVE, .layered_only = record.flags & LAYERED_ONLY,
            .collection = record.flags & COLLECTION, .switch1 = record.flags & SWITCH1, .layered_prepared = record.flags & LAYERED_PREPARED,
            .switch2_edition = record.flags & SWITCH2_EDITION, .arm32 = record.flags & ARM32,
            .nup_addons = record.flags & HAS_ADDONS ? NUP_ADDONS_PRESENT :
                          record.flags & NO_ADDONS ? NUP_ADDONS_NONE : NUP_ADDONS_UNKNOWN};
        strcpy(list[kept].name, record.name);
        strcpy(list[kept].title, record.title);
        memcpy(list[kept].display_version,record.display_version,sizeof record.display_version);
        list[kept].display_version[sizeof record.display_version]=0;
        strcpy(list[kept].nup_index, record.nup_index);
        ++kept;
    }
    *entries = list;
    *count = kept;
    *generation = head.generation;
    ok = true;
done:
    fclose(file);
    if (!ok) free(list);
    return ok;
}

bool iz_library_prepared_revision(const char *relative, uint64_t title, const char *index) {
    if ((title >> 56) != 4 || !index || strlen(index) != NUP_INDEX_HEX_SIZE - 1 ||
        strspn(index, "0123456789abcdef") != NUP_INDEX_HEX_SIZE - 1) return false;
    char expected[128];
    int n = snprintf(expected, sizeof expected, IZ_INSTALL_FOLDER "/games/%016" PRIx64 "-%s", title, index);
    return n > 0 && (size_t)n < sizeof expected && !strcasecmp(relative, expected);
}

/* Older indexes omitted the label of a directly readable prepared RomFS.
 * Repair the first frame from the exact NUP revision already in memory.
 * Leave the path, source type and shortcut identity of the folder intact. */
static void cached_prepared_titles(IzLibraryEntry *games, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        IzLibraryEntry *folder = games + i;
        if (!folder->loose || folder->layered_only || folder->title[0] ||
            (folder->title_id >> 56) != 4 || folder->needs_exefs) continue;
        for (size_t j = 0; j < count; ++j) {
            const IzLibraryEntry *nup = games + j;
            if (!nup->nup || nup->incomplete || !nup->title[0] || folder->title_id != nup->title_id ||
                !iz_library_prepared_revision(folder->name, folder->title_id, nup->nup_index)) continue;
            strcpy(folder->title, nup->title);
            if (!folder->display_version[0]) strcpy(folder->display_version, nup->display_version);
            break;
        }
    }
}

bool iz_library_cache_read(const char *dir, IzLibraryEntry **entries, size_t *count, uint64_t *generation) {
    if (!*dir) return false;
    char path[544];
    bool loaded = false;
    for (int i = 0; i < 2; ++i) {
        snprintf(path, sizeof(path), "%s/index.%d", dir, i);
        IzLibraryEntry *list;
        size_t length;
        uint64_t revision;
        if (!read_index(path, &list, &length, &revision)) continue;
        if (loaded && revision <= *generation) { free(list); continue; }
        if (loaded) free(*entries);
        *entries = list;
        *count = length;
        *generation = revision;
        loaded = true;
    }
    if (loaded) cached_prepared_titles(*entries, *count);
    return loaded;
}

static bool publish(FILE *file, bool ready, const char *temporary, const char *target,
                    bool (*current)(void *), void *context) {
    if (fclose(file)) ready = false;
    if (ready && (!current || current(context))) {
        remove(target);
        if (!rename(temporary, target)) return true;
    }
    remove(temporary);
    return false;
}

typedef struct {
    char magic[8];
    uint64_t revision;
    IzLibraryFocus focus;
    BrRecent recent;
    uint32_t checksum;
} FocusRecord;

static uint32_t focus_checksum(const FocusRecord *record, size_t length) {
    const unsigned char *bytes = (const unsigned char *)record;
    uint32_t sum = UINT32_C(2166136261);
    for (size_t i = 0; i < length; ++i)
        sum = (sum ^ bytes[i]) * UINT32_C(16777619);
    return sum;
}

static void record_attempt(BrRecent *recent, const IzLibraryFocus *focus) {
    if (!focus->path[0]) return;
    uint64_t key = br_recent_key(focus->path, focus->member);
    size_t index = 0;
    while (index + 1 < BR_RECENT_CAPACITY && recent->keys[index] && recent->keys[index] != key) ++index;
    memmove(recent->keys + 1, recent->keys, index * sizeof key);
    recent->keys[0] = key;
}

static bool read_focus_slot(const char *dir, unsigned slot, FocusRecord *out) {
    char path[544];
    snprintf(path, sizeof path, "%s/focus.%u", dir, slot);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    *out = (FocusRecord){0};
    const size_t size = fread(out, 1, sizeof *out, file);
    const size_t v1 = offsetof(FocusRecord, focus.offset) + sizeof out->focus.offset;
    const size_t v2 = offsetof(FocusRecord, recent);
    bool valid = size == sizeof *out && !memcmp(out->magic, "BREFC003", 8) &&
        out->checksum == focus_checksum(out, offsetof(FocusRecord, checksum));
    const bool first = size == v1 + sizeof(uint32_t) && !memcmp(out->magic, "BREFC001", 8);
    const bool legacy = first || (size == v2 + sizeof(uint64_t) && !memcmp(out->magic, "BREFC002", 8));
    if (legacy) {
        uint32_t old_checksum;
        size_t end = first ? v1 : v2;
        memcpy(&old_checksum, (unsigned char *)out + end, sizeof old_checksum);
        valid = old_checksum == focus_checksum(out, end);
        out->recent = (BrRecent){0};
    }
    const bool ok = valid && fgetc(file) == EOF && !ferror(file) && out->revision && (out->revision & 1) == slot &&
        memchr(out->focus.path, 0, sizeof out->focus.path) &&
        (out->focus.path[0] ? iz_library_game_path(out->focus.path) : out->focus.offset == 0);
    fclose(file);
    if (ok && legacy) record_attempt(&out->recent, &out->focus);
    return ok;
}

static bool latest_focus(const char *dir, FocusRecord *latest) {
    if (!dir || !*dir || strlen(dir) >= 512) return false;
    FocusRecord candidate;
    for (unsigned i = 0; i < 2; ++i) {
        if (read_focus_slot(dir, i, &candidate) && candidate.revision > latest->revision)
            *latest = candidate;
    }
    return latest->revision != 0;
}

bool iz_library_focus_history(const char *dir, IzLibraryFocus *out, BrRecent *recent) {
    FocusRecord record = {0};
    if (!latest_focus(dir, &record) || !record.focus.path[0]) return false;
    if (recent) *recent = record.recent;
    *out = record.focus;
    return true;
}

bool iz_library_focus_read(const char *dir, IzLibraryFocus *out) {
    return iz_library_focus_history(dir, out, NULL);
}

static bool publish_focus(const char *dir, uint64_t revision, const IzLibraryFocus *focus, const BrRecent *recent) {
    FocusRecord record = {.revision = revision, .recent = *recent};
    memcpy(record.magic, "BREFC003", sizeof record.magic);
    strcpy(record.focus.path, focus->path);
    record.focus.offset = focus->offset;
    record.focus.member = focus->member;
    record.checksum = focus_checksum(&record, offsetof(FocusRecord, checksum));
    char path[544], temporary[544];
    snprintf(path, sizeof path, "%s/focus.%u", dir, (unsigned)(record.revision & 1));
    snprintf(temporary, sizeof temporary, "%s/focus.tmp", dir);
    FILE *file = fopen(temporary, "wb");
    if (!file) return false;
    const bool ready = fwrite(&record, sizeof record, 1, file) == 1 && !fflush(file) && !fsync(fileno(file));
    return publish(file, ready, temporary, path, NULL, NULL);
}

uint64_t iz_library_focus_write(const char *dir, const IzLibraryFocus *focus) {
    if (!dir || !*dir || strlen(dir) >= 512 || !memchr(focus->path, 0, sizeof focus->path) ||
        !iz_library_game_path(focus->path)) return 0;
    FocusRecord old = {0};
    if (latest_focus(dir, &old) && (old.revision == UINT64_MAX ||
        (old.focus.offset == focus->offset && old.focus.member == focus->member && !strcmp(old.focus.path, focus->path)))) return 0;
    const uint64_t revision = old.revision + 1;
    record_attempt(&old.recent, focus);
    return publish_focus(dir, revision, focus, &old.recent) ? revision : 0;
}

void iz_library_focus_cancel(const char *dir, uint64_t revision, const IzLibraryFocus *expected) {
    FocusRecord record = {0};
    if (!revision || !latest_focus(dir, &record) || record.revision != revision ||
        record.focus.member != expected->member || record.focus.offset != expected->offset || strcmp(record.focus.path, expected->path)) return;
    const unsigned slot = (unsigned)(revision & 1);
    FocusRecord previous = {0};
    IzLibraryFocus empty = {0};
    const bool found = read_focus_slot(dir, slot ^ 1, &previous);
    /* Retire this attempt in its own slot. A late cancellation must not match
       the next request, even when it opens exactly the same card. */
    if (revision <= UINT64_MAX - 2 && publish_focus(dir, revision + 2, found ? &previous.focus : &empty,
            found ? &previous.recent : &(BrRecent){0})) return;
    if (read_focus_slot(dir, slot, &record) && record.revision == revision) {
        char path[544];
        snprintf(path, sizeof path, "%s/focus.%u", dir, slot);
        remove(path);
    }
}

bool iz_library_cache_write_checked(const char *dir, const IzLibraryEntry *entries, size_t count, uint64_t *generation,
                                    bool (*current)(void *), void *context) {
    if (!*dir || *generation == UINT64_MAX) return false;
    char path[544], temporary[544];
    const IndexHeader head = {{'B','R','E','R','I','D','X','9'}, *generation + 1, count};
    snprintf(path, sizeof(path), "%s/index.%u", dir, (unsigned)(head.generation % 2));
    snprintf(temporary, sizeof(temporary), "%s/index.tmp", dir);
    FILE *file = fopen(temporary, "wb");
    if (!file) return false;
    bool ok = fwrite(&head, sizeof(head), 1, file) == 1;
    for (size_t i = 0; ok && i < count; ++i) {
        const IzLibraryEntry *entry = &entries[i];
        Record record = {.bytes = entry->bytes, .title_id = entry->title_id, .cover_offset = entry->cover_offset,
            .source_key = entry->source_key, .art_key = entry->custom_art ? entry->source_art : entry->art_key, .cover_size = entry->cover_size,
            .package_version = entry->package_version, .parts = entry->parts,
            .flags = (entry->nup ? NUP : 0) | (entry->loose ? LOOSE : 0) | (entry->needs_exefs ? NEEDS_EXEFS : 0) |
                     (entry->split ? SPLIT : 0) | (entry->incomplete ? INCOMPLETE : 0) |
                     (entry->archive ? ARCHIVE : 0) | (entry->layered_only ? LAYERED_ONLY : 0) |
                     (entry->switch1 ? SWITCH1 : 0) | (entry->switch2_edition ? SWITCH2_EDITION : 0) |
                     (entry->layered_prepared ? LAYERED_PREPARED : 0) | (entry->collection ? COLLECTION : 0) | (entry->arm32 ? ARM32 : 0) |
                     (entry->nup_addons == NUP_ADDONS_PRESENT ? HAS_ADDONS : entry->nup_addons == NUP_ADDONS_NONE ? NO_ADDONS : 0)};
        if (!memchr(entry->name,0,sizeof entry->name) ||
            !memchr(entry->title,0,sizeof entry->title) ||
            !memchr(entry->nup_index,0,sizeof entry->nup_index)) { ok=false; break; }
        strcpy(record.name, entry->name);
        strcpy(record.title, entry->title);
        size_t length=0;
        while (length<sizeof entry->display_version && entry->display_version[length]) ++length;
        if (length>sizeof record.display_version) { ok=false; break; }
        if (length==sizeof record.display_version) record.flags|=FULL_VERSION;
        memcpy(record.display_version,entry->display_version,length);
        strcpy(record.nup_index, entry->nup_index);
        ok = fwrite(&record, sizeof(record), 1, file) == 1;
    }
    if (!publish(file, ok, temporary, path, current, context)) return false;
    *generation = head.generation;
    return true;
}

bool iz_library_cache_write(const char *dir, const IzLibraryEntry *entries, size_t count, uint64_t *generation) {
    return iz_library_cache_write_checked(dir, entries, count, generation, NULL, NULL);
}

static void art_path(char path[544], const char *dir, uint64_t key) {
    snprintf(path, 544, "%s/%016" PRIx64 ".rgba", dir, key);
}

bool iz_library_cover_exists(const char *dir, uint64_t key) {
    if (!*dir || !key) return false;
    char path[544];
    struct stat st;
    art_path(path, dir, key);
    return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size > (long)sizeof(ArtHeader);
}

bool iz_library_cover_read(const char *dir, uint64_t key, Cover *cover) {
    if (!*dir || !key) return false;
    char path[544];
    art_path(path, dir, key);
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    ArtHeader head;
    bool ok = fread(&head, sizeof(head), 1, file) == 1 && !memcmp(head.magic, "BRERART1", 8) && head.key == key &&
              head.width && head.width <= 512 && head.height && head.height <= 512;
    const size_t bytes = ok ? (size_t)head.width * head.height * 4 : 0;
    unsigned char *pixels = ok ? malloc(bytes) : NULL;
    ok = pixels && fread(pixels, 1, bytes, file) == bytes && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    if (!ok) { free(pixels); return false; }
    cover_clear(cover);
    *cover = (Cover){pixels, (int)head.width, (int)head.height};
    return true;
}

bool iz_library_cover_write(const char *dir, uint64_t key, const Cover *cover) {
    if (!*dir || !key || !cover->pixels || cover->width <= 0 || cover->width > 512 ||
        cover->height <= 0 || cover->height > 512) return false;
    char path[544], temporary[544];
    art_path(path, dir, key);
    snprintf(temporary, sizeof(temporary), "%s/art.tmp", dir);
    const ArtHeader head = {{'B','R','E','R','A','R','T','1'}, key, (uint32_t)cover->width, (uint32_t)cover->height};
    FILE *file = fopen(temporary, "wb");
    if (!file) return false;
    const size_t bytes = (size_t)head.width * head.height * 4;
    const bool ok = fwrite(&head, sizeof(head), 1, file) == 1 && fwrite(cover->pixels, 1, bytes, file) == bytes;
    return publish(file, ok, temporary, path, NULL, NULL);
}

void iz_library_cover_forget(const char *dir, uint64_t key) {
    if (!*dir || !key) return;
    char path[544];
    art_path(path, dir, key);
    remove(path);
}
