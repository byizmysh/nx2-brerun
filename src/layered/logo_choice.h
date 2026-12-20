// SPDX-License-Identifier: GPL-2.0-only
// Called only by the preview, after the normal choice. The launch rechecks
// the exact HOME record shown to the user. Never redirect a confirmed choice.
static u64 preview_logo_choice(const LfsGame *game, LfsPreview *preview, u64 first) {
    const bool automatic = game->mode == MODE_AUTO ||
        (game->mode == MODE_TITLE && game->prefer_running && first == host);
    if (!automatic || !lfs_native_switch2(game->title, game->kind) || game->external ||
        game->fallback_donor || game->svc_ok || is_self(first) ||
        !br_donor_logo_risk(preview->game_logo, preview->startup_user)) return first;
    const bool sd = card_saves_for(first);
    if ((!preview->requested_srs && !preview->requested_stack) ||
        (game->sdsaves && !sd) || (!sd && !need_save && !need_journal)) return first;

    // Avoid turning an unusual logo conflict into a full storage scan.
    // Time bounds admission of another check, not an already running OS call.
    const u64 start = armGetSystemTick();
    int reads = 0, checks = 0;
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < lfs_n; ++i) {
            u64 id = lfs_ids[i];
            if (id == first || is_self(id) || (id >> 56) != (pass ? 1u : 4u) || !listed(id)) continue;
            if (checks == 2 || reads == 16 || armTicksToNs(armGetSystemTick() - start) >= 180000000) goto done;
            ++reads;
            if (!control_of(id, NsApplicationControlSource_CacheOnly) ||
                br_logo_policy(ctl->nacp.logo_handling) != BR_LOGO_AUTO) continue;
            if (armTicksToNs(armGetSystemTick() - start) >= 180000000) goto done;
            const u64 program = switch2_program(game->kind, game->title, id);
            if ((program >> 56) != 4 || is_self(program) || !donor_available(id, program)) continue;
            ++checks;
            if (!allowed(id, 1) || donor_fit(id) != IZ_DONOR_MEMORY_FITS || card_saves_for(id) != sd) continue;
            if (!sd) {
                u64 size, journal;
                if (!save_sizes(id, &size, &journal) || size < need_save || journal < need_journal) continue;
            }
            char services[sizeof preview->services], name[sizeof preview->name];
            if (game_services_missing(id, services, sizeof services)) continue;
            LfsStartupUser user;
            name_and_user_of(id, name, sizeof name, &user);
            if (!user.read || user.logo != BR_LOGO_AUTO) continue;
            preview->startup_user = user;
            snprintf(preview->name, sizeof preview->name, "%s", name);
            say("Automatic: %016llx handles its own startup logo. Selected %016llx with automatic logo handling and the same save route.\n",
                (unsigned long long)first, (unsigned long long)id);
            return id;
        }
    }
done:
    say("Automatic: keeping %016llx. No verified alternative for the startup logo. %s\n",
        (unsigned long long)first, BR_LOGO_TIP);
    return first;
}
