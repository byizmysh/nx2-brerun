#include "virtual_romfs.h"
#include "nup_identity.h"
#include "romfs_header.h"
#include "romfs_layout.h"
#include "nup_lz4b.h"

#include <stdlib.h>
#include <string.h>
#define ZSTD_STATIC_LINKING_ONLY
#include <zstd.h>
#include <zstd_errors.h>
#include "nup_window.h"

enum { DATA_START = 512, MAX_DEPTH = 64, IO_BLOCK = 256 * 1024,
       LZ4B_CACHE_BLOCKS = 16, ZSTD_RECENT = 8 };

typedef struct {
    const char *name;
    uint32_t length, parent, child, file, sibling, table, blob;
    bool directory;
} Node;

typedef struct {
    const Nup *nup;
    Node *nodes;
    uint32_t *map;
    uint32_t count, capacity, map_mask, visited;
} Tree;

typedef struct {
    uint64_t offset;
    NupFile file;
} Span;

typedef struct {
    const Span *span;
    uint32_t index;
    size_t size;
    unsigned char data[NUP_LZ4B_MAX_BLOCK];
} Lz4bBlock;

typedef struct {
    const Span *span;
    NupLz4b extent;
    unsigned next;
    Lz4bBlock slots[LZ4B_CACHE_BLOCKS];
} Lz4bCache;

typedef struct {
    const Span *span;
    uint64_t at;
    size_t bytes;
    unsigned char *block;
} RecentBlock;

struct VirtualRomReader {
    unsigned char *input, *block, *raw;
    void *workspace;
    const unsigned char *whole;
    size_t workspace_size;
    ZSTD_DStream *decoder;
    ZSTD_inBuffer in;
    size_t cached_bytes, window;
    uint64_t compressed_at, decoded, cached_at;
    const VirtualRomFs *image;
    const Span *current;
    Lz4bCache *lz4b;
    RecentBlock recent[ZSTD_RECENT];
    unsigned slots, next;
    size_t max_file_blocks;
};

struct VirtualRomFs {
    const Nup *nup;
    VirtualRomReader *reader;
    unsigned char header[DATA_START], *tables;
    Span *spans;
    size_t count;
    uint64_t tables_at, size;
};

static uint32_t name_hash(uint32_t parent, const char *name, uint32_t length) {
    uint32_t hash = parent ^ 123456789u;
    for (uint32_t i = 0; i < length; ++i)
        hash = ((hash >> 5) | (hash << 27)) ^ (unsigned char)name[i];
    return hash;
}

static uint32_t bucket_count(uint32_t size) {
    if (size < 3) return 3;
    if (size < 19) return size | 1;
    const unsigned primes[] = {2, 3, 5, 7, 11, 13, 17};
    for (;; ++size) {
        size_t i = 0;
        while (i < sizeof(primes) / sizeof(*primes) && size % primes[i]) ++i;
        if (i == sizeof(primes) / sizeof(*primes)) return size;
    }
}

static uint32_t get_node(Tree *tree, uint32_t parent, const char *name, uint32_t n, bool directory) {
    uint32_t slot = name_hash(parent, name, n) & tree->map_mask;
    while (tree->map[slot]) {
        const uint32_t index = tree->map[slot];
        const Node *node = &tree->nodes[index];
        if (parent == node->parent && n == node->length && !memcmp(name, node->name, n))
            return directory == node->directory ? index : NUP_NONE;
        slot = (slot + 1) & tree->map_mask;
    }
    if (tree->count == tree->capacity) return NUP_NONE;
    uint32_t *list = directory ? &tree->nodes[parent].child : &tree->nodes[parent].file;
    const uint32_t index = tree->count++;
    tree->nodes[index] = (Node){.name = name, .length = n, .parent = parent, .sibling = *list,
        .child = NUP_NONE, .file = NUP_NONE, .blob = NUP_NONE, .directory = directory};
    *list = index;
    tree->map[slot] = index;
    return index;
}

