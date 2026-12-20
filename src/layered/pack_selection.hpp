// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../game_layout.h"
#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

// The mod picker and both Direct loaders must agree on profile order,
// missing files and the previous selection after an interrupted write.
namespace br_pack {
using Names = std::set<std::string>;
inline bool valid_name(const std::string &name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 0x300) return false;
    return std::none_of(name.begin(), name.end(), [](unsigned char ch) {
        return ch < 0x20 || ch == '/' || ch == '\\' || ch == ':';
    });
}

inline bool read_selection(const std::string &dir, Names &out, std::vector<std::string> *order = nullptr,
                    int *bound = nullptr, bool required = false, bool *present = nullptr) {
    if (!required && !iz_game_layout_ready(dir.c_str())) return false;
    const std::string path = dir + (required ? "/selection.txt" : "/profiles/selection.txt");
    std::string source = path;
    struct stat st{};
    if (lstat(source.c_str(), &st)) {
        if (errno != ENOENT) return false;
        source += ".previous";
        if (lstat(source.c_str(), &st)) return !required && errno == ENOENT;
    }
    if (!S_ISREG(st.st_mode) || st.st_size > 256 * 1024) return false;
    FILE *f = std::fopen(source.c_str(), "rb");
    if (!f) return false;
    std::string line;
    bool ok = true, first = true;
    auto accept = [&]() {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        bool header = first && line.size() == 7 && line.compare(0, 6, "/slot=") == 0 &&
                      line[6] >= '1' && line[6] <= '9';
        first = false;
        if (header) { if (bound) *bound = line[6] - '0'; return true; }
        if (!valid_name(line)) return false;
        if (out.insert(line).second && order) order->push_back(line);
        return out.size() <= 1024;
    };
    for (int ch; (ch = std::fgetc(f)) != EOF;) {
        if (ch != '\n') {
            if (line.size() > 0x300) { ok = false; break; }
            line += static_cast<char>(ch);
            continue;
        }
        if (!accept()) { ok = false; break; }
        line.clear();
    }
    if (ok && !line.empty()) ok = accept();
    ok = ok && out.size() <= 1024 && !std::ferror(f);
    if (std::fclose(f)) ok = false;
    if (present) *present = ok;
    return ok;
}

}
