# BreRun PC Link

Play supported games over a private local network. The computer serves the selected folder read-only while the console runs the game and keeps its own settings and saves. The existing BreRun PC Server protocol and command-line program names still work.

## Start playing

1. Extract the PC Link ZIP for your computer. The 1.3 release includes Windows x64, Linux x64, Linux ARM64 and macOS on Apple silicon. For other targets, see the build instructions below. On Windows run the included EXE. On macOS open **Start PC Link.command**. On Linux run **Start PC Link.sh** in a terminal. Linux and FreeBSD can use Zenity or KDialog, with a terminal prompt as a fallback.
2. Select a dedicated games folder. PC Link remembers this folder for future starts. To change it, finish playing, stop PC Link with **Ctrl+C** and run **Choose game folder**. A missing folder brings back the picker.
3. In BreRun press **− → Sources → PC Link**. The console discovers the server automatically. Select a supported game and press **A** for Direct. Leave the computer awake and PC Link running until the game closes.

The local dashboard shows library counts, skipped layouts, network addresses, connections, recent throughput and the last file opened. Counts include updates and DLC. Open PC Link in BreRun or press **X** in the list to update the folder counts. The dashboard reuses console listings without polling your disk. A failed listing preserves the last successful folder count. The folder check reads names and metadata. BreRun checks the actual game format when opening a title. Closing the browser tab leaves sharing active. Only the computer can access the dashboard.

## Supported layouts

| Source on the PC | What to expect |
| --- | --- |
| Switch 2 NUP | A single file or consecutive parts such as Game.nup.001 and Game.nup.002 |
| Switch 1 NSP or XCI | Direct for compatible 64-bit games with the required compat modules. Keep matching updates and DLC beside the base image. |
| Numbered NUP, NSP or XCI | At least two consecutive parts such as Game.nsp.00, Game.nsp.01 or Cart.xci.001, Cart.xci.002. PC Link joins reads in memory. The console receives one entry with the combined size. A whole file takes precedence. Check for gaps, empty files and inconsistent number widths if a set is missing. |
| Prepared Switch 1 game | A complete exefs folder including main and main.npdm, plus romfs.bin. A romfs.bin directory may contain consecutive nonempty parts 00 through 63. |
| NSZ | Convert to NSP on microSD before playing. |

Numbered sets must be complete before sharing. A missing final part cannot always be detected. Use the same case and number width across an entire set. Use short folder names without #, ; or = and keep games within four subdirectories of the shared folder. Spaces and Unicode names are supported. Restart PC Link after changing files. An open image that changes during play can interrupt the game. Unsaved progress may be lost if the PC sleeps or the network disconnects.

External Direct works without protocol 14. Only the external LayeredFS option for prepared games requires protocol 14 and compatible external paths. On a compatible prepared Switch 1 game, use **ZL** for the LayeredFS alternative.

## Connections

The default port is 28380. UDP handles discovery and TCP carries game reads. If a router blocks broadcasts or discovery is busy, highlight **PC Link**, press **Y · PC address** and enter the private IPv4 address and port shown on your PC. Clear the field to return to automatic discovery. With more than one PC, use a specific address to choose one. A manually selected address is saved on microSD. BreRun adapts read size to large transfers without a separate benchmark.

Use a trusted private network. Devices on that network can list the library and request supported game files without a login. Choose a folder containing only games you intend to share. Do not expose the port to the internet. The server does not install a background service or change firewall rules.

## Command line

Run the executable with no arguments for the usual desktop setup. Replace the sample program name below with the one in your ZIP.

```sh
./brerun-server-linux-amd64 --check "/path/to/Games"
./brerun-server-linux-amd64 --no-ui "/path/to/Games"
./brerun-server-linux-amd64 --bind 192.168.1.20 --port 28380 "/path/to/Games"
./brerun-server-linux-amd64 --choose
```

Passing a folder selects it for this run only and keeps the dashboard off unless you pass **--ui**. Use **--check** for a local folder report without network listeners. The desktop preference lives under BreRun/PC Link/folder.txt in the user configuration directory. Explicit bind addresses and custom ports may need manual connection.

## Build

Use Go 1.24 or newer with the standard library. In this directory run **go test ./...** and **go build -trimpath -o brerun-server .**. From the repository root run **python3 tools/package_pc_server.py /path/to/new-output** for the Windows, macOS, Linux and FreeBSD packages with SHA-256 checksums.

For a PC-only update, pass **--revision 1** to append .1 to the PC Link version while keeping the console binary unchanged.
