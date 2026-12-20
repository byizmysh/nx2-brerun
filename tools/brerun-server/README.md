# BreRun PC Server

Play a NUP or prepared game from a computer on the same local network. The server is a standalone program for Windows, Linux and macOS.

1. Open the program for your computer and choose the folder containing your games. On a headless PC, pass the folder on the command line.
2. On the console, open the library, press **− · Sources** and choose **PC server (Experimental)**.
3. Select a game and press **A · Play**. Leave the server window open until the game has closed. **Ctrl+C** stops sharing.

For Direct, share a .nup or numbered parts like .nup.001, .nup.002 and so on. Press **A** to play or **Y** to copy to microSD. These actions do not require protocol 14.

A typical prepared library contains `Games/My Game/exefs/main`, `Games/My Game/exefs/main.npdm` and `Games/My Game/romfs.bin`. Keep the rest of the game's ExeFS with them. A split image uses `romfs.bin/00`, `01` and consecutive nonempty parts, up to 64. BreRun reads them as one image. Use a folder on a local disk. If a folder is missing from the console list, check the game layout and remove `#`, `;` or `=` from game and parent folder names. Spaces and Unicode names are supported.

The default port is 28380. Automatic discovery uses UDP and game reads use TCP. If discovery is unavailable, highlight **PC server (Experimental)**, press **Y · Server address** and enter the manual address printed by the server. If prompted by your firewall, allow the server on the private network used by the console. The console needs an active kaiHEN running protocol 14 and compatible HEN and RO files with external-path support for LayeredFS streaming.

The server accepts read-only requests from the private IPv4 LAN and this computer. Devices on that LAN can list the selected library and read its game files, so select a dedicated games folder. Finish playing and restart the server after changing an image or its parts. If the source goes away during play, the game may freeze or close and unsaved progress may be lost. Close it from HOME if necessary and reopen BreRun for donor recovery.

## Command line

```sh
brerun-server "/path/to/Games"
brerun-server --bind 192.168.1.20 --port 28380 "/path/to/Games"
```

With a specific bind address or custom port, use the manual address on the console. With no arguments, the program opens the system folder chooser. Linux uses Zenity or KDialog when available and otherwise prompts in the terminal.

## Build from source

From this directory, with Go 1.24 or newer:

```sh
go test ./...
go build -trimpath -o brerun-server .
```

On Windows use `brerun-server.exe` as the output name. The program uses the Go standard library.

From the repository root, `python3 tools/package_pc_server.py /path/to/new-output` creates executables for Windows x64, Linux x64 and macOS (Intel and Apple Silicon), licence texts and SHA-256 checksums. To run the console client integration checks against a packaged native executable, use `python3 tests/series_brerun_server.py --binary /path/to/brerun-server`.

Switch 1 Direct also accepts whole NSP and XCI files. Select **PC Server**
and press **A** on the archive or **ZL** on a prepared Switch 1 folder.
Keep any matching update or DLC alongside the base game. Leave the server
running during play. Separate NSZ files are not streamed.
