// SPDX-License-Identifier: GPL-2.0-or-later
// A published directory may survive the SD commit while its final ready
// record does not. This path can only verify that copy and finish its record.
static bool managed_nup_target(const char* source, const std::string& path, uint64_t title) {
    const std::string base = IZ_SHARED_DATA "/games/" + IzNupWork::title_name(title);
    if (path == base) return true;
    Nup::Info info;
    return path.size() == base.size() + 65 && path.starts_with(base + "-") &&
           read_nup_selection(source, title, info) && path == base + "-" + info.index_digest;
}

bool Extract::CheckPendingNup(const PendingNup& job, const std::string& folder, bool& pending) {
    struct stat status{};
    const std::string ready = folder + "/" IZ_PREPARE_READY_NAME;
    const std::string temporary = folder + "/" IZ_PREPARE_READY_TEMP_NAME;
    const std::string root = IZ_SHARED_DATA "/games/";
    if (!job.title || job.index.size() != 64 || job.source.empty() || !job.bytes ||
        (folder != root + IzNupWork::title_name(job.title) &&
         folder != root + IzNupWork::version_name(job.title, job.index)) ||
        lfs_in_place() || lstat(folder.c_str(), &status) || !S_ISDIR(status.st_mode) ||
        !lstat(ready.c_str(), &status) || errno != ENOENT || iz_layered_romfs_blocked(folder.c_str()))
        return false;
    pending = !lstat(temporary.c_str(), &status);
    if (pending ? !preparation_record_matches(temporary) : errno != ENOENT) return false;

    IzNupWork::Receipt receipt{};
    IzLayeredMetadata metadata{};
    Nup::Info input;
    char why[256]{};
    return preparation_record_matches(folder + "/" IZ_PREPARE_INTENT_NAME) &&
           read_nup_receipt(folder, folder, job.title, receipt) &&
           job.source == receipt.source && job.bytes == receipt.bytes &&
           read_nup_selection(job.source.c_str(), job.title, input) && input.index_digest == job.index &&
           file_exists(folder + "/" IZ_PREPARE_EXEFS_CONTENT_NAME) &&
           iz_layered_inventory_verify(folder.c_str(), why, sizeof why) &&
           read_game_contents(folder.c_str(), nullptr, nullptr, &metadata) &&
           metadata.title == job.title && (metadata.kind == 2 || metadata.kind == 3) &&
           metadata.bytes && job.index == metadata.nup_index &&
           iz_layered_check_romfs(folder.c_str(), nullptr, &metadata) && !lfs_in_place();
}

extern "C" bool iz_layered_finish_nup(const char* source, const char* destination, uint64_t title,
                                      char* error, size_t error_size) {
    if (error && error_size) *error = 0;
    std::string reason;
    IzNupWork::Receipt receipt{};
    Nup::Info input;
    Nup::Found found;
    if (!source || !*source || !destination || !*destination || !title || lfs_in_place() ||
        !iz_layered_recoverable_nup(source, destination, title) ||
        !read_nup_receipt(destination, destination, title, receipt) ||
        !read_nup_selection(source, title, input, &found) ||
        !managed_nup_target(source, destination, title)) {
        reason = "This copy could not be matched to the original NUP. All files were kept.";
    } else if (Extract::StartNupVerify(found.parts, destination, reason,
                                       {source, input.index_digest, title, receipt.bytes})) return true;
    if (error && error_size) std::snprintf(error, error_size, "%s", reason.c_str());
    return false;
}
