// SPDX-License-Identifier: GPL-2.0-only
// Only the public catalog and a validated code go over the network.
// Nothing from a game image, the SD path, or a user's alias is sent.
static void fetch(BrArtRequest *r, Buffer *b,CURL *curl) {
    r->result=0;
    r->not_found=false;
    r->status="Could not reach GameTDB. Check Wi-Fi or use a local cover.";
    if (!configure(curl,b)) return;
    if (!*r->code) {
        if (get(curl,b,"https://www.gametdb.com/switchtdb.txt?LANG=EN",2*COVER_BYTES_LIMIT)!=200) return;
        if (!br_card_find(r->code,r->title,b->bytes,b->used)) {
            r->status="No unique match. Enter the GameTDB code.";
            return;
        }
    }
    char code[6];
    if (!br_card_code(code,r->code)) return;
    static const char *const regions[]={"","US","EN","JA","FR","DE","ES","IT","KO","PT","RU","ZH"};
    static const char *const folders[]={"cover","coverM","coverHQ"};
    _Static_assert(sizeof regions/sizeof *regions==BR_ART_REGIONS,"region choices");
    _Static_assert(sizeof folders/sizeof *folders==BR_ART_QUALITIES,"cover sizes");
    BrLibraryPrefs prefs=br_preferences_valid(r->preferences) ? r->preferences : (BrLibraryPrefs){0};
    // Keep the five original fallback regions. Only the first gets larger requests.
    unsigned first=prefs.region ? prefs.region : 1;
    bool oversized=false;
    for (unsigned i=0;i<=5;i++) {
        if (i==first) continue;
        for (int q=i ? 0 : (int)prefs.quality;q>=0;q--) {
            char url[160];
            snprintf(url,sizeof url,"https://art.gametdb.com/switch/%s/%s/%s.jpg",folders[q],regions[i ? i : first],code);
            long status=get(curl,b,url,COVER_BYTES_LIMIT);
            if (atomic_load(&r->cancel)) return;
            if (status==-1) { oversized=true; continue; }
            if (status==404) continue;
            if (status!=200) return;
            r->result=br_card_import(r->dir,b->bytes,b->used);
            r->status=r->result ? "Cover saved." : "Invalid image or SD write failed.";
            return;
        }
    }
    r->not_found=true;
    r->status=oversized ? "No available cover fits the 1 MiB limit." : "No cover available for this code.";
}
