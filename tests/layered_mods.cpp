#include "../src/layered/modsets.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
static void file(const fs::path &path, const std::string &bytes = "data") {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}
static std::string status(const std::string &path) {
    for (int i = 0; i < iz_modfiles_count(); ++i)
        if (iz_modfiles_path(i) == path) return iz_modfiles_status(i);
    return "(missing)";
}
int main(int argc, char **argv) {
    assert(argc == 2);
    const fs::path data(argv[1]);
    const auto a = data/"modsets/A", b = data/"modsets/B";
    file(a/"about.txt", "Author\nversion 2");
    file(a/"ui/font.bin"); file(a/"tree/sub"); file(a/"Code/hide");
    file(b/"romfs/UI/FONT.BIN"); file(b/"romfs/tree"); file(b/"romfs/about.txt");
    file(data/"modsets.enabled", "A\nB\n");
    assert(iz_modsets_edit(argv[1]) && iz_modsets_count() == 2);
    assert(iz_modfiles_read(argv[1], 0));
    assert(std::string(iz_modfiles_about()) == "Author version 2");
    assert(status("ui/font.bin") == "Active winner: B");
    assert(status("tree/sub") == "File / folder conflict");
    assert(status("Code/hide") == "(missing)" && status("about.txt") == "(missing)");
    assert(iz_modfiles_read(argv[1], 1) && status("about.txt") == "");
    fs::create_symlink(a/"ui/font.bin", b/"romfs/unsafe-link");
    assert(!iz_modfiles_read(argv[1], 0) && !iz_modfiles_count());
    fs::remove(b/"romfs/unsafe-link");
}