static bool import_dir(Tree *tree, uint32_t source, uint32_t dest, unsigned depth) {
    NupDir dir;
    if (depth > MAX_DEPTH || !nup_dir(tree->nup, source, &dir)) return false;
    for (uint32_t k = 0; k < dir.count; ++k) {
        if (++tree->visited > tree->capacity) return false;
        uint32_t item = nup_child(tree->nup, dir.first + k);
        if (item < tree->nup->dir_count) {
            NupDir child;
            if (!nup_dir(tree->nup, item, &child) || !child.name_size) return false;
            const uint32_t node = get_node(tree, dest, child.name, child.name_size, true);
            if (node == NUP_NONE || !import_dir(tree, item, node, depth + 1)) return false;
        } else {
            item -= tree->nup->dir_count;
            NupFile file;
            if (!nup_file(tree->nup, item, &file)) return false;
            const uint32_t node = get_node(tree, dest, file.name, file.name_size, false);
            if (node == NUP_NONE) return false;
            tree->nodes[node].blob = item;
        }
    }
    return true;
}

static uint32_t table_at(const Tree *tree, uint32_t node) {
    return node == NUP_NONE ? NUP_NONE : tree->nodes[node].table;
}

static bool build_tables(VirtualRomFs *rom, Tree *tree, bool allow_empty, IzResourceNode *resources) {
    uint32_t dir_bytes = 0, file_bytes = 0, dirs = 0, files = 0;
    for (uint32_t i = 0; i < tree->count; ++i) {
        Node *n = &tree->nodes[i];
        uint32_t *bytes = n->directory ? &dir_bytes : &file_bytes;
        n->table = *bytes;
        *bytes += (n->directory ? 24 : 32) + ((n->length + 3) & ~3u);
        if (n->directory) ++dirs; else ++files;
    }
    if (!files && !allow_empty) return false;
    const uint32_t dir_buckets = bucket_count(dirs);
    const uint32_t file_buckets = bucket_count(files);
    const size_t table_size = (size_t)(dir_buckets + file_buckets) * 4 + dir_bytes + file_bytes;
    if (table_size > NUP_TOC_LIMIT) return false;
    rom->tables = calloc(1, table_size);
    if (files && !resources) rom->spans = calloc(files, sizeof(*rom->spans));
    if (!rom->tables || (files && !resources && !rom->spans)) return false;
    unsigned char *dir_hash = rom->tables;
    unsigned char *dir_table = dir_hash + dir_buckets * 4;
    unsigned char *file_hash = dir_table + dir_bytes;
    unsigned char *file_table = file_hash + file_buckets * 4;
    memset(dir_hash, 0xff, dir_buckets * 4);
    memset(file_hash, 0xff, file_buckets * 4);
    uint64_t data_size = 0;
    for (uint32_t i = 0; i < tree->count; ++i) {
        const Node *n = &tree->nodes[i];
        const uint32_t parent = table_at(tree, n->parent);
        const uint32_t hash = name_hash(parent, n->name, n->length);
        unsigned char *entry, *bucket;
        if (n->directory) {
            entry = dir_table + n->table;
            bucket = dir_hash + (hash % dir_buckets) * 4;
            iz_put32(entry + 8, table_at(tree, n->child));
            iz_put32(entry + 12, table_at(tree, n->file));
            iz_put32(entry + 16, iz_le32(bucket));
            iz_put32(entry + 20, n->length);
            memcpy(entry + 24, n->name, n->length);
        } else {
            NupFile file = {0};
            if (resources) file.size = resources[i].size;
            else if (!nup_file(tree->nup, n->blob, &file)) return false;
            if (file.size > INT64_MAX) return false;
            data_size = (data_size + 15) & ~UINT64_C(15);
            if (!iz_span(data_size, file.size, INT64_MAX - DATA_START - table_size - 32)) return false;
            entry = file_table + n->table;
            bucket = file_hash + (hash % file_buckets) * 4;
            iz_put64(entry + 8, data_size);
            iz_put64(entry + 16, file.size);
            iz_put32(entry + 24, iz_le32(bucket));
            iz_put32(entry + 28, n->length);
            memcpy(entry + 32, n->name, n->length);
            if (resources) resources[i].offset = DATA_START + data_size;
            else if (file.size) rom->spans[rom->count++] = (Span){DATA_START + data_size, file};
            data_size += file.size;
        }
        iz_put32(entry, parent);
        iz_put32(entry + 4, table_at(tree, n->sibling));
        iz_put32(bucket, n->table);
    }
    rom->tables_at = DATA_START + ((data_size + 15) & ~UINT64_C(15));
    rom->size = rom->tables_at + table_size;
    const uint64_t header[] = {80, rom->tables_at, dir_buckets * 4,
        rom->tables_at + (uint64_t)(dir_table - rom->tables), dir_bytes,
        rom->tables_at + (uint64_t)(file_hash - rom->tables), file_buckets * 4,
        rom->tables_at + (uint64_t)(file_table - rom->tables), file_bytes, DATA_START};
    for (size_t i = 0; i < sizeof(header) / sizeof(*header); ++i) iz_put64(rom->header + i * 8, header[i]);
    return true;
}

