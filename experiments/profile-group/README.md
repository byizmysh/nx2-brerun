# BreRun Profile Lab (experimental)

This standalone homebrew application records a round number and its token count as one group. It owns its files under `sdmc:/switch/brerun-profile-lab/profiles/<account UID>/`. Choose an account with Left or Right and press A to write both values. Y reopens the store. A valid group has three tokens per round. X reclaims abandoned private writes and older complete generations, keeping the two newest intact ones.

Extract the separate experimental ZIP to the root of microSD. In Homebrew Menu open `/switch/brerun-profile-lab/brerun-profile-lab.nro`. In IZ2S open **BreRun Profile Lab**. The stable game launcher and its nx2-flow save module have separate installation directories. Profile Lab operates only on its own sample data.

## Application integration

A cooperating application links `group.cpp` and includes `group.h`. Create a private directory for one profile. Call `pg_open` and retain the returned view while reading that group. Each `pg_read` verifies the named file. Treat its output as usable only on success. Use `pg_commit(view, files, count)` to submit the full replacement group at a point where the application owns stable bytes for every file. An empty group is valid. Omission removes a logical filename in the new view. Release views with `pg_close`. After a competing commit or uncertain publication, reopen before deciding whether to retry.

The library writes the group to a private directory, synchronizes its files and records the logical paths, lengths and SHA-256 values in a checksummed manifest. After verifying the files it publishes the complete directory under a new generation name on the same filesystem. A reader validates each candidate and opens the newest intact group. Previous generations stay available during publication. Paths are limited to 512 UTF-8 bytes, groups to 1024 files and each file to the FAT32 file-size limit. Reserve space for the whole new group. Run `pg_compact_offline` only with exclusive ownership of the store and all readers and writers closed.

The original nx2-flow stand-in accepts filesystem Commit and gives games SD-backed file objects. An already opened object continues to refer to its original file after a directory rename. Arbitrary games provide no documented interface here to pause outstanding writes and submit one complete group. This experiment supplies that boundary in the application that owns the data. A hardware test should check both reported values after an ordinary exit and reopening. Host process termination exercises the publication and recovery logic. SD controllers and FAT metadata can also lose data during a physical power cut.

Build the separate NRO and ZIP with `bash experiments/profile-group/build.sh /path/to/output` using the project's devkitA64 and libounce installation. Run `python3 tests/series_profile_group.py` for synthetic host crash tests.
