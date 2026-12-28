<h1 align="center">NX2 BreRun</h1>

<p align="center">
  <img src="assets/icon.png" width="176" alt="NX2 BreRun app icon">
</p>

<p align="center">
  ☕ <strong>If you like my work on NX2 BreRun, you can buy me a coffee.</strong> Thank you for your support!
</p>

<p align="center">
  <img src="assets/brerun-support.png" width="740" alt="Donation QR codes for USDT (TRC-20), DOGE, ETH and BTC">
</p>

<p align="center">
  <strong>USDT TRC-20:</strong> <code>TXsLnDZqmFHopHpwuuboubTQwfdQDmEyQt</code><br>
  <strong>DOGE:</strong> <code>D7fGmiXNNKNYi9J3aV3tyAfzk78Dz9zGbd</code><br>
  <strong>ETH:</strong> <code>0xaFE5B930ED9C233aBaEeFD7F08b5eD95041D6033</code><br>
  <strong>BTC:</strong> <code>bc1qyrudksxgh7r6va5r26ee9gnpqlemmz06peeq84</code>
</p>

---

NX2 BreRun is a homebrew launcher for Nintendo Switch 2. Play Switch 2 NUP backups and supported Switch 1 games from one library. Direct reads compatible NSP and XCI files in place. For NSZ files, BreRun can reuse a prepared copy or create a standalone NSP on microSD.