bool iz_romfs_layout(IzResourceNode *entries, size_t count, IzRomfsLayout *layout) {
    if (!entries || !layout || !count || count > NUP_NODE_LIMIT) return false;
    Tree tree = {.count = count};
    tree.nodes = calloc(count, sizeof(*tree.nodes));
    if (!tree.nodes) return false;
    bool ok = true;
    VirtualRomFs rom = {0};
    for (size_t i = 0; i < count; ++i) {
        const IzResourceNode *r = entries + i;
        size_t n = r->name ? strlen(r->name) : SIZE_MAX;
        if (n > NUP_NAME_LIMIT || (i && (!n || r->parent >= i || !entries[r->parent].directory)) ||
            (!i && (n || r->parent || !r->directory))) { ok = false; break; }
        Node *node = tree.nodes + i;
        *node = (Node){.name = r->name, .length = n, .parent = r->parent, .directory = r->directory,
            .child = NUP_NONE, .file = NUP_NONE, .sibling = NUP_NONE};
        if (i) {
            uint32_t *head = r->directory ? &tree.nodes[r->parent].child : &tree.nodes[r->parent].file;
            node->sibling = *head;
            *head = i;
        }
    }
    if (ok) ok = build_tables(&rom, &tree, true, entries);
    if (ok) {
        memcpy(layout->header, rom.header, sizeof rom.header);
        layout->tables = rom.tables;
        layout->tables_at = rom.tables_at;
        layout->size = rom.size;
    } else free(rom.tables);
    free(tree.nodes);
    return ok;
}

static VirtualRomReader *virtual_rom_reader_open(void) {
    VirtualRomReader *reader = calloc(1, sizeof(*reader));
    if (!reader) return NULL;
    reader->raw = malloc(IO_BLOCK);
    if (reader->raw) return reader;
    free(reader);
    return NULL;
}

static void virtual_rom_reader_close(VirtualRomReader *reader) {
    if (!reader) return;
    free(reader->input);
    free(reader->block);
    for (unsigned i = 0; i < reader->slots; ++i) free(reader->recent[i].block);
    free(reader->raw);
    free(reader->workspace);
    free(reader->lz4b);
    free(reader);
}

static bool reader_prepare_zstd(VirtualRomReader *reader) {
    if (!reader->window || reader->decoder) return true;
    const size_t size = ZSTD_estimateDStreamSize(reader->window);
    if (ZSTD_isError(size)) return false;
    if (!reader->input) reader->input = malloc(IO_BLOCK);
    if (!reader->block) reader->block = malloc(IO_BLOCK);
    if (!reader->workspace) reader->workspace = malloc(size);
    if (!reader->input || !reader->block || !reader->workspace) return false;
    reader->workspace_size = size;
    reader->decoder = ZSTD_initStaticDStream(reader->workspace, size);
    if (!reader->decoder) return false;
    // Optional. Keep at most 2 MiB of previously requested data. No I/O,
    // allocations or eviction of the live decoder on a backwards hit.
    if (reader->max_file_blocks > 1) {
        while (reader->slots < ZSTD_RECENT && reader->slots + 1 < reader->max_file_blocks) {
            unsigned char *spare = malloc(IO_BLOCK);
            if (!spare) break;
            reader->recent[reader->slots++].block = spare;
        }
    }
    return true;
}

