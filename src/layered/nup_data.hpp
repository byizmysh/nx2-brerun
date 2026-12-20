// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../nup_lz4b.h"
#include "../nup_limits.h"
#include <switch.h>
#include <zstd.h>
#include <zstd_errors.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>

// Both preparation and the optional content check use this exact reader.
// A buffer belongs to one worker. The check never creates an output file.
struct BrNupBuffers {
    std::unique_ptr<uint8_t[]> data;
};

template <typename Reader, typename File, typename Output, typename Cancel>
bool br_copy_nup_entry(Reader& r, const File& f, Output& out, std::string& error,
                       const std::string& name, BrNupBuffers& buffers, Cancel stopped) {
    constexpr std::size_t kBlock = 1u << 20;
    Sha256Context sha;
    sha256ContextCreate(&sha);
    if (!buffers.data) {
        buffers.data.reset(new (std::nothrow) uint8_t[2*kBlock]);
        if (!buffers.data) {
            error = "Not enough memory to read " + name;
            return false;
        }
    }
    uint8_t *in = buffers.data.get(), *plain = in + kBlock;
    uint64_t got = 0;
    if (f.codec == NUP_RAW) {
        if (f.kept != f.size) {
            error = "Invalid raw size for " + name;
            return false;
        }
        for (uint64_t at = 0; at < f.kept;) {
            if (stopped()) {
                error = "stopped";
                return false;
            }
            const std::size_t take = static_cast<std::size_t>(std::min<uint64_t>(kBlock, f.kept - at));
            if (!r.ReadAt(f.at + at, in, take)) {
                error = name + " can't be read from the container";
                return false;
            }
            sha256ContextUpdate(&sha, in, take);
            if (!out.Write(in, take)) {
                error = name + " couldn't be written (is the card full?)";
                return false;
            }
            got += take;
            at += take;
        }
    } else if (f.codec == NUP_ZSTD) {
        ZSTD_DStream* z = ZSTD_createDStream();
        if (!z) {
            error = "Not enough memory to unpack " + name;
            return false;
        }
        std::size_t status = ZSTD_initDStream(z);
        if (!ZSTD_isError(status)) status = ZSTD_DCtx_setParameter(z, ZSTD_d_windowLogMax, BR_WINDOW_LOG_MAX);
        bool ok = !ZSTD_isError(status);
        if (!ok) error = "Could not initialize the decompressor for " + name;
        for (uint64_t at = 0; at < f.kept && ok;) {
            if (stopped()) {
                error = "stopped";
                ok = false;
                break;
            }
            const std::size_t take = static_cast<std::size_t>(std::min<uint64_t>(kBlock, f.kept - at));
            if (!r.ReadAt(f.at + at, in, take)) {
                error = name + " can't be read from the container";
                ok = false;
                break;
            }
            at += take;
            ZSTD_inBuffer zin{in, take, 0};
            ZSTD_outBuffer zout;
            do {
                if (stopped()) {
                    error = "stopped";
                    ok = false;
                    break;
                }
                const std::size_t before = zin.pos;
                zout = {plain, kBlock, 0};
                status = ZSTD_decompressStream(z, &zout, &zin);
                if (ZSTD_isError(status) || zout.pos > f.size - got ||
                    (!zout.pos && zin.pos == before && zin.pos < zin.size)) {
                    const auto code = ZSTD_getErrorCode(status);
                    if (code == ZSTD_error_frameParameter_windowTooLarge) error = BR_WINDOW_ERROR;
                    else if (code == ZSTD_error_memory_allocation) error = "Not enough memory to unpack " + name;
                    else error = name + " can't be unpacked: the container is damaged";
                    ok = false;
                    break;
                }
                sha256ContextUpdate(&sha, plain, zout.pos);
                if (zout.pos && !out.Write(plain, zout.pos)) {
                    error = name + " couldn't be written (is the card full?)";
                    ok = false;
                    break;
                }
                got += zout.pos;
            } while (zin.pos < zin.size || (status && zout.pos == kBlock));
        }
        ZSTD_freeDStream(z);
        if (!ok) {
            return false;
        }
        if (status) {
            error = name + ": the compressed stream ended early";
            return false;
        }
    } else if (f.codec == NUP_LZ4B) {
        NupLz4b extent;
        const auto read = [](void* context, uint64_t offset, void* output, std::size_t bytes) {
            return static_cast<Reader*>(context)->ReadAt(offset, output, bytes);
        };
        if (!nup_lz4b_open(&extent, read, &r, f.at, f.kept, f.size)) {
            error = name + " has an invalid LZ4B header or offset table";
            return false;
        }
        NupLz4bCursor cursor{};
        for (uint32_t block = 0; block < extent.blocks; ++block) {
            if (stopped()) {
                error = "stopped";
                return false;
            }
            std::size_t count;
            if (!nup_lz4b_next(&extent, &cursor, plain, in, &count)) {
                error = name + " has an unreadable or damaged LZ4B block";
                return false;
            }
            sha256ContextUpdate(&sha, plain, count);
            if (!out.Write(plain, count)) {
                error = name + " couldn't be written (is the card full?)";
                return false;
            }
            got += count;
        }
    } else {
        error = name + " is kept in a way this doesn't read";
        return false;
    }
    if (got != f.size) {
        error = name + ": " + std::to_string(got) + " bytes came out where the container says " + std::to_string(f.size);
        return false;
    }
    uint8_t sum[32];
    sha256ContextGetHash(&sha, sum);
    if (std::memcmp(sum, f.digest, 32) != 0) {
        error = name + " doesn't match the sum the container gives for it: the container is damaged";
        return false;
    }
    return true;
}
