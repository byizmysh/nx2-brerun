# Native Switch 2 shared saves

This GPL-2.0-only variant derives from the [archived kaiHEN source](../upstream/kaihen/standin) identified in [upstream.json](../upstream.json). The original Switch 1 binary and archived sources remain unchanged.

`device.patch` and `device_save.h` extend the slot layout with a separate ninth directory for a game's shared data. The eight user directories keep their existing names. Only the game's own primary account and device data in user storage are eligible. Device data has no profile ID. The module uses the same slot and title configuration as the original. See [save layout and recovery](../SAVES.md).

## Rebuild

From the repository root, with the Switch 2 SDK used by BreRun, Python 3, make and patch installed, run

```sh
python3 standin/switch2/build.py --sdk "$DEVKITPRO" /tmp/brerun-device.nso
cmp /tmp/brerun-device.nso standin/switch2/device.nso
python3 tests/device_saves.py
```

The builder verifies the archived source hashes, creates a temporary copy and applies the patch to that copy. The packaged binary is 24,317 bytes. Its SHA-256 is `39faff2a13dafecedb4173c504bf6a2728480e8ada0722188681a9d894cecef2`. Both the packaging tool and the launcher verify this digest. A different compiler may produce different bytes.

The host tests exercise the directory allocator and save lifecycle. In-game verification still requires a console.
