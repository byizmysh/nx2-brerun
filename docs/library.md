# Library sources

The USB drive and PC server rows show the last scan in this session. Open the source to scan again. The count includes archives and prepared games. A disconnected drive or a failed scan can be retried without leaving the library.

Follow the actions on the highlighted item. **ZL** tries Direct for supported 64-bit Switch 1 titles. On a PC archive **A** starts Direct and **Y** copies to microSD. Prepared folders show the selected game ID above the list. Only external LayeredFS needs protocol 14. See [Switch 1 Direct](switch1-direct.md) for the required modules.

## Optional startup picture

Put a 16:9 JPEG named `splash.jpg` beside `nx2-brerun.nro`. Use 320 × 180 to 1920 × 1080 and at most 1 MiB. The library continues loading during the picture. Press a button to skip or wait 0.9 seconds. The skip button will not also start the selected game. IZ2S game shortcuts, recovery and startup errors bypass the picture. Remove the picture to go straight to the library.

## Collections by view

Choose **X → Show games** and open **All games**, **Favorites**, **Switch 1** or **Switch 2**. Select a game and press **X → Collection** to put it in a folder for this view. Select **New collection** or an existing folder. Use **X → Show games** in the same view to open the folder. Press **B** in a folder to return to its tile, then **B** again for its parent view.

A game can have one folder in each view. For example, put the same game in **Family** under All games and **Weekend** under Favorites. Renaming or removing one folder leaves the others alone. Removing a favorite hides it from Favorites folders. Mark it as a favorite again to see it there. Search uses the All games folders and does not store your query.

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

In **All games**, open **Library** and press **Y** for **Library settings** and set **Default layout** to **Grid** or **List**. This stays the default everywhere unless you choose a different layout in a filtered view.

For example, open **Favorites** and change **Favorites layout** to **List**. Use **B** to save and return. The main library keeps its layout. Choose **Default** to follow the main setting again. Switch 1, Switch 2, Favorites and Search results each have their own choice. All collections share one **Collections layout**. Changing the layout does not store a search query or turn on **Remember view**. **X** resets all library preferences, including overrides and cover download preferences.
