#include "../src/layered/modsets.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace fs = std::filesystem;
static std::unique_ptr<IzModFiles, decltype(&iz_modfiles_free)> inspection(nullptr, iz_modfiles_free);
static bool read_modfiles(const char *data, int row) {
    inspection.reset(iz_modfiles_create(data, row));
    return inspection && iz_modfiles_read(inspection.get(), nullptr, nullptr);
}
static void file(const fs::path &path, const std::string &bytes = "data") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}
static std::string status(const std::string &path) {
    for (int i = 0; i < iz_modfiles_count(inspection.get()); ++i)
        if (iz_modfiles_path(inspection.get(), i) == path) return iz_modfiles_status(inspection.get(), i);
    return "(missing)";
}
int main(int argc, char **argv) {
    assert(argc == 2);
    const fs::path data(argv[1]);
    const auto a = data/"mods/A", b = data/"mods/B";
    file(a/"about.txt", "Author\nversion 2");
    file(a/"ui/font.bin"); file(a/"tree/sub"); file(a/"Code/hide");
    file(b/"romfs/UI/FONT.BIN"); file(b/"romfs/tree"); file(b/"romfs/about.txt");
    file(data/"profiles/selection.txt", "A\nB\n");
    assert(iz_modsets_edit(argv[1]) && iz_modsets_count() == 2);
    assert(!iz_modsets_dirty());
    assert(iz_modset_move(0, -1) == 0 && !iz_modsets_dirty());
    iz_modset_toggle(0); assert(iz_modsets_dirty());
    iz_modset_toggle(0);
    assert(iz_modsets_save() && !iz_modsets_dirty());
    assert(read_modfiles(argv[1], 0));
    assert(std::string(iz_modfiles_about(inspection.get())) == "Author version 2");
    assert(status("ui/font.bin") == "Active winner: B");
    assert(status("tree/sub") == "File / folder conflict");
    assert(status("Code/hide") == "(missing)" && status("about.txt") == "(missing)");
    assert(read_modfiles(argv[1], 1) && status("about.txt") == "");
    fs::create_symlink(a/"ui/font.bin", b/"romfs/unsafe-link");
    assert(!read_modfiles(argv[1], 0) && !iz_modfiles_count(inspection.get()));
    fs::remove(b/"romfs/unsafe-link");
    assert(iz_modset_move(0, -1) == 0 && iz_modset_move(0, 1) == 1);
    assert(read_modfiles(argv[1], 1) && status("ui/font.bin") == "Active winner: A");
    assert(iz_modsets_save() && iz_modsets_edit(argv[1]) && std::string(iz_modset_name(0)) == "B");
    std::vector<std::string> roots;
    auto collect = [](void *out, const char *path, bool) {
        static_cast<std::vector<std::string> *>(out)->emplace_back(path); return true;
    };
    char error[256];
    assert(iz_modsets_visit(argv[1], nullptr, collect, &roots, error, sizeof error) == 2);
    assert(roots[0] == (b/"romfs").string() && roots[1] == a.string());
    fs::rename(data/"profiles/selection.txt", data/"profiles/selection.txt.previous");
    assert(iz_modsets_edit(argv[1]) && std::string(iz_modset_name(0)) == "B");
    file(data/"profiles/selection.txt.tmp", "incomplete");
    assert(iz_modsets_save() && iz_modsets_enabled(argv[1]) == 2);
    fs::create_symlink(a/"about.txt", data/"profiles/selection.txt.tmp");
    iz_modset_toggle(0);
    assert(!iz_modsets_save() && iz_modsets_dirty() && fs::file_size(a/"about.txt") == 16);
    iz_modset_toggle(0);
    fs::remove(data/"profiles/selection.txt.tmp");
    assert(iz_modprofiles_list() && iz_modprofiles_count() == 0);
    assert(!iz_modprofile_save("../escape", 2, false) && !iz_modprofile_save("AUX.txt", 2, false));
    assert(iz_modprofile_save("Story", 3, false) && !iz_modprofile_save("story", 4, false));
    assert(iz_modsets_binding(argv[1]) == 0 && iz_modprofile_slot(0) == 3);
    iz_modset_toggle(0);
    assert(iz_modprofile_save("Plain", 0, false));
    const auto profiles_dir = data / "profiles/presets";
    for (unsigned i = 0; i < 127; ++i) fs::create_directory(profiles_dir / ("extra-" + std::to_string(i)));
    assert(!iz_modprofiles_list());
    assert(iz_modprofiles_count() == 2);
    assert(std::string(iz_modprofile_name(0)) == "Plain" && iz_modprofile_slot(0) == 0);
    assert(std::string(iz_modprofile_name(1)) == "Story" && iz_modprofile_slot(1) == 3);
    for (unsigned i = 0; i < 127; ++i) fs::remove(profiles_dir / ("extra-" + std::to_string(i)));
    assert(iz_modprofiles_list());
    assert(iz_modprofile_apply(1) && iz_modsets_binding(argv[1]) == 3 && iz_modsets_enabled(argv[1]) == 2);
    IzModSummary summary{};
    assert(iz_modsets_summary(argv[1], &summary) && summary.slot == 3 && summary.count == 2);
    assert(std::string(summary.profile) == "Story" && std::string(summary.names) == "B, A");
    assert(read_modfiles(argv[1], 0) && std::string(iz_modfiles_profile(inspection.get())) == "Story");
    iz_modset_move(0, 1);
    assert(read_modfiles(argv[1], 0) && !*iz_modfiles_profile(inspection.get()));
    assert(iz_modsets_summary(argv[1], &summary) && std::string(summary.profile) == "Story");
    iz_modset_move(1, -1);
    fs::create_directories(data/"profiles/presets/Twin");
    fs::copy_file(data/"profiles/presets/Story/selection.txt", data/"profiles/presets/Twin/selection.txt");
    assert(iz_modsets_summary(argv[1], &summary) && !*summary.profile);
    fs::remove_all(data/"profiles/presets/Twin");
    fs::create_directories(data/"profiles/presets/Unreadable/selection.txt");
    assert(iz_modsets_summary(argv[1], &summary) && !*summary.profile);
    fs::remove_all(data/"profiles/presets/Unreadable");
    fs::rename(data/"profiles/selection.txt", data/"profiles/selection.txt.previous");
    assert(iz_modsets_binding(argv[1]) == 3 && iz_modsets_enabled(argv[1]) == 2);
    assert(iz_modsets_summary(argv[1], &summary) && std::string(summary.profile) == "Story");
    assert(iz_modprofile_apply(0) && iz_modsets_binding(argv[1]) == 0 && iz_modsets_enabled(argv[1]) == 1);
    // The card can change while the profile list remains open. A stale
    // installation or an invalid RomFS root must not replace Plain or its slot.
    fs::rename(b, data/"held-pack");
    assert(!iz_modprofile_apply(1));
    assert(iz_modsets_summary(argv[1], &summary) && summary.slot == 0 &&
           std::string(summary.profile) == "Plain" && std::string(summary.names) == "A");
    // Refresh while the pack is absent; the subsequent retry should see
    // the restored pack without closing and reopening the profile list.
    assert(iz_modsets_edit(argv[1]) && iz_modprofiles_list());
    fs::rename(data/"held-pack", b);
    fs::rename(b/"romfs", b/"held-romfs");
    file(b/"romfs", "not a directory");
    assert(!iz_modprofile_apply(1) && iz_modsets_binding(argv[1]) == 0);
    fs::remove(b/"romfs"); fs::rename(b/"held-romfs", b/"romfs");
    assert(iz_modprofile_apply(1) && iz_modsets_summary(argv[1], &summary));
    assert(summary.slot == 3 && std::string(summary.profile) == "Story" && std::string(summary.names) == "B, A");
    assert(!iz_modset_missing(0) && !iz_modset_missing(1));
    assert(read_modfiles(argv[1], 1) && status("ui/font.bin") == "Active winner: A");
    assert(iz_modprofile_apply(0));
    file(data/"profiles/presets/Story/selection.txt", "/slot=7\nMissing\n");
    assert(!iz_modprofile_apply(1) && iz_modsets_binding(argv[1]) == 0 && iz_modsets_enabled(argv[1]) == 1);
    assert(iz_modprofile_save(iz_modprofile_name(1), 9, true));
    assert(iz_modprofile_apply(1) && iz_modsets_binding(argv[1]) == 9);
    assert(iz_modsets_unbind() && iz_modsets_binding(argv[1]) == 0);
    assert(iz_modprofile_delete(1) && iz_modprofiles_count() == 1);
    const auto second_game = data / "second-game";
    fs::create_directory(second_game);
    assert(iz_modsets_edit(second_game.c_str()) && iz_modprofiles_count() == 0);
    assert(!*iz_modprofile_name(0) && iz_modprofile_slot(0) < 0);
}