static void virtual_romfs_close(VirtualRomFs *rom) {
    if (!rom) return;
    if (rom->reader->image == rom) {
        rom->reader->image = NULL;
        rom->reader->current = NULL;
    }
    free(rom->tables);
    free(rom->spans);
    free(rom);
}

static VirtualRomFs *virtual_romfs_open(const Nup *nup, const NupPackage *const *layers,
                                       size_t count, VirtualRomReader *reader, bool allow_empty,
                                       const char **error) {
    const uint32_t capacity = nup->dir_count + nup->file_count + 1;
    uint32_t map_size = 2;
    while (map_size < 2 * capacity) map_size *= 2;
    Tree tree = {.nup = nup, .capacity = capacity, .map_mask = map_size - 1, .count = 1};
    tree.nodes = calloc(capacity, sizeof(*tree.nodes));
    tree.map = calloc(map_size, sizeof(*tree.map));
    VirtualRomFs *rom = calloc(1, sizeof(*rom));
    if (rom) rom->reader = reader;
    const char *reason = "Not enough memory to index the game files.";
    if (!rom || !tree.nodes || !tree.map) goto fail;
    rom->nup = nup;
    tree.nodes[0] = (Node){.name = "", .child = NUP_NONE, .file = NUP_NONE,
        .sibling = NUP_NONE, .directory = true};
    reason = "Invalid or unsupported RomFS tree in the NUP.";
    for (size_t i = 0; i < count; ++i)
        if (layers[i]->romfs != NUP_NONE && !import_dir(&tree, layers[i]->romfs, 0, 0)) goto fail;
    if (!build_tables(rom, &tree, allow_empty, NULL)) goto fail;
    free(tree.nodes);
    free(tree.map);
    tree.nodes = NULL;
    tree.map = NULL;

    reason = "Not enough memory for the RomFS read buffers.";
    for (size_t k = 0; k < rom->count; ++k) {
        const unsigned codec = rom->spans[k].file.codec;
        if (codec == NUP_ZSTD) {
            const uint64_t size = rom->spans[k].file.size;
            const size_t blocks = (size_t)(size / IO_BLOCK) + (size % IO_BLOCK != 0);
            if (blocks > reader->max_file_blocks) reader->max_file_blocks = blocks;
            const char *issue = br_nup_window(&nup->source, &rom->spans[k].file, &reader->window);
            if (issue) { reason = issue; goto fail; }
        }
        if (codec == NUP_LZ4B && !reader->lz4b && !(reader->lz4b = calloc(1, sizeof(*reader->lz4b)))) goto fail;
    }
    return rom;

fail:
    free(tree.nodes);
    free(tree.map);
    virtual_romfs_close(rom);
    if (error) *error = reason;
    return NULL;
}

static int addon_order(const void *a, const void *b) {
    const NupPackage *x = *(const NupPackage *const *)a, *y = *(const NupPackage *const *)b;
    if (nup_addon_index(x) != nup_addon_index(y)) return (int)nup_addon_index(x) - (int)nup_addon_index(y);
    if (x->version != y->version) return x->version < y->version ? -1 : 1;
    // Keep the container order when two layers report the same version.
    return (x > y) - (x < y);
}

void nup_rom_set_close(NupRomSet *set) {
    for (unsigned i = 0; i <= set->addons; ++i) virtual_romfs_close(set->images[i]);
    virtual_rom_reader_close(set->reader);
    *set = (NupRomSet){0};
}

