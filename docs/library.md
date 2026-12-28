# Library sources

## SD library layout

**R3 → Library layout** applies to all SD views, including search, favorites and collections. Cycle through **Classic**, **Gallery** and **Focus** with **A** and save with **X**. Choose **Classic** to return to the per-view Grid and List settings under **X → Y**. Gallery is the default when no layout is saved. Updates keep your existing layout.

Focus shows the current game above one row of nine covers. Use **Left / Right** to select, **L / R** to change pages, **Up** for library tools and **Down** for game options. The launch and alternate buttons use the same rules as Gallery. The background uses the available cover, even offline.

Gallery fits up to 16 portrait cards on a page. Short pages center the covers and balance the rows. Move with the D-pad or left stick and change pages with **L / R**. **X** opens the library tools and **Y** opens options for the selected game. The lower bar shows what **A** will do and offers **ZL** when an alternate launch is available.

The top row shows the current view, page, graphics limit in MiB and host platform. Blue marks a Switch 1 host and violet marks a Switch 2 host. An amber limit signals a possible mismatch with a previous Direct run. The number is the host limit. It does not measure free memory. A warning takes the place of the mod summary when applicable.

Gallery uses existing artwork. Posters fill the card. Square icons keep their proportions and fade into a title panel tinted from the artwork. Games without artwork use the whole card for the title. No artwork download is required.

## Choose a cover or Focus background

Place a JPEG or PNG in the BreRun data folder under `cards/`. The standard folder is `SD:/switch/nx2-brerun/cards/`. An existing IZ2S installation may use `SD:/iz2s/modules/nx2-brerun/cards/`. Subfolders are supported. Images may use any ordinary filename. A file named with the selected game's 16-digit Title ID appears first.

1. Select the game and press **X → Covers and backgrounds**. To add files by cable, press **X → USB-C (MTP)** in the picker. Files arrive in `cards/`. Uploading an image does not apply it.
2. Press **A** to open a folder or preview an image. Use **L / R** to change pages.
3. Press **A** again to apply the cover to that Title ID. For a wide image, **Y** sets the Focus background instead and leaves the cover unchanged. **B** returns to the files without changing the cover. From the file list, **B** goes up a folder or returns to the menu.

The picker works offline and leaves the original file in place. Use images up to 1 MiB and 2048 pixels on each side. Keep each folder to 512 visible items or fewer. Hidden files and symbolic links are excluded. Choose **Original cover** to undo the override.

## External sources

The USB drive and PC Link rows show the last scan in this session. Open the source to scan again. The count includes archives and prepared games. A disconnected drive or a failed scan can be retried without leaving the library.

Follow the actions on the highlighted item. **ZL** tries Direct for supported 64-bit Switch 1 titles. On a PC archive **A** starts Direct and **Y** copies to microSD. Prepared folders show the selected game ID above the list. Only external LayeredFS needs protocol 14. See [Switch 1 Direct](switch1-direct.md) for the required modules.

## Optional startup picture

Put a 16:9 JPEG named `splash.jpg` beside `nx2-brerun.nro`. Use 320 × 180 to 1920 × 1080 and at most 1 MiB. The library continues loading during the picture. Press a button to skip or wait 0.9 seconds. The skip button will not also start the selected game. IZ2S game shortcuts, recovery and startup errors bypass the picture. Remove the picture to go straight to the library.

## Quick search and recent games

Press **X** in the library, then **R** to search by game title, custom card name, file name or Title ID. The search covers the whole local library. Press **B** in the results to return to the previous view and its selected card. A canceled search or a query with no matches keeps the current view. Search text stays in memory.

Open **X → Show games → Recent** for up to 32 distinct launch attempts, newest first. This list can include a game that failed to start. Only games still in the library appear. Moving or renaming an image can remove it from Recent until the next launch attempt. Manual sorting and favorites stay unchanged.

During a session, BreRun remembers the selection separately for each filter and up to 16 collections. Moving the cursor does not write to the microSD card. **Remember view** can also reopen Recent the next time you open BreRun.

## Collections by view

Choose **X → Show games** and open **All games**, **Favorites**, **Switch 1** or **Switch 2**. Select a game and press **X → Collection** to put it in a folder for this view. Select **New collection** or an existing folder. Use **X → Show games** in the same view to open the folder. Press **B** in a folder to return to its tile, then **B** again for its parent view.

A game can have one folder in each view. For example, put the same game in **Family** under All games and **Weekend** under Favorites. Renaming or removing one folder leaves the others alone. Removing a favorite hides it from Favorites folders. Mark it as a favorite again to see it there. Search and Recent use the All games folders.

If a view has folders but no visible games, choose that view under **Show games** to manage its folders. **X** renames the highlighted folder and **Y** opens the removal confirmation. Your game list stays visible behind the menu.

Existing folders stay under **All games**. The first edit in another view creates a separate catalog under the same cards directory. If you back up your library preferences, keep the entire cards directory. With **Remember view** enabled, reopening a folder also restores its parent view. If the folder has no available games, BreRun tries the parent and then All games.

