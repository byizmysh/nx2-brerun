// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdbool.h>
#include "layered/upstream/lfs_run.h"

// Observing a worker's snapshot may revoke an existing grant, never create one.
static inline void br_accept_host(LfsSupport *cached, IzPathHost *grant, LfsSupport live) {
    live.confirmed_paths=iz_path_same_host(*grant,iz_path_host(&live));
    if (!live.confirmed_paths) *grant=(IzPathHost){0};
    *cached=live;
}

// Pure card query. Only the external LayeredFS route needs protocol 14 and
// validation of the installed host pair by the normal preparation worker.
static inline const char *br_route_issue(const LfsSupport *host, bool recovery,
                                         bool layered, bool external) {
    if (!layered) return NULL;
    if (recovery) return "Donor pending · ZL Diagnostics";
    if (!host || !host->answered) return "Check kaiHEN in Diagnostics";
    if (!host->usable) return "LayeredFS unavailable · Check host";
    if (!external) return NULL;
    if (host->protocol!=14) return "External paths unavailable · Use microSD";
    if (!iz_path_host(host).pid) return "External host unknown · Check kaiHEN";
    if (!host->confirmed_paths) return "External paths · A to check";
    return NULL;
}
