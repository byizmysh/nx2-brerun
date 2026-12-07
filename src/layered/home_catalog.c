// SPDX-License-Identifier: GPL-2.0-or-later
#include "home_catalog.h"
#include "../boot.h"
#include <switch.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static IzHomeTitle *titles;
static int title_count;
typedef struct { IzHomeRevision *rows; int count; bool has_base; } Versions;
static Versions versions;

static bool program_id(uint64_t id) {
    return !(id & 0xfff) && iz_program_platform(id) != IZ_HOST_UNKNOWN;
}

static void *grow(void *buffer, int count, int *capacity, size_t item_size) {
    if (count < *capacity) return buffer;
    if (*capacity > INT_MAX / 2) return NULL;
    int next = *capacity ? *capacity * 2 : 32;
    if ((size_t)next > SIZE_MAX / item_size) return NULL;
    void *p = realloc(buffer, (size_t)next * item_size);
    if (p) *capacity = next;
    return p;
}

static int title_order(const void *a, const void *b) {
    const IzHomeTitle *left = a, *right = b;
    int by_name = strcasecmp(left->name, right->name);
    if (by_name) return by_name;
    return (left->id > right->id) - (left->id < right->id);
}

static void title_name(IzHomeTitle *entry, NsApplicationControlData *control, size_t capacity) {
    snprintf(entry->name, sizeof entry->name, "%016llX", (unsigned long long)entry->id);
    if (!control) return;
    u64 size = 0;
    Result rc = nsGetApplicationControlData(NsApplicationControlSource_Storage, entry->id, control, capacity, &size);
    if (R_FAILED(rc) || size < sizeof control->nacp || size > capacity) return;
    NacpLanguageEntry *language = NULL;
    if (R_SUCCEEDED(nacpGetLanguageEntry(&control->nacp, &language)) && language && language->name[0])
        snprintf(entry->name, sizeof entry->name, "%.*s", (int)sizeof entry->name - 1, language->name);
}

bool iz_home_titles_refresh(void) {
    free(titles);
    titles = NULL;
    title_count = 0;
    if (R_FAILED(nsInitialize())) return false;
    const size_t control_room = sizeof(NacpStruct) + (4u << 20);
    NsApplicationControlData *control = malloc(control_room);
    bool ok = true;
    int capacity = 0;
    for (s32 offset = 0; ok;) {
        NsApplicationRecord records[32];
        s32 count = 0;
        if (R_FAILED(nsListApplicationRecord(records, 32, offset, &count)) || count < 0 || count > 32) { ok = false; break; }
        for (s32 i = 0; i < count; ++i) {
            uint64_t id = records[i].application_id;
            if (!program_id(id)) continue;
            int j = 0;
            while (j < title_count && titles[j].id != id) ++j;
            if (j < title_count) continue;
            IzHomeTitle *list = grow(titles, title_count, &capacity, sizeof *titles);
            if (!list) { ok = false; break; }
            titles = list;
            IzHomeTitle *entry = &titles[title_count++];
            entry->id = id;
            title_name(entry, control, control_room);
        }
        if (count < 32) break;
        if (offset > INT_MAX - count) { ok = false; break; }
        offset += count;
    }
    free(control);
    nsExit();
    if (!ok) { free(titles); titles = NULL; title_count = 0; }
    else if (title_count > 1) qsort(titles, title_count, sizeof *titles, title_order);
    return ok;
}

static bool same_revision(const IzHomeRevision *a, const IzHomeRevision *b) {
    return a->program == b->program && a->version == b->version && a->patch == b->patch;
}

static int version_order(const void *a, const void *b) {
    const IzHomeRevision *x = a, *y = b;
    if (x->program != y->program) return x->program < y->program ? -1 : 1;
    if (x->patch != y->patch) return x->patch ? -1 : 1;
    return x->version == y->version ? 0 : x->version > y->version ? -1 : 1;
}

static bool read_versions(uint64_t title, Versions *out) {
    if (!program_id(title) || R_FAILED(nsInitialize())) return false;
    bool ok = true;
    int capacity = 0;
    for (s32 offset = 0; ok;) {
        NsApplicationContentMetaStatus records[32];
        s32 count = 0;
        if (R_FAILED(nsListApplicationContentMetaStatus(title, offset, records, 32, &count)) || count < 0 || count > 32) { ok = false; break; }
        for (s32 i = 0; i < count; ++i) {
            const NsApplicationContentMetaStatus *record = &records[i];
            if (record->meta_type != NcmContentMetaType_Application && record->meta_type != NcmContentMetaType_Patch) continue;
            if (record->storageID != NcmStorageId_BuiltInUser && record->storageID != NcmStorageId_SdCard &&
                record->storageID != NcmStorageId_GameCard) continue;
            const uint64_t program = record->application_id & ~UINT64_C(0xfff);
            if (!program_id(program) || ((program ^ title) & UINT64_C(0x00fffffffffff000))) continue;
            IzHomeRevision row = {program, record->version, record->meta_type == NcmContentMetaType_Patch};
            if (!row.patch) out->has_base = true;
            int j = 0;
            while (j < out->count && !same_revision(&out->rows[j], &row)) ++j;
            if (j != out->count) continue;
            IzHomeRevision *list = grow(out->rows, out->count, &capacity, sizeof *out->rows);
            if (!list) { ok = false; break; }
            out->rows = list;
            out->rows[out->count++] = row;
        }
        if (count < 32) break;
        if (offset > INT_MAX - count) { ok = false; break; }
        offset += count;
    }
    nsExit();
    if (ok && out->count > 1) qsort(out->rows, out->count, sizeof *out->rows, version_order);
    if (!ok) { free(out->rows); *out = (Versions){0}; }
    return ok;
}

bool iz_home_versions_refresh(uint64_t title) {
    free(versions.rows);
    versions = (Versions){0};
    return read_versions(title, &versions);
}

static bool current(const Versions *v, int index) {
    return v->has_base && index >= 0 && index < v->count &&
        (!index || v->rows[index-1].program != v->rows[index].program);
}

bool iz_home_version_matches(uint64_t title, const IzHomeRevision *selected) {
    Versions fresh = {0};
    if (!selected || !read_versions(title, &fresh)) return false;
    bool match = false;
    for (int i = 0; i < fresh.count; ++i)
        if (current(&fresh, i) && same_revision(&fresh.rows[i], selected)) { match = true; break; }
    free(fresh.rows);
    return match;
}

int iz_home_titles_count(void) { return title_count; }
const IzHomeTitle *iz_home_title_at(int i) { return i >= 0 && i < title_count ? &titles[i] : NULL; }
int iz_home_versions_count(void) { return versions.count; }
const IzHomeRevision *iz_home_version_at(int i) { return i >= 0 && i < versions.count ? &versions.rows[i] : NULL; }
bool iz_home_versions_have_base(void) { return versions.has_base; }
bool iz_home_version_current(int i) { return current(&versions, i); }
void iz_home_catalog_close(void) {
    free(titles); titles = NULL; title_count = 0;
    free(versions.rows); versions = (Versions){0};
}
