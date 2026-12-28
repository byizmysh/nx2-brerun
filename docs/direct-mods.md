# Direct game mods

## RomFS folders

Select a game and open **L3 → RomFS mods**. Move up or down to select a row.
Left and right change pages. **A** turns a pack on or off, **X** shows
its files and **L/R** changes its priority. Higher numbers win file
conflicts. **B** saves local changes and returns. **Y** opens more tools,
including profiles and removal. The **Atmosphère** row controls the same
source in both Direct engines and LayeredFS. **X** shows its folder and status.

BreRun reads `SD:/atmosphere/contents/<Program ID>/romfs/` first, then
the game's local `romfs/` folder and finally the selected packs. This
works with an empty pack list. Use the actual game's ID. The source stays
untouched. Its `flags/fsmitm_disable.flag` blocks it even when the preference
is on. Cheats, code, images and manual files alongside RomFS stay separate.

For Direct, a NUP can stay packed. If a folder is missing at launch,
Switch 2 Direct logs the error and uses the original RomFS. Switch 1 Direct
stops if it cannot finish indexing the selected folders. Restore the folder
or turn off its saved selection and try again. Keep the SD card in
place. Direct and LayeredFS keep separate save slots.

## Link a Direct patch to a RomFS pack

In **IPS patches**, enable the exact patch, highlight it and press **Y**.
Select an installed local RomFS pack with **A**. Press **B** to cancel.
The mod name must fit in 70 UTF-8 bytes. The Atmosphère source stays separate.

The **Mods** switch and saved mod profiles now control both parts on the
next Direct launch. The patch waits while the pack is off or missing. A
missing profile or unreadable selection also keeps the linked patch off.
Build ID, file contents and conflict checks still apply. The last-run
status and the next-launch setting are shown separately.

Use **Y → Unlink and turn patch off** to return to independent controls.
Only independent patches can be switched in the in-game menu. Linking
does not import files or enable code in LayeredFS.

## IPS patches for Switch 1 and Switch 2 Direct

1. Select the game and open **L3 → IPS patches**.
2. Choose one of the import options. New patches start disabled.
   - **Import from SD card** opens the file browser. Use **A** to open a folder
     or import a file, **B** to go up and **X** to refresh.
   - **USB-C (MTP)** opens a [USB inbox](usb-transfers.md) for the selected game.
     Copy patch files to BreRun Inbox on the computer. Keep the original Build ID
     filenames for binary patches. Wait for the transfer to finish and press **B**.
   - **Import via FTP** displays a temporary address for this game. On a
     trusted local network, open the displayed address in an FTP client and
     upload to `/ips/`. No PIN is required. Keep the original Build ID names.
     For patches with identical names, create a separate folder for each one.
     Wait for the completed count, then press **B** to stop and import.
     Interrupted files are discarded. BreRun checks completed files before
     listing them. The inbox in the game's `downloads/ips/` folder retains
     the originals. Existing files cannot be overwritten via FTP.
     A batch can contain up to 32 files, with a limit of 16 MiB per binary
     patch or 512 KiB per IPSwitch text file.
3. Select a patch and press **A**. BreRun saves the choice for the next
   Direct launch. Each patch must match the loaded module's Build ID and
   fit its size. An update can change that ID. A changed patch needs
   selection again.
4. During play, press **+** and **−** together and open **IPS patches**
   if the overlay found matching files. **Applied** means the loader changed
   the game's bytes. **Already matched** means the game already had those
   values. After switching a patch, wait for the selection to save. **On next
   launch** and **Off next launch** take effect after restarting the game.
5. After exiting, open **L3 → IPS patches** again. The green **Applied last
   run** label refers to the last Direct launch. **On / Off** controls the
   next launch. **Different build last run** means the patch did not match
   a loaded module. Check the game update and Build ID.

The per-game `log.txt` records each matching patch by name. An incomplete
report, an older count-only log or a replaced patch cannot confirm a match.
Launch again with Direct to check. A successful write alone cannot confirm
that a mod produced a visible effect.

Use trusted files. A Build ID match cannot guarantee a patch will work.
For binary files, keep the original hexadecimal Build ID filename ending
in `.ips` or `.ips32`. The importer also converts basic IPSwitch
`.pchtxt` files up to 512 KiB once during import. It reads `@nsobid-`,
`@flag print_values`, `@flag offset_shift`, `@enabled`, `@disabled`,
hex records, comments and `@stop`. An empty selection or unsupported
instruction stops the import. The list shows up to 32 valid patches.

Manual installations go in the game's data folder under
`direct_patches/<variant>/<BuildID>.ips` or
`direct_patches/<variant>/<BuildID>.ips32`. Put the group name on line one
of `group.txt` beside each file. Two frame rate variants can both use
`fps`. Without a group file, folder names containing `fps` or
`resolution` select those groups. Other folders are independent.
A group of `none` makes the folder independent.

One variant per group and module build can be enabled. Changing a variant
replaces the previous choice. Overlapping changes from different groups
are rejected. Keep the older Switch 1 `switch1-patches` folder separate
from active Direct patches. LayeredFS and system patch directories keep
their own selections. The original game image and saves remain untouched.
