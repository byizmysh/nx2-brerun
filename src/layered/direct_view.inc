// SPDX-License-Identifier: GPL-2.0-only
// Index the active selection once on the main thread. During play the view
// only reads existing buffers and forwards requests to the storage adapter.
struct IzDirectView {
    struct Extent {
        uint64_t start, length, source;
        std::string file;
    };
    IzRomfsLayout layout{};
    std::vector<Extent> files;
    IzViewRead read;
    void *context;
    ~IzDirectView() { std::free(layout.tables); }
};

void iz_direct_view_close(IzDirectView *view) { delete view; }

IzDirectView *iz_direct_view_open(const char *data, uint64_t bytes, IzViewRead reader, void *ctx,
                                  uint64_t *size, char *error, size_t capacity) {
    if (!reader || !data || !size || !error || !capacity) return nullptr;
    *size = bytes;
    *error = 0;
    string folder(data);
    while (!folder.empty() && folder.back() == '/') folder.pop_back();
    Work work{nullptr, nullptr, nullptr, error, capacity};
    Inputs mods(work);
    mods.streaming = true;
    if (iz_modsets_inspect_roots(folder.c_str(), nullptr, Inputs::visit, &mods, error, capacity) <= 0 ||
        mods.tree.nodes.empty()) return nullptr;
    struct Reader {
        uint64_t size;
        IzViewRead fn;
        void *ctx;
        bool read(uint64_t at, void *to, size_t n) { return fn(ctx, nullptr, at, to, n); }
    } source{bytes, reader, ctx};
    Tree tree;
    if (!Tables{}.load(tree, source, 0, work)) {
        work.fail("Could not read the base RomFS tables.");
        return nullptr;
    }
    for (auto &[path, entry] : mods.tree.nodes) {
        if (entry.source.size() > 0x300 || !tree.put(path, std::move(entry))) {
            work.fail("A mod conflicts with a file or directory in the game.");
            return nullptr;
        }
    }
    vector<IzResourceNode> nodes;
    vector<const Entry*> sources;
    std::unique_ptr<IzDirectView> view(new (std::nothrow) IzDirectView);
    if (!view || !resource_layout(tree, nodes, sources, view->layout)) {
        work.fail("The selected mods exceed the RomFS limits.");
        return nullptr;
    }
    view->read = reader;
    view->context = ctx;
    for (size_t i = 1; i < nodes.size(); i++) {
        const auto &node = nodes[i];
        if (!node.directory && node.size)
            view->files.push_back({node.offset, node.size, sources[i]->at, sources[i]->source});
    }
    *size = view->layout.size;
    return view.release();
}

bool iz_direct_view_read(const IzDirectView *view, uint64_t at, void *to, size_t length) {
    if (!view || (!to && length) || at > view->layout.size || length > view->layout.size - at) return false;
    const auto &layout = view->layout;
    auto *dst = static_cast<unsigned char *>(to);
    auto next = std::lower_bound(view->files.begin(), view->files.end(), at,
        [](const IzDirectView::Extent &file, uint64_t pos) { return file.start + file.length <= pos; });
    while (length) {
        size_t take = length;
        if (at < sizeof layout.header) {
            take = std::min<uint64_t>(take, sizeof layout.header - at);
            std::memcpy(dst, layout.header + at, take);
        } else if (at >= layout.tables_at) {
            std::memcpy(dst, layout.tables + (at - layout.tables_at), take);
        } else if (next == view->files.end() || at < next->start) {
            const auto stop = next == view->files.end() ? layout.tables_at : next->start;
            take = std::min<uint64_t>(take, stop - at);
            std::memset(dst, 0, take);
        } else {
            const auto offset = at - next->start;
            take = std::min<uint64_t>(take, next->length - offset);
            const char *path = next->file.empty() ? nullptr : next->file.c_str();
            if (!view->read(view->context, path, next->source + offset, dst, take)) return false;
            if (offset + take == next->length) ++next;
        }
        dst += take;
        at += take;
        length -= take;
    }
    return true;
}
