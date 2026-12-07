# NX2 BreRun — Usage FAQ

Mods, patches, game updates, save slots, transfers and installation in NX2 BreRun.

- [1. What is the difference between mods, patches and game updates?](#1-what-is-the-difference-between-mods-patches-and-game-updates)
- [2. How do I add a mod from USB or through the browser?](#2-how-do-i-add-a-mod-from-usb-or-through-the-browser)
- [3. Which mod archives and folder layouts are supported?](#3-which-mod-archives-and-folder-layouts-are-supported)
- [4. Can I upload folders over FTP, and what happens to the archives?](#4-can-i-upload-folders-over-ftp-and-what-happens-to-the-archives)
- [5. How do I enable, order, inspect and remove mods?](#5-how-do-i-enable-order-inspect-and-remove-mods)
- [6. How do I use Atmosphère mods and mods for installed HOME games?](#6-how-do-i-use-atmosphère-mods-and-mods-for-installed-home-games)
- [7. How do I inspect and switch IPS and IPS32 patches?](#7-how-do-i-inspect-and-switch-ips-and-ips32-patches)
- [8. How do I manage game updates and check their version?](#8-how-do-i-manage-game-updates-and-check-their-version)
- [9. How do I use Direct loader slots for Switch 1 and Switch 2?](#9-how-do-i-use-direct-loader-slots-for-switch-1-and-switch-2)
- [10. How do LayeredFS saves and history work?](#10-how-do-layeredfs-saves-and-history-work)
- [11. Where is game data stored?](#11-where-is-game-data-stored)
- [12. How do I update BreRun and migrate existing data?](#12-how-do-i-update-brerun-and-migrate-existing-data)
- [13. How do I transfer games and manage SD card space?](#13-how-do-i-transfer-games-and-manage-sd-card-space)
- [14. What should I do if a game, mod or save does not work?](#14-what-should-i-do-if-a-game-mod-or-save-does-not-work)
- [15. How do I install NX2 BreRun in kaiHEN or IZ2S?](#15-how-do-i-install-nx2-brerun-in-kaihen-or-iz2s)
- [16. How do I use USB and PC game sources?](#16-how-do-i-use-usb-and-pc-game-sources)

## 1. What is the difference between mods, patches and game updates?

| Content | What it changes | Where to manage it |
| --- | --- | --- |
| RomFS resource mod | Text, textures, models, audio, interface assets and other game resources | **Mods** |
| IPS/IPS32 code patch | Executable bytes for a particular module Build ID | **Mods → More → Code patches** or **Launch and donor → Patch compatibility** |
| Game update | The game's update archive and its version | **Game update** |

A mod can require a particular game update or an additional code patch. A resource pack being installed successfully does not prove that the author supports the selected game version. A matching patch Build ID identifies the module; it does not prove that the patch will behave correctly.

## 2. How do I add a mod from USB or through the browser?

For USB, put the original ZIP or 7z on a FAT32 or exFAT drive. Open **Mods → Add mods → USB drive** from the selected game, browse to the archive, and choose **A · Install mod**. BreRun keeps the archive in the game's **Mod archives** and keeps the browser in the same folder so you can select another file. Back at the root returns you to Mods or Mod archives. In Mods, press **A** to enable the pack for a LayeredFS launch, then press **B** to save the selection.

For a browser upload, follow these steps.

1. Highlight the game in the library and open **Y → Mods**, or use the **Game content** shortcut.
2. Select **Add mods → Network transfer**. The transfer screen shows the game, destination and current four-digit code.
3. On a computer or phone on the same local network, open the exact **HTTP address shown by BreRun**, normally using port **38617**. Enter all four digits, including any leading zero.
4. Select the original `.zip` or `.7z` archive. Select several archives to create a queue; one batch can contain up to 64 files.
5. Keep BreRun open. Watch **Receiving**, **Installing** and **Installed** on the console or web page. A completed upload is checked and installed before the browser reports success. A rejected archive is marked as failed, and later queued files can still be processed.
6. When the queue is finished, press **A (Choose mods)** to stop the receiver and return to Mods. Select the new pack and press **A** to change it from **Off** to **On**. Press **B** to save local selection changes and return.
7. Launch through LayeredFS using the game version required by the mod. To check a visual mod, visit the scene, outfit or menu the author says it changes.

The destination is already tied to the selected game. There is no need to enter its TitleID in the browser or rebuild the archive yourself. A TitleID-scoped archive must match that game. The archive importer does not automatically guess between several games or alternative resource trees.

If the receiver locks after eight incorrect codes, stop and restart it on the console and use the newly displayed code. The receiver stops when BreRun exits or a game launches. For mod uploads, **A (Choose mods)** or **B (Stop & back)** stops the receiver and returns to Mods; wait for installation to finish first. On the main game-transfer screen, **B (Hide)** leaves the receiver running inside BreRun, while **L** stops it.

## 3. Which mod archives and folder layouts are supported?

The resource importer recognises these layouts, including one outer download folder:

```text
romfs/...
<TitleID>/romfs/...
contents/<TitleID>/romfs/...
atmosphere/contents/<TitleID>/romfs/...
atmosphere/titles/<TitleID>/romfs/...
```

A small `about.txt` beside `romfs/` can supply the pack description. Small author README, LICENSE and CREDITS documents remain available in the original archive. Recognition of an archive wrapper does not add support for every other type of file in it.

Supported compression:

- ZIP and ZIP64 with stored or Deflate entries.
- Unencrypted single-file 7z, including solid LZMA/LZMA2, Copy, Deflate, BZip2 and PPMd streams.

Not accepted by the automatic resource importer: password-protected archives, numbered 7z volumes, self-extracting executables, RAR, ambiguous multiple RomFS roots, multiple target games, unsafe paths/links and unsupported executable, cheat or patch payloads. A package that requires code changes should be handled through the appropriate patch mechanism instead of treating it as a resource-only pack.

There is no 512 MiB application cap. However:

- ZIP/7z inputs are kept as single files; on FAT32 an individual file must be smaller than 4 GiB.
- Extracted files must also fit the filesystem's per-file limit.
- The card needs room for the original archive, the staged extraction and, during replacement, the previous pack until the new one is published.
- The archive catalogue is bounded to 4,096 entries.
- 7z extraction runs on the console. Solid data is streamed instead of loading the complete unpacked archive into RAM. Speed depends on codec, compression settings, file count and the SD card; no universal MB/s figure is claimed.

Archive and file integrity, filename collisions and free space are checked before publication. Cancelling the receiver during extraction cleans the staged import and keeps the complete archive for a later retry.

## 4. Can I upload folders over FTP, and what happens to the archives?

The browser mod workflow is **HTTP**, even if you previously used FTP to copy files. An HTTP URL pointed at an FTP port does not become an HTTP transfer page.

| Method | Intended use | Destination |
| --- | --- | --- |
| BreRun browser Transfers | Game archives or per-game ZIP/7z resource packs | Games go to `SD:/Games/`; mod archives go to the selected game's `downloads/` |
| External full-SD FTP server, such as IZ2S FTP | Copy original archives or already unpacked folders | The chosen SD path; the FTP client must preserve the folder structure |
| Mounted SD card on a PC | The same folders, large-file preparation and offline backups | The chosen SD path |

To copy a whole unpacked mod folder, use an FTP **client** with the FTP server's displayed `ftp://` address. For the selected game, put the resource tree here:

```text
<data-root>/contents/<TitleID>/mods/<Mod name>/romfs/...
```

Then reopen or refresh Mods and enable the pack. Browser Transfers accepts archive files; it is not a recursive folder uploader. Generic FTP does not provide BreRun's automatic game-archive splitting.

Alternatively, copy an original `.zip` or `.7z` to:

```text
<data-root>/contents/<TitleID>/downloads/
```

Open Mods after the external copy finishes. BreRun processes supported archives there automatically. Do not copy into a live pack while the game is using it.

**Original ZIP/7z files are retained after extraction.** Completion records prevent the same unchanged archive from reinstalling on every visit. Deleting its installed pack also does not cause an unchanged retained archive to reinstall itself. A fresh browser upload can reinstall a deleted pack; the archive menu also offers explicit install/replacement actions.

To remove only the downloaded archive, open **More → Mod archives**, select it and use **X → Delete archive**. Removing the archive does not remove an already installed resource pack.

## 5. How do I enable, order, inspect and remove mods?

- **A** on a local card toggles **On / Off**. The cursor highlight and the enabled state are separate.
- **X** opens a pack's files and conflict information. Inspect the description and overlapping paths before combining packs.
- **L / R** changes local priority. A higher number wins when enabled packs provide the same file.
- **B** saves local changes and returns. If writing the selection fails, the menu keeps the pending choice so it can be retried.
- **Y → More** opens archives, profiles, one-time clean launch and advanced operations.

**Named profiles.** Use **More → Profiles** to save and later apply a set of enabled packs and their order. A profile can bind a LayeredFS save slot, useful for separating a modded playthrough from another one. This binding affects LayeredFS; it does not select the Direct loader slot. Missing packs are reported instead of silently substituting another pack or resetting the slot. Profile selection does not duplicate the installed resource files.

**One-time clean launch.** Use **More → Launch without mods** to test a launch without optional user mods while keeping the normal donor and save route. It does not delete packs or permanently rewrite the saved mod selection. This is a useful diagnostic comparison, not a way to undo changes a mod has already written into a save.

**Delete a local pack.** Highlight it, open **Y → More → Delete selected mod**, review the name, path and size, then confirm with **A**. Its active selection is disabled first. Saved profiles remain and can show that pack as missing. If the pack is applied to an installed HOME game, remove that application first. Saves, other packs and existing Atmosphère files are outside this deletion.

## 6. How do I use Atmosphère mods and mods for installed HOME games?

### Reuse an existing Atmosphère RomFS directory

BreRun can read matching resources from:

```text
SD:/atmosphere/contents/<Program ID>/romfs/
```

In the game's Mods screen, toggle the **Atmosphère** card with **A**. **X** shows the source details. The preference is saved immediately for that game. BreRun reads the existing source rather than copying or reorganising it.

Atmosphère resources are applied before selected local packs, so a selected local pack wins an overlapping resource path. A `flags/fsmitm_disable.flag` in the Atmosphère title directory disables that source. A one-time clean launch excludes optional resource sources. Changes to source files or source selection invalidate an outdated prepared full image.

This feature is for **RomFS resources through LayeredFS**. It does not import cheats, executable replacements, IPS patches or `manual_html`, and it does not make Atmosphère resource folders work in the Direct NUP/RomFS loader. BreRun's separate `mods/<name>/romfs` library preserves independently switchable packs; Atmosphère's active `contents/<ID>/romfs` tree is the resource source, not a BreRun mod-profile catalogue.

### Apply a local pack to an installed game

1. In Global settings, open **Installed game mods** to browse the console's installed application records, including games absent from the BreRun dump library.
2. Select the title and intended base/update revision. Numeric installed revisions are content-record identifiers; they are not necessarily the display string such as `1.3.0`.
3. Launch that edition from HOME once and close it so its Program ID can be confirmed.
4. Review the pack from that edition's list, or use **Mods → More → Apply to HOME game** for a selected local pack.
5. Check the displayed Program ID and file count, then confirm. BreRun rechecks the installed revision before changing resources.
6. Use the same reviewed operation to remove the pack from HOME later.

Browsing the list does not modify installed games. Application is explicit. BreRun records hashes of the files it owns, refuses conflicting or externally edited files and permits disjoint resources to coexist. Reopen the operation after an interruption to finish recovery. This action manages resource files for the installed game; it does not install a game update or make a code patch compatible.

## 7. How do I inspect and switch IPS and IPS32 patches?

Put an already compatible game-local patch in the game's `exefs_patches/` directory, retaining the package's Build ID filename. The catalogue also inspects `SD:/kaihen/exefs_patches/` and `SD:/kaihen/nro_patches/`. These are advanced code-patch sources, separate from the ZIP/7z RomFS importer.

1. Prepare/import the relevant game version so its module headers are available.
2. Open **Y → Mods → Y (More) → Code patches**. The same catalogue is available as **Patch compatibility** in launch settings.
3. Select a file and press **A** for its source, module match and overlapping packages. **X** on the catalogue refreshes it after a game or patch update.
4. In the details of an eligible matching **game-local** patch, use **X → A** to pause it for future BreRun launches. The original file stays in place.
5. Use the same reviewed action to restore its selection. BreRun rechecks file contents, Build ID and conflicts; a changed file remains paused.

Shared kaiHEN patch directories are inspected, not globally enabled/disabled by this per-game control. An NRO inside an unopened RomFS image can remain unverified. Keep the distinction between **matches**, **mismatches** and **unverified**; only the actual inspected module is identified by its Build ID.

For provenance, press **Y → Package source** on patch details. An optional `patch-sources.tsv` beside `layered.cfg` supplies local notes in the form `SHA-256<TAB>package name<TAB>source`. It is UTF-8 without a BOM. Limits are 64 KiB, 512 nonblank rows, 96 UTF-8 bytes for the name and 192 for the source. Patch files up to 16 MiB can be hashed for these notes. **X** rereads the file and notes. The displayed source is your recorded attribution, not an online authenticity verdict.

## 8. How do I manage game updates and check their version?

Open **Y → Game update** for a Switch 1 archive. The screen distinguishes:

- **Patch version:** the human-readable display version from the update's own NACP.
- **Package revision:** the separate numeric content revision.
- Source, size, enabled state and whether the current prepared import already uses it.

A missing or unreadable display version is shown as unavailable. BreRun does not substitute the base game's version or guess from a filename. Details remain visible while a separate update is Off.

Place a matching update beside its base, for example:

```text
Game.nsz                 Game.nsz.update.nsz
Game.nsp                 Game.nsp.update.nsp
Game.nsz                 Game.nsz.update.nsp
Game.xci                 Game.xci.update.nsp
```

For split archives, keep consecutive suffixes such as `.001`, `.002` and so on. Mixed NSP/NSZ updates are supported; when both are present, BreRun prefers the base's format, with NSP preferred for XCI. Title identity and version are checked.

Separate updates for NSP/NSZ are on by default. **A** toggles the update, **X** refreshes. The preference is stored beside the base as `<base-name>.update.cfg`. Switching may prepare another import; it does not delete existing prepared versions or saves. An update embedded in XCI or NUP cannot be separated by this toggle, and XCI update handling remains automatic. Running without an embedded update requires an appropriate standalone base dump.

## 9. How do I use Direct loader slots for Switch 1 and Switch 2?

1. Select the game and open **Y → Saved data**.
2. Press **Y (Direct slot)**.
3. Select **Slot 1–9** and press **A (Use slot)**.
4. Return to the library. The Direct loader card shows the selected slot. Launch the game normally.

Each game has its own selection. An unused slot starts a separate playthrough; switching back returns to the previous slot's files. Selection itself never copies, merges or deletes saves. The choice changes only `direct_slot` in `loader.cfg` and preserves other loader settings. Resetting performance settings also keeps the Direct slot selection.

The path is:

```text
<data-root>/contents/<TitleID>/saves/direct/slot-N/
```

An application's own save cells are **inside** that BreRun slot. For example, a game may have `account.sav`, `option.sav` and several `slot_00`/`slot_01` directories. They belong together within one BreRun `slot-1`; they must not be mistaken for separate BreRun slots and redistributed individually.

**Maintenance → Back up saved data** copies the selected Direct slot into a dated UTC directory under `backups/direct/slot-N/`. The LayeredFS **Slot history** operations below are a separate account-save mechanism; Direct slots do not automatically gain that complete history interface or the LayeredFS post-recovery snapshot workflow.

Old flat `saves/direct/` data is not read as a fallback. It must be moved as a complete tree into `saves/direct/slot-1/` using a checked migration. A malformed/unreadable selector or a mixed/invalid Direct directory is refused rather than silently selecting another playthrough.

## 10. How do LayeredFS saves and history work?

Open **Y → Launch and donor → Saved data**. This groups the regular **Slot**, **Save handling**, and **Import direct-loader save** controls.

- **Direct to SD card:** supported account saves are written to the selected SD slot during play. It requires the compatible save module and host route.
- **Through donor:** the session uses the donor's storage and returns progress to the corresponding SD slot during recovery. Close the game and reopen the same BreRun installation to complete that recovery.
- If **Allow its installed copy** is enabled, the installed game's system-save or separate-slot policy is shown in context. A system save and a BreRun SD slot are different destinations.
- A bound mod profile can override the ordinary LayeredFS slot. The UI identifies that binding.

Press **X** to save launch settings. LayeredFS account trees use `saves/slot-N/<profile-UID>/`; their snapshots use `backups/slot-N/`. This format is deliberately separate from Direct loader files. Merely renaming a system-save container or a UID directory does not convert it to another format.

Open **Y → Saved data → X (Slot history)** to work with LayeredFS history. **L / R** changes the viewed slot, **A** opens details and **Y (Actions)** exposes available operations for the selected entry.

- Create a checked manual snapshot of the slot's profile files.
- Name slots and snapshots, and pin recovery points that must be retained.
- Export a verified copy; `BreRun-files.tsv` records exported paths and sizes.
- Restore a snapshot into an explicitly chosen **unused** slot. Existing working slots are not overwritten.
- Choose **Use this slot on next launch**. With a mod binding, this updates the current binding without altering its saved preset or mod order; otherwise it changes the game's ordinary slot.
- Choose a retention policy: keep every snapshot, or retain at least 5 or 10 automatic snapshots while trimming eligible older exact duplicates. Unique, pinned, named and manual snapshots are preserved.

Before a direct-to-SD LayeredFS launch, BreRun makes and verifies a pre-launch copy of populated account profiles. After the game closes and a matching donor recovery completes, it automatically publishes a verified history snapshot. Empty slots need no copy. Errors keep **Retry / Back** available; retries reuse the same verified generation rather than duplicating it.

If a copy is reported as **Card write unconfirmed**, keep its source and reopen BreRun to recheck/confirm it. Retry an interrupted restore using the same snapshot and destination when offered. Verification of a snapshot proves the copy matches its source; it does not prove that the game successfully loaded or saved it.

**Import from Direct loader** copies the selected Direct slot into an unused LayeredFS slot for reviewed account profiles. It preserves the Direct source and existing slots. This is a copy operation for testing a launch route, not a universal save-format converter or a guarantee that every title accepts the result.

## 11. Where is game data stored?

BreRun uses one of these data roots:

| Card setup | Data root |
| --- | --- |
| Valid IZ2S card marker | `SD:/iz2s/modules/nx2-brerun/` |
| No valid IZ2S card marker | `SD:/switch/nx2-brerun/` |

The marker determines the data root even when the executable is opened through Homebrew Menu.

```text
contents/<UPPERCASE 16-digit base TitleID>/
  loader.cfg
  layered.cfg
  mods/<Pack name>/romfs/...
  downloads/<Original author archive>.zip   # or .7z; retained
  profiles/selection.txt
  profiles/presets/<Profile name>/...
  saves/direct/slot-1/...                   # Direct slots 1–9
  saves/slot-1/<profile-UID>/...             # LayeredFS slots 1–9
  backups/direct/slot-1/<UTC timestamp>/...
  backups/slot-1/<snapshot>/...
  exefs_patches/...
  patch-sources.tsv                         # optional local attribution
  romfs/...                                 # optional loose resources
  cache/<index>/...                         # game cache storage, not a save slot
```

The original game archive and its `.nxbrerun` import keep their existing locations. BreRun's save directories are not Atmosphère system-save containers. Reusing the familiar `contents/<TitleID>/romfs` resource layout does not make arbitrary saves interchangeable or make the separate pack library a SimpleModManager database.

## 12. How do I update BreRun and migrate existing data?

**If your data already uses numbered slots:** keep the existing game data root and selected slots. Updating the executable does not require moving those saves again.

**From an older installation:** make a verified backup before replacing or rearranging data. Close the game and reopen the current BreRun to finish donor restoration first. Replacing the NRO does not migrate saves, rename old game directories or merge different playthroughs.

For a reviewed one-game migration, the structural mappings are:

| Old data | Current destination within `contents/<TitleID>/` |
| --- | --- |
| Direct `save/`, or flat `saves/direct/` | Entire tree into `saves/direct/slot-1/` |
| `save-lfs/` | `saves/slot-1/`, preserving all profile UID directories |
| `save-lfs-N/` | `saves/slot-N/`, retaining all profile UID folders |
| `save-lfs-N.backups/` | `backups/slot-N/`, with any path-bound recovery metadata reviewed |
| `modsets/<Pack>/romfs/` | `mods/<Pack>/romfs/` |
| `modsets.inbox/` | `downloads/` |
| `modsets.enabled` and named presets | Current `profiles/selection.txt` and `profiles/presets/` layout; review bindings and metadata |

Resolve the correct base TitleID before moving data. If several old folders or a populated destination exist for that title, review them separately; do not merge or overwrite saves to make the names match. Recovery records may bind exact paths, games, sessions and slots, so a recursive search-and-replace is not an adequate migration.

Older data aliases and flat Direct saves are not supported as runtime compatibility paths.

## 13. How do I transfer games and manage SD card space?

Open **ZR → Transfers** from the library or Files. Enter the console's current four-digit code in the browser and send NUP, NSP, NSZ or XCI files. Select all parts of an already split archive together. The queue is visible on the browser and console.

**B** hides the panel while receiving continues. **X** pauses and retains partial data; **R** selects a paused transfer. To resume, reconnect with the current code and choose the same original file or parts. **Y → A** cancels a transfer and removes its partial data. **L** stops the receiver. Completed games are stored in `SD:/Games/` and can appear in the library after verification.

For game archives, the HTTP receiver can split a large upload into FAT32-sized parts, normally up to 4000 MiB. This game-transfer feature does not split a mod ZIP/7z input. A generic FTP upload also does not automatically split it. Keep consecutively numbered parts together; gaps, ambiguous part sets and size mismatches are reported.

**Maintenance → SD card storage** reports the source, import, prepared copy, resources, saves and snapshots. Review a prepared copy before reclaiming its space. **Keep prepared copy** protects a title; replacement defaults to **Keep both copies**. The new copy is verified before an eligible old one is removed. Original game dumps are retained.

For a large resource selection, **Mods → More → Prepare full image → Save and prepare** can build a separate full RomFS image from the prepared game, update and selected resources. Enable **Whole RomFS** to use a verified compatible image. Cancellation preserves sources, and changed inputs invalidate the cache. This is an advanced preparation option with additional storage and verification cost, not a requirement for ordinary mod installation.

## 14. What should I do if a game, mod or save does not work?

**A mod appears installed but nothing changes.** Check that its card is On, the game is launching through LayeredFS, its target TitleID/version matches, another pack does not override the same files, and the mod actually changes the scene you are viewing. Check whether the author requires an executable patch. Installation alone does not enable the pack.

**An archive was rejected.** Read the reported reason: wrong game, ambiguous root, unsupported payload, password/multivolume format, filename collision, damaged data or insufficient storage. Keep the original archive. Use the manual archive review for explicit replacement; an existing pack is never silently overwritten by automatic import.

**A new slot looks empty.** That is expected for an unused slot. Re-select the previous slot to return to its files. Internal in-game save cells and BreRun slots are not the same thing.

**A donor recovery is pending.** Close the game and reopen the same BreRun installation before starting the donor, changing versions or moving folders. Diagnostic recovery actions recheck the recorded session; bypassing the journal is not part of the update workflow.

**A game fails to start.** Open **Maintenance → Diagnostics** for that game. Inspect the last LayeredFS launch, preparation/recovery report, game log and previous log/crash report where available. **X** exports a viewed log/report. The failure screen can offer a source check, one clean launch, save history or another compatible donor. Reports distinguish preparation failure, submitted launch, matching host result and unconfirmed evidence.

A successful install, matching file hash, Build ID match or completed recovery is not itself proof of gameplay compatibility. Use the same account and selected slot, make a recognisable in-game save, close the game correctly, reopen BreRun for recovery where required, and load that progress again.

## 15. How do I install NX2 BreRun in kaiHEN or IZ2S?

The release includes **`nx2-brerun-v0.99.nro`** and **`nx2-brerun-v0.99.zip`**. The NRO contains the save module, fonts and icons. A separate `standin.nso` is not required; existing external module files are left untouched.

The ZIP supplies this one standard kaiHEN layout:

```text
switch/nx2-brerun/
  nx2-brerun.nro
  licenses/
    LICENSE
    THIRD_PARTY_NOTICES.md
    THIRD_PARTY_LICENSES.txt
    common/...
    switch1/...
    standin/...
    menu-icons/...
```

Extract it to the SD root with its paths intact. Licence texts and provenance are external files in `licenses/`; the archive contains no separate runtime `standin.nso` and no duplicate IZ2S executable tree. For a simple executable update, use the standalone NRO. A separate IZA is not produced.

The module still goes into the game's checked session copy when needed, just as before. Embedding it changes delivery, not its code, save format, donor recovery rules or required host capabilities. Normal Direct loader slots remain a separate save route.

Install the NRO at the entry point you use:

| Menu | Destination |
| --- | --- |
| kaiHEN / Homebrew Menu | `SD:/switch/nx2-brerun/nx2-brerun.nro` |
| IZ2S | `SD:/iz2s/modules/nx2-brerun/launcher.nro` |

Create the application folder if needed. If an older IZ2S menu uses `nx2-brerun.nro` in that module folder, update that alias with the same bytes. If you keep multiple launcher entries, update the entries you use. For a manual IZ2S installation, copy the ZIP's `licenses/` folder beside that NRO as well.

Before replacing the executable, close the game and reopen the current BreRun to complete donor recovery. Keep the previous NRO as a rollback copy, check the new file against `SHA256SUMS`, and verify the copy on the SD card. Replacing an NRO does not migrate old save layouts or merge playthroughs; see section 12.

## 16. How do I use USB and PC game sources?

### Browse USB or install a Switch 1 RomFS game

Choose **− → Sources → Browse USB files**. **A** opens a folder, **B** goes up one level, **X** refreshes, **Y** toggles the game filter, and **L/R** changes pages when needed.

- On an original Switch 1 NSP or XCI, **A · Prepare on SD** installs ExeFS and RomFS on microSD. Select the first part of a numbered archive. This route uses the console's game keys.
- In a prepared Switch 1 folder with ExeFS and RomFS, **ZR · Install on SD** copies the prepared game. The original USB files stay in place.
- After either installation, open the main SD library and press **A** on the **RomFS** card. To change the donor, open the game's launch options with **Y**.
- **ZR · Copy to SD** copies a supported game archive to the SD library. A supported Switch 2 NUP can also open directly from the USB browser.

### Open an experimental game library

**USB drive (Experimental)** and **PC server (Experimental)** require an active kaiHEN host reporting protocol 14. Prepared LayeredFS streaming also requires compatible HEN and RO files with external-path support. On stock IZ2S fast7, install the Switch 1 RomFS game on microSD and launch it from the SD library.

For PC streaming, run [BreRun PC Server](../tools/brerun-server/README.md) on the same local network and choose a dedicated folder of prepared games. A prepared game has its complete `exefs/` and an image at `romfs.bin` or consecutive parts in `romfs.bin/`. If discovery fails, highlight **PC server (Experimental)** and press **Y · Server address**. Enter the private IPv4 address and port printed by the server.

Keep the selected source available during play. A disconnected source can interrupt the game. If it freezes, close it from HOME and reopen BreRun to finish donor recovery.
