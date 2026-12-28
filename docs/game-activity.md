# Game activity and SD card storage

## Check time by profile

Select a game with a known title ID and open **Y → Advanced → Game activity**. Use **L/R** to switch between the game total and individual launch profiles. Press **B** to return. The game total includes all versions and Direct slots in the selected installation's game data folder.

- **Direct sessions** counts recorded Direct handoffs. A failed startup can still produce a session.
- **Time with frame activity** counts intervals of at most one second between observed returns from the graphics presentation function. A black screen or menu can still generate frames.
- **Estimated session time** includes frame activity. It uses the Direct logging worker's samples, normally two seconds apart. Gaps longer than 4.5 seconds are excluded. When frame activity covers more time than these samples, the estimate uses the frame time as a lower bound. Do not add the two numbers together.

Only new Direct sessions on either generation are measured. BreRun cannot observe LayeredFS play time or profile changes inside a game. It never counts the wait until the next library visit. **No launch profile** groups sessions with game-managed or unknown user selection. Profiles without a local nickname show a short account ID suffix.

The two alternating files `activity-v1.0` and `activity-v1.1` live in the game's BreRun data folder. They store aggregate times, counts and up to 16 account IDs plus the unassigned row. No nickname is stored. Avoid sharing those files publicly. The existing Direct report worker updates them around 12 seconds into a session, then about once a minute and on a reported exit. An abrupt shutdown can lose the latest interval. Reading the page uses the newest valid checkpoint. If neither file can be validated, BreRun leaves the damaged files in place.

## Check storage and compare files

1. Open **Y → Advanced → SD card storage**. Separate update and DLC archives appear on their own lines. Bundled content counts toward its containing image. Shared packages, missing files and incomplete indexes can make measurements partial.
2. Press **L** in the library storage page for **File review**. **Y** cycles through library order, largest first, newest first and name. Dates show the on-card modification date in UTC. Missing dates sort last. **X** refreshes dates and pending transfers. Changing order or refreshing keeps the highlighted path when available.
3. Press **A** on one complete single-file archive, then **A** on another of the same type. The comparison runs in the background. Press **B** to cancel. Pending files, shared packages and split images cannot be selected for a byte comparison.
4. **Same name** and **Possible copy** are hints. **Verified copy** requires the two files to match byte for byte during that check. **No verified match** can mean different contents, an interrupted read or a changed file. Press **B** to clear the pair and **B** again to go back.

File review cannot delete data. To remove eligible duplicate sources, return to **SD card storage → ZR Duplicates**. Check which file will be kept, mark each unwanted source with **A**, press **X** to review the selection and **X** again to confirm. This screen covers the library. The removal worker verifies the retained copy again. It never uses a prior File review match as permission to delete. Manage separate updates and DLC through **Game content**.
