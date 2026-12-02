# NX2 BreRun

<img src="assets/icon.png" width="176" alt="NX2 BreRun app icon">

Homebrew launcher for running Nintendo Switch 2 game backups in NUP format and Nintendo Switch game backups in NSZ, NSP, and XCI formats.

## Install on Switch 2

Download the microSD ZIP from [NX2 BreRun releases](https://github.com/byizmysh/nx2-brerun/releases). It contains a launcher and its matching save module for each installation below.

Native Switch 1 launches require an active LayeredFS session. Before updating after a LayeredFS launch, close the game and reopen your current copy of BreRun once to restore the donor. Keep your games, imports and save folders when copying the update.

### IZ2S Launcher

Requires [**IZ2S 0.5**](https://github.com/byizmysh/IZ2S-Platform/releases) or later.

1. Copy the ZIP's `iz2s/` folder to the root of the microSD. This places `launcher.nro`, `nx2-brerun.nro` and `standin.nso` together in `SD:/iz2s/modules/nx2-brerun/`.
2. Open **NX2 BreRun** in the IZ2S app library. Refresh or reopen the library if the entry is missing.

### kaiHEN and Homebrew Menu

Requires [**kaiHEN 20261201.1**](https://github.com/ouncebrew/kaihen/releases) or later.

1. Copy the ZIP's `switch/` folder to the root of the microSD. This places `nx2-brerun.nro` and `standin.nso` together in `SD:/switch/nx2-brerun/`.
2. Open `SD:/switch/nx2-brerun/nx2-brerun.nro` in Homebrew Menu.

**Using both launchers on one card.** Copy both folders from the same ZIP. A valid `SD:/iz2s/iz2sciv-sd-manifest.json` selects `SD:/iz2s/modules/nx2-brerun/` as the default data folder from either menu. Without that marker, the default is `SD:/switch/nx2-brerun/`. BreRun also checks both locations for existing game saves.

## Add games

### Switch 2 NUP and unpacked games

Press **A** on a **NUP** card or open the original archive in **Files**. BreRun uses the direct loader to read single-file and split NUPs from the microSD card.

- In both Homebrew Menu and IZ2S, the library scans `SD:/Games/`, `SD:/nx2-relink/`, `SD:/iz2s/modules/nx2-brerun/`, `SD:/nx2-flow/games/`, `SD:/nx2-brerun/games/`, `SD:/nx2/`, `SD:/switch/nx2-brerun/`, and `SD:/switch/nx2-relink/`, including subfolders. You can share one NUP collection with nx2-flow in `SD:/nx2-flow/games/`. Keep consecutive parts of a split dump together and use the same naming pattern for every part. Supported examples include `game.nup.001`, `game.nup.aa`, `game.nup.part1`, `game.part1.nup`, `game.001.nup`, `game.nu0`, and `00`, `01` in a game folder.
- When the archive header is readable and data is missing, the library marks the entry **Incomplete NUP** and shows a message to check the transfer and split parts.
- A game folder can contain `romfs.bin` or `romfs.bin.00`, `romfs.bin.01`, and the remaining consecutive parts. To launch it, the same folder needs the original executable modules and `main.npdm` inside `exefs/`.
- The scanner finds NUPs by their headers and skips `.nro` files. It loads available artwork from NUP, NSZ, NSP, and XCI metadata before import and can use installed artwork for the same Title ID. Use a sibling `game.nup.jpg` or `game.nup.png` for a NUP without artwork. For an unpacked game folder, use `cover.jpg`, `cover.png`, `icon.jpg`, or `icon.png` and optionally `title.txt` for the display name.
- The library shows the Title ID and display version from NUP metadata. It can read titles from both legacy and compressed NACP records. If the dump provides only a numeric package version, the library shows that number as a NUP version. The game receives the display version when one is present. An update-only NUP uses the base game's save folder, and a dump with missing package IDs can get its ID from `main.npdm`.
- For both NUPs and unpacked games, NX2 BreRun creates `nup-<title-id>/` in the selected data folder. Logs are in that directory and saved data is in its `save/` subdirectory.
- If a game fails during launch preparation, BreRun shows the failing step and any available details. ExeFS errors include the affected module, the applied limits, and the memory needed for the failing check. These reports are appended to `launch-errors.log` in the selected data folder. For crashes after the runtime starts, check the game's `nup-<title-id>/log.txt` and `crash.txt` when present.
- Open **Y → Options → Diagnostics** to check an image and read its game log or crash report on the console. The image check covers the NUP index and total size, or the RomFS layout and ExeFS headers for a loose game. The **Launch errors for all games** view reads the shared log, and the Diagnostics screen also shows information about the current homebrew session.

| Default data location | Saved data |
| --- | --- |
| Card without the IZ2S marker | `SD:/switch/nx2-brerun/nup-<title-id>/save/` |
| Card with the IZ2S marker | `SD:/iz2s/modules/nx2-brerun/nup-<title-id>/save/` |

To carry over a previous save, copy its `save/` folder into the matching `nup-<title-id>/` directory in the selected data folder.

Games that use CacheStorage keep it in `nup-<title-id>/cache/<index>/`, next to `save/`. The index is written as four hexadecimal digits, for example `cache/0000/`.

### Switch 1 NSZ, NSP, and XCI

BreRun launches compatible 64-bit Switch 1 games through LayeredFS. **Y → Compatibility mode (experimental)** opens the alternative Switch 1 loader.

1. Place your console's `prod.keys` beside the `nx2-brerun.nro` you launch. BreRun also checks both standard installation folders above and `SD:/switch/prod.keys`. One copy is enough for Homebrew Menu and IZ2S.
2. Put the base dump in `SD:/Games/Switch1/`. Name an adjacent update `Game.nsz.update.nsz`, `Game.nsp.update.nsp`, or `Game.xci.update.nsp` to match the base filename. On FAT32, use the 7-Zip method below to split the base or update and keep the original filename followed by `.001`, `.002`, and so on. The library shows one card for the base game. **Y → Game settings → Updates & add-ons** shows the attached update.
3. Open BreRun or press **X** to refresh, then press **A** on the Switch 1 card. Choose an installed Switch 1 game as the donor on the first launch. BreRun prepares the game's files in a `.nxbrerun` folder beside the archive and reuses the matching import and donor on later launches. To change the donor, use **Y → LayeredFS settings → Donor** and save with **X**.

On a supported 64-bit LayeredFS launch, the save module writes account saves to the selected microSD slot during play. Reopen BreRun after closing the game to restore the donor. If the launch uses donor save exchange, BreRun also checks the donor's save and journal space. When more space is needed, the warning lets you choose another donor or back up its saves and enlarge the allocation.

For a new Switch 1 LayeredFS game, the data folder is normally `nsz-<title-id>-layeredfs/`. BreRun can reuse an existing `nsz-<title-id>/` folder with saved progress.

Compatibility mode uses `save/`, and LayeredFS uses `save-lfs-<slot>/`. Both appear in **Y → Saved data**. On FAT32, LayeredFS can use the Switch filesystem's concatenation format for a `romfs.bin` of 4 GiB or more when the session supports it.

### Split a large NUP for a FAT32 microSD card

Set the split size to **4000 MiB** (4,194,304,000 bytes) so each part fits below the FAT32 limit of 4 GiB. [FAT32 file size limits](https://learn.microsoft.com/en-us/windows/win32/fileio/filesystem-functionality-comparison#limits)

1. Open **7-Zip File Manager** (`7zFM.exe`), browse to the original `.nup` file, and select it.
2. Choose **File → Split file…**, pick an output folder, and enter `4194304000` in **Split to volumes, bytes**. This produces raw segments such as `Game.nup.001` and `Game.nup.002`. [7-Zip split-file example](https://www.7-zip.org/recover.html)
3. Copy every part into the same folder, for example `SD:/Games/Game/`. Keep the full filenames, including the consecutive number suffixes.
4. Open BreRun or press **X** in the library to rescan. BreRun displays the parts as one game and reads them directly.

WinRAR's volume option creates an archive. If the original NUP is inside a multi-volume RAR, extract it on your computer starting with `.part1.rar`, then split the extracted `.nup` with the steps above. [WinRAR volume extraction](https://www.rarlab.com/rar_file.htm)

## Browse, back up, and delete saved data

Select a game and press **Y** to open **Options**, then choose **Saved data**. The list shows the files and folders inside that game's `save/` directory. Use up and down to move, **A** to open a folder, and **B** to go back. To delete an entry, select it, press **Y**, and confirm with **A**. Deleting a folder also deletes its contents.

Choose **Back up saved data** in **Y → Options** to copy the game's `save/` contents to a dated folder under `nup-<title-id>/backups/` in its data folder. The folder name uses UTC. BreRun publishes the backup folder after copying and flushing its files to the SD card.

When a game explicitly requests saved data for another title, a read-only request can open that title's existing `save/` folder in the same data location. A write request or a missing save returns the game's usual save-data-not-found result.

In **Y → Options**, choose **Delete game image** to remove the selected NUP, its detected parts, or the RomFS image for an unpacked game. Choose **Delete saved data** to clear the selected game's `save/` directory. Press **A** on the confirmation screen to apply the selected action.

The library shows four cards per row. Move up or down with the D-pad or left stick to scroll, or press **L / R** to skip two rows. BreRun shows its cached games and cover thumbnails while it checks the game directories listed above. Press **X** to refresh.

Press **−** in the game library to open **Files**. The file browser uses a list. Use **Y** there to toggle the game filter. Press **+** in BreRun to return to the launcher.

## Transfer over the local network

1. In the game library or **Files**, press **ZR** to open **Transfers**.
2. Open the displayed address in a browser on the same network. Enter the code, select your `.nup`, `.nsp` or `.nsz` game files, and press **Send files**. For a split NSP or NSZ, select all consecutive parts together. The browser sends them in order.
3. Press **B** to hide **Transfers** while the receiver runs in BreRun. Press **ZR** to see progress. Games appear in the library after their transfer completes.

To pause and keep the received data, press **X** during a transfer on the console or **Pause** in the browser. To free the space taken by a partial transfer, press **Y**, then **A** on the console, or select the file and use **Cancel transfer** in the browser. Completed uploads stay in `SD:/Games/`.

To resume a paused or interrupted transfer, open **Transfers**, enter the current code in the browser, and select the same file. The browser checks the saved position before continuing. Press **L** on the transfer screen to stop the receiver. The receiver also stops when you exit BreRun or launch a game. Saved progress remains on the card.

If the card refuses a single file of 4 GiB or more, BreRun splits it into parts of up to 4000 MiB. For example, `Game.nup` becomes `SD:/Games/Game/001`, `002`, and so on. BreRun scans the parts as one game and reads them directly at launch. To force a different part size, add `split=2000` to `menu.cfg` in the selected data folder, for example. Use a value from 1 to 4000 MiB, or use 0 for automatic splitting. Existing entries are protected from replacement.

Automatic splitting happens in BreRun's browser-based **Transfer**. The IZ2S FTP server writes one file per upload. To use an FTP client with FAT32, split large NUPs on the computer first and upload every part into the same game folder.

## Install RomFS mods

BreRun 0.9.0 supports translation packs, textures and other replacement files for games launched through LayeredFS.

1. Highlight the game and open **Y → LayeredFS settings → RomFS mod sets**. When the list is empty, the screen shows the game's data folder on your microSD.
2. Unpack each mod into its own `modsets/<set name>/romfs/` folder there. Keep the game's internal paths. For example, a translation that replaces `ui/menu.bin` goes in `modsets/10-Translation/romfs/ui/menu.bin`. Copy the extracted folders with a card reader or IZ2S FTP. The **Transfers** screen accepts game archives.
3. Reopen **RomFS mod sets**. Press **A** to toggle each set, press **X** to save, then launch the game through LayeredFS.

With a full RomFS image, you can enable several sets together. If two sets replace the same file, the folder that sorts last alphabetically supplies it. For example, `20-Textures` takes priority over `10-Translation`. Turning every set off restores the game's ordinary `mods/` folder as the source for replacements. With an unpacked `romfs/` directory, selected sets require a session that supports external RomFS paths.

## Loader room

Select a game and open **Y → Options → Game settings → Loader room**. Use left or right to choose a value from 384 to 2048 MiB. A larger reserve gives the loader more memory and leaves less for the running game.

Open **ExeFS budget** in **Game settings** to set a separate per-game limit for executable modules. **Auto** keeps the original 96 MiB limit per module, with a combined budget of Loader room minus 168 MiB. A manual budget starts at 96 MiB. Use left or right to adjust it in 8 MiB steps and **L / R** for 128 MiB steps. When a manual budget needs more space, BreRun raises Loader room to the required minimum. Both settings are applied when you confirm **Save changes**.

Press **B** to go back one screen. When leaving **Game settings** with pending changes, choose **Save changes** or **Discard changes**. Saved values take effect at the next launch. BreRun stores them in `nup-<title-id>/loader.cfg` in the selected data folder.

Choose **Reset to defaults** to restore all settings for the selected game. Press **B**, then choose **Save changes** to apply the reset.

## Game language

Open **Language** in **Game settings**. Use the D-pad or left stick to highlight one of the 18 Switch 2 languages and press **A** to return to the settings list. **System** uses the console's current language, and **Global default** follows the launcher default. Press the right stick in the library to open **Global settings**. Switch 1 LayeredFS launches apply the chosen language when the game's SDK supports the override. The game must include the chosen translation.

## Add-on content

BreRun reads up to 64 add-ons bundled in the same NUP as the game. When an add-on has multiple layers, later versions override earlier files. The game and its add-ons are read directly from the archive, including split NUPs.

Add-on content is enabled by default. Select the game and open **Y → Game settings → Add-on content**. Press **A** to toggle it, then press **B** and choose **Save changes**. BreRun saves the choice as `dlc=on` or `dlc=off` in the game's `loader.cfg`.

## Native NVN

Select a game, open **Y → Game settings**, and toggle **Native NVN** to try running with the game's graphics driver calls unmonitored. Press **B** and choose **Save changes** to apply it on the next launch. BreRun stores the choice as `nvnnative=on` or `nvnnative=off` in `loader.cfg`. While enabled, the runtime does not record FPS in the game log.

## Build from source on Linux

The commands below build the Switch 2-only variant. The combined build with Switch 1 support is available from [NX2 BreRun releases](https://github.com/byizmysh/nx2-brerun/releases).

Install Bash, Python 3 with Pillow, GNU Make, and the [devkitPro toolchain with ounce-devkit](https://github.com/ouncebrew/ounce-devkit). The SDK directory must contain devkitA64, libounce, the Switch 2 EGL/GLES libraries, and the `nacptool` and `elf2nro` tools. Install Noto Sans Regular, Noto Sans Bold, and Noto Sans CJK Bold. The default font paths match Arch Linux. Use `IZ2S_REGULAR_FONT`, `IZ2S_UI_FONT`, and `IZ2S_CJK_FONT` for other paths.

Prepare the following sources on your build machine.

- The runtime adapter expects the 0.1.12 source layout. Set `NX2_RELINK_SOURCE` to the extracted directory containing `runtime/`. [nx2-relink releases](https://github.com/Olmectron/nx2-relink/releases)
- Set `ZSTD_SRC` to the extracted Zstandard source directory. [Zstandard releases](https://github.com/facebook/zstd/releases)
- Put [`stb_image.h`](https://github.com/nothings/stb/blob/master/stb_image.h) in a directory of your choice and set `IZ2S_STB_INCLUDE` to that directory.

From the repository root, substitute your paths and run the following commands.

```bash
export DEVKITPRO=/opt/devkitpro
export NX2_RELINK_SOURCE=/path/to/nx2-relink
export IZ2S_STB_INCLUDE=/path/to/stb-headers
export IZ2S_PYTHON=python3
ZSTD_SRC=/path/to/zstd
toolchain="$DEVKITPRO/devkitA64/bin/aarch64-none-elf"

make -C "$ZSTD_SRC/lib" libzstd.a \
  CC="$toolchain-gcc" AR="$toolchain-ar" \
  CFLAGS="-O2 -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE" \
  ZSTD_LIB_COMPRESSION=0 ZSTD_NO_ASM=1 ZSTD_LEGACY_SUPPORT=0

export IZ2S_ZSTD_INCLUDE="$ZSTD_SRC/lib"
export IZ2S_ZSTD_LIB="$ZSTD_SRC/lib/libzstd.a"
./build.sh --release
```

Use a clean output directory. The release build writes a versioned NRO and ZIP into `dist/`. Pass a directory as the next argument to change the destination. The build generates the font atlas and converts the high-resolution PNG in `assets/icon.png` to a 256 × 256 JPEG for the NRO. It uses no dumps, keys, or firmware files.

## Credits and notices

- **Game launching and storage.** [nx2-relink](https://github.com/Olmectron/nx2-relink) provides the direct runtime. [nx2-flow](https://github.com/Olmectron/nx2-flow) contributed the archive reader, split-file naming, add-on handling, diagnostics, save fixes and indexed SD cache. [nx2-layered](https://github.com/Olmectron/nx2-layered) supplies shared LayeredFS and donor helpers. Thanks to Olmectron, ptichalouf, cosminneamtiu and hellmew for their work on these features.
- **Switch 1 imports and saves.** NX BreRun provides the importer, including archive-reading code from [SeedSwap](https://github.com/Hinoaaaaaf212/SeedSwap). The bundled SD save module comes from [Olmectron's kaiHEN fork](https://github.com/Olmectron/kaihen/tree/b1f31b5a5b137275051c458d2bb230d4fda53cb5/standin).
- **Console libraries and tools.** [ounce-devkit](https://github.com/ouncebrew/ounce-devkit) and [devkitPro](https://devkitpro.org/) provide the build environment. The devkitA64 toolchain supplies the GCC and Newlib runtimes. The console SDK includes libounce, libnx, a notice for mimalloc, and the OunceVK graphics stack with Mesa.
- **Packaging and artwork.** [IZ2S Platform](https://github.com/byizmysh/IZ2S-Platform) supplies the app packaging and validation tools. Pillow generates the launcher icon and font atlas at build time.
- **Game data, media and fonts.** Zstandard, LZ4 and zlib handle compressed data. stb_image decodes covers. FFmpeg and dav1d provide media decoding. Noto Sans and Noto Sans CJK supply the menu glyphs.
- **Shaders.** The [Maxwell shader compiler](https://github.com/DCNick3/shader-compiler-rs) uses sirit, SPIRV-Headers, Boost, range-v3 and fmt. The full build also uses [SPIRV-Cross](https://github.com/KhronosGroup/SPIRV-Cross).

Attributions and terms for individual components are in the [third-party notices](THIRD_PARTY_NOTICES.txt) and the [0.9.0 component inventory](https://github.com/byizmysh/nx2-brerun/blob/v0.9.0/THIRD_PARTY_NOTICES.md).

## License

The original NX2 BreRun code is licensed under the [GNU General Public License, version 2 only](LICENSE) (`GPL-2.0-only`). Third-party code, libraries and fonts retain their respective licenses.
