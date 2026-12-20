// Game-local Direct variants are opt-in. A single directory rename changes
// the whole group. Markers bind the choice to the file name AND the bytes.
namespace {
using VariantMap = std::map<string, string>;
constexpr char DirectFlags[] = "/.brerun-direct-ips";

bool variant_markers(const string &root, VariantMap &markers) {
    if (kind(root) == Kind::missing) return true;
    if (kind(root) != Kind::dir) return false;
    bool ok = true;
    list_directory(root, [&](const string &name) {
        const bool linked = name.size() > 130 && name.size() <= 200 && name[129] == '.' &&
                            component(name.substr(130));
        if ((!linked && name.size() != 129) || name[64] != '.' ||
            (name.substr(0,64) + name.substr(65,64)).find_first_not_of("0123456789abcdef") != string::npos ||
            !empty_marker(root + "/" + name) || !markers.emplace(name.substr(0,64), name).second)
            ok = false;
    });
    return ok && !incomplete;
}
string variant_group(const string &root, const string &name) {
    const string path = root + "/group.txt";
    if (kind(path) == Kind::missing) {
        const auto label = fold(name);
        if (label.find("fps") != string::npos) return "fps";
        if (label.find("resolution") != string::npos) return "resolution";
        return "pack-" + label;
    }
    if (kind(path) != Kind::file) return {};
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return {};
    string group;
    for (int c; group.size() <= 64 && (c = std::fgetc(f)) != EOF && c != '\n' && c != '\r';)
        group.push_back((char)c);
    const bool ok = !std::ferror(f);
    if (std::fclose(f) || !ok || group.size() > 64 || !component(group)) return {};
    return fold(group) == "none" ? "pack-" + fold(name) : fold(group);
}
string variant_hash(const string &s) {
    return fingerprint(std::vector<unsigned char>(s.begin(), s.end()));
}
void direct_variants(const string &data) {
    const string root = data + "/direct_patches";
    if (kind(root) == Kind::missing) return;
    VariantMap markers;
    if (!variant_markers(data + DirectFlags, markers)) { incomplete = true; return; }
    br_pack::Names selected;
    bool checked = false, readable = false;
    list_directory(root, [&](const string &pack) {
        // A power loss before the final rename can leave a verified or
        // partial staging directory. Neither is a published patch.
        if (pack.compare(0,8,".import-")==0) return;
        const auto dir = root + "/" + pack;
        if (kind(dir) != Kind::dir) return;
        const auto group = variant_group(dir, pack);
        if (group.empty()) { incomplete = true; return; }
        list_directory(dir, [&](const string &name) {
            const size_t count = patches.size();
            inspect(Scope::direct, dir, pack, name);
            if (count == patches.size()) return;
            auto &p = patches.back();
            p.group = group;
            p.key = variant_hash(group + "/" + p.id);
            p.marker = p.key + "." + variant_hash(p.name + "/" + p.digest);
            const auto &flag = markers[p.key];
            p.held = flag.compare(0,129,p.marker) != 0;
            if (!p.held && flag.size()>129) {
                if (!checked) {
                    checked = true;
                    readable = br_pack::read_selection(data,selected);
                }
                p.follow = flag.substr(130);
                p.held = !readable || !selected.count(p.follow) ||
                    kind(data+"/mods")!=Kind::dir || kind(data+"/mods/"+p.follow)!=Kind::dir;
                p.status += " · follows " + p.follow;
            }
            p.status = "Direct · " + group + " · " + p.status;
        });
    });
}

bool switch_variant(const string &data, const Patch &variant) {
    const string flags = data + DirectFlags;
    VariantMap current;
    if (incomplete || !ensure(flags) || !variant_markers(flags, current)) return false;
    const auto old = current[variant.key];
    if (!variant.held)
        return old == variant.marker + (variant.follow.empty() ? "" : "." + variant.follow) && !rmdir((flags + "/" + old).c_str());
    const string target = flags + "/" + variant.marker;
    if (!card_spelling(flags, variant.marker)) return false;
    return old.empty() ? !mkdir(target.c_str(), 0777) : move_new(flags + "/" + old, target);
}
} // namespace

#include "direct_selection.inc"

// The caller passes a validated, private copy of a game module. Nothing
// writes to a package, the system's patch directories or another process.
int iz_direct_patch_module(const char *data, const unsigned char *build, unsigned char *image, size_t length) {
    if (!data || !*data || !build || !image || !length) return -1;
    string root=data;
    while (!root.empty() && root.back()=='/') root.pop_back();
    const bool publish=direct.loading && direct.data==root;
    if (!publish && kind(root + DirectFlags) == Kind::missing) return 0;
    patches.clear();
    modules.clear();
    incomplete = unknown_nso = false;
    entries = range_count = read_bytes = 0;
    const auto id = hex_bytes(build, 32);
    modules.push_back({"Direct", id, length + 0x100, false, false, false});
    direct_variants(root);
    if(incomplete) return kind(root + DirectFlags) == Kind::missing ? 0 : -1;
    std::vector<std::vector<unsigned char>> pending;
    std::vector<Patch *> active;
    for (auto &p : patches) {
        if (p.held || p.id != id) continue;
        if (!p.eligible || incomplete) return -1;
        for (auto *other : active) if (overlaps(other->ranges, p.ranges)) return -1;
        Patch check{};
        check.scope = Scope::direct;
        check.path = p.path;
        pending.emplace_back();
        if (!read_patch(check, &pending.back()) || p.digest != check.digest) return -1;
        active.push_back(&p);
    }
    for (size_t i=0; i<pending.size(); ++i) {
        Patch p{};
        p.scope = Scope::direct;
        if (!records(p, pending[i], image, length)) return -1;
        active[i]->changed = p.changed;
    }
    if (publish) {
        direct.builds.push_back(id);
        for (const auto &p:patches) if (p.eligible && p.id==id)
            add_choice(p, p.held ? IZ_IPS_OFF : p.changed ? IZ_IPS_APPLIED : IZ_IPS_MATCHED);
    }
    return (int)pending.size();
}
