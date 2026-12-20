// SPDX-License-Identifier: GPL-2.0-or-later

// A game's container unpacked on the card into a folder that kaiHEN's LayeredFS takes as it is (a "game folder"):
//
//   <folder>/exefs/        the game's program: its modules, the newest that has one, and an empty <name>.stub for each
//                          module name it hasn't (so that the title it runs in place of keeps none of its own)
//   <folder>/romfs.bin     its files, the game's and its updates' laid over them, as one RomFS image
//   <folder>/info.txt      what it is (title_id, kind, title, publisher, version, save, journal): lines of key=value
//   <folder>/icon.jpg      its icon, when the container has one
//   <folder>/control.nacp  its control data, when the container has it
//
// It is made under a hidden name beside where it goes (".<name>.unpacking"), and given its name only once it is whole (the
// caller deletes the container then, if it is to be). On a thread of its own: Look() says how far it is.
#pragma once

#include "../../storage_verify.h"
#include <cstdint>
#include <string>
#include <vector>

#include "nup.h"
#include "../bridge.h"

namespace Extract {

struct Progress {
    bool running{};
    bool cancelled{};
    bool romfs_mismatch{};
    bool finished{}; // The last one ended (well or not): `error` is empty when it went well.
    std::uint64_t done{}, total{}; // Bytes written, of all there are to write.
    std::string stage;   // What it is doing, in words.
    std::string error;   // Why it stopped, when it did.
    std::string folder;  // The folder made (card path as the C library takes it), once it is whole.
    std::string recovery; // An identified unfinished archive folder that can be retained before retry.
};

/// A NUP container's game unpacked into `into` (as the C library takes it; it mustn't be there yet). False, with `error`,
/// when it can't even begin.
bool StartNup(const std::vector<Nup::Part>& parts, const std::string& source, const std::string& into,
              std::uint64_t title, std::string& error);
struct PendingNup {
    std::string source, index;
    std::uint64_t title{}, bytes{};
};
bool CheckPendingNup(const PendingNup& job, const std::string& folder, bool& pending);
bool StartNupVerify(const std::vector<Nup::Part>& parts, const std::string& folder, std::string& error,
                    const PendingNup& job = {});

/// Stage an existing Switch NSZ import for a native LayeredFS launch.
bool StartSwitch(const std::string& imported, const std::string& into, std::uint64_t title, std::uint64_t romfs_size,
                 const char* name, const char* replace, std::uint64_t reclaim, std::string& error,
                 const std::string& confirmed = {}, std::uint64_t fresh = 0);
bool StartUsbRomfs(const std::string& source, const std::string& into, const IzLayeredMetadata&, std::string& error);
/// Whether the main module of a verified 64-bit Switch import has a Switch 2 code header.
bool SwitchEditionProgram(const std::string& imported);
struct SwitchCopy {
    std::string folder, name;
    std::uint64_t title{};
};
bool PreviousSwitchCopy(const std::string& root, const char* keep, std::uint64_t keep_title, SwitchCopy& copy);
bool RemoveSwitchCopy(const std::string& root, const std::string& folder, IzStorageProgress progress, void* context);
bool SwitchPinned(const std::string& root, std::uint64_t title);
bool SetSwitchPinned(const std::string& root, std::uint64_t title, bool pinned);

/// An NSP file's game, or a game card's dump's (XCI), unpacked the same way with the console's keys (`keys`: a prod.keys
/// file), with its update's NSP over it when `update` isn't empty (an update on the same game card is taken by itself). `want`:
/// which game, of a dump that has more than one (0: its largest).
bool StartNsp(const std::string& nsp, const std::string& update, const std::string& keys, const std::string& into, std::uint64_t want,
              std::string& error, const std::string& confirmed = {});

/// The games in an NSP or a game card's dump (a collection's card has several): read with the keys, at once.
struct Title {
    std::uint64_t title{};
    std::string name;
    std::uint64_t size{};
    bool selects_user{}, arm32{};
};
bool Games(const std::string& path, const std::string& keys, std::vector<Title>& out, std::string& error, IzSwitchArchive* stream = nullptr);

Progress Look();
/// Asks the one that runs to stop: what it made is deleted, the container stays.
void Cancel();
/// Once it has finished: its thread is let go, and Look() is empty again.
void Clear();
void Stop();

/// Bytes free on the card the path is on; 0 when that can't be told.
bool SwitchSize(const std::string& imported, std::uint64_t romfs_size, std::uint64_t& bytes);
bool QueryFreeSpace(const std::string& path, std::uint64_t& bytes);
std::uint64_t FreeSpace(const std::string& path);

/// The size of the game folder a container makes (its program and its files), and whether the container can be unpacked at
/// all: false, with `error`, when it can't.
bool NupSize(const std::vector<Nup::Part>& parts, std::uint64_t& size, std::string& error,
             IzNupCancel cancelled, void* context);

} // namespace Extract