bool nup_rom_set_open(NupRomSet *set, const Nup *nup, const NupPackage *const *layers,
                      size_t count, bool addons_enabled, const char **error) {
    set->reader = virtual_rom_reader_open();
    if (!set->reader) {
        if (error) *error = "Not enough memory for the RomFS read buffer.";
        return false;
    }
    set->images[0] = virtual_romfs_open(nup, layers, count, set->reader, false, error);
    if (!set->images[0]) goto fail;
    set->addons_disabled = !addons_enabled;

    uint64_t owner = 0;
    if (addons_enabled) nup_program(nup, layers, count, &owner);
    const NupPackage *addons[NUP_PACKAGE_LIMIT];
    size_t used = 0;
    for (unsigned i = 0; i < nup->package_count; ++i) {
        const NupPackage *p = &nup->packages[i];
        if (nup_addon_index(p) && br_nup_addon(owner, p->id)) addons[used++] = p;
    }
    qsort(addons, used, sizeof(addons[0]), addon_order);
    for (size_t first = 0; first < used;) {
        if (set->addons == NUP_ADDON_LIMIT) {
            if (error) *error = "More than 128 distinct add-ons. Turn off add-ons to start this game.";
            goto fail;
        }
        const unsigned index = nup_addon_index(addons[first]);
        size_t end = first + 1;
        while (end < used && nup_addon_index(addons[end]) == index) {
            if (addons[end - 1]->version == addons[end]->version &&
                addons[end - 1]->romfs != addons[end]->romfs) {
                if (error) *error = "Conflicting copies of the same DLC. Turn off add-ons or check the NUP.";
                goto fail;
            }
            ++end;
        }
        VirtualRomFs *image = virtual_romfs_open(nup, addons + first, end - first, set->reader, true, error);
        if (!image) goto fail;
        set->indices[set->addons] = index;
        set->images[++set->addons] = image;
        first = end;
    }
    if (!reader_prepare_zstd(set->reader)) {
        if (error) *error = "Not enough memory for the compressed NUP. Increase Loader room or use an unpacked copy.";
        goto fail;
    }
    return true;

fail:
    nup_rom_set_close(set);
    return false;
}

uint64_t virtual_romfs_size(const VirtualRomFs *rom) {
    return rom ? rom->size : 0;
}

bool romfs_image_fits(const unsigned char header[80], uint64_t size) {
    const uint64_t data = iz_le64(header + 72);
    if (iz_le64(header) != 80 || data < 80 || data > size) return false;
    // Both hash tables need a bucket and the directory table needs a root.
    // An empty filesystem has no file records. Tables may precede the file data.
    const uint64_t min_bytes[] = {4, 24, 4, 0};
    uint64_t start[4], length[4];
    for (unsigned i = 0; i < 4; ++i) {
        start[i] = iz_le64(header + 8 + 16 * i);
        length[i] = iz_le64(header + 16 + 16 * i);
        if (start[i] < 80 || !iz_span(start[i], length[i], size) ||
            length[i] < min_bytes[i] || length[i] % 4 ||
            (i == 3 && length[i] && length[i] < 32)) return false;
        for (unsigned j = 0; j < i; ++j) {
            if (length[i] && length[j] && start[i] < start[j] + length[j] &&
                start[j] < start[i] + length[i]) return false;
        }
    }
    return true;
}

static size_t min_size(uint64_t a, size_t b) { return a < b ? (size_t)a : b; }

// A short stream can advertise a larger history than its entire output.
// Reuse the tail of the fixed workspace for that output. The decoder at
// the front then needs no separate history. Resume normal block streaming
// on the next entry, even after an interrupted read.
static bool decode_wide_entry(VirtualRomFs *rom, const NupFile *file) {
    VirtualRomReader *r = rom->reader;
    if (file->size > r->window || file->size >= r->workspace_size) return false;
    const size_t room = r->workspace_size - (size_t)file->size;
    r->decoder = NULL;
    r->cached_bytes = 0;
    ZSTD_DStream *z = ZSTD_initStaticDStream(r->workspace,room);
    if (!z || ZSTD_isError(ZSTD_initDStream(z)) ||
        ZSTD_isError(ZSTD_DCtx_setMaxWindowSize(z,BR_WINDOW_LIMIT)) ||
        ZSTD_isError(ZSTD_DCtx_setParameter(z,ZSTD_d_stableOutBuffer,1))) return false;
    ZSTD_outBuffer out = {(unsigned char *)r->workspace + room, (size_t)file->size, 0};
    size_t status = 1;
    const NupSource *source = &rom->nup->source;
    for (uint64_t at=0; at<file->stored;) {
        const size_t take = min_size(file->stored-at, IO_BLOCK);
        if (!source->read(source->user,file->offset+at,r->input,take)) return false;
        at += take;
        ZSTD_inBuffer in = {r->input,take,0};
        while (in.pos < in.size) {
            const size_t old_in = in.pos, old_out = out.pos;
            status = ZSTD_decompressStream(z,&out,&in);
            if (ZSTD_isError(status) || (old_in == in.pos && old_out == out.pos)) return false;
        }
    }
    if (status || out.pos != out.size) return false;
    r->whole = out.dst;
    r->cached_at = 0;
    r->cached_bytes = out.size;
    return true;
}

