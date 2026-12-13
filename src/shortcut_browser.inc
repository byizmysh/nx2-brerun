/* Only the regular SD library publishes shortcuts. The browser remains the launch owner. */
static void shortcut_digest(const char *source, char out[33]) {
    unsigned char hash[32];
    sha256CalculateHash(hash, source, strlen(source));
    for (size_t i = 0; i < 16; ++i) snprintf(out + i * 2, 3, "%02x", hash[i]);
}

static void shortcut_text(char *dst, size_t capacity, const char *src) {
    size_t length = strnlen(src, capacity - 1);
    /* A truncated UTF-8 character starts at or before the continuation bytes. */
    while (length && ((unsigned char)src[length] & 0xc0) == 0x80) --length;
    for (size_t i = 0; i < length; ++i)
        dst[i] = (unsigned char)src[i] < 32 || (unsigned char)src[i] == 127 ? ' ' : src[i];
    dst[length] = 0;
}

static void describe_shortcut(const Entry *game, IzShortcut *entry) {
    *entry = (IzShortcut){.available = 1};
    entry->platform = game->switch2_edition ? 3 : game_is_switch2(game) ? 2 : 1;
    const unsigned source = game->nup ? 1 : game->loose ? 2 : 3;
    char data[768];
    snprintf(entry->title_id, sizeof entry->title_id, "%016" PRIx64, game->title_id);
    snprintf(data, sizeof data, "%u/%u/%s/%s", entry->platform, source, entry->title_id,
             game->nup_index[0] ? game->nup_index : game->name);
    shortcut_digest(data, entry->id);
    shortcut_text(entry->title, sizeof entry->title, display_name(game));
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

static void refresh_shortcuts(Browser *b) {
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    if (status == IZ_SHORTCUT_READY) {
        bool changed = strcmp(list->provider, IZ_NUP_VERSION) != 0;
        for (size_t i = 0; i < list->count; ++i) {
            IzShortcut *entry = &list->entries[i], current;
            if (shortcut_game(b, entry, &current)) {
                if (!strcmp(entry->revision, current.revision)) {
                    strcpy(current.icon, entry->icon);
                    if (!strcmp(entry->confirmed, IZ_NUP_VERSION))
                        strcpy(current.confirmed, entry->confirmed);
                }
                if (memcmp(entry, &current, sizeof current)) changed = true;
                *entry = current;
            } else if (entry->available) {
                entry->available = 0;
                changed = true;
            }
        }
        if (changed && !iz_shortcuts_publish(list, IZ_NUP_VERSION)) status = IZ_SHORTCUT_INVALID;
    }
    if (status != IZ_SHORTCUT_READY) { free(list); list = NULL; }
    set_detail_list(b, list);
}

static bool export_shortcut_icon(const Browser *b, const Entry *game, IzShortcut *entry) {
    Cover cover = {0};
    char path[512];
    if (!iz_library_cover_read(b->cache_dir, game->art_key, &cover) &&
        (!join_path(path, sd_root, game->name) || !read_game_cover(b->switch_keys, game, path, &cover))) return true;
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

static bool shortcut_options(Browser *b, u64 keys) {
    const bool remove = keys == HidNpadButton_Y && b->shortcut_published;
    const bool confirm = keys == HidNpadButton_X;
    if (!game_option_visible(b, GAME_OPTION_IZ2S) || (!remove && !confirm && keys != HidNpadButton_A)) return false;
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    IzShortcut current, described;
    const Entry *game = &b->options_game;
    describe_shortcut(game, &current);
    const char *message = "Could not write the IZ2S shortcut. Check the SD card.";
    if (status == IZ_SHORTCUT_INVALID) message = "Could not read the IZ2S catalog.";
    else {
        IzShortcut *published = iz_shortcut_find(list, current.id);
        if (remove) {
            if (published) {
                const size_t i = (size_t)(published - list->entries);
                memmove(published, published + 1, (list->count - i - 1) * sizeof *published);
                --list->count;
            }
            if (!published || iz_shortcuts_publish(list, IZ_NUP_VERSION)) {
                iz_shortcut_detail_remove(current.id);
                set_detail_list(b, list);
                list = NULL;
                b->shortcut_published = false;
                message = "Shortcut removed. Game and saves kept.";
            }
        } else if (!b->library_scan_complete || !shortcut_game(b, &current, &described)) {
            message = "Refresh the library and check for duplicate games.";
        } else if (!published && list->count == IZ_SHORTCUT_LIMIT) {
            message = "The IZ2S catalog is full (64 shortcuts).";
        } else {
            if (published && !strcmp(current.revision, published->revision)) {
                strcpy(current.icon, published->icon);
                if (!strcmp(published->confirmed, IZ_NUP_VERSION))
                    strcpy(current.confirmed, IZ_NUP_VERSION);
            }
            if (confirm) strcpy(current.confirmed, IZ_NUP_VERSION);
            if (export_shortcut_icon(b, game, &current)) {
                if (!published) published = &list->entries[list->count++];
                *published = current;
                if (iz_shortcuts_publish(list, IZ_NUP_VERSION)) {
                    set_detail_list(b, list);
                    list = NULL;
                    b->shortcut_published = true;
                    message = current.confirmed[0] ? "Published to IZ2S · User confirmed" : "Published to IZ2S · Unverified";
                }
            }
        }
    }
    free(list);
    snprintf(b->shortcut_status, sizeof b->shortcut_status, "%s", message);
    return true;
}

static void read_shortcut_status(Browser *b) {
    IzShortcut game;
    describe_shortcut(&b->options_game, &game);
    int status;
    IzShortcuts *list = load_shortcuts(&status);
    const IzShortcut *entry = status == IZ_SHORTCUT_READY ? iz_shortcut_find(list, game.id) : NULL;
    b->shortcut_published = entry != NULL;
    const char *label = status == IZ_SHORTCUT_INVALID ? "Could not read the IZ2S catalog." :
        !entry ? "Add a shortcut to the IZ2S library" : !entry->available ? "Shortcut unavailable" :
        !strcmp(entry->confirmed, IZ_NUP_VERSION) && !strcmp(entry->revision, game.revision) ?
        "Published to IZ2S · User confirmed" : "Published to IZ2S · Unverified";
    snprintf(b->shortcut_status, sizeof b->shortcut_status, "%s", label);
    free(list);
}
