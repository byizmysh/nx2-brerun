# Save slot and recovery

BreRun chooses the existing game data folder and passes `save-lfs-<slot>` to the nx2-flow module. The path passed to the game starts at the SD root. The module appends the profile UID as 32 lowercase hexadecimal digits, high half first. A different game or slot therefore has its own save directory even when it uses the same donor.

A direct SD session takes a verified copy of the slot's profile directories before launch. The slot can change while the game runs. The card has no system save journal, so an interrupted multi-file save can be incomplete.

Reopen BreRun after leaving the game. It restores the staged game files and compares the donor's logical saves for a direct SD session. A legacy swap also needs this recovery to return the donor's original saves. A runtime status file from an older BreRun installation describes that earlier session.

To check persistence, save a visible change, close the game, and reboot before reopening BreRun. Use the same profile and slot on the next launch.