static bool decode_block(VirtualRomFs *rom, const Span *span, uint64_t offset) {
    VirtualRomReader *reader = rom->reader;
    if (reader->image == rom && reader->current == span && offset >= reader->cached_at && offset - reader->cached_at < reader->cached_bytes)
        return true;
    if (reader->whole) {
        reader->whole = NULL;
        reader->cached_bytes = 0;
    }
    if (!reader->decoder) {
        reader->decoder = ZSTD_initStaticDStream(reader->workspace,reader->workspace_size);
        if (!reader->decoder) return false;
        reader->current = NULL;
    }
    if (reader->slots && reader->current && reader->cached_bytes) {
        // Swap buffers once per requested block. Do not retain the blocks
        // skipped while advancing a long compressed stream.
        RecentBlock *slot = &reader->recent[reader->next++ % reader->slots];
        unsigned char *spare = slot->block;
        *slot = (RecentBlock){reader->current, reader->cached_at, reader->cached_bytes, reader->block};
        reader->block = spare;
        reader->cached_bytes = 0;
    }
    if (reader->image != rom || reader->current != span || offset < reader->decoded) {
        reader->image = rom;
        reader->current = span;
        reader->compressed_at = reader->decoded = reader->cached_bytes = 0;
        reader->in = (ZSTD_inBuffer){0};
        if (ZSTD_isError(ZSTD_initDStream(reader->decoder)) ||
            ZSTD_isError(ZSTD_DCtx_setMaxWindowSize(reader->decoder, reader->window))) return false;
    }
    const NupFile *file = &span->file;
    while (reader->decoded <= offset) {
        ZSTD_outBuffer out = {reader->block, min_size(file->size - reader->decoded, IO_BLOCK), 0};
        const bool last = file->size - reader->decoded == out.size;
        size_t status = 1;
        // A full output buffer can precede a checksum or the last frame marker.
        // Consume the full stream before caching its last block. Empty frames
        // are legal. One extra decoded byte contradicts the index.
        while (out.pos < out.size || (last && (status != 0 || reader->in.pos < reader->in.size ||
                                               reader->compressed_at < file->stored))) {
            if (reader->in.pos == reader->in.size && reader->compressed_at < file->stored) {
                const size_t bytes = min_size(file->stored - reader->compressed_at, IO_BLOCK);
                if (!rom->nup->source.read(rom->nup->source.user,
                        file->offset + reader->compressed_at, reader->input, bytes)) return false;
                reader->compressed_at += bytes;
                reader->in = (ZSTD_inBuffer){reader->input, bytes, 0};
            }
            const size_t old_in = reader->in.pos, old_out = out.pos;
            unsigned char extra;
            ZSTD_outBuffer tail = {&extra, 1, 0};
            status = ZSTD_decompressStream(reader->decoder, out.pos == out.size ? &tail : &out, &reader->in);
            if (ZSTD_isError(status) && ZSTD_getErrorCode(status) == ZSTD_error_frameParameter_windowTooLarge)
                return decode_wide_entry(rom,file);
            if (tail.pos || ZSTD_isError(status) || (old_in == reader->in.pos && old_out == out.pos)) return false;
        }
        reader->cached_at = reader->decoded;
        reader->cached_bytes = out.pos;
        reader->decoded += out.pos;
    }
    return true;
}

