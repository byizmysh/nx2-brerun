# Development versions

Each independent change and its regression test share a commit with a unique
`Change-Key` trailer. Use a `Needs-Change` trailer for each prerequisite.
Keep version bumps in separate commits. Annotated version tags identify
builds and include the SHA-256 of their NRO.

Use `git changes list` in the development checkout. In other clones use
`python3 tools/changes.py list` or configure the alias locally.

```sh
git config --local alias.changes '!python3 tools/changes.py'
git changes list
git changes show library-themes
git changes check library-themes
git changes plan prepared-storage-usage
```

Use `check` to see whether a single change can be undone right now. Use
`plan` to preview a whole dependency chain before touching any files. For
example, removing `prepared-storage-usage` requires removing
`game-cache-usage` first. The plan applies each inverse in order in a
temporary Git index. It stops at the first conflict and leaves the branch,
working tree and real index alone. Run these commands from any directory
inside the repository.

To remove a single change from a clean branch, run
`git changes undo library-themes`. For a longer chain, review the plan
and undo one item at a time in the printed order.
This creates a commit, keeping later work and version numbers intact.
Review the diff, rerun affected tests, then assign a fresh build number.
If a nearby edit changed the patch context, BreRun tries a three-way merge in
a temporary Git index. The result must touch exactly the original set of files
and pass a fresh patch check. A dependency, conflict or missing file change
stops the operation before it writes to your checkout. Review those commits
together. A clean patch alone cannot prove runtime compatibility.

`git log --first-parent --oneline v1.1..HEAD` lists all commits in the
series, including undone changes. Use `git tag -l 'v1.1-*' --sort=version:refname`
for builds and `git show --no-patch v1.1-1` for one build.
