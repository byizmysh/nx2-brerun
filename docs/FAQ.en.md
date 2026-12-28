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
- [17. How do I launch a Switch 2 NUP with LayeredFS?](#17-how-do-i-launch-a-switch-2-nup-with-layeredfs)

## 1. What is the difference between mods, patches and game updates?

| Content | What it changes | Where to manage it |
| --- | --- | --- |
| RomFS resource mod | Text, textures, models, audio, interface assets and other game resources | **Mods** |
| IPS/IPS32 code patch | Executable bytes for a particular module Build ID | **Mods → More → Code patches** or **Launch and donor → Patch compatibility** |
| Game update | The game's update archive and its version | **Updates & DLC** |

A mod can require a particular game update or an additional code patch. A resource pack being installed successfully does not prove that the author supports the selected game version. A matching patch Build ID identifies the module; it does not prove that the patch will behave correctly.

## 2. How do I add a mod from USB or through the browser?

For a direct computer connection, choose **L3 → RomFS mods → Add mods → USB-C (MTP)**. See [USB-C transfers](usb-transfers.md).

For a USB drive, put the original ZIP or 7z on a FAT32 or exFAT drive. Open **Mods → Add mods → USB drive** from the selected game, browse to the archive, and choose **A · Install mod**. BreRun keeps the archive in the game's **Mod archives** and keeps the browser in the same folder so you can select another file. Back at the root returns you to Mods or Mod archives. In Mods, press **A** to enable the pack for a LayeredFS launch, then press **B** to save the selection.

For a browser upload, follow these steps.

1. Highlight the game, press **L Stick (L3)** and choose **RomFS mods**.
2. Select **Add mods → Network transfer**. The transfer screen shows the game, destination and current four-digit code.
3. On a computer or phone on the same local network, open the exact **HTTP address shown by BreRun**, normally using port **38617**. Enter all four digits, including any leading zero.
4. Select the original `.zip` or `.7z` archive. Select several archives to create a queue; one batch can contain up to 64 files.
5. Keep BreRun open. Watch **Receiving**, **Installing** and **Installed** on the console or web page. A completed upload is checked and installed before the browser reports success. A rejected archive is marked as failed, and later queued files can still be processed.
6. When the queue is finished, press **A (Choose mods)** to stop the receiver and return to Mods. Select the new pack and press **A** to change it from **Off** to **On**. Press **B** to save local selection changes and return.
7. Launch through Direct or LayeredFS using the game version required by the mod. To check a visual mod, visit the scene, outfit or menu the author says it changes.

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

- **A** on a local row toggles **On / Off**. The cursor highlight and the enabled state are separate.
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

In the game's Mods screen, toggle the **Atmosphère** row with **A**. **X** shows the source details. The preference is saved immediately for that game. BreRun reads the existing source rather than copying or reorganising it.

Atmosphère resources are applied before selected local packs, so a selected local pack wins an overlapping resource path. A `flags/fsmitm_disable.flag` in the Atmosphère title directory disables that source. A one-time clean launch excludes optional resource sources. Changes to source files or source selection invalidate an outdated prepared full image.

**Direct and LayeredFS** read the same RomFS source on both generations, even when no local pack is selected. This switch only covers the game's loose RomFS files. Manage Direct IPS patches separately. Files such as `romfs.bin`, executable replacements, cheats and manuals are outside the source.

### Apply a local pack to an installed game

1. In Global settings, open **Installed game mods** to browse the console's installed application records, including games absent from the BreRun dump library.
2. Select the title and intended base/update revision. Numeric installed revisions are content-record identifiers; they are not necessarily the display string such as `1.3.0`.
3. Launch that edition from HOME once and close it so its Program ID can be confirmed.
4. Review the pack from that edition's list, or use **Mods → More → Apply to HOME game** for a selected local pack.
5. Check the displayed Program ID and file count, then confirm. BreRun rechecks the installed revision before changing resources.
6. Use the same reviewed operation to remove the pack from HOME later.

Browsing the list does not modify installed games. Application is explicit. BreRun records hashes of the files it owns, refuses conflicting or externally edited files and permits disjoint resources to coexist. Reopen the operation after an interruption to finish recovery. This action manages resource files for the installed game; it does not install a game update or make a code patch compatible.

## 7. How do I inspect and switch IPS and IPS32 patches?

For **Direct** on either generation, open **L3 → IPS patches**. To send a patch from a computer by cable, choose **USB-C (MTP)**. Select a file with **Import from SD card**, or choose **Import via FTP**, upload to the displayed folder using an FTP client and press **B** when complete. Turn on the new row with **A**. You can also change matching selections in the overlay. Restart the game to apply them. See [Direct game mods](direct-mods.md) for supported formats.

For **LayeredFS**, use the patch catalogue described below.

Put an already compatible game-local patch in the game's `exefs_patches/` directory, retaining the package's Build ID filename. The catalogue also inspects `SD:/kaihen/exefs_patches/` and `SD:/kaihen/nro_patches/`. These are advanced code-patch sources, separate from the ZIP/7z RomFS importer.

1. Prepare/import the relevant game version so its module headers are available.
2. Open **L3 → RomFS mods → Y (More) → Code patches**. The same catalogue is available as **Patch compatibility** in launch settings.
3. Select a file and press **A** for its source, module match and overlapping packages. **X** on the catalogue refreshes it after a game or patch update.
4. In the details of an eligible matching **game-local** patch, use **X → A** to pause it for future BreRun launches. The original file stays in place.
5. Use the same reviewed action to restore its selection. BreRun rechecks file contents, Build ID and conflicts; a changed file remains paused.

Shared kaiHEN patch directories are inspected, not globally enabled/disabled by this per-game control. An NRO inside an unopened RomFS image can remain unverified. Keep the distinction between **matches**, **mismatches** and **unverified**; only the actual inspected module is identified by its Build ID.

For provenance, press **Y → Package source** on patch details. An optional `patch-sources.tsv` beside `layered.cfg` supplies local notes in the form `SHA-256<TAB>package name<TAB>source`. It is UTF-8 without a BOM. Limits are 64 KiB, 512 nonblank rows, 96 UTF-8 bytes for the name and 192 for the source. Patch files up to 16 MiB can be hashed for these notes. **X** rereads the file and notes. The displayed source is your recorded attribution, not an online authenticity verdict.

## 8. How do I manage game updates and check their version?

Highlight the original Switch 1 archive and open **L3 → Updates & DLC**. The first section lists separate updates. The second section lists add-ons. Both use the same switches.

- Press **A** to change one switch. BreRun saves the choice immediately.
- Matching copies of a verified patch revision share one switch. For a duplicate, select **Manage copies** beneath the switch and press **A**. Check **Remove** and **Keep** before confirming. **L / R** changes the file selected for removal. For a single package, press **−** to review it. Confirm with **A** or cancel with **B**. This removes all numbered parts of the chosen package.
- Press **Y (Use only)** on a patch to use that version and turn off the other updates.
- Press **X** to refresh after copying files, or **B** to return.
- **Selected** marks the one update used for launch. An enabled **Standby** version takes over if you turn the selected one off. Turn all updates off to use the base game.
- BreRun reads the display version from the patch's own metadata. If only a numeric package revision is available, BreRun labels it **Revision**.

Place a matching update beside its base, for example:

```text
Game.nsz                 Game.nsz.update.nsz
Game.nsp                 Game.nsp.update.nsp
Game.nsz                 Game.nsz.update.nsp
Game.xci                 Game.xci.update.nsp
```

Keep numbered parts together with consecutive suffixes such as `.001` and `.002`. BreRun groups the parts as one update. It also finds files with the exact `[patch TitleID]` when the base name includes `[base TitleID]`. Put those files beside the game, in .packages/ or `.packages/<game name>/` beside it, or in the corresponding .packages/ location under `SD:/Games/Switch1/`.

Matching updates default to **On** unless an earlier choice applies. A named attachment has priority, with the base format preferred (NSP for XCI). Among tagged packages, a higher numeric `[v...]` tag sorts first. The importer checks ownership and revision before applying the selected file. Use **Y** to override the order. The preference file (`<base-name>.update.cfg`) belongs to this archive and all its parts. Changing versions can require another preparation. Existing imports and saves stay on the card. An update embedded in an XCI or NUP remains part of that image.

### Can I switch DLC separately?

Yes. Enable a valid game update first. Without one, DLC rows are grey and BreRun loads the game without those add-ons. Each grey switch shows the remembered preference. Turning an update back on restores your choices. New add-ons default to **On**.

- For local **LayeredFS** archives, place a separate NSP or NSZ per add-on in the same locations as tagged updates. Include the exact `[DLC TitleID]` in each filename. BreRun verifies the package and prepares it on first use. This requires a compatible 64-bit game, **Service stand-in** and a different donor. An add-on may require a newer update.
- **Direct** accepts NSP updates and matching NSP add-ons beside the base NSP or XCI. The **Direct loader DLC** switch controls the whole group for this mode. Individual **Off** choices are also respected. Use LayeredFS for NSZ content.
- For a prepared folder or a Switch 2 NUP, **L3 → DLC** toggles the entire group where supported.

## 9. How do I use Direct loader slots for Switch 1 and Switch 2?

1. Select the game and open **Y → Saved data**.
2. On the Direct loader screen, press **Y (Direct slot)**. If a NUP opens the LayeredFS save settings, press **R (Direct saves)** first.
3. Select **Slot 1–9** and press **A (Use slot)**.
4. Return to the library. The Direct loader card shows the selected slot. Launch the game normally.

Each game has its own selection. An unused slot starts a separate playthrough; switching back returns to the previous slot's files. Selection itself never copies, merges or deletes saves. The choice changes only `direct_slot` in `loader.cfg` and preserves other loader settings. Resetting performance settings also keeps the Direct slot selection.

The path is:

```text
<data-root>/contents/<TitleID>/saves/direct/slot-N/
```

An application's own save cells are **inside** that BreRun slot. For example, a game may have `account.sav`, `option.sav` and several `slot_00`/`slot_01` directories. They belong together within one BreRun `slot-1`; they must not be mistaken for separate BreRun slots and redistributed individually.

**Advanced → Back up saved data** copies the selected Direct slot into a dated UTC directory under `backups/direct/slot-N/`. The LayeredFS **Slot history** operations below are a separate account-save mechanism; Direct slots do not automatically gain that complete history interface or the LayeredFS post-recovery snapshot workflow.

Old flat `saves/direct/` data is not read as a fallback. It must be moved as a complete tree into `saves/direct/slot-1/` using a checked migration. A malformed/unreadable selector or a mixed/invalid Direct directory is refused rather than silently selecting another playthrough.

### How do I delete one whole slot?

1. Open **Y → Saved data**. Highlight a slot folder, a populated number under **Y (Direct slot)** or the **Slot** row in LayeredFS. **R** switches save modes for supported games.
2. Press **− (Delete slot)** and check the game, mode and slot number. **Direct 1** and **LayeredFS 1** use separate folders.
3. Press **B** to cancel or **A** to delete that folder permanently. This removes every player profile and any shared progress in the selected slot. Backups, snapshots, other slots and system saves stay intact.

The picker always shows numbers 1–9. A backup can still reserve a number. Deletion takes effect immediately, even if you later discard changes to the launch settings. If donor recovery or a save confirmation is pending, finish it first. If SD cleanup stops after removal, BreRun reports a separate `.deleting-…` folder. Check the card before playing again.

## 10. How do LayeredFS saves and history work?

Open **Y → Saved data** for a game that defaults to LayeredFS. If a NUP opens the Direct loader save screen, press **R (LayeredFS saves)** to view its other route. The LayeredFS screen groups **Slot**, **Save handling**, and **Import direct-loader save**.

On Switch 2, look for **Direct loader** or **LayeredFS** under the slot name. When Direct uses slot 1, a new LayeredFS playthrough normally starts in slot 2. BreRun picks a different unused number when possible. It keeps existing progress, snapshots, manual choices and mod profile bindings. Even if both modes show the same number, their files remain separate. LayeredFS can store a folder per player and a shared **device** folder. Switching modes does not move your Direct saves.

- **Direct to SD card:** supported account saves are written to the selected SD slot during play. It requires the compatible save module and host route.
- **Through donor:** the session uses the donor's storage and returns progress to the corresponding SD slot during recovery. Close the game and reopen the same BreRun installation to complete that recovery.
- If **Allow its installed copy** is enabled, the installed game's system-save or separate-slot policy is shown in context. A system save and a BreRun SD slot are different destinations.
- A bound mod profile can override the ordinary LayeredFS slot. The UI identifies that binding.

On Switch 2, a game can also save data shared by everyone on the console. With **Direct to SD card**, BreRun keeps that data in `saves/slot-N/device/` when the game uses the shared save. Selecting another user changes the account folder within that slot. Selecting another slot changes both the account folders and the shared folder. Direct loader has a separate set of slots. Saving in one launch method never synchronizes the other.

Save inside the game and wait for writing to finish before closing it. Reopen BreRun and let it reach the library after each LayeredFS session, including after a crash. This lets BreRun return staged game files, check the donor and take a snapshot of a populated slot. An empty slot has no game progress to back up.

BreRun reads back each new recovery record and checks its contents again before moving files or restoring saves. If **Donor recovery pending** stays on screen, keep the donor closed. Open **ZL → Donor recovery** and press **X** to check the current record without changing any files. The report shows the donor folder ID and save route when available. An external record means the launcher that used the donor must finish its own recovery. Press **X** in the report to export a copy. Press **B** to go back. Use **A** to retry in BreRun when appropriate. For the last attempt, open **LayeredFS restore log**. Keep the card and the recovery files intact. Do not delete the journal or replace it with an older copy to clear the warning.

Press **X** to save launch settings. LayeredFS account trees use `saves/slot-N/<profile-UID>/`; their snapshots use `backups/slot-N/`. This format is deliberately separate from Direct loader files. Merely renaming a system-save container or a UID directory does not convert it to another format.

From the save-folder list, press **X (Slot history)** to work with LayeredFS history. Use **R (Browse save files)** or **R (Direct saves)** from a game's LayeredFS save settings to reach that list. **L / R** changes the viewed slot, **A** opens details and **Y (Actions)** exposes available operations for the selected entry.

- Create a checked manual snapshot of the slot's profile files.
- Name slots and snapshots, and pin recovery points that must be retained.
- Export a verified copy. `BreRun-files.tsv` records paths and sizes. `BreRun-slot.txt` identifies the game, slot, mode and SHA-256 digest.
- Restore a snapshot into an explicitly chosen **unused** slot. Existing working slots are not overwritten.
- Choose **Use this slot on next launch**. With a mod binding, this updates the current binding without altering its saved preset or mod order; otherwise it changes the game's ordinary slot.
- Choose a retention policy: keep every snapshot, or retain at least 5 or 10 automatic snapshots while trimming eligible older exact duplicates. Unique, pinned, named and manual snapshots are preserved.

Before a direct-to-SD LayeredFS launch, BreRun makes and verifies a pre-launch copy of populated account profiles. After the game closes and a matching donor recovery completes, it automatically publishes a verified history snapshot. Empty slots need no copy. Errors keep **Retry / Back** available; retries reuse the same verified generation rather than duplicating it.

If a copy is reported as **Card write unconfirmed**, keep its source and reopen BreRun to recheck/confirm it. Retry an interrupted restore using the same snapshot and destination when offered. Verification of a snapshot proves the copy matches its source; it does not prove that the game successfully loaded or saved it.

### How do I back up the library?

Choose **R Stick → Back up all saves** after the library finishes loading. Review the estimated space. Press **A** to export new or changed saves. Press **B** to stop after the current slot. A retry skips matching verified exports. The scan covers recognized games and their numbered slots in the current library. Historical snapshots are separate.

Direct backups are grouped by slot under each game's `backups/direct/` folder. LayeredFS exports remain in `SD:/BreRun/exports/<TitleID>/`. The two modes keep separate saves even when their slot numbers match. You can [share one verified LayeredFS export by Wi-Fi or USB-C](usb-transfers.md).

### How do I import a save folder from microSD?

1. In **Slot history**, select a LayeredFS slot or snapshot, press **Y** and choose **Export to SD card**. Keep the entire folder under `SD:/BreRun/exports/<TitleID>/` with its original name, both BreRun files and all profile folders. Older exports with only a TSV file lack game identification. Create a new export from the original slot if available.
2. Close the game and finish any pending donor recovery. In the library, press **Y**, highlight **Saved data** and press **ZR → SD card**. Use **L / R** to browse exports and **Y** to review individual profile IDs. Check the displayed size and the proposed LayeredFS slot.
3. Press **A** to copy every profile and any supported shared device data. BreRun checks the files and publishes the new slot only if the destination is still free. Press **A** to view it or **B** to return. The export, current slot and launch settings stay unchanged.

For external saves, put a flat Direct save under `SD:/BreRun/imports/<TitleID>/save/` or a supported LayeredFS tree under `SD:/BreRun/imports/<TitleID>/lfs-save/` with account or device folders. Choose the exact game and review the detected source and free slot. Keep a copy of the original. For a verified BreRun ZIP, choose **ZR → USB-C (MTP)** and follow the [transfer guide](usb-transfers.md).

**Import from Direct loader** copies the selected Direct slot into an unused LayeredFS slot for reviewed account profiles. It preserves the Direct source and existing slots. This is a copy operation for testing a launch route, not a universal save-format converter or a guarantee that every title accepts the result.

## 11. Where is game data stored?

BreRun uses one of these data roots:

| Card setup | Data root |
| --- | --- |
| Fresh kaiHEN or IZ2S installation | `SD:/switch/nx2-brerun/` |
| Existing IZ2S legacy profile | `SD:/iz2s/modules/nx2-brerun/` |

IZ2S 0.6.0 and later share the kaiHEN app directory. When an upgraded card still has its legacy IZ2SCiv manifest and BreRun data, both menus continue to use that profile. IZ2S keeps its own menu assets and preferences under `SD:/iz2s/`.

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
  saves/slot-1/device/...                    # Switch 2 shared save, when used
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

Open **ZR → Wi-Fi** from the library or Files. Enter the console's current four-digit code in the browser and send NUP, NSP, NSZ or XCI files. Select all parts of an already split archive together. The browser and console show each file's result. Queue ETA estimates upload time at the current speed. Checking and installing files can take additional time.

In the same browser tab, choose **Retry** next to a file or **Send unfinished files** to continue the queue. BreRun checks the saved position before resuming and skips files already confirmed in this queue. If the archive was saved but the mod could not be installed, retry installation from **Mods**.

When the queue finishes and the console shows a saved NUP, press **A → Verify NUP contents** to check its files, including split parts. Press **B** to stop the check or return from the report. This leaves the uploaded data in place.

**B** hides the panel while receiving continues. **X** pauses and retains partial data; **R** selects a paused transfer. To resume, reconnect with the current code and choose the same original file or parts. **Y → A** cancels a transfer and removes its partial data. **L** stops the receiver. Completed games are stored in `SD:/Games/` and can appear in the library after verification.

For game archives, the HTTP receiver can split a large upload into FAT32-sized parts, normally up to 4000 MiB. This game-transfer feature does not split a mod ZIP/7z input. A generic FTP upload also does not automatically split it. Keep consecutively numbered parts together; gaps, ambiguous part sets and size mismatches are reported.

**Advanced → Game activity** shows Direct sessions for this title. Use **L/R** to inspect launch profiles. The estimate includes the time with frame activity. LayeredFS play time is unavailable. See [Game activity and SD card storage](game-activity.md) for measurement limits and file comparison.

**Advanced → SD card storage** reports the source, separate updates, DLC, import, prepared copy, resources, saves and snapshots. Review a prepared copy before reclaiming its space. **Keep prepared copy** protects a title; replacement defaults to **Keep both copies**. The new copy is verified before an eligible old one is removed. Original game dumps are retained.

For a large resource selection, **Mods → More → Prepare full image → Save and prepare** can build a separate full RomFS image from the prepared game, update and selected resources. Enable **Whole RomFS** to use a verified compatible image. Cancellation preserves sources, and changed inputs invalidate the cache. This is an advanced preparation option with additional storage and verification cost, not a requirement for ordinary mod installation.

## 14. What should I do if a game, mod or save does not work?

**A mod appears installed but nothing changes.** Check that its row is On, its target TitleID/version matches, another pack does not override the same files, and the mod actually changes the scene you are viewing. Check whether the author requires an executable patch. Installation alone does not enable the pack.

**An archive was rejected.** Read the reported reason: wrong game, ambiguous root, unsupported payload, password/multivolume format, filename collision, damaged data or insufficient storage. Keep the original archive. Use the manual archive review for explicit replacement; an existing pack is never silently overwritten by automatic import.

**A new slot looks empty.** That is expected for an unused slot. Re-select the previous slot to return to its files. Internal in-game save cells and BreRun slots are not the same thing.

**A donor recovery is pending.** Close the game and reopen the same BreRun installation before starting the donor, changing versions or moving folders. Diagnostic recovery actions recheck the recorded session; bypassing the journal is not part of the update workflow.

**Which DLC is in my NUP?** Open **Y → Advanced → Diagnostics → Check game files** and run a quick check. The report groups matching packages by add-on index and lists their latest Title ID, revision and package count. Conflicting copies are marked. This checks the archive contents even when DLC is disabled.

**A game fails to start.** Open **Advanced → Diagnostics** for that game. Inspect the last LayeredFS launch, preparation/recovery report, game log and previous log/crash report where available. **X** exports a viewed log/report. The failure screen offers the relevant log and, where applicable, a retry, another donor, or a one-time Direct loader launch for a NUP. Reports distinguish preparation failure, submitted launch, matching host result and unconfirmed evidence.

A successful install, matching file hash, Build ID match or completed recovery is not itself proof of gameplay compatibility. Use the same account and selected slot, make a recognisable in-game save, close the game correctly, reopen BreRun for recovery where required, and load that progress again.

## 15. How do I install NX2 BreRun in kaiHEN or IZ2S?

For Switch 2, use [IZ2S 0.6.0 or later](https://github.com/byizmysh/IZ2S-Platform) or [kaiHEN 20261208 or later](https://github.com/SeanHeuc/kaihen). The same BreRun download works with both.

The release includes a standalone NRO and a kaiHEN ZIP. The NRO contains the save modules, fonts and icons. You can install it without a separate `standin.nso`.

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

For a manual installation on either platform, create `SD:/switch/nx2-brerun/` if necessary and copy the NRO to `SD:/switch/nx2-brerun/nx2-brerun.nro`. If you upgraded from an older IZ2S installation, keep your [existing data folder](#11-where-is-game-data-stored).

Before replacing the executable, close the game and reopen the current BreRun to complete donor recovery. Keep the previous NRO as a rollback copy, check the new file against `SHA256SUMS`, and verify the copy on the SD card. Replacing an NRO does not migrate old save layouts or merge playthroughs; see section 12.

## 16. How do I use USB and PC game sources?

### Browse USB or install a Switch 1 RomFS game

Choose **− → Sources → Browse USB files**. **A** opens a folder, **B** goes up one level, **X** refreshes, **Y** toggles the game filter, and **L/R** changes pages when needed.

- On an original Switch 1 NSP or XCI, **A · Prepare on SD** installs ExeFS and RomFS on microSD. Select the first part of a numbered archive. This route uses the console's game keys.
- In a prepared Switch 1 folder with ExeFS and RomFS, **ZR · Install on SD** copies the prepared game. The original USB files stay in place.
- After either installation, open the main SD library and press **A** on the **RomFS** card. To change the donor, open the game's launch options with **Y**.
- **ZR · Copy to SD** copies a supported game archive to the SD library. A supported Switch 2 NUP can also open directly from the USB browser.

### Open an experimental game library

Press **− → Sources** and choose **USB drive** or **PC Link**. Press **A** for Direct on supported NUP files, 64-bit Switch 1 NSP/XCI images and prepared Switch 1 games. Only external LayeredFS needs an active kaiHEN host reporting protocol 14 and compatible HEN and RO files with external-path support. For Solid NSZ, prepare an NSP on microSD first.

For LAN play, open [BreRun PC Link](../tools/brerun-server/README.md) on the computer and select a dedicated games folder on first use. Discovery and read sizing are automatic. If discovery fails, highlight **PC Link**, press **Y · PC address** and enter the private IPv4 address and port shown on the computer. Clear the address to restore automatic discovery. The desktop dashboard is optional.

Keep the selected source available during play. A disconnected source can interrupt the game. If it freezes, close it from HOME and reopen BreRun to finish donor recovery.

## 17. How do I launch a Switch 2 NUP with LayeredFS?

1. Open BreRun from a compatible Switch 2 game. Highlight a native Switch 2 NUP or loose game in the SD library. On a Direct loader card press **ZL (Try LayeredFS)** for one launch. You can also press **Y**, then **ZL** on the first row. **A** keeps using your saved launch method.
2. On the first visit, choose **Prepare & Play** after checking the required and available microSD space. BreRun keeps the original NUP and builds a separate ExeFS and RomFS folder. When a compatible donor cannot be selected, BreRun asks for a choice.
3. To make LayeredFS the normal launch method for this title, choose **Use LayeredFS for this game** in **Play options**. Pressing **A** from the library uses that preference on later launches. The same menu offers **Use Direct loader for this game** to set it back.
4. To open LayeredFS resources without starting the game, choose **L3 → RomFS mods**. If the prepared folder is missing, choose **Prepare & Open Mods**.

Each method has its own save slots. A one-time launch preserves the saved default. **Saved data** opens the default route, and **R** switches between the Direct and LayeredFS views. Preparation includes the base game and its bundled updates. Use **L3 → DLC** to enable or disable bundled DLC for this game. Direct reads it from the NUP. LayeredFS requires a prepared copy with the DLC and **Service stand-in** enabled. Prepared RomFS cards with an `aoc` folder share the same preference. Turning DLC off leaves its files on the card. After playing through LayeredFS, close the game from HOME and reopen BreRun to complete donor recovery.

Different revisions of the same NUP can have separate prepared folders and share the title's save settings. Direct loader and LayeredFS can use the same loose native Switch 2 image. Their save slots remain separate.

The donor list shows the titles reported by HOME, including unavailable games. Use **Left / Right** to change pages. Native Switch 2 games can use both Switch 2 games and verified **Nintendo Switch 2 Editions** as donors. **Automatic** prefers the compatible game you opened BreRun from. **Random compatible title** includes verified Editions in the pool. Both skip Editions known to have too little stack or system reserve. Select a donor by name to remember it for this game, or choose **Automatic** to clear that preference.

**Logo may stall** means the game expects the system to dismiss the startup logo but the donor normally dismisses it itself. With **Automatic**, BreRun briefly checks for a compatible alternative with automatic logo handling and the same save route. If it cannot verify one, the original choice stays in place. Choose a title by name or use **Current title** to keep an explicit selection. This check cannot predict every startup failure.

To try a **Nintendo Switch 2 Edition** as the donor, open **LayeredFS settings → Donor** and choose the Edition by name. If you opened BreRun from that Edition, you can also choose **Current title**. HOME may list it under the original Switch 1 ID. BreRun shows it once and checks for the corresponding Switch 2 program again before launch. If you see **Edition not verified**, open BreRun from the installed Switch 2 Edition and check the list again. Compatibility depends on the donor and the game.

Dimmed rows explain why a title cannot be selected. **Low stack or reserve** means the donor's original memory settings are below the game's request. **Recommended** indicates a compatible current host with sufficient reported stack and system reserve. It does not confirm that the game will start. If one donor works better, select it by name to remember it for this game.

To compare attempts, open **Y → Advanced → Diagnostics**. The LayeredFS log keeps startup observations by attempt and donor after recovery. A system error reported during the same time window may belong to another application.

If Direct loader reports a launch or memory error and **ZL (Try LayeredFS)** appears, press **ZL** to try the same game once. BreRun checks the game again before preparing it. If the console closed the application, reopen BreRun and press **ZL** on the game's card.

### When do I choose a player?

For Switch 2 LayeredFS, BreRun opens the system **Select a user** screen after preparation and before the launch request, including when you choose a different donor. Choose the player whose account save you want in the current slot. Canceling stops the launch and returns the staged files. If recovery is interrupted, reopen BreRun before starting either game.

### How do I set the game language?

Highlight the game and open **Y → Game language**. Choose a language and press **A** to save. **B** cancels the change. **Global default** follows your library preference. **System** leaves the language up to the console and game. Both Direct loader and LayeredFS use the preference of the game you selected.

Only translations included in the game are available. Some games remember an in-game language setting. Check that setting if the language stays the same. For LayeredFS, BreRun verifies a temporary language change before launch and restores the original file during recovery. If BreRun cannot prepare the selected language, check free space and the game files, or choose **System**.

### Can I use one split image for both launch methods?

Yes. Keep `exefs/` and `romfs.bin/` in the same game folder. Put the image parts inside `romfs.bin/` as `00`, `01`, and so on. Use up to 64 equal-sized parts. The last part can be shorter.

For an older loose Switch 2 game with adjacent `romfs.bin.00`, `romfs.bin.01` files, the first LayeredFS launch moves the numbered files into the common directory on the same card. The game image is stored once. Keep the card inserted and reopen BreRun after closing the game. If conversion is interrupted, BreRun rolls back an unfinished move or verifies the completed directory. Leave the recovery record and all parts in place until recovery completes. A previous Direct loader build may require the older names.

Loose Switch 2 games may lack the empty `subsdkN.stub` files that the built-in extractor normally supplies. When you launch through LayeredFS, BreRun adds missing placeholders for unused modules in `exefs/`. These keep unused donor modules out of the game and let BreRun find a free position for the save module. No files are added while browsing or using Direct loader. If you see an ExeFS conflict, check the original game folder before retrying. Do not remove any game modules.

### What if the game is already on the microSD card?

For a complete NUP on the card, select the game and use **ZL (Try LayeredFS) → Prepare & Play**. BreRun prepares ExeFS and writes the RomFS using the card's supported layout. It creates numbered parts if it cannot write the full image in one file. A supported complete archive with **Split archive** in its tools can also be split into a new folder directly on the card.

For a prepared game, keep `exefs/` and the existing `romfs.bin` together. BreRun can read a supported complete image or numbered parts. If the game has older `romfs.bin.00`, `romfs.bin.01` siblings, its first LayeredFS launch checks and moves them into the shared layout.

For a new archive upload, use **Transfers** in BreRun and select the whole archive in your browser. The receiver splits it when needed. For a prepared folder copied with ordinary FTP, send the complete image if it fits on the card or send the existing `romfs.bin/00`, `01`, and later parts. If a previous copy stopped early, retry from a complete source because missing data cannot be recovered by splitting.

### How do I change settings or add a shortcut?

In **Saved data**, **Launch settings**, **Library defaults**, **Performance & display** and **Global settings**, press **X** to save and go back. **B** goes back immediately when nothing changed. Otherwise choose **Save changes** or **Discard changes** with **A**, or press **B** to keep editing. Changing external path access always requires review. **Y** resets the highlighted game or performance setting. Direct slots apply immediately when you confirm a slot with **A**.

In IZ2S, use **R3 → Pin all games in IZ2S → On** and save with **X**. This includes new SD games on future scans. Select **Off** to remove automatic pins. Any games you pinned individually stay on the panel.

For one game, press **Y** and highlight **Show in IZ2S**. Press **A** to always pin, **X** to pin a game you tested, **Y** to always hide it or **R** to use the global setting again. These controls are hidden in stock kaiHEN. The [IZ2S catalog](shortcuts-v1.md) holds 64 games. Individual pins take priority. If a game is hidden in IZ2S itself, restore it there.

To see library details for pinned games, use an IZ2S launcher build that supports the BreRun details export. Open the BreRun library and let it finish loading, then return with **+ Launcher**. In IZ2S, choose **L3 → Appearance → List** and select a pinned game.

Use **Y → Play options → Prepared copy → ZR (Verify RomFS)** for a full comparison with the original NUP. **B** cancels the comparison. A regular launch runs shorter file and metadata checks. When the full comparison confirms damage, **Rebuild prepared copy** keeps the old folder separately and rebuilds from the original NUP. If microSD cannot record the damage, the in-session block remains until BreRun closes.

For **Delete duplicates**, BreRun verifies the prepared copy before removing a marked source. Sources with bundled DLC are kept. If a copy or its source changes during the check, BreRun can leave the original in place.

With **Whole RomFS** enabled, microSD `romfs.bin` can benefit from faster reads on a compatible kaiHEN fork with optimized file reads. The fork supplies the read optimization.
