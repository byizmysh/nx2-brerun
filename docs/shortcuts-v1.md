# BreRun Shortcut Catalog v1

Open BreRun from IZ2S. Use **R3 → Pin all games in IZ2S** and save with
**X**. On includes eligible SD games added on future scans. Off removes
automatic pins and leaves individual pins in place. Both controls are hidden
in stock kaiHEN.

Highlight a game and press **Y → Show in IZ2S**. The row shows its current
rule and status. Each action takes effect immediately.

| Button | Result |
| --- | --- |
| **A** | Always pin this game or refresh its existing pin. |
| **X** | Always pin and confirm that you tested this edition with this version of BreRun. |
| **Y** | Always hide this game, even when global pinning is enabled. |
| **R** | Clear the exception and follow the global setting again. |

The first sync preserves earlier shortcuts as individual pins. BreRun stores
exceptions in its private `shortcuts/pins.v1` file. Only a complete SD scan can
update the catalog. Ambiguous or incomplete games are skipped for automatic
pinning. An unavailable individual pin keeps its place until removed.
The v1 catalog holds 64 shortcuts. Individual pins take priority, followed
by previously published automatic pins and then new games in library order.
If the panel is full, hide a game to free a place. No game or save files change.

IZ2S reads the catalog on library entry or refresh. Press **Y** on a card
in IZ2S to view its status, mark it as a favorite or hide it. IZ2S keeps
its own hidden cards and favorites across catalog updates.

The installed provider is `SD:/switch/nx2-brerun/nx2-brerun.nro`.
The regular build publishes `SD:/nx2-brerun/shortcuts/v1/catalog.brc`.
The test build uses its own data directory. No game files, save paths or private
runtime parameters are exported.

## Catalog

All integers are unsigned little-endian. Fixed-width strings are UTF-8, have a
terminating zero and do not contain control characters. Hexadecimal fields are
lowercase ASCII of the indicated length, followed by a zero. Writers zero-fill
remaining bytes. A file is exactly 48 + 256 × entry count bytes.

| Header offset | Size | Meaning |
| --- | --- | --- |
| 0 | 8 | ASCII `BRSCAT1` followed by LF |
| 8 | 4 | Schema version, 1 |
| 12 | 4 | Capabilities, bit 0 for catalog, bit 1 for v1 launch |
| 16 | 8 | Positive generation, incremented at publish |
| 24 | 16 | BreRun version, as in NACP |
| 40 | 4 | Entry count, 0 to 64 |
| 44 | 4 | Reserved, zero |

| Entry offset | Size | Meaning |
| --- | --- | --- |
| 0 | 33 | Opaque shortcut ID, exactly 32 hex characters, unique in the catalog |
| 33 | 96 | Title |
| 129 | 16 | Display version, may be empty |
| 145 | 16 | Version of BreRun used for user confirmation, or empty |
| 161 | 17 | Game Title ID, 16 hex characters |
| 178 | 1 | Platform, 1 Switch, 2 Switch 2, 3 Switch 2 Edition |
| 179 | 1 | Availability at the last complete BreRun library scan, 0 or 1 |
| 180 | 17 | Icon tag, 16 hex characters, or empty |
| 197 | 33 | Opaque edition/version revision, exactly 32 hex characters |
| 230 | 26 | Reserved, zero |

An icon, when present, is `icons/<id>-<tag>.rgba`, relative to the catalog
directory. It is exactly 36,864 bytes, top-to-bottom rows of 96 RGBA pixels.
Render a fallback if the icon is missing or unreadable. Cap the read at 64
records and reject invalid lengths, malformed fields or duplicate IDs.
Ignore unsupported schemas and leave the installed BreRun app available.
Only a missing primary catalog permits trying `catalog.brc.previous`.

Bulk sync can publish titles first. The card worker adds artwork in the background.
Each icon is complete before a catalog references it. It keeps the previous
catalog and its referenced icons readable after replacement. The ID
distinguishes the platform, Title ID and source kind. For NUP images with an
index digest it follows the source across a move, provided there is a unique
match. For other sources it uses the library path. If BreRun cannot establish a
unique identity after a move, the old shortcut becomes unavailable and the user
can publish a new one. The revision covers the version and known image metadata.
A metadata match does not establish that the game launches.

## Launch

Use the installed NRO via the normal NRO handoff. Pass one additional argument
after the executable: `--brerun-shortcut-v1=<id>`. Send it only if the catalog
advertises v1 launch, the entry is available, and the installed provider version
matches the catalog. Otherwise the provider can be opened with no arguments.
An unknown provider version or unavailable game must never lead to a guessed
path or to another game being selected.

After updating BreRun, open it once and let the SD library refresh. Return to
IZ2S and refresh the cards. A launcher may offer only **Open BreRun** until
the versions match. A v1 request already issued against an earlier numbered
build in the same release series can still complete after live verification.
This never transfers a working-status confirmation to a newer build.

On a shortcut launch, BreRun shows the game title and icon while it completes
any pending donor recovery and automatic save snapshot. The last library
index supplies a location for a unique matching ID. BreRun reopens the source
and checks its identity and revision before launching. This single lookup
does not replace the full library index or refresh unrelated cards. A missing
or stale location triggers one full SD search. An incomplete search, ambiguous
match, changed version or interrupted recovery stops automatic launch.

Press **B** during lookup to return to the launcher. BreRun uses the same
launch method and donor checks as **A** in its library. For Direct loader
games that need a startup user, BreRun selects a sole verified local profile
or opens the system picker. Games that choose their own user retain that
behavior. With LayeredFS, the system and game handle user selection. If
preparation, a donor or confirmation is needed, BreRun shows that step.

## Optional details in IZ2S List view

Open the BreRun SD library once after updating. Existing pins refresh without
being removed or added again. In IZ2S, choose **L3 → Appearance → List**.
Highlight a game to see its format, size, Title ID, version, launch method,
slot, saved profiles, mod selection, matching preset, save and snapshot dates
when applicable, source and preparation or host notices. Dates use UTC.
The information reflects the last completed BreRun refresh. It can change
after a different host, user or launch method is selected.

After the SD scan, BreRun queues available shortcuts on its existing card
reader. The selected game takes priority. A completed card also refreshes
after returning from settings. Nothing is written if the bytes match.
The optional file is `details/<id>.brd` under the v1 export. A flushed
temporary file replaces the old file, keeping a `.previous` sibling.
Removing a pin in BreRun removes its detail files. The v1 manifest, icon,
shortcut identity, handoff and favorites are unchanged.

The record is exactly 1600 bytes, with byte-aligned fields in this order.
Text fields are NUL-terminated UTF-8. Numeric flags are single bytes.

| Fields | Bytes |
| --- | --- |
| Literal `BRSCARD1`, provider, ID, revision, title ID | 8, 16, 33, 33, 17 |
| Platform, warning, direct, zero padding | 1, 1, 1, 2 |
| Format, size, version, route | 40, 32, 40, 128 |
| Profiles, mods, preset, modified, snapshot | 128, 200, 96, 40, 40 |
| Relative source label, hint, full title | 512, 96, 128 |
| FNV-1a 64 of bytes 0 through 1591, little endian | 8 |

The reader checks the installed provider, record identity, edition, revision,
length, flags, text and checksum. It reads a previous record only while the
main file is absent. A missing, unsupported or invalid record leaves the
ordinary shortcut intact. Every field is display-only, including the source
label. IZ2S never opens a game or save path from the record.
