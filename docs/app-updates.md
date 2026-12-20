# Updating NX2 BreRun

For Switch 2, use [IZ2S 0.6.0 or later](https://github.com/byizmysh/IZ2S-Platform) or [kaiHEN 20261208 or later](https://github.com/SeanHeuc/kaihen). The same BreRun download works with both.

Open **Global settings** with the right stick button, then choose **Y · Updates**. Network checks only run on request. Launching the library or a game does not check for releases.

## Install from GitHub

1. Close the game and complete any donor recovery. From **Updates**, select **Stable release** and press **A**. For experimental builds, explicitly choose **Preview builds** instead. This checks up to 20 recent public releases and picks the highest numbered preview. It never makes previews the default.
2. Check the version and download size. **B** goes back. Press **A** on the controller to download and install the selected version. Leave at least one NRO's worth of free space plus 1 MiB.
3. You can cancel before the final switch. Keep the console powered while the update is being installed. After success, exit and reopen BreRun to use the new version.

Only numeric tags such as `v1.2`, `v1.2.1` or preview tags such as `v1.2-3` are considered. No downgrade is offered. Each package must include the exactly named `nx2-brerun-v<version>.nro` asset with a valid SHA-256 digest and size in GitHub release metadata. The limit is 128 MiB. The asset must be served by GitHub or its approved HTTPS download hosts. The package is streamed to a temporary file. BreRun checks the download and reads it back before replacing the installed NRO.

The online check uses the [GitHub releases API](https://docs.github.com/en/rest/releases/releases) and [release asset metadata](https://docs.github.com/en/rest/releases/assets). The digest protects file integrity. Trust in the publisher still depends on the release repository. There is no separate publisher signature. If the API rate limit is reached, the stable check can still display the release tag. Use the local option when a verified download is unavailable.

## Install from microSD

1. Close any running game and let BreRun finish donor recovery. Keep the console powered while updating.
2. Place the versioned NRO and its matching `SHA256SUMS` from the same trusted release in `SD:/switch/nx2-brerun/updates/`. Keep the original file names. A checksum detects changes to the NRO. It cannot authenticate two files supplied together by an untrusted source.
3. Run the standard `SD:/switch/nx2-brerun/nx2-brerun.nro`. Test installations and apps opened from a different path cannot update this copy.
4. Choose **Install from microSD**. Check the version and press **A** to install or **B** to cancel. Once the files are being switched, wait for the result.
5. After success, exit and reopen BreRun. Verify the version before playing.

The installed file must match this running version. Only a newer standard BreRun NRO is accepted. A higher numeric build suffix within the same release counts as newer. Leave space for another copy of the NRO plus 1 MiB. The input package is preserved. Settings, licenses, games, mods and saves are outside the update transaction.

## Recovery

BreRun keeps the previous file beside the application as `nx2-brerun.nro.previous-<version>`. Existing backups are never overwritten. The update stops if a recovery record is present or if it cannot verify the package. Before switching it verifies the staged NRO by reading it back. After switching it reads and verifies the installed NRO and backup.

File replacement uses two renames. A sudden loss of power between them can leave the launch name missing. If this happens, use a computer or an independent SD file manager. Preserve both files, check the backup against the previous trusted release, and rename that backup to `nx2-brerun.nro` only if the launch name is absent. If the installed file is present but damaged, move it aside before restoring. Never use an incomplete `.installing-*` file for recovery. Do not remove any donor recovery records or save data.