[Download BreRun](https://github.com/byizmysh/nx2-brerun/releases/latest) · [Installation](#install-on-switch-2) · [Usage FAQ](docs/FAQ.en.md)

## Features

- **Launch modes.** Use Direct for supported games from both generations. Where available, press **ZL** to try the other mode once. Switch 1 Direct is experimental. 32-bit Switch 1 games use LayeredFS.
- **Updates and DLC.** Choose a Switch 1 update and toggle individual add-ons. Manage bundled Switch 2 DLC from **Add-on content**.
- **Mods and IPS patches.** Import ZIP and 7z packs, set RomFS priority and link a mod to a code patch. Both Direct loaders support IPS, IPS32 and compatible IPSwitch files.
- **In-game overlay.** Press **+ and − together** in Direct to open performance controls, check FPS and see which patches applied.
- **Saved data.** Direct and LayeredFS keep separate slots. Duplicate a Direct slot or copy compatible LayeredFS progress into a free Direct slot.
- **Library and transfers.** Arrange cards in collections, manage covers and send files from a browser with a four-digit code. Browse USB drives or stream supported games from [BreRun PC Server](tools/brerun-server/README.md).

The launcher interface is in English. Choose a language supported by the game in **Y → Game language**.

### Play from the library

**A** starts the selected game with its usual settings. Where both modes are available, the card shows **ZL** beside the alternative. Press it to try that mode once. The saved default stays the same.

Open **R3 → Global settings** and set **Switch 1 launch** and **Switch 2 launch** independently. Direct is the initial choice for both. With a Switch 2 NUP selected, open **Y → Launch settings → Default mode** to override the global setting for that game. Press **Y** on the same row to use the global mode again. Existing per-game choices are preserved. A game with only one supported mode keeps that mode.

| Game | Usual launch with A | One launch with ZL |
| --- | --- | --- |
| Supported 64-bit Switch 1 game | Direct | LayeredFS |
| Supported Switch 1 game with LayeredFS selected | LayeredFS | Direct |
| 32-bit Switch 1 game | LayeredFS | Unavailable |
| Switch 2 | Direct | LayeredFS |
| Switch 2 with LayeredFS saved as the default | LayeredFS | Direct |

Each mode keeps its own saves. An amber flask marks experimental options. For Switch 1 Direct, a Switch 1 host is recommended, especially for opening movies. You can still use a Switch 2 host after setting up Direct.

The header shows the current host’s graphics limit. For Switch 1 Direct, the library also shows the last recorded peak alongside the limit from that run. A gamepad badge recommends a Switch 1 host without interrupting launch. A lock marks a game that requires a Switch 2 host. LayeredFS uses the donor’s settings.

Press **Y** for **Game options**. Start with **Launch settings**, **Saved data**, **Game language** or **Performance & display**. The **Content** section lists available mods, updates and DLC. **Advanced** includes storage, diagnostics, backup and removal where available.

## Install on Switch 2

For Switch 2, use [IZ2S 0.6.0 or later](https://github.com/byizmysh/IZ2S-Platform) or [kaiHEN 20261208 or later](https://github.com/SeanHeuc/kaihen). The same BreRun download works with both.

1. Download the ZIP or NRO from [Releases](https://github.com/byizmysh/nx2-brerun/releases/latest) and verify it against `SHA256SUMS`.
   - **ZIP** — extract the archive to the microSD root. It includes the NRO and its adjacent `licenses/` folder.
   - **NRO** — copy the file to `SD:/switch/nx2-brerun/nx2-brerun.nro`. The save module, fonts and icons are embedded.
2. For your first Switch 1 Direct launch, hold **R** while opening an installed original Switch 1 game to enter the launcher. Open **NX2 BreRun**. It prepares the required compatibility libraries on your console when you first start a supported game.
3. Select a game and press **A**. If you normally play through LayeredFS, check the mode and slot before starting a new save.

### Existing IZ2S data

Existing cards with a legacy IZ2SCiv manifest keep their BreRun profile in `SD:/iz2s/modules/nx2-brerun/` when it already holds settings or game data. A fresh installation on either supported platform uses `SD:/switch/nx2-brerun/`. Game data stays under `contents/<TitleID>/` in the selected root.

### Updating an existing installation

If your version has a built-in updater, close the game, let donor recovery finish and open **R3 → Y (Updates)**. You can [update from GitHub or microSD](docs/app-updates.md).

For a manual update, close the game and reopen BreRun to finish any pending donor recovery. Back up the NRO and your data folder, then follow the [installation steps](#install-on-switch-2). Keep your existing games, mods, slots and backups. Restoring an older NRO does not undo data migrations.

BreRun keeps game data in `contents/<TitleID>/` and uses numbered Direct loader slots. It does not search old game-data aliases or copy saves from another installation automatically.

> **Keep your numbered slots.** If a game appears to have lost progress after updating, check the launch mode, player and save slot before creating a save. Try **ZL → LayeredFS** to continue a previous LayeredFS playthrough. Only saves in the old directory layout need [manual migration](docs/FAQ.en.md#12-how-do-i-update-brerun-and-migrate-existing-data).

### Optional side-by-side console test

A candidate built with `build.sh --test-nro` appears as **NX2 BreRun Test**. Copy it to `SD:/switch/nx2-brerun-test/nx2-brerun-test.nro`. Existing test profiles under `SD:/iz2s/modules/nx2-brerun-test/` follow the same rules as regular profiles. The test build has its own slots, history, settings and prepared files. Games in shared library folders and installed HOME titles remain visible. Reopen the same test launcher after closing a LayeredFS game so its donor can be restored.

## Game content

Highlight a game in the library and press **L Stick** to open that game’s **Mods** or **Updates & DLC**. For a NUP with bundled DLC, the shortcut opens the selected game’s content menu, which includes **Add-on content**. **B** returns to the library with the same game selected. The same content controls are available through **Y** on a game. See the [usage FAQ](docs/FAQ.en.md) for mods, patches and game updates.

Settings and game-option rows use muted, coloured Lucide icons with the same controller navigation. In Mods, an explicit **On / Off** switch shows each pack's state independently of the cursor outline.

To add a ZIP or 7z archive, use **Mods → Add mods → USB drive** or **Network transfer**. New packs start Off. [Import and activate a mod](docs/FAQ.en.md#2-how-do-i-add-a-mod-from-usb-or-through-the-browser)

In **Mods**, local packs and the **Atmosphère** source share one list. Press **A** to toggle a row and **X** for files or source details. **L/R** changes local priority. Higher numbers win file conflicts. **B** saves local changes before returning. A failed write keeps the list open. Atmosphère preferences are saved immediately. **Y → More** includes profiles, archive import, one-time clean launch and **Delete selected mod**. Moving between rows uses the loaded list.

**Y → Advanced → Source archives** is a technical file list. It includes original archives, updates and duplicate copies hidden from the normal library. **A** opens the selected source's folder in Files; **X** refreshes the list. From Files, it shows archives in the current folder. Use this page to locate source files or incomplete transfers. Mod selection belongs in **Mods**.

## Add games

The library refreshes on entry, when BreRun resumes and after a transfer, installation or content change. A failed scan retries once. **X** still refreshes file lists. BreRun keeps entries from readable folders when a scan is partial and writes the scan result and available reasons for skipped archives to `library-scan.log` under the selected data root.

After you close a game and reopen BreRun, the library selects the same copy and restores its position on screen. This applies to direct launches, LayeredFS and experimental Switch 1 compatibility mode. If the card is missing from the cached list, BreRun looks for it during the library scan. Moving to another card keeps your new selection.

| Game or format | Where to put it | Launch method |
| --- | --- | --- |
| Switch 2 NUP, including split dumps | `SD:/Games/` or another library folder below | Press **A** to stream the archive with the direct loader. |
| Switch 1 NSZ, NSP, or XCI base dump, including numbered parts | Any library folder listed below | Press **A** to use the saved mode. Supported 64-bit games default to Direct. For 32-bit games, use LayeredFS with a matching donor. |
| Extracted ExeFS and RomFS | A game subfolder of a library folder | The available launch method depends on the game's files and platform. |

For Switch 2 ExeFS + RomFS folders supported by the direct loader, **A** starts the game directly in **Automatic** mode. To use LayeredFS for that copy, open **Y → Launch settings** and select **LayeredFS** as its launch method.

If a direct launch request fails, closing the error returns to the screen that issued it. Opening another game from the library or Files starts with that game's own menu context.

Before a direct Switch 2 launch, BreRun forwards the confirmed profile supplied by the homebrew session. If no confirmed profile is available, it opens the system user selector before starting the game. Canceling keeps the library open without scheduling a game. **Y → Advanced → Launch with a fallback profile** offers an explicit choice, and a matching **Diagnostics → Loader crash report** also offers **Y → Retry with profile**. Choose your usual Switch profile. The selection applies to one launch when the system has no profile for the game. BreRun keeps using that game's selected Direct loader slot.

- In both Homebrew Menu and IZ2S, the library scans `SD:/Games/`, `SD:/nx2-relink/`, `SD:/iz2s/modules/nx2-brerun/`, `SD:/nx2-brerun/games/`, `SD:/nx2/`, `SD:/switch/nx2-brerun/`, and `SD:/switch/nx2-relink/`, including subfolders. Use `SD:/Games/` to share a library between launchers.
- Keep consecutive parts of a split dump together and use the same naming pattern for every part. Supported examples include `game.nup.001`, `game.nup.aa`, `game.nup.part1`, `game.part1.nup`, `game.001.nup`, `game.nu0`, and `00`, `01` in a game folder.
- When the archive header is readable and data is missing, the sidebar marks the entry **Incomplete NUP** and shows a message to check the transfer and split parts.
- To browse a FAT32 or exFAT drive, open **− → Sources → Browse USB files**. **A** opens the selected folder, **Y** changes the file filter, **X** refreshes, and **L/R** pages through the list. **ZR** offers the applicable file or folder action. See [USB and PC game sources](docs/FAQ.en.md#16-how-do-i-use-usb-and-pc-game-sources) for installation and streaming.
- A game folder can contain `romfs.bin` or `romfs.bin.00`, `romfs.bin.01`, and the remaining consecutive parts. A prepared LayeredFS folder can also hold the image as `romfs.bin/00`, `romfs.bin/01`, and so on. To launch it, the same folder needs the original executable modules and `main.npdm` inside `exefs/`.
- The scanner finds NUPs by their headers and skips `.nro` files. The library loads artwork from NUPs and supported NSP, NSZ and XCI archives automatically, before the first launch or import. Reading encrypted archive metadata requires your own `prod.keys`. The library also checks for installed artwork with the same title ID. An image beside a dump, such as `game.nup.jpg` or `game.nsp.png`, or `cover.jpg`, `cover.png`, `icon.jpg`, or `icon.png` in an unpacked folder can supply missing artwork. Use `title.txt` in an unpacked folder to set the display name.
- The library shows the Title ID and display version from NUP metadata. It can read titles from both legacy and compressed NACP records. If the dump provides only a numeric package version, the library shows that number as a NUP version. The game receives the display version when one is present. An update-only NUP uses the base game's save folder, and a dump with missing package IDs can get its ID from `main.npdm`.
- Cards show the platform in the left badge and the format in the right badge. Switch 1 uses a muted red and Switch 2 uses blue. The sidebar retains the full format and status, such as **ExeFS + RomFS** or **Split NUP**. For an archive without a recognizable platform, the badge reads **Unknown**.

Prepared Switch 1 ExeFS and RomFS games start with **A** from the SD library. Press **Y** and open the launch options to change the donor or other settings when needed.

### Checking a NUP

Open **Advanced → Diagnostics → Check game files** for a NUP. Press **A** for a quick check of its index, program, parts and large compressed file headers. **Y** reads and decompresses each entry in memory and compares its SHA-256 with the value in the index. Use this after a transfer or if a game consistently stops in the same place. Neither check runs automatically at launch.

If the NUP contains updates or DLC identified as belonging to another game, **Skipped for launch** lists their counts separately. BreRun leaves these packages in the source file.

**B** cancels the check. **X** exports the resulting report. If BreRun has a matching original NUP for a prepared game, **X** on the check row checks that source and **Y** verifies its contents. The prepared copy has its own check. A matching checksum confirms that the bytes agree with the index. It does not establish who created the image or whether a game will run.

### Compressed NUPs

BreRun reads raw, Zstandard, and LZ4B entries in NUP v1. LZ4B entries use independently compressed blocks. A read can start at the requested block, including in an add-on or a split NUP.

Use the upstream [NUP repacker](https://github.com/Olmectron/nx2-flow/blob/v0.4.1-pre2/tools/nup_compress_lz4b.py) on a PC. It requires Python and the `lz4` package and accepts a single NUP with raw or LZ4B entries. To verify the repacked output before copying it to the card, run:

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
- Open **Y → Advanced → Diagnostics** to check an image and read its game log or crash report on the console. The image check covers the NUP index and total size, or the RomFS layout and ExeFS headers for a loose game. The **Launch errors for all games** view reads the shared log, and the Diagnostics screen also shows information about the current homebrew session.
- Press **X** while viewing a diagnostic log to export the full file to `nx2-brerun-logs/` under the selected data root. The exported filename includes the game title, log type, and UTC timestamp.
- If LayeredFS archive preparation is interrupted, select the same NSP or XCI and title again. When BreRun can match an unfinished folder to the archive and update, **Keep files and retry** moves the unfinished files aside and starts preparation again from the original archive. The check compares the part layout and samples from each part.
- Newly prepared LayeredFS copies record SHA-256 for their ExeFS files. BreRun checks the contents before selecting a donor. Older prepared folders continue to use their existing checks.

| Card layout | Default location for new saves |
| --- | --- |
| **Fresh kaiHEN or IZ2S installation** | `SD:/switch/nx2-brerun/contents/<TitleID>/saves/direct/slot-1/` |
| **Existing IZ2S legacy profile** | `SD:/iz2s/modules/nx2-brerun/contents/<TitleID>/saves/direct/slot-1/` |

`<TitleID>` is the uppercase, 16-digit base game ID, shared by the direct loader, Switch 1 settings, saves and mod tools. The hardware-test build uses `nx2-brerun-test` in place of `nx2-brerun`. Each game has one canonical directory; old game-data paths are not used. Back up and migrate older layouts before launching their games.

On a fresh installation, Super Mario Odyssey uses this layout.

```text
SD:/switch/nx2-brerun/contents/0100000000010000/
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

Read the [data migration FAQ](docs/FAQ.en.md#12-how-do-i-update-brerun-and-migrate-existing-data) before moving existing data. Data already using the current per-game directories and numbered slots needs no further conversion. Flat Direct saves are refused; there is no runtime fallback.

Games that use CacheStorage keep it in `contents/<TitleID>/cache/<index>/`, next to `saves/direct/`. The index is written as four hexadecimal digits, for example `cache/0000/`.

## Browse, back up, and delete saved data

Select a game and press **Y** to open **Options**, then choose **Saved data**. The list shows the game's numbered Direct loader and LayeredFS save folders. Press **Y → Direct slot**, choose **Slot 1–9**, and press **A → Use slot** to set the Direct loader slot for this game, including Switch 2 games. The active slot also appears on the library card. Selecting an empty slot starts a separate playthrough; switching slots never copies or deletes saved data. All in-game save cells stay inside the selected BreRun slot. Use up and down to move, **A** to open a folder, and **B** to go back. To delete an entry, select it, press **Y**, and confirm with **A**. Deleting a folder also deletes its contents.

To remove a **whole slot**, highlight its folder under **Saved data** or its number in the Direct slot picker, then press **− (Delete slot)**. In the LayeredFS save settings, press **−** on the **Slot** row. Review the game, mode and slot number. **A** permanently removes the folder and every profile in it. **B** cancels. Other slots, snapshots and backups remain on the card. The numbered positions stay in the picker. Reusing an empty slot starts a new playthrough.

Choose **Y → Advanced → Direct save backups** to copy the selected `saves/direct/slot-N/` contents to a dated folder under `contents/<TitleID>/backups/direct/slot-N/`. The folder name uses UTC. BreRun publishes the backup folder after copying and flushing its files to the SD card.

When a game explicitly requests saved data for another title, a read-only request can open the other title’s selected `saves/direct/slot-N/` folder under the running game’s data root. A write request or a missing save returns the game's usual save-data-not-found result.

Open **Y → Advanced → Delete game image** to remove the selected dump and all matching numbered parts, including parts after a gap. For an unpacked game, the action removes its RomFS data. Choose **Delete all saved data** to clear the active save folders, including Compatibility mode saves and LayeredFS slots. Each action has its own confirmation. Game image deletion leaves saved data and separately stored updates or imports in place.

The default grid shows four cards per row. Move up or down with the D-pad or left stick to scroll, or press **L / R** to skip two rows. BreRun shows its cached games and cover thumbnails while it checks the game directories listed above. The library updates automatically after content changes and when BreRun regains focus. You can keep moving between games while BreRun checks the card. A new refresh supersedes the earlier one and keeps the selected game in view if it is still present.

Choose **X → Show games** to open a collection or filter by platform, favorites or a search. Press **L / R** to change pages. Press **B** in a folder to return to its tile, then **B** for its parent view. **X → Collection** assigns the selected title to a folder in the current view. [All games, Favorites, Switch 1 and Switch 2](docs/library.md#collections-by-view) keep independent folders. In **Show games**, highlight a collection and use **X** to rename it or **Y** to remove the group after confirmation. Multiple copies with the same title ID count once. Games on disconnected drives keep their membership until you remove it. Collection edits leave files, saves, covers and favorites in place.

Press **X** in the library for filters, collections, favorites, card names and cover artwork. Press **Y** here to open **Library settings**. Enable **Remember view** to reopen your last collection, platform or favorites on startup. This option is off by default. Search terms stay in memory only. If the view has no matches, BreRun shows all games. Set **Default layout** to **List** under All games for eight games per page with the selected game’s details on the right. Move with **Up / Down**, page with **Left / Right** or **L / R**, and switch back to **Grid** without losing the selection or filter. Highlight **Theme** and use **Left / Right** to preview Classic, Lagoon, Dusk or High contrast. Press **B** to save. This changes menu and library colors across all views and leaves game artwork untouched. **Menu sounds** starts at **Off**. Choose **Low**, **Medium** or **High** to hear short cues when you move, select or go back. Switch it off and on to retry if the audio output is unavailable. Choose a preferred GameTDB region and Standard, Medium or High quality. **A** or **Left / Right** changes the selection, **X** restores defaults and **B** saves and returns. Region and quality apply to future downloads. BreRun keeps the 1 MiB image limit and tries smaller images and other regions when necessary. **Download missing covers** skips existing covers and works on the current view only. Press **B** to stop. Saved covers remain available offline.

Open **R3 → Global settings** and press **Y** for **BreRun updates**. Choose **Stable release** to check GitHub, or **Preview builds** to check experimental versions. To update offline, put the versioned NRO and `SHA256SUMS` from the same release in `SD:/switch/nx2-brerun/updates/` and select **Install from microSD**. Check the offered version and press **A** to confirm. **B** cancels before installation starts.

Finish any pending donor recovery first. Keep the console on until verification finishes, then close and reopen BreRun. The old NRO stays in the application folder as `nx2-brerun.nro.previous-<version>`. If a power interruption leaves the main NRO missing, keep the backup and copy it back as `nx2-brerun.nro` before reopening BreRun. Keep your data and save folders in place.

Press **−** in the game library to open **Sources**. Choose **Browse SD card files** or **Browse USB files**. Use **Y** in the file browser to toggle the game filter. Press **+** in BreRun to return to the launcher.

## Transfer over the local network

1. In the game library or **Files**, press **ZR** to open **Transfers**.
2. Open the displayed address in a browser on the same network. Enter the four-digit code, select `.nup`, `.nsp`, `.nsz`, or `.xci` files, and press **Send files**. For a previously split archive, select all its numbered parts together. Select one file or queue several files. The browser sends one archive at a time.
3. Press **B** to hide **Transfers** while the receiver runs in BreRun. Press **ZR** to see progress. Games appear in the library after their transfer completes.

To pause and keep the received data, press **X** during a transfer on the console or **Pause** in the browser. To free the space taken by a partial transfer, press **Y**, then **A** on the console, or select the file and use **Cancel transfer** in the browser. Completed uploads stay in `SD:/Games/`.

To resume a paused or interrupted transfer, open **Transfers**, enter the current code in the browser, and select the same file or set of parts. The browser checks the saved position before continuing. Use **R** on the console to move between paused transfers. Press **L** on the transfer screen to stop the receiver. The receiver also stops when you exit BreRun or launch a game. Saved progress remains on the card.

If the card refuses a single file of 4 GiB or more, BreRun splits it into parts of up to 4000 MiB. For example, `Game.nup` becomes `SD:/Games/Game/001`, `002`, and so on. `Game.nsp` becomes `SD:/Games/Game.nsp/Game.nsp.001`, `Game.nsp.002`, and so on. NSZ uses the same layout with its own extension. BreRun scans each resulting set as one archive. To force a different part size, add `split=2000` to `menu.cfg` under the selected data root, for example. Use a value from 1 to 4000 MiB, or use 0 for automatic splitting. Existing entries are protected from replacement.

Automatic splitting happens in BreRun's browser-based **Transfers**. The IZ2S FTP server writes one file per upload. To use an FTP client with FAT32, split large archives on the computer first and upload every part into the same game folder.

## Loader room

Open **Loader room** under **Y → Performance & display**. Use left or right to choose a value from 384 to 3072 MiB. A larger reserve gives the loader more memory and leaves less for the running game.

Open **ExeFS budget** in **Game settings** to set a separate per-game limit for executable modules. **Auto** checks module sizes and temporary memory for Switch 2 Direct. At the default reserve, BreRun can retry preparation once with more room before the game starts. It keeps your selected profile and does not change saved settings. The automatic per-module ceiling is 1024 MiB. The combined budget is Loader room minus 168 MiB. A manual budget starts at 96 MiB. Use left or right to adjust it in 8 MiB steps and **L / R** for 128 MiB steps. When a manual budget needs more space, BreRun raises Loader room to the required minimum. Both settings are applied when you confirm **Save changes**.

In **Game settings**, press **X** to save and go back. **B** offers to save or discard pending edits. Press **B** again to keep editing. **Y** resets the highlighted setting. Saved values take effect at the next launch. BreRun stores them in `contents/<TitleID>/loader.cfg` under the selected data root.

Choose **Reset to defaults** to restore the launch settings shown for the selected game; its selected Direct loader slot is retained. Press **X** to apply the reset.

### Game-reported memory

For direct NUP launches, **Y → Performance & display → Game-reported memory** changes how much memory the game sees. Choose **Auto** or 2048–12288 MiB in steps of 128 MiB. **L / R** moves by 1024 MiB. Physical allocations still depend on the host. On **Auto**, press **X** to toggle **Learn at startup (experimental)**. It starts off. After a repeatable stall before the first frame, the loader can try 8992 or 9600 MiB on a subsequent start. A manual value pauses learning.

## Game language

Select a game and open **Y → Game language**. Use the D-pad or left stick to highlight a language and press **A** to return to the settings list. **Global default** follows the launcher's default and **System** uses the console's language. Direct and compatibility launches apply the selection when the game supports the chosen translation. Switch 1 games launched through LayeredFS use the same language setting. BreRun passes it to the game's Switch 1 SDK when the standard language function can be found. Games can also have their own saved language setting. If the SDK cannot accept the override, the game launches with its usual language and BreRun records the reason in the LayeredFS log. Close the game and reopen BreRun to restore the original executables before opening the donor or switching to another launcher.

## Global settings

Press the right stick in the library to set the default language, initial LayeredFS save slot, prepared-copy replacement prompt and **LayeredFS progress screens** (Compact or Detailed). **External RomFS paths (this session)** can read the original image, update layer and mod directories in place on hosts that support `nx2.ini`. Press **X** to save or **B** to review unsaved changes. BreRun asks for confirmation when you change external paths.

Confirm external paths only if you know the running host supports `nx2.ini`. BreRun binds this choice to the process ID and protocol reported by the ready HEN. It checks again when you save the setting, before publishing external paths, and before handing off the launch. Observing an unavailable host or a different identity clears the choice. If the host changes during preparation, reopen the game and use standard paths or confirm the new host. A known fork on the card is only an installation hint.

The public status reports HEN's process ID, protocol and initialization result, and LayeredFS reports its phase and result. The official 20261201 release and both nx2-20261201 forks share the same protocol header. These fields cannot identify `nx2.ini` support automatically. [Official protocol 13](https://github.com/ouncebrew/kaihen/blob/20261201/libkaihen/include/kaihen/protocol.h) · [Official protocol 14](https://github.com/ouncebrew/kaihen/blob/20261201.1/libkaihen/include/kaihen/protocol.h) · [nx2 fork](https://github.com/Olmectron/kaihen/blob/b1f31b5a5b137275051c458d2bb230d4fda53cb5/libkaihen/include/kaihen/protocol.h) · [nx2 autoloader fork](https://github.com/Olmectron/kaihen/blob/8c9621ff653b16d9394f58cae64082bc7ded8976/libkaihen/include/kaihen/protocol.h)

## Add-on content

**Switch 1.** Open **Y → Updates & DLC** on the original archive and enable a matching update. Direct reads matching NSP add-ons beside the base NSP or XCI. Turn on **Direct loader DLC** and choose the add-ons you want. Without an active update, the switches turn grey and remember your selections. [Update and DLC guide](docs/FAQ.en.md#8-how-do-i-manage-game-updates-and-check-their-version)

**Switch 2.** Direct reads up to 64 bundled add-ons from a NUP, including split files. Later layers override earlier files. Bundled DLC starts enabled. Highlight **Y → Add-on content** and press **A** to switch the group on or off. If BreRun could not read the setting, **A** retries the read first. LayeredFS needs a prepared copy with the DLC and **Service stand-in** enabled.

## In-game overlay

Press **+ and − together** during a supported Direct session. Choose the sidebar or full-screen menu. The menu shortcut starts enabled and the **Performance HUD** starts hidden. Use **R3** for [global overlay settings](docs/performance.md#overlay-controls) or **Y → Performance & display** for a single game. Leave **Native NVN** off for the Switch 2 overlay. Pause first if needed, as the game may continue running.

Open **IPS patches** in the overlay to check the result of the current launch. Changes to patch selection apply on the next launch. [Import and manage Direct patches](docs/direct-mods.md#ips-patches-for-switch-1-and-switch-2-direct)

## Switch 1 Direct rendering

For a compatible game, choose **Y → Performance & display → Direct performance → 3D resolution**. The experimental options reach 2160p internally. The output resolution stays the same. Keep **Game default** for normal play. Higher settings can reduce frame rate or cause glitches.

## Native NVN

Open **Y → Performance & display**, then toggle **Native NVN** to try running with the game's graphics driver calls unmonitored. Press **X** to apply it on the next launch. BreRun stores the choice as `nvnnative=on` or `nvnnative=off` in `loader.cfg`. While enabled, the runtime does not record FPS in the game log.

## Nintendo Switch games on Switch 2

1. **Set up the key file.** BreRun first looks for your console's `prod.keys` in the selected data root. It then checks `SD:/iz2s/modules/nx2-brerun/prod.keys`, `SD:/switch/nx2-brerun/prod.keys`, and `SD:/switch/prod.keys`. One copy is enough for both IZ2S and Homebrew Menu.
2. Put your base dump in any of the library folders listed above or one of their subfolders. `SD:/Games/Switch1/` also works. For a supported multi-game XCI, choose the card for the title you want to play. Native LayeredFS can also prepare 32-bit games with a compatible 32-bit donor and matching address space. The experimental compatibility loader requires a 64-bit game. For FAT32, use the same 7-Zip **File → Split file…** workflow described above. Keep parts together with consecutive suffixes such as `Game.nsz.001`, `Game.nsz.002`, or `Game.nsp.00`, `Game.nsp.01`. BreRun reads the parts as one archive and shows one card.
3. To supply an update, name it `Game.nsz.update.nsz`, `Game.nsp.update.nsp`, or `Game.xci.update.nsp` and place it beside the matching base dump. NSP and NSZ updates can also be mixed: for example, `Game.nsz.update.nsp`. If both update formats exist, BreRun prefers the base archive’s format (NSP for XCI). If the update is split, use the same name followed by `.001`, `.002`, and so on. BreRun checks the title ID and version. An XCI can also supply a matching update from the cartridge image.
4. Select a **Switch 1** game in the library and press **A** to start with its saved settings. Direct reads supported NSP and XCI archives in place. For NSZ, BreRun can reuse a prepared copy or create a standalone NSP on microSD. LayeredFS can prepare ExeFS and RomFS in a `.nxbrerun` folder beside the archive. Press **B** to cancel preparation. Later launches reuse the matching import. Use **Y → Launch settings** for the donor and **Y → Saved data** for slots.

BreRun reads the cover from a Switch 1 archive before import when your console keys are available. Open **Y → Updates & DLC** to see the patch’s display version (for example `1.3.0`), its separate package revision, source, size and whether it is already applied to the current import. The display version comes from the patch’s own NACP; a missing or unreadable version is shown as unavailable, without substituting the base game’s version or guessing from the filename. Update details remain visible when the update is off. Separate updates beside an NSP or NSZ base are **on by default**. Press **A** to toggle a revision or **Y** to use just that revision. Turn all revisions off for the base game. **X** refreshes this list. The choice is saved beside the base as `<base-name>.update.cfg` and applies to its numbered parts too. Switching can require preparation of another import. Existing prepared versions and saved progress stay on microSD, and switching back reuses a matching import. An XCI's update remains automatic; an update already bundled inside an XCI or NUP needs a separate base dump to run without it. The library shows the base game as a single card. The library favors a ready import when it finds duplicate entries for the same title. Use **Files** to select a specific archive.

Copies of the same verified update revision share a switch. In **Updates & DLC**, select **Manage copies** directly below a duplicate and press **A**. With two update files, the review shows which copy will be removed and which will stay. **L / R** switches files. To remove a single update or DLC package, highlight it and press **−**. Check the path and size, then press **A** to delete or **B** to cancel. A split package includes all its numbered parts. Separate NSP and NSZ packages and supported prepared add-ons can be removed. Content bundled inside a game image stays intact.

Highlight **Saved data** in the **Y** menu. For Switch 1 games that support Direct, press **A** for Direct slots and history or **R** for LayeredFS saves. Within `contents/<TitleID>/` under the selected data root, **Direct** uses `saves/direct/slot-N/`, and **LayeredFS** uses `saves/slot-<slot>/`. **Y → Game language** sets the language. **Y → Performance & display** opens the overlay, graphics and memory settings. The experimental compatibility launcher is under **Y → Advanced**, marked with **!** and opened through a confirmation.

### Switch graphics and shader preparation

When the session supplies the legacy `nvdrv` service, the runtime can use the game's native graphics path. Other supported sessions use the OpenGL ES compatibility adapter. BreRun can prepare shaders on the console before starting a game, reuse translations from its cache, or use a matching `shaders.bin`. Put an existing compatible pack beside `romfs.bin` in the import folder. **Preparing shaders** appears when advance preparation is selected. Shaders can also be translated when the game first uses them.

Compatibility varies by game, session, and shader coverage.

## LayeredFS

A donor is an installed game that supplies the process for a LayeredFS launch. The first time you use LayeredFS for a Switch 1 game, pick a compatible installed donor. BreRun saves your selection for later launches. Games with an older automatic preference also prompt for a donor once. If donor preparation fails, the error shows the reason and **A → Choose another donor** returns to the list. You can also change the selection from the library with **Y → Launch settings → Donor**. Civilization VII follows the same compatibility rules as other donors. The Switch 1 donor list filters installed Switch 2 Editions even when HOME lists them under a Switch 1 application ID.

For Switch 1, use **Y → Launch settings** for the donor and **Y → Saved data** for slots. Open **Saved data** to choose a slot, change **Save handling**, or review an import from the direct loader. **Direct to SD card** writes account saves to the slot during play. **Through donor** uses the donor's storage during play and copies progress back to that same SD slot when you reopen BreRun. The installed copy's system-save or separate-slot choice appears only when **Allow its installed copy** is on. A mod profile can bind the regular slot; the screen identifies that binding. Press **X** to save settings. Reopen BreRun after a session to complete restoration.

If files from an earlier game remain in a donor and the launch record is missing, BreRun offers to return the files. Review the suggested game folder, select another available folder, or create a new one. Confirm the destination with **A**. BreRun restores any donor mods set aside by that session. You can press **B** before confirming, or reopen BreRun to resume an interrupted return. Recovery moves game files and leaves saved progress in place.

If preparation fails, the error screen identifies the operation that failed and shows the path to the LayeredFS log when available. For a Switch 1 game, **Choose another donor** opens the installed games list. If the game closes immediately after launch with **Service stand-in** enabled, you can turn it off for that game and retry. This also turns off direct microSD account saves for that launch.

The selected library card shows the configured save route, the profiles already present in the microSD slot and the selected RomFS packs. A bound mod-profile slot takes precedence over the normal game slot. The card identifies a named mod profile only when its saved order and slot uniquely match. For an installed game's own donor it shows the separate self-slot or system save setting. Direct NUPs display their selected Direct loader slot. Account names identify folders already on the card. The console can still prompt for a different account at launch. BreRun refreshes the library automatically when you return to it.

On a LayeredFS preparation or launch error, **R** checks the original file for this attempt. **ZR** opens confirmation for one retry without user mods. **ZL** opens the selected game's save history at the relevant slot. Select a verified snapshot to restore it to a free slot. Closing diagnostics or history returns to the same error. A retry rechecks the donor and save route.

When the selected microSD save route is unavailable, **R** opens the active host and installation report, **L** can reopen the Switch 1 donor picker and **ZL** opens save history. **A** performs a fresh check. **X** still requires an explicit decision to use this donor's system saves for one launch.

On the direct microSD save route, an unreadable donor process record can be tried. BreRun still checks known incompatibilities. Direct account saves use space on the card. On the save-exchange route, a donor with insufficient allocation can be backed up and resized from the confirmation screen.

Press **B** to return to the previous screen. Press **Y** on a LayeredFS launch screen to open the full game options menu, then **B** to return to that screen. Use **Launch settings** to change the launch setup, **Mods** to open the mod selection and **Maintenance** to check files or storage. Press **B** in Maintenance to return to the game options.

### Patch compatibility

For Switch 1 or Switch 2 Direct, open **Y → IPS patches** under **Content**. Choose **Import from SD card** or **Import via FTP**. For FTP, upload to the displayed address with an FTP client and press **B** when complete. Imported files start disabled. Press **A** to select a patch for the next matching launch. See [Direct game mods](docs/direct-mods.md) for IPS, IPS32, IPSwitch and the in-game overlay.

Open **Y → Mods → Y (More) → Code patches**. BreRun compares the Build ID in each IPS or IPS32 filename with the prepared game’s NSO headers. It reads loose ExeFS and packaged ExeFS, and checks NRO files in loose RomFS directories. It lists the game’s `exefs_patches/` together with the shared kaiHEN NSO and NRO patch folders. Select a row for its source, module and overlapping packages. Press **X** to reread the files after a game or mod update. In the details of a matching game-local patch, **X → A** pauses it for future BreRun launches. Its original file stays in the same folder. The same action restores its selection after another check of its contents, Build ID and conflicts. BreRun rechecks an explicitly restored package against the prepared module and the SHA-256 of the staged copy on subsequent launches. A changed file remains paused. Shared kaiHEN folders are available for inspection.

**Package source.** Open a file in **Patch compatibility** and press **Y → Package source** to see its current SHA-256. In this screen **X** rereads the file and its source notes. Place the optional UTF-8 file `patch-sources.tsv` beside `layered.cfg` in the selected game's data folder. Each line contains the 64 hexadecimal digits of the SHA-256, the package name and its recorded source, separated by two literal tabs. A source may be an author, release, URL or local archive name. BreRun displays it as plain text. The same game-specific file supplies notes when inspecting shared packages. See the [code-patch FAQ](docs/FAQ.en.md#7-how-do-i-inspect-and-switch-ips-and-ips32-patches).

Identical rows appear once. Up and Down cycle through distinct records for the same digest. Replacing a file changes its displayed SHA-256 on the next read. An unlisted digest shows an unknown source. An unreadable or malformed list is identified separately. The source list is optional and has a 64 KiB limit, with up to 512 nonblank rows. Names can use up to 96 UTF-8 bytes and sources up to 192. BreRun checks regular package files up to 16 MiB. A matching digest associates the file with a local note.

A shared patch can belong to another installed game. A game-local mismatch identifies a different prepared build when the module headers could all be read. An NRO inside an unopened RomFS image remains unverified. On official kaiHEN loose ExeFS replacements take priority over IPS and ZBIC modules have a patching limitation. Matching a Build ID checks file identity. IPS carries no expected original bytes and cannot attest to the patch author's intent. [kaiHEN patch formats](https://github.com/ouncebrew/kaihen/blob/20261201.1/layeredfs/README.md#what-a-mod-can-replace)

### RomFS mod sets

Under the game's data folder, put each set in its own directory, for example `mods/Translation/romfs/`. Match the game's internal RomFS paths underneath. Open **Y → Mods**, toggle sets with **A** and save on return with **B**. For a full RomFS image, several sets can be active together. Use up and down to select a row. Left and right change pages. Use **L/R** to change a set’s priority and **B** to save and return. When several active sets contain the same path, the last enabled set in the numbered order supplies the file. Press **X** on a set to inspect its files, description and overlapping paths. The screen opens while BreRun checks the card. Press **B** to return during the check or **X** to read the files again after it completes. With all sets off, every pack in `mods/` remains disabled.

BreRun automatically includes `SD:/atmosphere/contents/<Program ID>/romfs/` for the matching game's **Direct and LayeredFS** launches. Use the exact 16-digit ID of the game being launched. Keep the game's internal resource paths inside `romfs/`. No copying into a BreRun folder is needed. Open **Y → Mods**, select **Atmosphère** and press **A** to disable or enable this source for that game. The preference is saved immediately. **X** opens its details. **X** on that details screen refreshes the status and **B** returns. The preference is separate from mod profiles and save slots.

Atmosphere resources are applied first, followed by `contents/<TitleID>/romfs/` in the game data root and then the game's selected BreRun sets, so local resources win when paths overlap. BreRun reads the Atmosphere source without changing it and respects `flags/fsmitm_disable.flag` in that title's directory. A prepared resource image is checked against the current source; editing or disabling the source prevents reuse of an outdated image. This option supports loose **RomFS resources only**. It does not import `romfs.bin`, `exefs/`, `exefs.nsp`, IPS patches, cheats or `manual_html`. Detected unsupported components are noted on the source screen. See the [Atmosphere loader documentation](https://github.com/Atmosphere-NX/Atmosphere/blob/master/docs/components/modules/loader.md) for its separate code replacement and patch formats.

The mod sets, profiles and archive inbox show their loading status while BreRun reads the card. Press **B** to return once the current check finishes.

Open **Y → Mods → Y (More) → Profiles** to manage named profiles. A profile stores the checked sets in priority order. While saving or replacing a profile, use **L/R** to choose **Game setting** or bind it to a numbered save slot. **A** applies a profile immediately. The selected sets and slot binding are saved together. The installed game's separate self-save rule still applies when that route is in use. **ZR** in the profiles screen releases an active binding and saves the current selection. Replacing and deleting a named profile both require confirmation.

For a one-time clean launch, choose **Y → Mods → Y (More) → Launch without mods** and confirm. BreRun skips the selected sets, the ordinary `mods/` folder, automatic Atmosphere resources and the title’s optional BreRun-managed ExeFS patches. The game still uses its usual donor and save routing, including its selected slot. The next regular launch reads the saved mod selection again.

Choose **Y → Mods → Add mods** to open the same browser-based **Transfers** receiver used for ROMs. Open the displayed `http://` address on port 38617 and enter its four-digit code. For mods, the page names the selected game and accepts ZIP and 7z archives into that game's `downloads/`. ROM Transfers continues to accept NUP/NSP/NSZ/XCI into `SD:/Games/`. One receiver runs at a time; changing its destination saves any partial upload before restarting it with a new code. The mod screen's **A → Choose mods** and **B** stop the receiver and return to the mod list (or the installed game's HOME pack list). Interrupted transfers can be resumed with the same file; existing archives are preserved, so use a new name for a replacement archive. **Y** from **More → Mod archives** opens the same Transfers screen. The console and web page both show the queue (up to 64 files per batch), progress, speed and estimated time remaining. Use **Up/Down** to page through the console queue. Speed measures received data; the estimate excludes completed bytes when resuming. The destination folder is shown at the top. Each completed upload is checked and installed automatically, before the web page reports success. Both queues show **Installing** and **Installed**, and a rejected archive is reported as a failure. The web queue continues past an invalid archive so later files can still install. No FTP client is needed for this workflow. Send the original author ZIP or 7z without repacking it. BreRun recognizes `romfs/`, `<TitleID>/romfs/`, `contents/<TitleID>/romfs/`, `atmosphere/contents/<TitleID>/romfs/` and the older `atmosphere/titles/<TitleID>/romfs/`, including one outer download folder. A scoped archive must match the selected game exactly; archives containing several games or alternative RomFS roots are rejected. Small author README, LICENSE and CREDITS documents remain inside the original archive. An optional small `about.txt` beside `romfs/` becomes the pack description. Archives copied with an external FTP client are processed automatically when you open Mods. Successful imports are recorded so reopening Mods, or deleting an installed pack, does not reinstall an unchanged archive. Original archives remain in `downloads/`. A fresh browser upload can reinstall a deleted pack. Previously imported packs from older builds are recognized by checking their owned resource tree and CRCs; their files and selections stay unchanged. Edited or unowned packs are preserved. Existing packs are never replaced automatically; use **More → Mod archives** for explicit replacement, retry or archive deletion. BreRun checks FAT filename collisions, unsupported code and patch formats, CRCs and available space. It stages files before publishing them. An interrupted replacement restores the previous imported pack or finishes cleaning up a completed install. Packs installed by hand are preserved. Available SD space and the filesystem's file-size limit determine what can be stored; ZIP and 7z archives remain single files (FAT32: less than 4 GiB). ZIP64 is supported. The catalog remains bounded to 4,096 entries. The inbox accepts stored and Deflate ZIP/ZIP64 files and unencrypted 7z archives, including solid LZMA/LZMA2, Copy, Deflate, BZip2 and PPMd streams. 7z resources are streamed through libarchive and verified before publication; solid archives do not need a full unpacked copy in RAM. Password-protected archives, numbered 7z volumes, self-extracting executables and RAR are not accepted. The automatic path reuses its checked catalog instead of scanning the same solid archive three times. New packs start disabled; choose which to enable in Mods. Automatic installation does not change saved mod selections, profiles, saves or HOME resources. Stopping the receiver during extraction cancels and cleans its staged import; the complete archive is retained for the next Mods visit. To remove a local pack, select its row, open **Y → More → Delete selected mod**, review the name, path and size, then confirm with **A**. The active selection is disabled first; saved profiles are retained and may show the removed pack as missing. Packs currently applied to HOME must be removed from HOME before deleting their local source. In the archive inbox, **X → Delete archive** removes only the selected archive. Deletion stages the selected item separately and finishes an interrupted cleanup when the mod library is reopened; saves and Atmosphère folders are outside that operation.

From the library, press the **right stick → Installed game mods** to browse the console's application records, including games absent from the BreRun library. Choose a title, then a current base or update revision for the intended Program ID. The list shows numeric installed content revisions and the Program ID last reported by LayeredFS. That status identifies the program, while the console’s installed-content records supply the revision. Other installed revisions remain visible for reference. Press **X** to refresh after an update or a cartridge change.

Place unpacked packs under the displayed game's `mods/<name>/romfs/` folder, or copy an original author ZIP or 7z to `downloads/` and open Mods for automatic installation. Press **A** on a pack to review installation or removal. Open that edition from HOME once and close it so its Program ID can be confirmed. BreRun checks the current installed revision again before applying the change. Missing metadata, a different HOME program or a conflicting manually installed file are reported in the menu.

To use a translation or texture pack when launching the installed game directly from HOME, first launch that edition from HOME once and close it. Open the corresponding game's mod sets in BreRun and choose **More → Apply to HOME game** (or press the **left stick** on the pack). Confirm the Program ID found in kaiHEN’s status and the number of files. The application must also have an installed system record. BreRun keeps a SHA-256 manifest of the resources it adds and refuses a conflicting or edited file. Disjoint files from other mods can share the same folders. Open the same action to remove a pack. Reopen this action after an interrupted change so BreRun can finish recovery before using the modded game again.



### Prepared files and recovery reports

With a single imported `romfs.bin`, BreRun prepares a small ExeFS copy and temporarily moves RomFS to the donor. When you reopen BreRun after closing the game, it returns RomFS to the import and restores the staged donor files. Use the same BreRun build to restore the donor before switching to an older build.

When an import has sibling files named `romfs.bin.00`, `romfs.bin.01`, and so on, BreRun needs space to prepare the LayeredFS image. For images of 4 GiB or more it tries a regular file, then the Switch filesystem's concatenation format. If the card cannot create either, BreRun writes `romfs.bin/00`, `romfs.bin/01`, and so on, in parts of up to 4000 MiB. A matching import that already has this part directory can be reused directly. Keep all parts together in order. kaiHEN 20261201 supports up to 64 parts in this layout. Before preparing another Switch game, BreRun shows the selected donor and the previous eligible prepared copy. **Keep both copies** is selected by default. Choose **Replace previous copy** only to reclaim an eligible earlier copy. Replacement checks the previous kit against the matching original import across the eight library folders. A missing import, changed files, an active recovery session or a protected copy prevents removal. BreRun prepares, verifies and commits the new copy before removing the previous one. If both copies do not fit, the screen shows the shortfall in bytes. To reclaim the old copy separately, open its **Y → Advanced → SD card storage**, press **R** and confirm with **A**. Turn on **Keep prepared copy** under **Y → Launch settings** and press **X** to protect that title's prepared files. Each preparation step shows the additional space needed and the free space on the microSD before copying. The Switch 1 cards show **Ready**, **Prepare files**, or **Import needed**. Once copying has started, the preparation screen estimates the time remaining as progress is measured.

Open **Y → Advanced → SD card storage** on a game to see its source, import, prepared files, mod sets, save slots, snapshots, exports, game cache and free space. When you select a prepared folder directly, its size appears once under **Selected game files**. **Prepared copies** includes the other versions of the same game. **Game cache** measures the files under this game’s `cache/` folder separately from save slots. For a Switch 1 archive with a matching import, **Y** checks the prepared copy in the background. **R** reviews the copy before freeing its space. BreRun checks the files against the import and records their hashes. A protected copy or an open recovery session needs attention before removal.

If the console loses power, reopen the same storage page. Use **R** to resume checked cleanup or **ZL** to return a parked copy that still contains every original file. Once files have been removed, finish cleanup and open the game to prepare a fresh copy from its import. The two installation layouts share this recovery state.

Keep the original NSZ, NSP, or XCI for the Switch 1 library entry. BreRun uses it to locate the matching import. The archive and its extracted import both occupy space. Their sizes can differ, especially for compressed NSZ files. Saved data and imports are stored outside the LayeredFS cache.

If preparing the LayeredFS copy of an imported Switch 1 game is interrupted, reopen that game. **Keep files and retry** preserves a matching unfinished copy next to the prepared game and starts again from the imported files. The preserved folder still occupies space on microSD.

Open **Y → Advanced → Diagnostics → Last LayeredFS launch** for the selected game. The report records its preparation folder, the requested RomFS sets in priority order, the matching profile when identifiable, the donor and the applicable account-save slot. It distinguishes a one-time clean launch and a preparation failure from a submitted launch request. The report captures preferences before preparation and reads no save contents or keys. Large selections show how many additional sets were omitted. When you reopen this report, BreRun checks the last host event against the original process and counter baseline. It excludes the current menu process and marks the result unconfirmed if another launch intervened or HEN restarted. After you close the game and reopen BreRun, the same report shows whether BreRun returned the donor files, undid a failed preparation, stopped at a specific recovery step, or finished with a save warning. The result belongs to that launch and its original data folder. If the matching record is unavailable, the report leaves recovery unconfirmed. Press **X** to export the report exactly as displayed.

If automatic snapshot cleanup stops partway through, **Save history** may flag a folder starting with `.retired-` under the slot’s backup directory. Keep that folder and the visible snapshots together when backing up the card. The folder may contain only part of a snapshot, so BreRun excludes it from restore actions.

After you close a direct microSD game and reopen BreRun, successful donor recovery automatically copies that session’s slot into **Save history**. BreRun rechecks the matching launch report, slot and recovery record before copying. A verified copy becomes visible in history, and the launcher continues without a confirmation or success dialog. An empty slot needs no copy. If copying fails, the error remains available with **A** to retry or **B** to return. A retry reuses the same generation; an already published snapshot is not copied again. Auto-sleep is held off while copying. You can also open the game’s **Last LayeredFS launch** report and press **Y** to request a copy manually. The snapshot contains the profile files currently in that slot; it does not establish whether the game launched successfully.

Use **Y → Advanced → Diagnostics** to check a Switch 1 archive and view or export its logs. **LayeredFS preparation and launch** tracks import, preparation, save resizing, and the launch request, including the last completed step. `layered-status.txt` under the selected data root reports session support. The game's `layered-log.txt` records the selected donor, save allocation, and launch request. Compatibility depends on the game and the donor, whose original system permissions still apply. With **Whole RomFS** enabled, official kaiHEN 20261201 supports replacing the donor’s complete RomFS using the `romfs.replace` marker. On a host that ignores replacement markers, `romfs.bin` overlays the donor’s files. The separate **External RomFS paths (this session)** option requires a compatible kaiHEN fork that reads `nx2.ini`. [kaiHEN LayeredFS documentation](https://github.com/ouncebrew/kaihen/blob/20261201/layeredfs/README.md#what-a-mod-can-replace)

For games with many loose translations or textures, open **Y → Mods → Y (More) → Prepare full image** and choose **Save and prepare**. BreRun builds a separate full image from the prepared base, optional `romfs.layer.bin`, game-local `romfs/`, enabled Atmosphere resources and selected sets in their saved order. **B** cancels preparation. Allow room for the new copy alongside the source and any previous cache. Large images are split into consecutive FAT32 parts.

Enable **Whole RomFS** to use the verified image. On an active protocol 14 LayeredFS host, BreRun temporarily moves the separate cache into the standard title folder as `romfs.bin` with `romfs.replace`. A directory of FAT32 parts moves as a unit. The rename needs no second copy of the image. Keep space for filesystem metadata and reopen BreRun after closing the game to return the cache and restore the donor. A compatible session with confirmed **External RomFS paths** can read the cache in place. BreRun rechecks SHA-256 for the input images, loose files and result. This reads the images again at launch. A changed input, damaged cache or clean launch uses the ordinary resource path. The per-game data folder stores the copy in `.brerun-resource-cache-v1/`; after closing the game and returning to BreRun, that cache directory can be removed to reclaim its space.

### Account saves on microSD

Slot history opens at the slot selected by your current mod profile, if it has a binding. Choosing **Use this slot on next launch** updates that binding without changing the saved preset or mod order. With no binding, the action updates the game's ordinary LayeredFS slot.

If power is lost while restoring a snapshot, reopen BreRun and retry the same snapshot in the same slot. A complete staged copy is verified again and published without copying its files a second time. An incomplete attempt can leave a hidden `.restore-…` folder inside the game directory, beside `saves/`. History asks you to retry only when it has verified the staged copy and found the destination free. Otherwise, the restore message shows the folder name and slot to inspect. To reclaim that space, shut down the Switch and open the microSD on a computer. Show hidden folders and check the slot in `BreRun-restore.txt` before removing the temporary folder. Keep your save slots and `backups/` folders.

If History reports **Card write unconfirmed**, it shows the restored slot after verifying the copy and publishing its folder. Keep the source snapshot and check the restored slot after reopening BreRun before using it.

An export from slot history includes `BreRun-files.tsv`. It lists every exported profile directory and file with its relative path and file size. BreRun checks the directory counts, reads each file back by name, and publishes the export only when the file list and contents match.

For a Switch 1 game the usual path is `contents/<TitleID>/saves/slot-<slot>/<profile-UID>/` under the selected data root. The UID is the Switch user's 32-digit hexadecimal ID. Two games sharing a donor keep separate directories. Snapshots are kept in `backups/slot-<slot>/`. Old aliases are not read.

The NRO embeds the exact verified upstream `standin.nso`; it is copied from read-only program data into the checked session buffer and verified again before use. The module runs in the game and writes account saves to the selected slot during play. It writes no BreRun diagnostic log during gameplay.

**Service stand-in** defaults to On for 64-bit Switch 1 games and native Switch 2 titles launched through LayeredFS, including Switch 2 Editions with a Switch 2 title ID. Existing manual choices are preserved. The module is unavailable for 32-bit games. Turning it off disables direct SD account saves for that launch. The console and game handle user selection at launch. A save slot does not select a user. Direct loader slots are separate.

A game running over a different donor uses the selected microSD slot for account saves when both options and the module are available. Other save requests can reach the donor's system saves. If the requested SD route becomes unavailable, BreRun shows the reason. Press **A** to recheck, **Y** to change settings, or **X** to allow the displayed donor's system-save swap for this launch. With direct saves switched off, the existing donor swap and recovery apply. Over the game's own installed copy, its system-save or self-slot setting applies. The direct NUP loader uses its own save path.

Before a direct SD launch, BreRun backs up the slot's profile directories under `backups/slot-<slot>/` and verifies the copy. A power cut during an in-game write can leave a partial save on microSD. The backup contains the state from before the game started.

If **Donor recovery** shows an external record, close the game and reopen the launcher you last used with the donor. Several launchers share that location. If two records are present, keep the donor closed and check both launchers before starting another game. Keep both records and your save backups intact.

After a direct SD session, reopen BreRun to restore the staged files. BreRun compares the donor's save directories and file hashes with the pre-launch record. `SAME` in `SD:/switch/nx2-brerun/layered-restore.txt` means the logical donor files matched at both checks. To check the game's progress, make a recognizable save and load it with the same profile and slot. The repository includes the full procedure in [CONSOLE_TEST.txt](CONSOLE_TEST.txt).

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
- For the full release with Switch support, also extract [the v0.2.6 runtime sources](https://github.com/Olmectron/nx2-flow/releases/tag/v0.2.6). Point `NXBR_CLASSIC_SOURCE` to the directory containing `loader/runtime/`.
- Prepare the NX BreRun `0.1.92-r129` source snapshot and the devkitA64 Maxwell compiler archive built with the r126 toolchain inputs. The full build also uses the Switch portlibs for LZ4 and zlib and the libounce hardware video API.
- Extract [Zstandard v1.5.7](https://github.com/meta/zstd/releases/tag/v1.5.7). Set `ZSTD_SRC` to its source directory.
- Put [`stb_image.h` v2.30](https://github.com/nothings/stb/blob/master/stb_image.h) in a directory of your choice and set `IZ2S_STB_INCLUDE` to that directory.

From the repository root, substitute your paths and run the following commands.

```bash
export DEVKITPRO=/opt/devkitpro
export NX2_RELINK_SOURCE=/path/to/nx2-relink-0.1.12
export NXBR_CLASSIC_SOURCE=/path/to/classic-runtime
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

Use a clean output directory. `./build.sh --release` writes a versioned NRO and ZIP into `dist/`. The version comes from `build.sh`. Pass a directory as the next argument to change the destination. `./build.sh --test-nro /path/to/output` builds the isolated test NRO. The default build also produces only a versioned NRO.

The build checks the unchanged upstream save module, embeds it and prepares the external `licenses/` directory, generates the font atlas and converts `assets/icon.png` into the NRO icons. It verifies all embedded resources in the finished read-only segment. No dumps, keys or firmware files are needed. Leave `IZ_SWITCH1_SOURCE` unset to build the NX2-only variant. The older two-layout ZIP/IZA tools are not used by this release build.

## Credits and notices

- **Game launching and storage.** [nx2-relink](https://github.com/Olmectron/nx2-relink) provides the direct runtime. [nx2-flow](https://github.com/Olmectron/nx2-flow) contributed the archive reader, split-file naming, add-on handling, diagnostics, save fixes, indexed SD cache and parts of the Switch 1 Direct runtime. [nx2-layered](https://github.com/Olmectron/nx2-layered) supplies shared LayeredFS and donor helpers. Thanks to [Olmectron](https://github.com/Olmectron), ptichalouf, cosminneamtiu and hellmew for their work on these features.
- **Switch 1 imports and saves.** NX BreRun provides the importer, including archive-reading code from [SeedSwap](https://github.com/Hinoaaaaaf212/SeedSwap). The bundled SD save module comes from [Olmectron's kaiHEN fork](https://github.com/Olmectron/kaihen/tree/b1f31b5a5b137275051c458d2bb230d4fda53cb5/standin).
- **USB and FTP.** The USB reader uses [FatFs](licenses/common/FatFs.txt) by ChaN. The FTP server builds on [ftpsrv](https://github.com/TotalJustice/ftpsrv) by TotalJustice.
- **Console libraries and tools.** [ounce-devkit](https://github.com/ouncebrew/ounce-devkit) and [devkitPro](https://devkitpro.org/) provide the build environment. The devkitA64 toolchain supplies the GCC and Newlib runtimes. The console SDK includes libounce, libnx, a notice for mimalloc, and the OunceVK graphics stack with Mesa.
- **Packaging and artwork.** [IZ2S Platform](https://github.com/byizmysh/IZ2S-Platform) provides the original packaging and validation tools. Pillow generates the launcher icon and font atlas at build time. The menu icons come from [Lucide](https://github.com/lucide-icons/lucide) and its contributors.
- **Game data, archives and fonts.** Zstandard, LZ4 and zlib handle compressed data. BreRun uses minizip for ZIP files and [libarchive](https://github.com/libarchive/libarchive) for 7z files. stb_image decodes covers. Noto Sans and Noto Sans CJK supply the menu glyphs.
- **Shaders.** The [Maxwell shader compiler](https://github.com/DCNick3/shader-compiler-rs) uses sirit, SPIRV-Headers, Boost, range-v3 and fmt. The full build also uses [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross).

See the [component inventory](THIRD_PARTY_NOTICES.md) and [third-party license texts](THIRD_PARTY_LICENSES.txt) for individual credits and terms.

## License

The original NX2 BreRun code is licensed under the [GNU General Public License, version 2 only](LICENSE) (`GPL-2.0-only`). Third-party code, libraries and fonts retain their respective licenses.
