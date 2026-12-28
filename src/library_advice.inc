// SPDX-License-Identifier: GPL-2.0-only
// Determine the default action even when the one-shot alternative is hidden.
static bool br_library_layered(const Browser *b, const Entry *e) {
    if (e->arm32) return true;
    if ((e->switch1 || e->loose) && switch1_can_direct(e)) return b->original_global_settings.layered1;
    if (!game_is_switch2(e)) return e->switch1 || e->layered_only;
    return b->card_ready && b->card_details.route_known && !b->card_details.direct;
}

static const char *br_library_issue(const Browser *b, const Entry *e) {
    if (b->view!=VIEW_LIBRARY || !e || e->directory || library_needs_details(b,e)) return NULL;
#ifndef IZ_PREVIEW
    return br_route_issue(&b->layered.support,b->recovery_retry,br_library_layered(b,e),false);
#else
    return b->recovery_retry && br_library_layered(b,e) ? "Donor pending · ZL Diagnostics" : NULL;
#endif
}

#ifndef IZ_PREVIEW
static void br_publish_host(Browser *b, LfsSupport live) {
    br_accept_host(&b->layered.support,&b->layered.paths_grant,live);
    b->session_paths=b->layered.support.confirmed_paths;
    b->quick_layered=b->host_platform==IZ_HOST_SWITCH2 && live.answered && live.usable;
}
#endif

// The scan worker owns the staging book until its release/acquire handoff.
// A result entered in Diagnostics always wins over an older scan in flight.
static BrPlayBook br_reports;
#ifndef IZ_PREVIEW
static BrPlayBook br_scanned_reports;
#endif
static const char *br_report_format(const Entry *e) {
    if (e->nup) return "NUP";
    if (e->loose || e->layered_only) return "RomFS";
    switch (iz_archive_kind(e->name,NULL)) {
        case IZ_ARCHIVE_XCI: return "XCI";
        case IZ_ARCHIVE_NSZ: return "NSZ";
        case IZ_ARCHIVE_NSP: return "NSP";
        default: return "Archive";
    }
}

static const char *br_card_report(const Browser *b,const Entry *e,char line[96]) {
    if (!br_reports.count || !b->card_ready || !e || !e->title_id || e->directory ||
        b->view!=VIEW_LIBRARY || library_needs_details(b,e)) return NULL;
    const IzGameCardDetails *d=&b->card_details;
    if (game_is_switch2(e) && !d->route_known) return NULL;
    bool patch=!e->nup && d->active_revision && d->active_revision<=UINT64_C(0x100000000);
    const BrPlayNote *note=br_play_latest(&br_reports,e->title_id,br_library_layered(b,e),
        game_is_switch2(e),br_report_format(e),patch?d->active_version:e->display_version,
        patch?(unsigned)(d->active_revision-1):e->package_version);
    if (!note) return NULL;
    char host[32];
    if (note->host==b->host_program_id) strcpy(host,"this host");
    else snprintf(host,sizeof host,"%016llX",(unsigned long long)note->host);
    snprintf(line,96,"%s · %s · %s",note->outcome==6?"Reloaded":note->outcome==5?"Saved":"Played",
        note->layered?"LayeredFS":"Direct",host);
    return line;
}
