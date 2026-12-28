// SPDX-License-Identifier: GPL-2.0-only
// Build one independent image for the newest version of each add-on.
// A DLC is never an overlay on the base game's file tree.
static bool PlanAddons(const NupToc& toc, u64 game, NupPlan& plan, std::string& error, const NupStop& stop) {
    std::map<u64, const NupPackage*> selected;
    for (const auto& pack : toc.packages) {
        if (pack.kind != 2 || pack.romfs == UINT32_MAX) continue;
        const auto title = br_nup_addon_title(game, pack.title);
        if (!title) continue;
        auto& current = selected[title];
        if (selected.size() > NUP_ADDON_LIMIT) {
            error = "This NUP has more than 128 distinct add-ons.";
            return false;
        }
        if (!current || pack.version > current->version) current = &pack;
        else if (pack.version == current->version && pack.romfs != current->romfs) {
            error = "The NUP contains conflicting copies of the same add-on.";
            return false;
        }
    }
    u64 remaining = toc.children_count;
    for (const auto& [title, pack] : selected) {
        std::vector<std::pair<std::string,u64>> entries;
        if (stop()) return false;
        if (!toc.Walk(pack->romfs, entries, stop) || entries.size() > remaining) {
            error = "The NUP add-on file list is invalid.";
            return false;
        }
        remaining -= entries.size();
        if (entries.empty()) continue;
        NupImage image;
        u64 bytes = 0;
        for (const auto& [path, number] : entries) {
            if (stop()) return false;
            const auto size = toc.File(number).size;
            if (size > INT64_MAX - 15 - bytes || !image.files.emplace(path,
                std::make_pair(size, static_cast<u32>(image.numbers.size()))).second) {
                error = "The NUP contains a duplicate path or an oversized add-on.";
                return false;
            }
            bytes += size + 15;
            image.numbers.push_back(number);
        }
        if (!LayOut(image.files, image.layout, error, stop)) return false;
        if (image.layout.size > INT64_MAX - plan.total) {
            error = "The NUP's add-ons exceed the supported size.";
            return false;
        }
        // Each stored image must be readable as one file by the provider.
        image.files.clear();
        plan.total += image.layout.size;
        char leaf[17];
        std::snprintf(leaf, sizeof leaf, "%016llx", static_cast<unsigned long long>(title));
        plan.addons.emplace(leaf, std::move(image));
    }
    return true;
}
