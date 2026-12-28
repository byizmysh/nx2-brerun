# Third-party notices

This inventory covers NX2 BreRun. Individual source headers and the original license texts give the applicable terms for each component. The archive of the full build also includes the two notices from the Switch 1 importer source snapshot.

## Both build variants

| Component | Use and license |
| --- | --- |
| Lucide | Pinned SVG menu icons from revision `8e3f283942b76e31d97515695d2cc250db1f2fa4`, rasterized with supersampling into 32/48 px alpha masks. ISC; inherited Feather icons retain MIT. [Source](https://github.com/lucide-icons/lucide/tree/8e3f283942b76e31d97515695d2cc250db1f2fa4) · [Retained license](assets/menu-icons/LICENSE) |
| libarchive, liblzma and bzip2 | Streaming 7z reader: pinned libarchive 3.8.9 (BSD-2-Clause), liblzma 5.8.2 (0BSD), bzip2 library (BSD-style terms). The shipped `THIRD_PARTY_LICENSES.txt` retains the notices. Only the 7z reader and unfiltered input are enabled; no external extraction commands run on the console. [libarchive](https://github.com/libarchive/libarchive/tree/v3.8.9) · [XZ](https://github.com/tukaani-project/xz/tree/v5.8.2) |
| Expat | XML parser used for the WebDAV directory listing. [MIT license](licenses/common/Expat-MIT.txt) |
| ftpsrv | FTP protocol by TotalJustice, MIT. Vendored from the IZ2S 0.5.0 adaptation of upstream revision `99253bdd62fac99f251f1bf25043afdf3f4b38e7`. BreRun adds a per-game virtual filesystem, upload transaction handling, an optional login-free endpoint, and fixes for disconnected clients and partial replies. [Source](https://github.com/TotalJustice/ftpsrv) · [Retained license](licenses/common/ftpsrv-MIT.txt) |
| kaiHEN configuration parser | The read-only environment view uses the official 20261201.1 parser under GPL-2.0-only. The local header uses portable integer types. [Source](https://github.com/ouncebrew/kaihen/blob/20261201.1/hen/source/config.cpp) |
| nx2-relink | The direct-launch runtime is adapted from 0.1.12, including per-title numbered Direct save slots and read-only cross-title routing to the selected slot. MIT. [Source](https://github.com/Olmectron/nx2-relink/tree/v0.1.12) |
| nx2-flow | Loader and shared format routines use MIT. The ported menu archive reader and LayeredFS runner have GPL-2.0-or-later headers. [Source](https://github.com/Olmectron/nx2-flow) |
| USB mass-storage reader | Adapted from nx2-flow v0.7.3, GPL-2.0-or-later. Includes FatFs R0.16 by ChaN under the terms in `licenses/common/FatFs.txt`. |
| kaiHEN add-on provider | Unmodified GPL-2.0-only [module distributed with nx2-flow v0.8.0](https://github.com/Olmectron/nx2-flow/blob/v0.8.0/menu/standin.nso) for Switch 2 LayeredFS add-ons. [Source identified by upstream](https://github.com/Olmectron/kaihen/tree/nx2-usb-romfs-autoloader-20261208.1/standin). See standin/LICENSE. |
| ARMv7 in-game menu | Optional 32-bit overlay by Olmectron, GPL-2.0-or-later. Includes the original timing helper and font. BreRun supplies its own settings, staging and recovery. [Source](https://github.com/Olmectron/nx2-flow/tree/7a87acb160d977ab3010371a3dc1d0d65150219f/loader/ovl32) and [build notes](standin/arm32/README.md). |
| kaiHEN stand-in | The original `standin.nso` from nx2-flow v0.6.4, embedded unchanged in the NRO. The source is from Olmectron/kaihen revision `b1f31b5a5b137275051c458d2bb230d4fda53cb5`, under GPL-2.0-only. The client headers use ISC. The source, license and provenance are under `standin/`. The NRO also embeds a GPL-2.0-only derivative for native Switch 2 device saves. Its changes and build instructions are in [standin/switch2](standin/switch2/README.md). |
| nx2-layered | Shared LayeredFS and donor helpers inherited through the port. MIT. [Source](https://github.com/Olmectron/nx2-layered) |
| Zstandard | Statically linked compression and decompression under the BSD-3-Clause option. The Switch 1 Direct build links the full portlibs library for on-device setup. [Source and license](https://github.com/facebook/zstd) |
| stb_image | Cover image decoding. The source offers MIT or a public-domain dedication. This distribution retains the MIT notice. [Source and license](https://github.com/nothings/stb/blob/master/stb_image.h) |
| Noto Sans and Noto Sans CJK | The shipped NRO embeds rasterized glyphs. The installed fonts used to generate them identify SIL OFL 1.1 in their license records. [Noto Sans](https://github.com/notofonts/latin-greek-cyrillic) · [Noto Sans CJK](https://github.com/notofonts/noto-cjk) |
| libounce and libnx | Console SDK and runtime. ISC. The installed SDK also includes the MIT notice for mimalloc. [Source and notices](https://github.com/ouncebrew/libounce) |
| OunceVK / Mesa | Switch 2 EGL and GLES. The installed SDK links `libouncevk-gl.a` through its EGL linker script. The package includes Mesa's predominantly MIT licensing notice and a zlib notice. [Source and notices](https://github.com/ouncebrew/ouncevk) |
| devkitA64 standard runtimes | GCC 15.2.0 runtime libraries use GPL-3.0 with the GCC Runtime Library Exception where marked. Newlib 4.6.0 has per-file terms listed in its copyright inventory. [GCC exception](https://gcc.gnu.org/onlinedocs/libstdc++/manual/license.html) · [Newlib](https://sourceware.org/newlib/) |

## Full build with Switch 1 support

| Component | Use and license |
| --- | --- |
| NX BreRun | Statically incorporated import and compatibility runtime. See the snapshot's per-file terms and its bundled `LICENSE-NX-BreRun` notice. |
| SeedSwap | Archive-reading code from the importer snapshot has GPL-2.0-only headers. See `LICENSE-SeedSwap` and `vendor/seedswap-dump/` in the importer source snapshot. |
| LZ4 | Statically linked portlib version 1.9.3. BSD-2-Clause for the library. [License](https://github.com/lz4/lz4/blob/v1.9.3/lib/LICENSE) |
| zlib | The Switch portlib is version 1.3.1. The zlib notice distributed with the graphics SDK has the same text. [License](https://github.com/madler/zlib/blob/v1.3.1/LICENSE) |
| Maxwell shader compiler | MPL-2.0 for the compiler source. Its C++ build uses sirit (BSD-3-Clause), SPIRV-Headers (MIT), Boost and range-v3 (BSL-1.0), and fmt (MIT with the upstream notice). [Source and vendored components](https://github.com/DCNick3/shader-compiler-rs/tree/f9f0fbc998279a663d0bc98937a0bde880efc8db) |
| SPIRV-Cross | The compiled core and GLSL sources in the pinned snapshot offer Apache-2.0 or MIT. The notice includes the MIT option for those files. [Source](https://github.com/KhronosGroup/SPIRV-Cross) |

## Build tools and corresponding source

Bash, Python, Pillow, Make, Patch, and the SDK host tools run on the build machine. The release includes the generated font atlas and icon, plus the NRO. Host executables and Python packages are not shipped with it.

The repository tree contains NX2 BreRun's source and build scripts. A complete corresponding-source distribution for the combined NRO also needs the exact incorporated NX BreRun and SeedSwap sources, the modified shader compiler inputs, and the sources and patches matching the applicable SDK components. This inventory and the adjacent licenses/ directory in the kaiHEN ZIP document the inputs. The local release export has not been verified as a complete corresponding-source bundle.

The local mod archive workflow uses minizip/zlib for ZIP and libarchive for 7z for automatic verification and installation after a completed transfer. Original author ZIP and 7z archives are preserved; per-game completion records prevent repeated automatic imports. No third-party mod assets are embedded in the application.

## Optional Switch 1 Direct loader

The VP9 fallback uses [FFmpeg](https://ffmpeg.org/), copyright the FFmpeg
developers, from the devkitPro Switch portlibs GPL build (libavcodec 61).
See the [FFmpeg source](https://github.com/FFmpeg/FFmpeg/tree/n7.1) and
[portlibs build recipes](https://github.com/devkitPro/pacman-packages).
This build reports GPL version 2 or later. The GPL version 2 text is in LICENSE.

BreRun compiles a modified game component from Olmectron's
[nx2-flow v0.8.0](https://github.com/Olmectron/nx2-flow/tree/v0.8.0/loader).
The Switch 1 keyboard interface was checked against the [v0.9.1 MIT keyboard adapter](https://github.com/Olmectron/nx2-flow/blob/v0.9.1/loader/runtime/swkbd2.c). BreRun uses its own worker, event handling and cancellation policy.
The Direct graphics and frame pacing sources come from the [v0.8.2 runtime](https://github.com/Olmectron/nx2-flow/tree/v0.8.2/loader/runtime). The game component is MIT licensed and includes AMD FidelityFX and Zstandard.
See [Direct.txt](licenses/switch1/Direct.txt). The USB reader comes from the
v0.8.0 GPL-2.0 menu. On-device module setup uses its [compatibility helper](https://github.com/Olmectron/nx2-flow/tree/v0.8.0/menu/source) under GPL-2.0-or-later, adapted for the BreRun worker and staged storage. The build adapter and the storage integration in
this repository are distributed under BreRun's GPL-2.0-only terms.
No console compatibility modules or game data are included.

### Cover downloads

Optional GameTDB cover downloads use libcurl 7.69.1 (curl license, reproduced in THIRD_PARTY_LICENSES.txt). Game names and covers come from https://www.gametdb.com/ and remain with their respective owners. No artwork is redistributed.

Optional application updates use the existing libcurl HTTPS client and json-c 0.16
(https://github.com/json-c/json-c, MIT license, reproduced in THIRD_PARTY_LICENSES.txt).
