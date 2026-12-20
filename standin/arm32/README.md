# Optional 32-bit overlay

The embedded ARMv7 overlay uses [Olmectron's ovl32](https://github.com/Olmectron/nx2-flow/tree/7a87acb160d977ab3010371a3dc1d0d65150219f/loader/ovl32), GPL-2.0-or-later. See [the full license](../../licenses/common/GPL-2.0.txt). The overlay title and message identify BreRun. Sources, including the shared font and frame timing helper, are pinned in `sources.sha256`. The loader, archive mapping and rom32 component are excluded.

To rebuild from a local checkout of the linked tree, run `python3 standin/arm32/build.py /path/to/checkout` using Python 3 and arm-none-eabi-gcc 16.2.0 with binutils 2.47. Set ARM32_GCC to select the executable. The NRO build verifies the resulting binary. Recheck both the size and SHA-256 if the source or compiler changes.

With a prepared 32-bit Switch 1 game on microSD, enable **LayeredFS settings → In-game menu**. Hold **+ and −** together during play. Experimental, off by default. Menu choices during play last for this session. A missing free module slot, corrupt overlay or failed write stops the launch. Reopen BreRun after play to finish recovery.

A different donor uses the usual save exchange and the selected numbered slot. An installed copy can use its own system save. The overlay has no save access or persistent settings file.
