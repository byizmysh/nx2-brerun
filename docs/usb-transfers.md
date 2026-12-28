# USB-C transfers (experimental)

Connect the console to a computer with a USB data cable. Close other USB transfer tools first. Open a receiver from the table below, then open **BreRun Inbox** in an MTP file manager. The label after Inbox identifies the destination. Send individual files and keep BreRun open until it confirms the result. Press **B** to stop USB and return to the previous screen.

**Optional library hint.** Open **Global settings** with the right stick button, turn on **USB transfer hint** and save with **X**. The setting defaults to off. While the library is idle, the computer may briefly list **NX2 BreRun USB link**. This interface has no file access. Once a USB host assigns an address, BreRun shows a hint for eight seconds. Charging alone does not trigger it. Press **ZR** while the hint is visible to highlight **USB-C (MTP)** for game files. Press **A** to start or **B** to go back. Choose other destinations from their own menus below. The hint stays hidden during recovery and other transfers. If the host does not recognize the link, use the regular **ZR** menu.

| What to send | Open on the console | Result |
|---|---|---|
| Game, update or add-on package | Library or Files → **ZR → USB-C (MTP)** | Complete NUP, NSP, NSZ and XCI files go to `SD:/Games/`. Review available updates on the original game under **L3 → Updates & DLC**. |
| RomFS pack | **L3 → RomFS mods → Add mods → USB-C (MTP)** | BreRun checks and installs a ZIP or 7z archive for the selected game. Review the enabled packs on return. The same receiver works in Installed game mods. |
| Direct patch | **L3 → IPS patches → USB-C (MTP)** | Import an IPS, IPS32 or supported IPSwitch PCHTXT file. Keep the original hexadecimal Build ID filename on binary patches. Enable the imported patch and restart the game. |
| Save backup | **Y → highlight Saved data → ZR → USB-C (MTP)** | Receive a LayeredFS backup ZIP made by BreRun for that game. The receiver verifies the export. Press **B**, review the source and choose whether to copy it into a free slot. |
| Cover or Focus background | **X → Covers and backgrounds → X** in the file list | Receive a JPEG or PNG up to 1 MiB. Press **B** to review the images. Preview with **A**. Apply a cover with **A** or a wide background with **Y**. |

## Copy a verified backup to the computer

1. Close the game and finish pending recovery. Open **Y**, highlight **Saved data**, then choose **ZR → SD card**.
2. Select an existing BreRun LayeredFS export with **L/R**. If there is none, create one in Slot history first. Sharing requires the original verified export with its manifest.
3. Press **ZL** for USB-C. Leave enough free space on microSD for a temporary ZIP. Only the selected archive is visible to the computer. Copy it and check the file before pressing **B** to stop sharing and remove the temporary ZIP.
4. Alternatively, press **X** for a short-lived Wi-Fi download link. Open it on the same trusted network within two minutes.

## Limits and recovery

- USB-C and USB drive are separate choices. USB drive reads an attached disk. MTP connects the console to a computer. The inbox cannot browse your microSD or read your live saves.
- Send up to 64 files per session. Choose the original game image, including files of 4 GiB or more. The computer must send its exact size using MTP SendObjectPropList for large files. BreRun streams the data and checks available space. On FAT32 it automatically splits large games into up to 100 parts of up to 4000 MiB. On a filesystem that supports it, the default is a single file. Existing archive, save, patch and image format limits still apply. ZIP and 7z mods must fit in one file.
- If your file manager cannot report a 64-bit size, or for already split archives or resumable transfers, choose **ZR → Wi-Fi**. Press **ZL** or tap the speed limit at the top right to change it for this Wi-Fi session. Off is the default.
- From an idle Wi-Fi receiver for games or mods, **ZR** switches to USB-C. If another menu reports a busy receiver, return to Transfers and stop Wi-Fi with **L**.
- If the cable disconnects, close the receiver with **B**, reopen it and send only the unfinished files again. Completed files remain in place. A name collision requires another name or a review of the existing file.
- MTP support is experimental. Connection, throughput, sleep and reconnect behavior still require testing with a physical console and computer.
