#include "session.h"
#include "../settings.h"
#include "../embedded_assets.h"

void iz_layered_measure_space(IzLayeredSession *l, const char *app) {
    const IzSpaceAmount zero = {.kind = IZ_SPACE_ESTIMATE};
    IzPreparationSpace plan = {.imported = zero, .temporary = zero};
    if (l->folder[0]) {
        plan.prepared = zero;
    } else if (l->nsz && !l->nsz_cache[0]) {
        if (l->import_bytes) plan.imported = (IzSpaceAmount){l->import_bytes, IZ_SPACE_ESTIMATE};
        else plan.imported = (IzSpaceAmount){0};
        plan.prepared = iz_space_first_kit(l->import_bytes, l->import_exefs_bytes);
    } else if (l->copy_bytes) {
        plan.prepared = (IzSpaceAmount){l->copy_bytes, IZ_SPACE_ESTIMATE};
    }

    plan.mods = iz_space_mod_files(l->data, l->clean_once);
    const bool reviewed = l->preview_ready && l->preview.donor;
    const uint64_t donor = reviewed ? l->preview.donor :
        l->settings.mode == IZ_DONOR_TITLE ? l->settings.donor : 0;
    const bool self = donor && l->id && (donor & ~UINT64_C(0xfff)) == (l->id & ~UINT64_C(0xfff));
    const bool direct = reviewed ? l->preview.sdsaves :
        donor && !self && iz_layered_card_saves(l) && l->fallback_donor != donor;
    l->space_checks_donor = !reviewed && !self;
    if (self && !l->settings.self_slot) plan.saves = zero;
    else if (direct && l->profile_slot >= 0)
        plan.saves = iz_space_slot_files(l->data, iz_layered_effective_slot(l));
    /* The allocation limits in a donor preview describe capacity, not the
     * bytes stored there. The exchange route measures those saves at launch. */

    if ((l->nsz && iz_game_language_code(iz_switch1_game_language(app, l->id))) ||
        (iz_layered_switch2_session(l) && iz_game_language_code(iz_game_language(app, l->id)))) {
        /* The language override may temporarily expand a compressed resource. */
        plan.temporary = (IzSpaceAmount){0};
    } else if (l->metadata.kind == 4 && l->settings.overlay32 && !l->external.title) {
        plan.temporary = (IzSpaceAmount){BR_OVERLAY32_BYTES, IZ_SPACE_LIMIT};
    } else if (!self && iz_layered_standin_on(l)) {
        size_t bytes;
        iz_embedded_standin(&bytes);
        if ((l->id >> 56) == 4 && (direct || !reviewed)) {
            size_t native_bytes;
            iz_embedded_device_standin(&native_bytes);
            if (native_bytes > bytes) bytes = native_bytes;
        }
        if (l->metadata.kind == 2 && l->metadata.nup_index[0]) {
            size_t addon_bytes;
            iz_embedded_addon_standin(&addon_bytes);
            if (addon_bytes > bytes) bytes = addon_bytes;
        }
        plan.temporary = (IzSpaceAmount){bytes, IZ_SPACE_LIMIT};
    }
    plan.total = iz_space_total(&plan);
    l->space = plan;
    l->free_known = iz_layered_free_space(&l->free_bytes);
}
