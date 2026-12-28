# Optional WebDAV backups

BreRun sends a verified LayeredFS export only when you request it. Automatic backups of changed Direct slots are off by default. The two formats appear together in the remote list, labelled by mode. Unverified external folders are excluded.

## Set up a folder

Create a dedicated folder on your HTTPS WebDAV server. It needs to support HEAD, conditional PUT with `If-None-Match: *`, GET and PROPFIND with depth 1. Use the final folder URL including its trailing slash. BreRun rejects plain HTTP and does not follow redirects.

Create `SD:/BreRun/webdav.cfg` as plain UTF-8 text. Replace the example values below. Put each setting on a separate line.

```ini
url=https://nas.example.org/dav/brerun/
user=backup-user
password=replace-with-app-password
```

The file stores the password in plain text on microSD. Use a separate app password limited to this folder and keep the card private. Omit both credential lines for anonymous access. Credentials use HTTP Basic inside the verified HTTPS connection. Do not embed credentials in the URL. For a private certificate authority, the client can pass a CA file at `SD:/BreRun/webdav-ca.pem` to libcurl. Use the public certificate only. The server certificate must match the host name and the system clock must be correct. Private CA support depends on the console TLS backend.

## Queue changed Direct slots

To opt in, add this line to the same `webdav.cfg` file before playing.

```ini
direct_auto=1
```

This enables automatic backups for Direct games on both supported generations using that configuration. Remove the line or set `direct_auto=0` to stop marking slots and pause uploads. Configuring a server alone leaves this feature off.

1. Play with Direct and close the game. The loader records which slot to check. It does not upload during play.
2. Reopen the normal library. Once donor recovery has finished and the library is idle, BreRun compares each marked slot with its latest dated backup. It makes a new verified copy under `contents/<TitleID>/backups/direct/slot-N/` when needed. A matching local generation can be reused. If you played several times without opening the library, only the latest state of that slot is captured.
3. BreRun prepares all local backups before sending. The queue retains each pending generation separately. It marks a backup complete only after reading the server ZIP back and comparing every byte. A slot unchanged since its last verified backup needs no upload.
4. Press **B** to pause. If Wi-Fi fails, keep the dated backups in place. BreRun retries pending work the next time the normal library opens. For a manual retry open **Y → Saved data → ZR → SD card → − WebDAV** and press **ZR**. This retries the queue for all games in this installation. The WebDAV screen shows whether the Direct queue is enabled.

The queue belongs to this installation, server URL and user. Changing the URL or user leaves queued work under the previous account. A password change for the same account allows retries. Queue records refer to local backup folders. Moving or changing a pending backup prevents its upload. A server may retain an incomplete file after a disconnection. If the same transfer keeps failing, inspect that file on the server. BreRun never replaces it.

## Back up LayeredFS manually

1. Close the game and finish any pending recovery. Create a LayeredFS export in Slot history if necessary.
2. Open **Y**, highlight **Saved data**, then choose **ZR → SD card**. Select the export with **L/R**.
3. Press **−** to open WebDAV. Check the HTTPS folder and export, then press **X** to upload. Keep the card inserted until the comparison finishes.

BreRun creates a temporary ZIP on the card. Each remote filename contains the game ID, export name and SHA-256 of the ZIP. If the name already exists, BreRun reads it for comparison. New uploads use a conditional create. A successful backup requires a byte-for-byte match after downloading from the server. **B** cancels the current operation. Failed or canceled transfers keep the original export. The server may retain an incomplete file. Review that file on the server or create a new dated export before retrying.

## Restore

1. Open **Y → Saved data → ZR → SD card** and press **−**. This works even if no local export was found.
2. Press **A** to browse backups for this game. Use **L/R** to select one and **Y** to refresh. Refreshing keeps the selected file if it still exists. A failed refresh leaves the previous list visible. Press **A** to download and verify the ZIP on microSD.
3. Review the profiles and destination. Only a separate press of **A** copies the export into a free slot. **B** keeps the verified export on the card without creating a slot. The active slot stays unchanged. If there is no free destination, resolve that separately and reopen the backup.

Direct ZIP names contain `-dsav-`. Each ZIP includes the entire Direct tree, including root files and empty folders. The importer checks the game ID, backup name and tree digest before adding a dated copy to Direct backups. To restore that local copy later, use **Direct backups**. LayeredFS ZIP names contain `-slot-` and restore through the regular SD export list. Neither route switches the active slot.

Allow space for the temporary ZIP, unpacked export and new slot. A matching local export can be reused. BreRun refuses to replace different data under the same export name. The listing is limited to 4 MiB and 1,024 matching backups per game. The ZIP32 archive must fit in a single file below 4 GiB. Use a trusted server. The digest checks data integrity and does not authenticate the person who created a backup.