## Arrange a view

Open **All games**, **Favorites**, **Switch 1** or **Switch 2**. Highlight a game and press **X → X (Move card)**. Move it with **Up / Down**, jump a page with **L / R**, then press **A** to save or **B** to cancel. Copies with the same title ID move together.

Each view follows **All games** until you save an order of its own. New titles appear after the arranged titles. In **Move card**, use **Y → A** to follow the main order again. In All games the same action restores automatic sorting. This only changes the selected view and keeps its folders intact. Change the order from the parent view when browsing a collection or search results.

## Collection artwork

Open **Show games** and select a collection to see its picture filename. Create `cards/folders/` in BreRun's data directory and place a square PNG or JPEG there. For example, a collection named **Family games** uses `SD:/switch/nx2-brerun/cards/folders/Family games.png` in the standard installation. For an existing installation with data under `SD:/iz2s/modules/nx2-brerun/`, use the same path relative to that folder.

Use a 256 × 256 picture for best results. The limits are 2048 × 2048 and 1 MiB per file. BreRun tries `.png` first and then `.jpg`. Replace each of `/ \ : * ? " < > |` and any trailing spaces or periods with `_`. Collections that map to the same filename share artwork. Renaming or removing a collection leaves your pictures untouched.

To give a folder its own picture in a particular view, put a file with the same name in `cards/folders/favorites/`, `cards/folders/switch1/` or `cards/folders/switch2/`. For example, `cards/folders/favorites/Weekend.jpg` takes priority over `cards/folders/Weekend.png` in Favorites. If neither format works in the view folder, BreRun tries the shared picture.

Reopen **Show games** after changing the files. Only the visible page loads artwork. Missing or unreadable pictures keep the folder icon.

## Layout by view

In Classic, open **All games → Library** and press **Y** for **Library settings**. Set **Default layout** to **Grid** or **List**. This stays the default everywhere unless you choose a different layout in a filtered view.

For example, open **Favorites** and change **Favorites layout** to **List**. Use **B** to save and return. The main library keeps its layout. Choose **Default** to follow the main setting again. Switch 1, Switch 2, Favorites, Recent and Search results each have their own choice. All collections share one **Collections layout**. Changing the layout does not store a search query or turn on **Remember view**. **X** resets all library preferences, including overrides and cover download preferences.

## Optional Focus banners

Focus normally uses the selected game's existing cover. The picker saves an override as `cards/banners/<TitleID>.focus`. Remove this override with BreRun closed to use the original artwork. For a manual banner, put a JPEG or PNG under `cards/banners/` in BreRun's data directory. Name it after the 16-digit uppercase Title ID, for example `cards/banners/010000000000ABCD.jpg`. JPEG takes precedence. Restart BreRun after replacing a file. Remove the banner to go back to the normal cover.

Use an image of at most 1 MiB, 320–2048 pixels wide, 120–1080 pixels high, between 3:2 and 4:1. Keep important details on the right. BreRun checks for a local banner only after the selection settles and visible covers have loaded. It does not download banners.

## Status filters and touch controls

Open **X → Show games**, highlight All games, Favorites, Switch 1 or Switch 2, and use **Y** to cycle Any status, Ready to play and Needs attention. Press **A** to open the filtered view. Enable Remember view to use it next time. Readiness uses available metadata and the current host. It cannot predict whether a particular game will run.

In the library, tap a card to select it or swipe to change pages. Use the action button to open the selected game. A swipe never starts a game.

## Additional microSD folder

Choose **R Stick → Additional games folder**. Press **A** to enter a folder, **B** to go up, **X** to select the open folder, or **Y** to remove the extra location from the next scan. The change takes effect the next time BreRun opens. Existing games stay in place. Avoid folders that overlap standard library locations.

## Display and touch

The library keeps a 1920 × 1080 layout when you dock or undock. On an idle library screen, BreRun checks the system's display mode after a change. If the system reports at least 2560 × 1440 in the dock and enough memory is available, BreRun scales the interface to a filtered 1440p output. The fallback sizes are 1080p and 720p. This affects the menu only. A 4K TV can still report a 1080p application surface.

Focus reuses scaled cover and banner pixels within an 8 MiB budget. Text, warnings and actions stay independent of the artwork. If the cache cannot be allocated, the artwork is drawn directly.

In **Saved data**, tap a slot to open its folder or tap **X** for history. In the history list, swipe horizontally to change slots or vertically to move through the list. Tap a snapshot to see its profiles. You can tap a profile to select it. Deletion and restore confirmations require the controller.

## When a donor needs recovery

Close the game before trying recovery. Press **ZL** from the library when a recovery warning is visible. Read the next step on **Donor recovery**. Press **X** for details or **Y** for the last restore log, then **B** to return. Press **A** to retry once the cause is resolved. If a different launcher owns the session, reopen that launcher first. Keep both copies of the data and the recovery records until recovery succeeds.
