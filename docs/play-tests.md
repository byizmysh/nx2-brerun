# Compatibility history

Open **Diagnostics → Compatibility history** from the options for a game with a known title ID. Record the observation while you are still using the same host and game version.

1. Press **Y** to select Direct or LayeredFS. Pick the mode you actually tested. Switching modes clears the result you were about to record.
2. Use **L** or **R** to pick the furthest result you verified. For example, choose **Saved in game** after saving. Choose **Reloaded save** only after restarting and confirming that the game loaded your progress.
3. Press **A** to record the result. Press **B** to leave without adding a result.
4. Use **X** to export the visible history to the diagnostic export folder. Open **Compatibility history** from general Diagnostics to view or export results for all games.

The latest 128 reports across all games are stored in `play-tests.txt` in the BreRun data directory. Each row includes the title ID, name, platform, source type, library version and revision, selected launch mode, host program ID, BreRun build, result and time if available. The library version and host are read when you record the result. They cannot establish which update, profile or host was running earlier. A zero host ID means the host was unknown.

Results stay on the microSD card. BreRun does not infer a result from a launch request, publish your history, change settings or mark shortcuts as confirmed. Review the exported file before sharing it.

If BreRun cannot validate the history, it leaves the file in place. Back up the data folder before trying to recover an older copy. A previous copy is read when a replacement was interrupted and the main file is missing.
