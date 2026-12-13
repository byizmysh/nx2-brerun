# Save slot and recovery

BreRun selects `contents/<TitleID>/saves/slot-<N>` under its active data folder. Each profile has a directory named by its 32-digit lowercase hexadecimal user ID, high half first. A different game or slot has its own directory even with the same donor.

For a native Switch 2 game running through another Switch 2 game with direct microSD saves, the game can also use `device/` inside the slot. This folder is shared by the users of that slot. It appears when the game requests shared data. Changing profiles keeps shared data available. Changing slots isolates both shared and profile data. The direct loader has separate slots.

A direct SD session takes a verified copy of the slot's profile directories and any shared data before launch. The slot can change while the game runs. The card has no system save journal, so an interrupted multi-file save can be incomplete.

Reopen BreRun after leaving the game. It restores the staged game files and compares the donor's logical saves for a direct SD session. A legacy swap also needs this recovery to return the donor's original saves. A runtime status file from an older BreRun installation describes that earlier session.

To check persistence, save a visible change, close the game and reopen BreRun to finish recovery. Launch again with the same profile and slot. The launch report records the requested route. Only a successful load in the game confirms persistence.
