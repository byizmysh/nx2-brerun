// The same catalog and selection code used by the on-console menu.
#include "../src/layered/home_catalog.h"
#include <switch.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>
static int format;

static const uint64_t game = UINT64_C(0x010013c00e930000), edition = UINT64_C(0x040013c00e930000);
static bool unavailable, listing_failure, unknown_name, only_patch, changed, empty, absent_base;
Result nsInitialize(void) { return unavailable; }
void nsExit(void) {}
Result nsListApplicationRecord(NsApplicationRecord *out, s32 size, s32 offset, s32 *count) {
    assert(size == 32);
    if (!offset) {
        for (int i = 0; i < size; ++i) out[i].application_id = i == 2 ? UINT64_C(0x0100000000001001) : game;
        *count = size;
    } else {
        if (listing_failure) return 1;
        out[0].application_id = edition; *count = 1;
    }
    return 0;
}
Result nsGetApplicationControlData(int source, uint64_t id, NsApplicationControlData *out, size_t room, u64 *size) {
    (void)source; assert(room >= sizeof *out);
    if (unknown_name) return 1;
    memset(out,0,sizeof *out);
    if (format && id==edition) {
        NacpLanguageEntry text[32]={0};
        strcpy(text[format==2 ? 31 : 0].name,"Edition™ 日本語");
        if (format==4) {
            strcpy(text[0].name,"\xff\xfe");
            memset(text[1].name,'A',126);
            strcpy(text[1].name+126,"界");
        }
        out->nacp.titles_data_format=1;
        z_stream z={.next_in=(Bytef *)text,.avail_in=sizeof text,
            .next_out=out->nacp.lang_data.compressed_data.buffer,.avail_out=0x2ffe};
        assert(deflateInit2(&z,6,Z_DEFLATED,-15,8,Z_DEFAULT_STRATEGY)==Z_OK);
        assert(deflate(&z,Z_FINISH)==Z_STREAM_END);
        out->nacp.lang_data.compressed_data.buffer_size=z.total_out-(format==3);
        deflateEnd(&z);
    } else strcpy(out->nacp.lang_data.lang[0].name, id==game?"Original":"Edition");
    *size = sizeof *out; return 0;
}
Result nacpGetLanguageEntry(NacpStruct *control,NacpLanguageEntry **entry) {
    assert(!control->titles_data_format);
    *entry = control->lang_data.lang; return 0;
}
Result nsListApplicationContentMetaStatus(uint64_t id, s32 offset, NsApplicationContentMetaStatus *out, s32 size, s32 *count) {
    assert(id == game && size == 32);
    if (empty) { *count = 0; return 0; }
    if (!offset) {
        for (int i = 0; i < size; ++i)
            out[i] = (NsApplicationContentMetaStatus){only_patch ? NcmContentMetaType_Patch : NcmContentMetaType_Application,
                absent_base ? 0 : NcmStorageId_GameCard,0,game};
        *count = size;
    } else {
        if (listing_failure) return 1;
        out[0] = (NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,65536,game+0x800};
        out[1] = (NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,changed ? 196608u : 131072u,edition+0x800};
        out[2] = (NsApplicationContentMetaStatus){NcmContentMetaType_Patch,NcmStorageId_SdCard,1,edition+0x1800};
        *count = 3;
    }
    return 0;
}

int main(void) {
    assert(iz_home_titles_refresh() && iz_home_titles_count() == 2);
    assert(iz_home_title_at(0)->id == edition && iz_home_title_at(1)->id == game);
    for (format=1;format<=4;++format) {
        assert(iz_home_titles_refresh());
        const char *label=iz_home_title_at(0)->name;
        if (format==3) assert(!strcmp(label,"040013C00E930000"));
        else if (format==4) assert(strlen(label)==126 && strspn(label,"A")==126);
        else assert(!strcmp(label,"Edition™ 日本語"));
    }
    format=0;
    unknown_name = true;
    assert(iz_home_titles_refresh() && !strcmp(iz_home_title_at(0)->name,"010013C00E930000"));
    assert(iz_home_versions_refresh(game) && iz_home_versions_count() == 3);
    IzHomeRevision active = *iz_home_version_at(2);
    assert(iz_home_version_current(0) && !iz_home_version_current(1) && iz_home_version_current(2));
    assert(active.program == edition && active.patch && active.version == 131072);
    assert(iz_home_version_matches(game, &active));
    changed = true; assert(!iz_home_version_matches(game, &active));
    changed = false; only_patch = true; assert(!iz_home_version_matches(game, &active));
    only_patch = false; absent_base = true; assert(!iz_home_version_matches(game, &active));
    absent_base = false; listing_failure = true;
    assert(!iz_home_titles_refresh() && !iz_home_titles_count());
    assert(!iz_home_versions_refresh(game) && !iz_home_versions_count());
    listing_failure = false; empty = true;
    assert(iz_home_versions_refresh(game) && !iz_home_versions_count() && !iz_home_version_matches(game,&active));
    unavailable = true; assert(!iz_home_titles_refresh() && !iz_home_versions_refresh(game));
    iz_home_catalog_close();
    assert(!iz_home_title_at(-1) && !iz_home_version_at(0) && !iz_home_version_current(5));
}
