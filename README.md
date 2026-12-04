# NX2 BreRun

<img src="assets/icon.png" width="176" alt="NX2 BreRun app icon">

Homebrew launcher for Nintendo Switch 2. Run Switch 2 backups in NUP format and Switch 1 backups in NSZ, NSP, and XCI formats from the microSD card.

The current test interface uses English for all console locales. Game language is configured separately.

Press **Y** on a game for launch settings, mods, supported updates and saved data, in that order. **Saved data** opens the slots and **X** opens their history. **Launch and donor** contains the LayeredFS donor and save-route settings. For a direct NUP, **Launch settings** opens its language, graphics and memory options. **Maintenance** contains SD storage, source archives, diagnostics, backup and removal where available.

## Install on Switch 2

Download the ZIP from [Releases](https://github.com/byizmysh/nx2-brerun/releases) and extract it to the root of the microSD card. The ZIP supplies the launcher and its matching save module for both kaiHEN and IZ2S. On startup BreRun checks `SD:/iz2s/iz2sciv-sd-manifest.json`. A valid IZ2SCiv marker selects `SD:/iz2s/modules/nx2-brerun/` as the data root, even when you open BreRun from Homebrew Menu. Without the marker it uses `SD:/switch/nx2-brerun/`. On a card with both layouts, update both from the same ZIP. [Release downloads](https://github.com/byizmysh/nx2-brerun/releases)

If the selected installation folder has no `standin.nso`, BreRun checks the other standard folder for the same edition of the app. It verifies the module before use. The card marker and existing save folders determine where each game's data is stored.

Use [**IZ2S 0.5**](https://github.com/byizmysh/IZ2S-Platform/releases) or later, or [**kaiHEN 20261201.1**](https://github.com/ouncebrew/kaihen/releases) or later. Native Switch 1 launches use an active LayeredFS session. Writing account saves directly to microSD also requires compatible RO/HEN filesystem access. The launch screen shows the save route available for the selected game and donor. [Account saves on microSD](#account-saves-on-microsd)

### Updating an existing installation

To check the shared libraries on a mounted card, run `python3 nx2-brerun-update.pyz verify-system /path/to/card`. It reads `kaihen/system.json`, lists each component and its version, and compares each listed library with its size and SHA-256. A mismatch identifies the file on the card. The running HEN version is shown separately under Diagnostics.

For an update with a rollback copy, connect the microSD to a computer and keep the release ZIP beside `nx2-brerun-update.pyz`. Close the game and reopen the previous BreRun once to finish any pending donor restoration before removing the card. From a terminal, run the following with Python 3.9 or later. Replace `VERSION` with the downloaded package version and `/path/to/card` with the card's mount point or Windows drive, such as `E:/`.

```sh
python3 nx2-brerun-update.pyz install nx2-brerun-vVERSION.zip /path/to/card
python3 nx2-brerun-update.pyz rollback /path/to/card
```

The first command verifies the ZIP, backs up the files it is about to replace, and installs both layouts. It checks the files again after writing them. The second command restores the state before that update, including on cards that originally had only one layout. Game folders, mod sets and saves are outside the package file list. If the card was disconnected during installation, reconnect it to the computer and run the first command again or use the second command to restore the previous files before launching BreRun. Keep the hidden `.nx2-brerun-update` directory on the card for rollback. To check a ZIP on the computer, run `python3 nx2-brerun-update.pyz verify nx2-brerun-vVERSION.zip`.

If the updater finds a pending journal for donor recovery, returned game files or a temporary system language, reopen the current BreRun on the console and finish recovery before changing versions or rolling back. The `install` command with the matching verified ZIP can restore missing launcher files first. For a card installed by unzipping, the updater verifies the existing launcher and module files before using that ZIP for repair.

Rollback keeps the backups until it verifies the restored files. It needs room for a temporary copy of the largest file it has to restore. If the card fills up, the updater identifies the file and keeps its backup for the next attempt.

If the updater stops while it is still preparing files, `rollback` frees the space used by that attempt and keeps the release already on the card. Repeating the command after reconnecting the card has the same result.

If a launcher or another package file goes missing after a successful update, run `install` again with the same ZIP. The updater restores missing files for either menu and keeps the original rollback point. A file you edited is left in place and the updater reports its path. Every `rollback` checks the resulting files. If a previous file is missing from both the card and the backup, the command reports which file needs the previous release package.

If you last launched a game through LayeredFS, close the game and reopen the current BreRun build to restore the donor before replacing the NRO. Leave existing game folders in place, including the matching `.nxbrerun` imports beside their archives. BreRun checks both standard installation folders for existing per-game data and reuses the folder containing saved progress. When both layouts already hold saves for the game, the layout selected by the marker takes priority. BreRun copies data from the older NX BreRun location when it first accesses a Switch game without a local data folder.

### [IZ2S](https://github.com/byizmysh/IZ2S-Platform) Launcher

IZ2S versions look for either `launcher.nro` or `nx2-brerun.nro` in the module folder. The ZIP supplies the same program under both names.

1. Extract `nx2-brerun-vVERSION.zip` into the **root of the SD card**. Keep the directory structure from the archive.
2. Check that `SD:/iz2s/modules/nx2-brerun/` contains the NRO and `standin.nso`.
3. Open **NX2 BreRun** in the IZ2S app library. Refresh or reopen the library if the entry is missing.

For a manual update, replace the NRO filename used by your IZ2S menu and copy the matching `standin.nso` into the same module folder. If both NRO names are present, update both.

### Optional side-by-side console test

A candidate built with `build.sh --test-nro` appears as **NX2 BreRun Test**. Its two folders are `SD:/switch/nx2-brerun-test/` and `SD:/iz2s/modules/nx2-brerun-test/`. The IZ2S marker selects which test data folder to use from either menu. The test binary uses separate account-save slots, history, launcher settings, save module and prepared game directory even when the menu omits its path. Games in shared library folders and installed HOME titles are still visible. When testing LayeredFS, close the game and reopen the same test launcher to return the donor before switching builds.

### kaiHEN and Homebrew Menu

1. Create `SD:/switch/nx2-brerun/` on the console's SD card.
2. Copy `nx2-brerun-vVERSION.nro` into that directory as `nx2-brerun.nro`. The complete path is `SD:/switch/nx2-brerun/nx2-brerun.nro`.
3. Copy the matching `standin.nso` to `SD:/switch/nx2-brerun/standin.nso`.
4. Open **NX2 BreRun** in Homebrew Menu.

## Game content

Highlight a game in the library and press **L Stick** to open that game’s **Mods** or **Game update**. NUP games show their supported **Add-on content** controls. **B** returns to the library with the same game selected. The same content controls are available through **Y** on a game. [Инструкция на русском](docs/game-content.ru.md)

Settings and game-option rows use muted, coloured Lucide icons with the same controller navigation. In Mods, an explicit **On / Off** switch shows each pack's state independently of the cursor outline.

In **Mods**, the selected game's local packs and **Atmosphère** source appear together as cards. **A** enables or disables an item; **X** opens its files or source details. **L/R** changes local pack priority: higher numbers win overlapping files. **B** saves local changes before returning; a failed write keeps the selection open. Atmosphère preferences are saved when toggled. **Y → More** contains archive import, profiles, one-time clean launch, **Delete selected mod**, and advanced operations marked **!**. Folder reads stay in the background; moving between cards does not scan the SD card.

**Y → Maintenance → Source archives** is a technical file list. It includes original archives, updates and duplicate copies hidden from the normal library. **A** opens the selected source's folder in Files; **X** refreshes the list. From Files, it shows archives in the current folder. Use this page to locate source files or incomplete transfers. Mod selection belongs in **Mods**.

## Add games

Press **X** in the library to refresh. BreRun keeps entries from readable folders when a scan is partial and writes the scan result and available reasons for skipped archives to `library-scan.log` under the selected data root.

After you close a game and reopen BreRun, the library selects the same copy and restores its position on screen. This applies to direct launches, LayeredFS and experimental Switch 1 compatibility mode. If the card is missing from the cached list, BreRun looks for it during the library scan. Moving to another card keeps your new selection.

| Game or format | Where to put it | Launch method |
| --- | --- | --- |
| Switch 2 NUP, including split dumps | `SD:/Games/` or another library folder below | Press **A** to stream the archive with the direct loader. |
| Switch 1 NSZ, NSP, or XCI base dump, including numbered parts | Any library folder listed below | Press **A** and choose an installed donor on the first launch. BreRun remembers your choice for this game. |
| Extracted ExeFS and RomFS | A game subfolder of a library folder | The available launch method depends on the game's files and platform. |

For Switch 2 ExeFS + RomFS folders supported by the direct loader, **A** starts the game directly in **Automatic** mode. To use LayeredFS for that copy, open **Y → Launch and donor** and select **LayeredFS** as its launch method.

If a direct launch request fails, closing the error returns to the screen that issued it. Opening another game from the library or Files starts with that game's own menu context.

Before a direct Switch 2 launch, BreRun forwards the confirmed profile supplied by the homebrew session. If no confirmed profile is available, it opens the system user selector before starting the game. Canceling keeps the library open without scheduling a game. **Y → Maintenance → Launch with a fallback profile** offers an explicit choice, and a matching **Diagnostics → Loader crash report** also offers **Y → Retry with profile**. Choose your usual Switch profile. The selection applies to one launch when the system has no profile for the game. BreRun keeps using that game's existing direct save folder.

- In both Homebrew Menu and IZ2S, the library scans `SD:/Games/`, `SD:/nx2-relink/`, `SD:/iz2s/modules/nx2-brerun/`, `SD:/nx2-flow/games/`, `SD:/nx2-brerun/games/`, `SD:/nx2/`, `SD:/switch/nx2-brerun/`, and `SD:/switch/nx2-relink/`, including subfolders. `SD:/nx2-flow/games/` can hold one shared set of NUPs for both launchers.
- Keep consecutive parts of a split dump together and use the same naming pattern for every part. Supported examples include `game.nup.001`, `game.nup.aa`, `game.nup.part1`, `game.part1.nup`, `game.001.nup`, `game.nu0`, and `00`, `01` in a game folder.
- When the archive header is readable and data is missing, the sidebar marks the entry **Incomplete NUP** and shows a message to check the transfer and split parts.
- A game folder can contain `romfs.bin` or `romfs.bin.00`, `romfs.bin.01`, and the remaining consecutive parts. A prepared LayeredFS folder can also hold the image as `romfs.bin/00`, `romfs.bin/01`, and so on. To launch it, the same folder needs the original executable modules and `main.npdm` inside `exefs/`.
- The scanner finds NUPs by their headers and skips `.nro` files. The library loads artwork from NUPs and supported NSP, NSZ and XCI archives automatically, before the first launch or import. Reading encrypted archive metadata requires your own `prod.keys`. The library also checks for installed artwork with the same title ID. An image beside a dump, such as `game.nup.jpg` or `game.nsp.png`, or `cover.jpg`, `cover.png`, `icon.jpg`, or `icon.png` in an unpacked folder can supply missing artwork. Use `title.txt` in an unpacked folder to set the display name.
- The library shows the Title ID and display version from NUP metadata. It can read titles from both legacy and compressed NACP records. If the dump provides only a numeric package version, the library shows that number as a NUP version. The game receives the display version when one is present. An update-only NUP uses the base game's save folder, and a dump with missing package IDs can get its ID from `main.npdm`.
- Cards show the platform in the left badge and the format in the right badge. Switch 1 uses a muted red and Switch 2 uses blue. The sidebar retains the full format and status, such as **ExeFS + RomFS** or **Split NUP**. For an archive without a recognizable platform, the badge reads **Unknown**.

### Compressed NUPs

BreRun reads raw, Zstandard, and LZ4B entries in NUP v1. LZ4B entries use independently compressed blocks. A read can start at the requested block, including in an add-on or a split NUP.

Use the upstream [nx2-flow repacker](https://github.com/Olmectron/nx2-flow/blob/v0.4.1-pre2/tools/nup_compress_lz4b.py) on a PC. It requires Python and the `lz4` package and accepts a single NUP with raw or LZ4B entries. To verify the repacked output before copying it to the card, run:

```sh
python nup_compress_lz4b.py original.nup compressed.nup --verify
```

On FAT32, pack the NUP first and then split the output as described below. Keep all parts in the same folder.

### Split a large NUP for a FAT32 microSD card

Set the split size to **4000 MiB** (4,194,304,000 bytes) so each part fits below the FAT32 limit of 4 GiB. [FAT32 file size limits](https://learn.microsoft.com/en-us/windows/win32/fileio/filesystem-functionality-comparison#limits)

1. Open **7-Zip File Manager** (`7zFM.exe`), browse to the original `.nup` file, and select it.
2. Choose **File → Split file…**, pick an output folder, and enter `4194304000` in **Split to volumes, bytes**. This produces raw segments such as `Game.nup.001` and `Game.nup.002`. [7-Zip split-file example](https://www.7-zip.org/recover.html)
3. Copy every part into the same folder, for example `SD:/Games/Game/`. Keep the full filenames, including the consecutive number suffixes.
4. Open BreRun or press **X** in the library to rescan. BreRun displays the parts as one game and reads them directly.

WinRAR's volume option creates an archive. If the original NUP is inside a multi-volume RAR, extract it on your computer starting with `.part1.rar`, then split the extracted `.nup` with the steps above. [WinRAR volume extraction](https://www.rarlab.com/rar_file.htm)

## Direct-loader saves and diagnostics

- For NUPs and unpacked games launched through the NX2 runtime, BreRun creates `contents/<TitleID>/` under the selected data root. Logs are in that directory and saved data is in its selected `saves/direct/slot-N/` subdirectory (slots 1–9, default 1). Switch 1 games use the paths in the Switch section below.
- If a game fails during launch preparation, BreRun shows the failing step and any available details. ExeFS errors include the affected module, the applied limits, and the memory needed for the failing check. These reports are appended to `launch-errors.log` under the selected data root. For direct Switch 2 launches, Diagnostics can open the last two saved crash reports. The reports are stored as `crash.txt` and `crash.prev.txt` alongside `log.txt` in the game's data folder.
- For direct Switch 2 launches, open **Previous game log** in Diagnostics to read `log.prev.txt`. Interrupted rotations can leave copies named `log.prev.txt.rotate.<id>.hold` in the same folder. Earlier builds used `log.prev.hold`. These files remain available for manual inspection.
- Open **Y → Maintenance → Diagnostics** to check an image and read its game log or crash report on the console. The image check covers the NUP index and total size, or the RomFS layout and ExeFS headers for a loose game. The **Launch errors for all games** view reads the shared log, and the Diagnostics screen also shows information about the current homebrew session.
- Press **X** while viewing a diagnostic log to export the full file to `nx2-brerun-logs/` under the selected data root. The exported filename includes the game title, log type, and UTC timestamp.
- If LayeredFS archive preparation is interrupted, select the same NSP or XCI and title again. When BreRun can match an unfinished folder to the archive and update, **Keep files and retry** moves the unfinished files aside and starts preparation again from the original archive. The check compares the part layout and samples from each part.
- Newly prepared LayeredFS copies record SHA-256 for their ExeFS files. BreRun checks the contents before selecting a donor. Older prepared folders continue to use their existing checks.

| Card layout | Default location for new saves |
| --- | --- |
| **Without an IZ2S marker** | `SD:/switch/nx2-brerun/contents/<TitleID>/saves/direct/slot-1/` |
| **With a valid IZ2S marker** | `SD:/iz2s/modules/nx2-brerun/contents/<TitleID>/saves/direct/slot-1/` |

`<TitleID>` is the uppercase, 16-digit base game ID, shared by the direct loader, Switch 1 settings, saves and mod tools. The hardware-test build uses `nx2-brerun-test` in place of `nx2-brerun`. Each game has one canonical directory; old game-data paths are not used. Apply the verified one-time migration before opening existing games in test 193.

For example, the test data for Super Mario Odyssey is organized as:

```text
SD:/iz2s/modules/nx2-brerun-test/contents/0100000000010000/
  romfs/                       # optional shared resources, Atmosphere layout
  flags/fsmitm_disable.flag    # optional: disables this loose romfs/ source
  mods/<pack>/romfs/           # individually selectable resource packs
  downloads/<original>.zip    # author ZIP or .7z, unchanged after installation
  profiles/selection.txt      # active order and optional slot binding
  profiles/presets/<name>/    # named selections
  saves/direct/slot-1/        # Direct loader slot 1; slots 2–9 are separate
  saves/slot-1/<profile-UID>/  # LayeredFS slot 1; slots 2–9 are separate
  backups/direct/slot-1/      # dated Direct loader backups for slot 1
  backups/slot-1/             # snapshots for LayeredFS slot 1
  loader.cfg
  layered.cfg
```

This adopts Atmosphere's `contents/<TitleID>/romfs/` resource layout; BreRun's save slots and recovery records retain their own format. It does not convert system save containers or make them interchangeable by renaming a folder. Original game dumps and internal prepared executable/image copies keep their existing locations and donor recovery rules.

`tools/migrate_game_layout.py` prepares a full SHA-256-verified backup and concrete plan for the test data roots over FTP. Its `--apply` mode requires verified test version 193 and clear donor journals. The requested cleanup preserves every Zelda save and snapshot and removes old saves for the other identified test games. Other game data, original ZIPs, resource packs and selections are retained. The stable installation is outside its scope. Each new tree is uploaded and verified before publication; original trees are removed only after verification from a fresh FTP connection. A pending marker prevents the new application from opening a partially migrated library. The complete original backup stays on the PC.

Test 195 supports only numbered Direct loader slots. `tools/migrate_direct_slots.py` backs up every current test Direct save tree and moves its complete contents into `saves/direct/slot-1/` after the verified 195 installation. Its restartable FTP transaction checks source, staged and published files by SHA-256, preserves local and SD backups, and finishes with a fresh connection. Flat Direct saves are refused; there is no runtime fallback. Stable installations, LayeredFS slots, games and mods are outside this migration's write scope.

Games that use CacheStorage keep it in `contents/<TitleID>/cache/<index>/`, next to `saves/direct/`. The index is written as four hexadecimal digits, for example `cache/0000/`.

## Browse, back up, and delete saved data

Select a game and press **Y** to open **Options**, then choose **Saved data**. The list shows the game's numbered Direct loader and LayeredFS save folders. Press **Y → Direct slot**, choose **Slot 1–9**, and press **A → Use slot** to set the Direct loader slot for this game, including Switch 2 games. The active slot also appears on the library card. Selecting an empty slot starts a separate playthrough; switching slots never copies or deletes saved data. All in-game save cells stay inside the selected BreRun slot. Use up and down to move, **A** to open a folder, and **B** to go back. To delete an entry, select it, press **Y**, and confirm with **A**. Deleting a folder also deletes its contents.

Choose **Y → Maintenance → Back up saved data** to copy the selected `saves/direct/slot-N/` contents to a dated folder under `contents/<TitleID>/backups/direct/slot-N/`. The folder name uses UTC. BreRun publishes the backup folder after copying and flushing its files to the SD card.

When a game explicitly requests saved data for another title, a read-only request can open the other title’s selected `saves/direct/slot-N/` folder under the running game’s data root. A write request or a missing save returns the game's usual save-data-not-found result.

Open **Y → Maintenance → Delete game image** to remove the selected dump and all matching numbered parts, including parts after a gap. For an unpacked game, the action removes its RomFS data. Choose **Delete all saved data** to clear the active save folders, including Compatibility mode saves and LayeredFS slots. Each action has its own confirmation. Game image deletion leaves saved data and separately stored updates or imports in place.

The library shows four cards per row. Move up or down with the D-pad or left stick to scroll, or press **L / R** to skip two rows. BreRun shows its cached games and cover thumbnails while it checks the game directories listed above. Press **X** to refresh. You can keep moving between games while BreRun checks the card. A new refresh supersedes the earlier one and keeps the selected game in view if it is still present.

Press **−** in the game library to open **Files**. The file browser uses a list. Use **Y** there to toggle the game filter. Press **+** in BreRun to return to the launcher.

## Transfer over the local network

1. In the game library or **Files**, press **ZR** to open **Transfers**.
2. Open the displayed address in a browser on the same network. Enter the four-digit code, select `.nup`, `.nsp`, or `.nsz` files, and press **Send files**. For a previously split NSP or NSZ, select all its numbered parts together. Select one file or queue several files. The browser sends one archive at a time.
3. Press **B** to hide **Transfers** while the receiver runs in BreRun. Press **ZR** to see progress. Games appear in the library after their transfer completes.

To pause and keep the received data, press **X** during a transfer on the console or **Pause** in the browser. To free the space taken by a partial transfer, press **Y**, then **A** on the console, or select the file and use **Cancel transfer** in the browser. Completed uploads stay in `SD:/Games/`.

To resume a paused or interrupted transfer, open **Transfers**, enter the current code in the browser, and select the same file or set of parts. The browser checks the saved position before continuing. Use **R** on the console to move between paused transfers. Press **L** on the transfer screen to stop the receiver. The receiver also stops when you exit BreRun or launch a game. Saved progress remains on the card.

If the card refuses a single file of 4 GiB or more, BreRun splits it into parts of up to 4000 MiB. For example, `Game.nup` becomes `SD:/Games/Game/001`, `002`, and so on. `Game.nsp` becomes `SD:/Games/Game.nsp/Game.nsp.001`, `Game.nsp.002`, and so on. NSZ uses the same layout with its own extension. BreRun scans each resulting set as one archive. To force a different part size, add `split=2000` to `menu.cfg` under the selected data root, for example. Use a value from 1 to 4000 MiB, or use 0 for automatic splitting. Existing entries are protected from replacement.

Automatic splitting happens in BreRun's browser-based **Transfers**. The IZ2S FTP server writes one file per upload. To use an FTP client with FAT32, split large archives on the computer first and upload every part into the same game folder.

## Loader room

Open **Loader room** under **Y → Launch settings** for a NUP or **Y → Language and performance** for a LayeredFS game. Use left or right to choose a value from 384 to 2048 MiB. A larger reserve gives the loader more memory and leaves less for the running game.

Open **ExeFS budget** in **Game settings** to set a separate per-game limit for executable modules. **Auto** keeps the original 96 MiB limit per module, with a combined budget of Loader room minus 168 MiB. A manual budget starts at 96 MiB. Use left or right to adjust it in 8 MiB steps and **L / R** for 128 MiB steps. When a manual budget needs more space, BreRun raises Loader room to the required minimum. Both settings are applied when you confirm **Save changes**.

Press **B** to go back one screen. When leaving **Game settings** with pending changes, choose **Save changes** or **Discard changes**. Saved values take effect at the next launch. BreRun stores them in `contents/<TitleID>/loader.cfg` under the selected data root.

Choose **Reset to defaults** to restore all settings for the selected game. Press **B**, then choose **Save changes** to apply the reset.

### Game-reported memory

For direct NUP launches, **Y → Launch settings → Game-reported memory** changes how much memory the game sees. Choose **Auto** or 2048–12288 MiB in steps of 128 MiB. **L / R** moves by 1024 MiB. Physical allocations still depend on the host. On **Auto**, press **X** to toggle **Learn at startup (experimental)**. It starts off. After a repeatable stall before the first frame, the loader can try 8992 or 9600 MiB on a subsequent start. A manual value pauses learning.

## Game language

Open **Language** in **Game settings**. Use the D-pad or left stick to highlight a language and press **A** to return to the settings list. **Global default** follows the launcher's default and **System** uses the console's language. Direct and compatibility launches apply the selection when the game supports the chosen translation. Switch 1 games launched through LayeredFS use the same language setting. BreRun passes it to the game's Switch 1 SDK when the standard language function can be found. Games can also have their own saved language setting. If the SDK cannot accept the override, the game launches with its usual language and BreRun records the reason in the LayeredFS log. Close the game and reopen BreRun to restore the original executables before opening the donor or switching to another launcher.

## Global settings

Press the right stick in the library to set the default language, initial LayeredFS save slot, prepared-copy replacement prompt and **LayeredFS progress screens** (Compact or Detailed). **External RomFS paths (this session)** can read the original image, update layer and mod directories in place on hosts that support `nx2.ini`. Press **B** and choose **Save changes** or **Discard changes**.

Confirm external paths only if you know the running host supports `nx2.ini`. BreRun binds this choice to the process ID and protocol reported by the ready HEN. It checks again when you save the setting, before publishing external paths, and before handing off the launch. Observing an unavailable host or a different identity clears the choice. If the host changes during preparation, reopen the game and use standard paths or confirm the new host. A known fork on the card is only an installation hint.

The public status reports HEN's process ID, protocol and initialization result, and LayeredFS reports its phase and result. The official 20261201 release and both nx2-20261201 forks share the same protocol header. These fields cannot identify `nx2.ini` support automatically. [Official protocol 13](https://github.com/ouncebrew/kaihen/blob/20261201/libkaihen/include/kaihen/protocol.h) · [Official protocol 14](https://github.com/ouncebrew/kaihen/blob/20261201.1/libkaihen/include/kaihen/protocol.h) · [nx2 fork](https://github.com/Olmectron/kaihen/blob/b1f31b5a5b137275051c458d2bb230d4fda53cb5/libkaihen/include/kaihen/protocol.h) · [nx2 autoloader fork](https://github.com/Olmectron/kaihen/blob/8c9621ff653b16d9394f58cae64082bc7ded8976/libkaihen/include/kaihen/protocol.h)

## Add-on content

BreRun reads up to 64 add-ons bundled in the same NUP as the game. When an add-on has multiple layers, later versions override earlier files. The game and its add-ons are read directly from the archive, including split NUPs.

Add-on content is enabled by default. Select the game and open **Y → Add-on content**. Press **A** to toggle it, then press **B** and choose **Save changes**. BreRun saves the choice as `dlc=on` or `dlc=off` in the game's `loader.cfg`.

## Native NVN

Open **Y → Launch settings** for a NUP or **Y → Language and performance** for a LayeredFS game, then toggle **Native NVN** to try running with the game's graphics driver calls unmonitored. Press **B** and choose **Save changes** to apply it on the next launch. BreRun stores the choice as `nvnnative=on` or `nvnnative=off` in `loader.cfg`. While enabled, the runtime does not record FPS in the game log.

## Nintendo Switch games on Switch 2

1. **Set up the key file.** BreRun first looks for your console's `prod.keys` in the selected data root. It then checks `SD:/iz2s/modules/nx2-brerun/prod.keys`, `SD:/switch/nx2-brerun/prod.keys`, and `SD:/switch/prod.keys`. One copy is enough for both IZ2S and Homebrew Menu.
2. Put your base dump in any of the eight library folders listed above or one of their subfolders. `SD:/Games/Switch1/` also works. The importer supports NSZ, NSP, and XCI containing one Switch 1 base game. Native LayeredFS can also prepare 32-bit games with a compatible 32-bit donor and matching address space. The experimental compatibility loader requires a 64-bit game. For FAT32, use the same 7-Zip **File → Split file…** workflow described above. Keep parts together with consecutive suffixes such as `Game.nsz.001`, `Game.nsz.002`, or `Game.nsp.00`, `Game.nsp.01`. BreRun reads the parts as one archive and shows one card.
3. To supply an update, name it `Game.nsz.update.nsz`, `Game.nsp.update.nsp`, or `Game.xci.update.nsp` and place it beside the matching base dump. NSP and NSZ updates can also be mixed: for example, `Game.nsz.update.nsp`. If both update formats exist, BreRun prefers the base archive’s format (NSP for XCI). If the update is split, use the same name followed by `.001`, `.002`, and so on. BreRun checks the title ID and version. An XCI can also supply a matching update from the cartridge image.
4. Select a **Switch 1** game in the library and press **A** to start with its saved settings. The first start prepares ExeFS and RomFS in a `.nxbrerun` folder beside the archive. Press **B** to cancel preparation. Later launches reuse the matching import. To change the donor or save slot, open **Y → Launch and donor** and press **X** to save your choice.

BreRun reads the cover from a Switch 1 archive before import when your console keys are available. Open **Y → Game update** to see the patch’s display version (for example `1.3.0`), its separate package revision, source, size and whether it is already applied to the current import. The display version comes from the patch’s own NACP; a missing or unreadable version is shown as unavailable, without substituting the base game’s version or guessing from the filename. Update details remain visible when the update is off. Separate updates beside an NSP or NSZ base are **on by default**. Press **A** to switch between the updated and base versions; **X** refreshes the status. The choice is saved beside the base as `<base-name>.update.cfg` and applies to its numbered parts too. Switching can require preparation of another import. Existing prepared versions and saved progress stay on microSD, and switching back reuses a matching import. An XCI's update remains automatic; an update already bundled inside an XCI or NUP needs a separate base dump to run without it. The library shows the base game as a single card. The library favors a ready import when it finds duplicate entries for the same title. Use **Files** to select a specific archive.

Press **Y → Saved data** to browse compatibility-mode saves and LayeredFS slots in one list. Within `contents/<TitleID>/` under the selected data root, **Compatibility mode (experimental)** uses `saves/direct/slot-N/`, and **LayeredFS** uses `saves/slot-<slot>/`. **Y → Language and performance** opens the language and graphics settings. The experimental compatibility launcher is under **Y → Maintenance**, marked with **!** and opened through a confirmation.

### Switch graphics and shader preparation

When the session supplies the legacy `nvdrv` service, the runtime can use the game's native graphics path. Other supported sessions use the OpenGL ES compatibility adapter. BreRun can prepare shaders on the console before starting a game, reuse translations from its cache, or use a matching `shaders.bin`. Put an existing compatible pack beside `romfs.bin` in the import folder. **Preparing shaders** appears when advance preparation is selected. Shaders can also be translated when the game first uses them.

Compatibility varies by game, session, and shader coverage.

## LayeredFS

A donor is an installed game that supplies the process for a LayeredFS launch. On the first launch of each Switch 1 game, pick a compatible installed donor. BreRun saves your selection for later launches. Games with an older automatic preference also prompt for a donor once. If donor preparation fails, the error shows the reason and **A → Choose another donor** returns to the list. You can also change the selection from the library with **Y → Launch and donor → Donor**. Civilization VII follows the same compatibility rules as other donors. The Switch 1 donor list filters installed Switch 2 Editions even when HOME lists them under a Switch 1 application ID.

Switch 1 launch settings show **Donor** and one **Saved data** entry with the selected location and slot. Open **Saved data** to choose a slot, change **Save handling**, or review an import from the direct loader. **Direct to SD card** writes account saves to the slot during play. **Through donor** uses the donor's storage during play and copies progress back to that same SD slot when you reopen BreRun. The installed copy's system-save or separate-slot choice appears only when **Allow its installed copy** is on. A mod profile can bind the regular slot; the screen identifies that binding. Press **X** to save settings. Reopen BreRun after a session to complete restoration.

If files from an earlier game remain in a donor and the launch record is missing, BreRun offers to return the files. Review the suggested game folder, select another available folder, or create a new one. Confirm the destination with **A**. BreRun restores any donor mods set aside by that session. You can press **B** before confirming, or reopen BreRun to resume an interrupted return. Recovery moves game files and leaves saved progress in place.

If preparation fails, the error screen identifies the operation that failed and shows the path to the LayeredFS log when available. For a Switch 1 game, **Choose another donor** opens the installed games list. If the game closes immediately after launch with **Service stand-in** enabled, you can turn it off for that game and retry. This also turns off direct microSD account saves for that launch.

The selected library card shows the configured save route, the profiles already present in the microSD slot and the selected RomFS packs. A bound mod-profile slot takes precedence over the normal game slot. The card identifies a named mod profile only when its saved order and slot uniquely match. For an installed game's own donor it shows the separate self-slot or system save setting. Direct NUPs display their own save folder. Account names identify folders already on the card. The console can still prompt for a different account at launch. Press **X** in the library to refresh after editing files externally.

On a LayeredFS preparation or launch error, **R** checks the original file for this attempt. **ZR** opens confirmation for one retry without user mods. **ZL** opens the selected game's save history at the relevant slot. Select a verified snapshot to restore it to a free slot. Closing diagnostics or history returns to the same error. A retry rechecks the donor and save route.

When the selected microSD save route is unavailable, **R** opens the active host and installation report, **L** can reopen the Switch 1 donor picker and **ZL** opens save history. **A** performs a fresh check. **X** still requires an explicit decision to use this donor's system saves for one launch.

On the direct microSD save route, an unreadable donor process record can be tried. BreRun still checks known incompatibilities. Direct account saves use space on the card. On the save-exchange route, a donor with insufficient allocation can be backed up and resized from the confirmation screen.

Press **B** to return to the previous screen. Press **Y** on a LayeredFS launch screen to open the full game options menu, then **B** to return to that screen. Use **Launch and donor** to change the launch setup, **Mods** to open the mod selection and **Maintenance** to check files or storage. Press **B** in Maintenance to return to the game options.

### Patch compatibility

Open **Y → Mods → Y (More) → Code patches**. BreRun compares the Build ID in each IPS or IPS32 filename with the prepared game’s NSO headers. It reads loose ExeFS and packaged ExeFS, and checks NRO files in loose RomFS directories. It lists the game’s `exefs_patches/` together with the shared kaiHEN NSO and NRO patch folders. Select a row for its source, module and overlapping packages. Press **X** to reread the files after a game or mod update. In the details of a matching game-local patch, **X → A** pauses it for future BreRun launches. Its original file stays in the same folder. The same action restores its selection after another check of its contents, Build ID and conflicts. BreRun rechecks an explicitly restored package against the prepared module and the SHA-256 of the staged copy on subsequent launches. A changed file remains paused. Shared kaiHEN folders are available for inspection.

**Package source.** Open a file in **Patch compatibility** and press **Y → Package source** to see its current SHA-256. In this screen **X** rereads the file and its source notes. Place the optional UTF-8 file `patch-sources.tsv` beside `layered.cfg` in the selected game's data folder. Each line contains the 64 hexadecimal digits of the SHA-256, the package name and its recorded source, separated by two literal tabs. A source may be an author, release, URL or local archive name. BreRun displays it as plain text. The same game-specific file supplies notes when inspecting shared packages. [Инструкция на русском](docs/patch-sources.ru.md)

Identical rows appear once. Up and Down cycle through distinct records for the same digest. Replacing a file changes its displayed SHA-256 on the next read. An unlisted digest shows an unknown source. An unreadable or malformed list is identified separately. The source list is optional and has a 64 KiB limit, with up to 512 nonblank rows. Names can use up to 96 UTF-8 bytes and sources up to 192. BreRun checks regular package files up to 16 MiB. A matching digest associates the file with a local note.

A shared patch can belong to another installed game. A game-local mismatch identifies a different prepared build when the module headers could all be read. An NRO inside an unopened RomFS image remains unverified. On official kaiHEN loose ExeFS replacements take priority over IPS and ZBIC modules have a patching limitation. Matching a Build ID checks file identity. IPS carries no expected original bytes and cannot attest to the patch author's intent. [kaiHEN patch formats](https://github.com/ouncebrew/kaihen/blob/20261201.1/layeredfs/README.md#what-a-mod-can-replace)

### RomFS mod sets

Under the game's data folder, put each set in its own directory, for example `mods/Translation/romfs/`. Match the game's internal RomFS paths underneath. Open **Y → Mods**, toggle sets with **A** and save on return with **B**. For a full RomFS image, several sets can be active together. Move between cards with the D-pad or either stick; holding a direction repeats. Use **L/R** to change a set’s priority and **B** to save and return. When several active sets contain the same path, the last enabled set in the numbered order supplies the file. Press **X** on a set to inspect its files, description and overlapping paths. The screen opens while BreRun checks the card. Press **B** to return during the check or **X** to read the files again after it completes. With all sets off, every pack in `mods/` remains disabled.

BreRun automatically includes `SD:/atmosphere/contents/<Program ID>/romfs/` for the matching game's **LayeredFS** launches. Use the exact 16-digit ID of the game being launched, not the donor. Keep the game's internal resource paths inside `romfs/`. No copying into a BreRun folder is needed. Open **Y → Mods**, select **Atmosphère** and press **A** to disable or enable this source for that game; the preference is saved immediately. **X** opens its details; **X** on that details screen refreshes the status and **B** returns. The preference is separate from mod profiles and save slots.

Atmosphere resources are applied first, followed by `contents/<TitleID>/romfs/` in the game data root and then the game's selected BreRun sets , so local resources win when paths overlap. BreRun reads the Atmosphere source without changing it and respects `flags/fsmitm_disable.flag` in that title's directory. A prepared resource image is checked against the current source; editing or disabling the source prevents reuse of an outdated image. This option supports loose **RomFS resources only**. It does not import `romfs.bin`, `exefs/`, `exefs.nsp`, IPS patches, cheats or `manual_html`, and it is not used by direct NUP/RomFS launches. Detected unsupported components are noted on the source screen. See the [Atmosphere loader documentation](https://github.com/Atmosphere-NX/Atmosphere/blob/master/docs/components/modules/loader.md) for its separate code replacement and patch formats.

The mod sets, profiles and archive inbox show their loading status while BreRun reads the card. Press **B** to return once the current check finishes.

Open **Y → Mods → Y (More) → Profiles** to manage named profiles. A profile stores the checked sets in priority order. While saving or replacing a profile, use **L/R** to choose **Game setting** or bind it to a numbered save slot. **A** applies a profile immediately. The selected sets and slot binding are saved together. The installed game's separate self-save rule still applies when that route is in use. **ZR** in the profiles screen releases an active binding and saves the current selection. Replacing and deleting a named profile both require confirmation.

For a one-time clean launch, choose **Y → Mods → Y (More) → Launch without mods** and confirm. BreRun skips the selected sets, the ordinary `mods/` folder, automatic Atmosphere resources and the title’s optional BreRun-managed ExeFS patches. The game still uses its usual donor and save routing, including its selected slot. The next regular launch reads the saved mod selection again.

Choose **Y → Mods → Add mods** to open the same browser-based **Transfers** receiver used for ROMs. Open the displayed `http://` address on port 38617 and enter its four-digit code. For mods, the page names the selected game and accepts ZIP and 7z archives into that game's `downloads/`. ROM Transfers continues to accept NUP/NSP/NSZ/XCI into `SD:/Games/`. One receiver runs at a time; changing its destination saves any partial upload before restarting it with a new code. The mod screen's **A → Choose mods** and **B** stop the receiver and return to the mod cards (or the installed game's HOME pack list). Interrupted transfers can be resumed with the same file; existing archives are preserved, so use a new name for a replacement archive. **Y** from **More → Mod archives** opens the same Transfers screen. The console and web page both show the queue (up to 64 files per batch), progress, speed and estimated time remaining. Use **Up/Down** to page through the console queue. Speed measures received data; the estimate excludes completed bytes when resuming. The destination folder is shown at the top. Each completed upload is checked and installed automatically, before the web page reports success. Both queues show **Installing** and **Installed**, and a rejected archive is reported as a failure. The web queue continues past an invalid archive so later files can still install. No FTP client is needed for this workflow. Send the original author ZIP or 7z without repacking it. BreRun recognizes `romfs/`, `<TitleID>/romfs/`, `contents/<TitleID>/romfs/`, `atmosphere/contents/<TitleID>/romfs/` and the older `atmosphere/titles/<TitleID>/romfs/`, including one outer download folder. A scoped archive must match the selected game exactly; archives containing several games or alternative RomFS roots are rejected. Small author README, LICENSE and CREDITS documents remain inside the original archive. An optional small `about.txt` beside `romfs/` becomes the pack description. Archives copied with an external FTP client are processed automatically when you open Mods. Successful imports are recorded so reopening Mods, or deleting an installed pack, does not reinstall an unchanged archive. Original archives remain in `downloads/`. A fresh browser upload can reinstall a deleted pack. Previously imported packs from older builds are recognized by checking their owned resource tree and CRCs; their files and selections stay unchanged. Edited or unowned packs are preserved. Existing packs are never replaced automatically; use **More → Mod archives** for explicit replacement, retry or archive deletion. BreRun checks FAT filename collisions, unsupported code and patch formats, CRCs and available space. It stages files before publishing them. An interrupted replacement restores the previous imported pack or finishes cleaning up a completed install. Packs installed by hand are preserved. The former 512 MiB archive/pack/HOME-application and 128 MiB resource caps are removed. Available SD space and the filesystem's file-size limit determine what can be stored; ZIP and 7z archives remain single files (FAT32: less than 4 GiB). ZIP64 is supported. The catalog remains bounded to 4,096 entries. The inbox accepts stored and Deflate ZIP/ZIP64 files and unencrypted 7z archives, including solid LZMA/LZMA2, Copy, Deflate, BZip2 and PPMd streams. 7z resources are streamed through libarchive and verified before publication; solid archives do not need a full unpacked copy in RAM. Password-protected archives, numbered 7z volumes, self-extracting executables and RAR are not accepted. The automatic path reuses its checked catalog instead of scanning the same solid archive three times. New packs start disabled; choose which to enable in Mods. Automatic installation does not change saved mod selections, profiles, saves or HOME resources. Stopping the receiver during extraction cancels and cleans its staged import; the complete archive is retained for the next Mods visit. To remove a local pack, select its card, open **Y → More → Delete selected mod**, review the name, path and size, then confirm with **A**. The active selection is disabled first; saved profiles are retained and may show the removed pack as missing. Packs currently applied to HOME must be removed from HOME before deleting their local source. In the archive inbox, **X → Delete archive** removes only the selected archive. Deletion stages the selected item separately and finishes an interrupted cleanup when the mod library is reopened; saves and Atmosphère folders are outside that operation.

From the library, press the **right stick → Installed game mods** to browse the console's application records, including games absent from the BreRun library. Choose a title, then a current base or update revision for the intended Program ID. The list shows numeric installed content revisions and the Program ID last reported by LayeredFS. That status identifies the program, while the console’s installed-content records supply the revision. Other installed revisions remain visible for reference. Press **X** to refresh after an update or a cartridge change.

Place unpacked packs under the displayed game's `mods/<name>/romfs/` folder, or copy an original author ZIP or 7z to `downloads/` and open Mods for automatic installation. Press **A** on a pack to review installation or removal. Open that edition from HOME once and close it so its Program ID can be confirmed. BreRun checks the current installed revision again before applying the change. Missing metadata, a different HOME program or a conflicting manually installed file are reported in the menu.

To use a translation or texture pack when launching the installed game directly from HOME, first launch that edition from HOME once and close it. Open the corresponding game's mod sets in BreRun and choose **More → Apply to HOME game** (or press the **left stick** on the pack). Confirm the Program ID found in kaiHEN’s status and the number of files. The application must also have an installed system record. BreRun keeps a SHA-256 manifest of the resources it adds and refuses a conflicting or edited file. Disjoint files from other mods can share the same folders. Open the same action to remove a pack. Reopen this action after an interrupted change so BreRun can finish recovery before using the modded game again.



### Prepared files and recovery reports

With a single imported `romfs.bin`, BreRun prepares a small ExeFS copy and temporarily moves RomFS to the donor. When you reopen BreRun after closing the game, it returns RomFS to the import and restores the staged donor files. Use the same BreRun build to restore the donor before switching to an older build.

When an import has sibling files named `romfs.bin.00`, `romfs.bin.01`, and so on, BreRun needs space to prepare the LayeredFS image. For images of 4 GiB or more it tries a regular file, then the Switch filesystem's concatenation format. If the card cannot create either, BreRun writes `romfs.bin/00`, `romfs.bin/01`, and so on, in parts of up to 4000 MiB. A matching import that already has this part directory can be reused directly. Keep all parts together in order. kaiHEN 20261201 supports up to 64 parts in this layout. Before preparing another Switch game, BreRun shows the selected donor and the previous eligible prepared copy. **Keep both copies** is selected by default. Choose **Replace previous copy** only to reclaim an eligible earlier copy. Replacement checks the previous kit against the matching original import across the eight library folders. A missing import, changed files, an active recovery session or a protected copy prevents removal. BreRun prepares, verifies and commits the new copy before removing the previous one. If both copies do not fit, the screen shows the shortfall in bytes. To reclaim the old copy separately, open its **Y → Maintenance → SD card storage**, press **R** and confirm with **A**. Turn on **Keep prepared copy** under **Y → Launch and donor** and press **X** to protect that title's prepared files. Each preparation step shows the additional space needed and the free space on the microSD before copying. The Switch 1 cards show **Ready**, **Prepare files**, or **Import needed**. Once copying has started, the preparation screen estimates the time remaining as progress is measured.

Open **Y → Maintenance → SD card storage** on a game to see its source, import, prepared files, mod sets, save slots, snapshots, exports and free space. For a Switch 1 archive with a matching import, **Y** checks the prepared copy in the background. **R** reviews the copy before freeing its space. BreRun checks the files against the import and records their hashes. A protected copy or an open recovery session needs attention before removal.

If the console loses power, reopen the same storage page. Use **R** to resume checked cleanup or **ZL** to return a parked copy that still contains every original file. Once files have been removed, finish cleanup and open the game to prepare a fresh copy from its import. The two installation layouts share this recovery state.

Keep the original NSZ, NSP, or XCI for the Switch 1 library entry. BreRun uses it to locate the matching import. The archive and its extracted import both occupy space. Their sizes can differ, especially for compressed NSZ files. Saved data and imports are stored outside the LayeredFS cache.

If preparing the LayeredFS copy of an imported Switch 1 game is interrupted, reopen that game. **Keep files and retry** preserves a matching unfinished copy next to the prepared game and starts again from the imported files. The preserved folder still occupies space on microSD.

Open **Y → Maintenance → Diagnostics → Last LayeredFS launch** for the selected game. The report records its preparation folder, the requested RomFS sets in priority order, the matching profile when identifiable, the donor and the applicable account-save slot. It distinguishes a one-time clean launch and a preparation failure from a submitted launch request. The report captures preferences before preparation and reads no save contents or keys. Large selections show how many additional sets were omitted. When you reopen this report, BreRun checks the last host event against the original process and counter baseline. It excludes the current menu process and marks the result unconfirmed if another launch intervened or HEN restarted. After you close the game and reopen BreRun, the same report shows whether BreRun returned the donor files, undid a failed preparation, stopped at a specific recovery step, or finished with a save warning. The result belongs to that launch and its original data folder. If the matching record is unavailable, the report leaves recovery unconfirmed. Press **X** to export the report exactly as displayed.

After you close a direct microSD game and reopen BreRun, successful donor recovery automatically copies that session’s slot into **Save history**. BreRun rechecks the matching launch report, slot and recovery record before copying. A verified copy becomes visible in history, and the launcher continues without a confirmation or success dialog. An empty slot needs no copy. If copying fails, the error remains available with **A** to retry or **B** to return. A retry reuses the same generation; an already published snapshot is not copied again. Auto-sleep is held off while copying. You can also open the game’s **Last LayeredFS launch** report and press **Y** to request a copy manually. The snapshot contains the profile files currently in that slot; it does not establish whether the game launched successfully.

Use **Y → Maintenance → Diagnostics** to check a Switch 1 archive and view or export its logs. **LayeredFS preparation and launch** tracks import, preparation, save resizing, and the launch request, including the last completed step. `layered-status.txt` under the selected data root reports session support. The game's `layered-log.txt` records the selected donor, save allocation, and launch request. Compatibility depends on the game and the donor, whose original system permissions still apply. With **Whole RomFS** enabled, official kaiHEN 20261201 supports replacing the donor’s complete RomFS using the `romfs.replace` marker. On a host that ignores replacement markers, `romfs.bin` overlays the donor’s files. The separate **External RomFS paths (this session)** option requires a compatible kaiHEN fork that reads `nx2.ini`. [kaiHEN LayeredFS documentation](https://github.com/ouncebrew/kaihen/blob/20261201/layeredfs/README.md#what-a-mod-can-replace)

For games with many loose translations or textures, open **Y → Mods → Y (More) → Prepare full image** and choose **Save and prepare**. BreRun builds a separate full image from the prepared base, optional `romfs.layer.bin`, game-local `romfs/`, enabled Atmosphere resources and selected sets in their saved order. **B** cancels preparation. Allow room for the new copy alongside the source and any previous cache. Large images are split into consecutive FAT32 parts.

Enable **Whole RomFS** to use the verified image. On an active protocol 14 LayeredFS host, BreRun temporarily moves the separate cache into the standard title folder as `romfs.bin` with `romfs.replace`. A directory of FAT32 parts moves as a unit. The rename needs no second copy of the image. Keep space for filesystem metadata and reopen BreRun after closing the game to return the cache and restore the donor. A compatible session with confirmed **External RomFS paths** can read the cache in place. BreRun rechecks SHA-256 for the input images, loose files and result. This reads the images again at launch. A changed input, damaged cache or clean launch uses the ordinary resource path. The per-game data folder stores the copy in `.brerun-resource-cache-v1/`; after closing the game and returning to BreRun, that cache directory can be removed to reclaim its space.

### Account saves on microSD

Slot history opens at the slot selected by your current mod profile, if it has a binding. Choosing **Use this slot on next launch** updates that binding without changing the saved preset or mod order. With no binding, the action updates the game's ordinary LayeredFS slot.

If power is lost while restoring a snapshot, reopen BreRun and retry the same snapshot in the same slot. A complete staged copy is verified again and published without copying its files a second time. An incomplete attempt can leave a hidden `.restore-…` folder inside the game directory, beside `saves/`. History asks you to retry only when it has verified the staged copy and found the destination free. Otherwise, the restore message shows the folder name and slot to inspect. To reclaim that space, shut down the Switch and open the microSD on a computer. Show hidden folders and check the slot in `BreRun-restore.txt` before removing the temporary folder. Keep your save slots and `backups/` folders.

If History reports **Card write unconfirmed**, it shows the restored slot after verifying the copy and publishing its folder. Keep the source snapshot and check the restored slot after reopening BreRun before using it.

An export from slot history includes `BreRun-files.tsv`. It lists every exported profile directory and file with its relative path and file size. BreRun checks the directory counts, reads each file back by name, and publishes the export only when the file list and contents match.

For a Switch 1 game the usual path is `contents/<TitleID>/saves/slot-<slot>/<profile-UID>/` under the selected data root. The UID is the Switch user's 32-digit hexadecimal ID. Two games sharing a donor keep separate directories. Snapshots are kept in `backups/slot-<slot>/`. Old aliases are not read.

The ZIP includes the same `standin.nso` in both layouts. The module runs in the game and writes account saves to the selected slot during play. It writes no BreRun diagnostic log during gameplay.

**Service stand-in** defaults to On for 64-bit Switch 1 games. Switch 2 games and Switch 2 Editions launched through LayeredFS default to Off. To try direct saves for one of them, turn on both **Service stand-in** and **Saves on the card**. The module is unavailable for 32-bit games. Turning it off disables direct SD account saves for that launch.

A game running over a different donor uses the selected microSD slot for account saves when both options and the module are available. Other save requests can reach the donor's system saves. If the requested SD route becomes unavailable, BreRun shows the reason. Press **A** to recheck, **Y** to change settings, or **X** to allow the displayed donor's system-save swap for this launch. With direct saves switched off, the existing donor swap and recovery apply. Over the game's own installed copy, its system-save or self-slot setting applies. The direct NUP loader uses its own save path.

Before a direct SD launch, BreRun backs up the slot's profile directories under `backups/slot-<slot>/` and verifies the copy. A power cut during an in-game write can leave a partial save on microSD. The backup contains the state from before the game started.

After a direct SD session, reopen BreRun to restore the staged files. BreRun compares the donor's save directories and file hashes with the pre-launch record. `SAME` in `SD:/nx2-flow/layered-restore.txt` means the logical donor files matched at both checks. To check the game's progress, make a recognizable save and load it with the same profile and slot. The ZIP includes the full test in `TEST-SD-SAVES.txt`.

## Advanced direct-loader options

The direct loader also supports matching `mods/Code/*.nxh` code mods.
Place an empty `hooks.off` file in the game's data directory to turn
them off. On a host with no system resource, the loader can provide
address regions from a reserved heap pool. The optional `vam` file
specifies its size in MiB, or zero to turn it off.

## Build from source on Linux

Install Bash, Python 3 with Pillow, GNU Make, Patch, and the [devkitPro toolchain with ounce-devkit](https://github.com/ouncebrew/ounce-devkit). The SDK directory must contain devkitA64, libounce, the Switch 2 EGL/GLES libraries, and the `nacptool` and `elf2nro` tools. Install Noto Sans Regular, Noto Sans Bold, and Noto Sans CJK Bold. The default font paths match Arch Linux. Use `IZ2S_REGULAR_FONT`, `IZ2S_UI_FONT`, and `IZ2S_CJK_FONT` for other paths.

Prepare the following sources on your build machine.

- Extract [nx2-relink v0.1.12](https://github.com/Olmectron/nx2-relink/releases/tag/v0.1.12). `NX2_RELINK_SOURCE` must point to the directory with its `runtime/` subdirectory.
- For the full release with Switch support, also extract [nx2-flow v0.2.6](https://github.com/Olmectron/nx2-flow/releases/tag/v0.2.6). Point `NX2_FLOW_SOURCE` to the directory containing `loader/runtime/`.
- Prepare the NX BreRun `0.1.92-r129` source snapshot and the devkitA64 Maxwell compiler archive built with the r126 toolchain inputs. The full build also links the Switch portlibs for LZ4, FFmpeg, dav1d and zlib. If the FFmpeg prefix differs from `$DEVKITPRO/portlibs/switch`, set `NXBR_MOVIE_FFMPEG` to the matching prefix with `include/` and `lib/`.
- Extract [Zstandard v1.5.7](https://github.com/meta/zstd/releases/tag/v1.5.7). Set `ZSTD_SRC` to its source directory.
- Put [`stb_image.h` v2.30](https://github.com/nothings/stb/blob/master/stb_image.h) in a directory of your choice and set `IZ2S_STB_INCLUDE` to that directory.

From the repository root, substitute your paths and run the following commands.

```bash
export DEVKITPRO=/opt/devkitpro
export NX2_RELINK_SOURCE=/path/to/nx2-relink-0.1.12
export NX2_FLOW_SOURCE=/path/to/nx2-flow-0.2.6
export IZ_SWITCH1_SOURCE=/path/to/nx-brerun-0.1.92-r129
export NXBR_NATIVE_SHADER_COMPILER=/path/to/r126/libnxbr_maxwell.a
export IZ2S_STB_INCLUDE=/path/to/stb-headers
export IZ2S_PYTHON=python3
ZSTD_SRC=/path/to/zstd-1.5.7
toolchain="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"

make -C "$ZSTD_SRC/lib" libzstd.a \
  CC="$toolchain-gcc" AR="$toolchain-ar" \
  CFLAGS="-O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE" \
  ZSTD_LIB_COMPRESSION=0 ZSTD_NO_ASM=1 ZSTD_LEGACY_SUPPORT=0

export IZ2S_ZSTD_INCLUDE="$ZSTD_SRC/lib"
export IZ2S_ZSTD_LIB="$ZSTD_SRC/lib/libzstd.a"
./build.sh --release
```

Use a clean output directory. The release build writes versioned `.nro` and `.zip` files into `dist/`; the version is set in `build.sh`. Pass a directory as the next argument to change the destination. The ZIP contains the launcher and save module for both SD layouts, the console save test and third-party notices. The build generates the font atlas and converts the high-resolution PNG in `assets/icon.png` to a 256 × 256 JPEG for the NRO. It uses no dumps, keys, or firmware files. Leave `IZ_SWITCH1_SOURCE` unset to build the NX2-only variant.

To build the IZA package for the IZ2S app library, run `./build.sh` without `--release` and set `IZ2S_PLATFORM_SOURCE` to the IZ2S 0.5.0 or newer source directory. The IZA installs `launcher.nro`, the matching save module and license notices together.

## License

The original NX2 BreRun code is available under the GNU General Public License, version 2 only (`GPL-2.0-only`). Third-party components retain their respective licenses. The SD ZIP includes the license and third-party notices in both installation folders. [GPLv2](LICENSE) · [Component inventory](THIRD_PARTY_NOTICES.md) · [Retained notices](THIRD_PARTY_LICENSES.txt)
