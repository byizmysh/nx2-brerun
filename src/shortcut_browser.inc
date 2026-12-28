/* Only the regular SD library publishes shortcuts. The browser remains the launch owner. */
static void shortcut_digest(const char *source, char out[33]) {
    unsigned char hash[32];
    sha256CalculateHash(hash, source, strlen(source));
    for (size_t i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", hash[i]);
}

static void shortcut_text(char *dst, size_t capacity, const char *src) {
    // A single invalid title would cause IZ2S to reject the entire catalog.
    // Keep valid code points intact, including at a field boundary.
    if (!capacity) return;
    const unsigned char *p = (const unsigned char *)src;
    size_t n = 0;
    while (*p && n + 1 < capacity) {
        if (*p < 128) {
            dst[n++] = *p < 32 || *p == 127 ? ' ' : (char)*p;
            ++p;
            continue;
        }
        const unsigned bytes = *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
        bool valid = *p >= 0xc2 && *p <= 0xf4 &&
            !((*p == 0xe0 && p[1] < 0xa0) || (*p == 0xed && p[1] >= 0xa0) ||
              (*p == 0xf0 && p[1] < 0x90) || (*p == 0xf4 && p[1] >= 0x90));
        for (unsigned i = 1; valid && i < bytes; ++i) valid = (p[i] & 0xc0) == 0x80;
        if (!valid) {
            dst[n++] = '?';
            ++p;
            continue;
        }
        if (bytes >= capacity - n) break;
        memcpy(dst + n, p, bytes);
        n += bytes;
        p += bytes;
    }
    dst[n] = 0;
}

static void describe_shortcut(const Entry *game, IzShortcut *entry) {
    *entry = (IzShortcut){.available = 1};
    entry->platform = game->switch2_edition ? 3 : game_is_switch2(game) ? 2 : 1;
    const unsigned source = game->nup ? 1 : game->loose ? 2 : 3;
    char data[768];
    snprintf(entry->title_id, sizeof entry->title_id, "%016" PRIx64, game->title_id);
    // The original catalog used discriminator 2 for every NUP. Keep IDs
    // stable across a platform correction, including explicit pin exceptions.
    snprintf(data, sizeof data, "%u/%u/%s/%s", game->nup ? 2u : entry->platform, source, entry->title_id,
             game->nup_index[0] ? game->nup_index : game->name);
    shortcut_digest(data, entry->id);
    shortcut_text(entry->title, sizeof entry->title, display_name(game));
    if (!entry->title[0]) strcpy(entry->title, entry->title_id);
    shortcut_text(entry->version, sizeof entry->version, game->display_version);
    snprintf(data, sizeof data, "%s/%u/%s/%" PRIu64 "/%u/%" PRIu64, entry->id,
             game->package_version, entry->version, game->bytes, game->parts,
             game->nup_index[0] ? UINT64_C(0) : game->source_key);
    shortcut_digest(data, entry->revision);
}

static const Entry *shortcut_game(const Browser *b, const IzShortcut *entry, IzShortcut *described) {
    const Entry *match = NULL;
    const uint64_t title = strtoull(entry->title_id, NULL, 16);
    for (size_t i = 0; i < b->count; ++i) {
        const Entry *candidate = &b->items[i];
        if (candidate->title_id != title || !game_option_available(candidate, GAME_OPTION_IZ2S)) continue;
        IzShortcut found;
        describe_shortcut(candidate, &found);
        if (strcmp(entry->id, found.id)) continue;
        if (match) return NULL;
        match = candidate;
        *described = found;
    }
    return match;
}

static IzShortcuts *load_shortcuts(int *status) {
    IzShortcuts *list = malloc(sizeof *list);
    *status = list ? iz_shortcuts_read(list) : IZ_SHORTCUT_INVALID;
    return list;
}

static void set_detail_list(Browser *b, IzShortcuts *list) {
    free(b->detail_list);
    b->detail_list = list;
    b->details_due = 0;
    if (list)
        for (size_t i = 0; i < list->count; ++i)
            if (list->entries[i].available) b->details_due |= UINT64_C(1) << i;
}

static bool export_shortcut_icon(const char *cache, const char *keys, const Entry *game, IzShortcut *entry) {
    Cover cover = {0};
    char path[512];
    if (!iz_library_cover_read(cache, game->art_key, &cover) &&
        (!join_path(path, sd_root, game->name) || !read_game_cover(keys, game, path, &cover))) return true;
    unsigned char *rgba = malloc(IZ_SHORTCUT_ICON_BYTES);
    const int side = cover.width < cover.height ? cover.width : cover.height;
    if (rgba && side > 0) {
        const int x0 = (cover.width - side) / 2, y0 = (cover.height - side) / 2;
        for (int y = 0; y < 96; ++y)
            for (int x = 0; x < 96; ++x)
                memcpy(rgba + 4 * (y * 96 + x),
                       cover.pixels + 4 * ((y0 + y * side / 96) * cover.width + x0 + x * side / 96), 4);
    }
    const bool ready = rgba && side > 0 && iz_shortcut_icon(entry, rgba);
    free(rgba);
    cover_clear(&cover);
    return ready;
}

// Manual pins survive library moves and temporary unavailability. Inherited
// pins are a projection of the last complete scan, never a list of new rules.
static bool fill_shortcuts(const Browser *b, const IzPinRules *pins, IzShortcuts *old, IzShortcuts *next) {
    const bool all = b->original_global_settings.iz2s_all;
    for (int pass = 0; pass < 2; ++pass) {
        const int mode = pass ? IZ_PIN_DEFAULT : IZ_PIN_ALWAYS;
        if (pass ? !all : !pins->count) continue;
        // Retain the current order within each group. An explicit pin may
        // displace an automatic one when the v1 catalog is full.
        for (size_t i = 0; i < old->count; ++i) {
            const IzShortcut *prior = &old->entries[i];
            if (iz_pin_get(pins, prior->id) != mode) continue;
            IzShortcut current;
            if (!shortcut_game(b, prior, &current)) {
                if (mode == IZ_PIN_DEFAULT) continue;
                current = *prior;
                current.available = 0;
            } else if (!strcmp(prior->revision, current.revision)) {
                strcpy(current.icon, prior->icon);
                if (!strcmp(prior->confirmed, IZ_NUP_VERSION)) strcpy(current.confirmed, prior->confirmed);
            }
            if (next->count == IZ_SHORTCUT_LIMIT) return false;
            next->entries[next->count++] = current;
        }
        for (size_t i = 0; i < b->count; ++i) {
            const Entry *game = &b->items[i];
            if (!game_option_available(game, GAME_OPTION_IZ2S)) continue;
            IzShortcut candidate, unique;
            describe_shortcut(game, &candidate);
            if (iz_pin_get(pins, candidate.id) != mode || iz_shortcut_find(old, candidate.id) ||
                !shortcut_game(b, &candidate, &unique)) continue;
            if (next->count == IZ_SHORTCUT_LIMIT) return false;
            next->entries[next->count++] = unique;
        }
    }
    return true;
}

static void shortcut_label(Browser *b, const IzShortcut *game, IzShortcuts *list, const IzPinRules *pins) {
    const IzShortcut *entry = iz_shortcut_find(list, game->id);
    b->shortcut_rule = iz_pin_get(pins, game->id);
    b->shortcut_published = entry != NULL;
    const char *mode = b->shortcut_rule == IZ_PIN_DEFAULT ? "Global" :
        b->shortcut_rule == IZ_PIN_ALWAYS ? "Always pin" : "Always hide";
    const char *state = !entry ? (b->shortcut_rule == IZ_PIN_DEFAULT && b->original_global_settings.iz2s_all ?
        (list->count == IZ_SHORTCUT_LIMIT ? "Panel full (64)" : "Not pinned") : "Hidden") :
        !entry->available ? "Unavailable" :
        !strcmp(entry->confirmed, IZ_NUP_VERSION) && !strcmp(entry->revision, game->revision) ?
        "Pinned · User confirmed" : "Pinned · Unverified";
    snprintf(b->shortcut_status, sizeof b->shortcut_status, "%s · %s", mode, state);
}

static void sync_shortcuts(Browser *b, u64 keys) {
    char *message = keys ? b->shortcut_status : b->shortcut_feedback;
    size_t room = keys ? sizeof b->shortcut_status : sizeof b->shortcut_feedback;
    *message = 0;
    if (!b->iz2s_menu || b->view != VIEW_LIBRARY || !b->library_scan_complete || b->original_global_settings.route_error) {
        snprintf(message, room, "Refresh the library and check library.cfg on microSD.");
        return;
    }
    int status;
    IzShortcuts *old = load_shortcuts(&status), *next = calloc(1, sizeof *next);
    IzPinRules *pins = malloc(sizeof *pins);
    const char *error = "Could not read IZ2S shortcut settings. Check the SD card.";
    if (status == IZ_SHORTCUT_INVALID || !pins || !next) goto done;
    const int rules = iz_pins_read(pins, old);
    if (rules == IZ_SHORTCUT_INVALID) goto done;
    bool save = rules == IZ_SHORTCUT_MISSING && (pins->count || b->original_global_settings.iz2s_all);
    const int mode = keys == HidNpadButton_Y ? IZ_PIN_NEVER :
                     keys == HidNpadButton_R ? IZ_PIN_DEFAULT : IZ_PIN_ALWAYS;
    IzShortcut game = {0};
    if (keys) {
        describe_shortcut(&b->options_game, &game);
        IzShortcut unique;
        if (mode == IZ_PIN_ALWAYS && !shortcut_game(b, &game, &unique)) {
            error = "Refresh the library and check for duplicate games.";
            goto done;
        }
        if (mode != iz_pin_get(pins, game.id)) {
            if (!iz_pin_set(pins, game.id, mode)) {
                error = "Too many individual rules. Select Use global for another game.";
                goto done;
            }
            save = true;
        }
    }
    next->generation = old->generation;
    strcpy(next->provider, old->provider);
    const bool fits = fill_shortcuts(b, pins, old, next);
    if (keys && mode == IZ_PIN_ALWAYS) {
        IzShortcut *selected = iz_shortcut_find(next, game.id);
        if (!selected) {
            error = "IZ2S already has 64 individual pins. Remove one first.";
            goto done;
        }
        if (keys == HidNpadButton_X) strcpy(selected->confirmed, IZ_NUP_VERSION);
        if (!export_shortcut_icon(b->cache_dir, b->switch_keys, &b->options_game, selected)) {
            error = "Could not save the IZ2S icon. Check the SD card.";
            goto done;
        }
    }
    // Persist ownership first. A retry can rebuild the public catalog from
    // these rules, even if the SD card was removed during publication.
    if (save && !iz_pins_write(pins)) {
        error = "Could not save IZ2S pin settings. Check the SD card.";
        goto done;
    }
    const bool changed = old->count != next->count ||
        (status == IZ_SHORTCUT_READY && strcmp(old->provider, IZ_NUP_VERSION)) ||
        memcmp(old->entries, next->entries, next->count * sizeof *next->entries);
    if (changed && !iz_shortcuts_publish(next, IZ_NUP_VERSION)) {
        error = "IZ2S sync failed. Check the SD card and reopen the library.";
        goto done;
    }
    for (size_t i = 0; i < old->count; ++i)
        if (!iz_shortcut_find(next, old->entries[i].id)) iz_shortcut_detail_remove(old->entries[i].id);
    if (keys) shortcut_label(b, &game, next, pins);
    else if (!fits && (changed || b->shortcut_notify))
        snprintf(message, room, "IZ2S shows up to 64 games. Individual pins take priority.");
    else if (b->shortcut_notify)
        snprintf(message, room, "IZ2S shortcuts: %u. Individual choices kept.", (unsigned)next->count);
    set_detail_list(b, next);
    next = NULL;
    error = NULL;
done:
    if (error) {
        snprintf(message, room, "%s", error);
        set_detail_list(b, NULL);
    }
    free(old);
    free(pins);
    free(next);
}

static void refresh_shortcuts(Browser *b) {
    sync_shortcuts(b, 0);
}

static bool shortcut_options(Browser *b, u64 keys) {
    if (!game_option_visible(b, GAME_OPTION_IZ2S) ||
        (keys != HidNpadButton_A && keys != HidNpadButton_X &&
         !(keys == HidNpadButton_Y && b->shortcut_rule != IZ_PIN_NEVER) &&
         !(keys == HidNpadButton_R && b->shortcut_rule != IZ_PIN_DEFAULT))) return false;
    sync_shortcuts(b, keys);
    return true;
}

static void read_shortcut_status(Browser *b) {
    IzShortcut game;
    describe_shortcut(&b->options_game, &game);
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    IzPinRules *pins = malloc(sizeof *pins);
    b->shortcut_rule = IZ_PIN_DEFAULT;
    b->shortcut_published = false;
    if (status == IZ_SHORTCUT_INVALID || !pins || iz_pins_read(pins, list) == IZ_SHORTCUT_INVALID)
        snprintf(b->shortcut_status, sizeof b->shortcut_status, "Could not read IZ2S shortcut settings.");
    else shortcut_label(b, &game, list, pins);
    free(pins);
    free(list);
}