/* The console serializes RomFS reads across the base game and its add-ons. */
static bool lz4b_payload(VirtualRomFs *rom, const Span *span, uint64_t offset, unsigned char *out, size_t bytes) {
    VirtualRomReader *reader = rom->reader;
    Lz4bCache *cache = reader->lz4b;
    if (cache->span != span) {
        const NupFile *file = &span->file;
        const NupSource *source = &rom->nup->source;
        if (!nup_lz4b_open(&cache->extent, source->read, source->user, file->offset, file->stored, file->size))
            return false;
        cache->span = span;
    }
    const size_t block_size = (size_t)1 << cache->extent.shift;
    while (bytes) {
        const uint32_t index = (uint32_t)(offset >> cache->extent.shift);
        Lz4bBlock *block = NULL;
        for (size_t i = 0; i < LZ4B_CACHE_BLOCKS; ++i) {
            if (cache->slots[i].span == span && cache->slots[i].index == index) {
                block = &cache->slots[i];
                break;
            }
        }
        if (!block) {
            block = &cache->slots[cache->next++ % LZ4B_CACHE_BLOCKS];
            block->span = NULL;
            if (!nup_lz4b_block(&cache->extent, index, block->data, reader->raw, &block->size)) return false;
            block->span = span;
            block->index = index;
        }
        const size_t within = (size_t)(offset & (block_size - 1));
        if (within >= block->size) return false;
        const size_t take = min_size(block->size - within, bytes);
        memcpy(out, block->data + within, take);
        out += take;
        offset += take;
        bytes -= take;
    }
    return true;
}

static bool payload(VirtualRomFs *rom, const Span *span, uint64_t offset,
                    unsigned char *out, size_t bytes) {
    VirtualRomReader *reader = rom->reader;
    const NupFile *file = &span->file;
    if (file->codec == NUP_LZ4B) return lz4b_payload(rom, span, offset, out, bytes);
    if (file->codec == NUP_RAW) {
        while (bytes) {
            const size_t take = min_size(bytes, IO_BLOCK);
            if (!rom->nup->source.read(rom->nup->source.user, file->offset + offset, reader->raw, take))
                return false;
            memcpy(out, reader->raw, take);
            out += take;
            offset += take;
            bytes -= take;
        }
        return true;
    }
    while (bytes) {
        const unsigned char *data = NULL;
        size_t available = 0;
        for (unsigned i = 0; i < reader->slots; ++i) {
            const RecentBlock *slot = &reader->recent[i];
            if (span != slot->span || offset < slot->at || offset - slot->at >= slot->bytes) continue;
            const size_t skip = (size_t)(offset - slot->at);
            data = slot->block + skip;
            available = slot->bytes - skip;
            break;
        }
        if (!data) {
            if (!decode_block(rom, span, offset)) {
                reader->current = NULL;
                reader->cached_bytes = 0;
                return false;
            }
            const size_t skip = (size_t)(offset - reader->cached_at);
            data = (reader->whole ? reader->whole : reader->block) + skip;
            available = reader->cached_bytes - skip;
        }
        const size_t take = min_size(available, bytes);
        memcpy(out, data, take);
        out += take;
        offset += take;
        bytes -= take;
    }
    return true;
}

bool virtual_romfs_read(VirtualRomFs *rom, uint64_t offset, void *output, size_t length) {
    if (!rom || !iz_span(offset, length, rom->size)) return false;
    unsigned char *out = output;
    while (length) {
        size_t take;
        if (offset < DATA_START) {
            take = min_size(DATA_START - offset, length);
            memcpy(out, rom->header + offset, take);
        } else if (offset >= rom->tables_at) {
            take = min_size(rom->size - offset, length);
            memcpy(out, rom->tables + (offset - rom->tables_at), take);
        } else {
            size_t lo = 0, hi = rom->count;
            while (lo < hi) {
                const size_t mid = lo + (hi - lo) / 2;
                if (rom->spans[mid].offset + rom->spans[mid].file.size <= offset) lo = mid + 1;
                else hi = mid;
            }
            const Span *span = lo < rom->count ? &rom->spans[lo] : NULL;
            if (!span || offset < span->offset) {
                take = min_size((span ? span->offset : rom->tables_at) - offset, length);
                memset(out, 0, take);
            } else {
                const uint64_t within = offset - span->offset;
                take = min_size(span->file.size - within, length);
                if (!payload(rom, span, within, out, take)) return false;
            }
        }
        offset += take;
        out += take;
        length -= take;
    }
    return true;
}
