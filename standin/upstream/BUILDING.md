# Archived upstream source

`kaihen/standin/` contains the unchanged module sources and build scripts from
Olmectron/kaihen revision `b1f31b5a5b137275051c458d2bb230d4fda53cb5`, branch
`nx2-20261201`. The nx2-flow v0.6.4 README identifies that branch as the source
of its bundled module. The required client headers are in
`kaihen/libkaihen/include/`. Their ISC license and the module's GPL-2.0-only
license are included. `source-files.json` records each original file hash.

The release build of BreRun checks and copies `../standin.nso`. It does not
compile this source or substitute a locally built module. That NSO matches
both the nx2-flow v0.6.4 release ZIP and its source tag byte for byte; it also
matches the v0.6.3 module. See `../upstream.json` for archive hashes and URLs.

To compile the archived source without network access, use an already installed
devkitPro toolchain containing devkitA64, libounce, elf2nso, make, and Python 3:

```sh
make -C standin/upstream/kaihen/standin \
  DEVKITPRO=/absolute/path/to/devkitpro \
  PYTHON=python3 \
  OUT=/absolute/path/to/separate-build-directory
```

The release packages the verified archive member from upstream.
No HEN or other firmware code or firmware binaries are included here.
