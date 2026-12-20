#!/usr/bin/env python3
"""List, inspect or undo independent changes on the current branch."""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path


def git(*args, data=None):
    run = subprocess.run(["git", *args], input=data, stdout=subprocess.PIPE)
    if run.returncode:
        raise SystemExit(run.returncode)
    return run.stdout


def text(*args):
    return git(*args).decode().strip()


def history():
    commits = {}
    raw = git("log", "--first-parent", "--reverse", "-z",
              "--format=%H%x00%s%x00%(trailers:key=Change-Key,valueonly,separator=%x20)%x00"
              "%(trailers:key=Needs-Change,valueonly,separator=%x20)%x00%(trailers:key=Undo-Change,valueonly,separator=%x20)").decode()
    fields = raw.split("\0")[:-1]
    for i in range(0, len(fields), 5):
        sha, subject, name, needs, undo = fields[i:i + 5]
        if undo:
            commits.pop(undo, None)
        if name:
            if name in commits or not re.fullmatch(r"[a-z0-9][a-z0-9.-]*", name):
                sys.exit("Duplicate or invalid Change-Key in " + sha)
            commits[name] = sha, subject, set(needs.split())
    return commits


def undo_order(commits, key):
    """Choose the newest eligible change first, including each dependent once."""
    pending = {key}
    while True:
        users = {name for name, (_, _, needs) in commits.items() if needs & pending}
        if users <= pending:
            break
        pending.update(users)

    order = []
    while pending:
        required = set().union(*(commits[name][2] for name in pending))
        for name in reversed(commits):
            if name in pending and name not in required:
                pending.remove(name)
                order.append(name)
                break
        else:
            sys.exit("Dependency cycle in undo plan: " + ", ".join(sorted(pending)))
    return order


def inverse(sha, base, scratch):
    """Apply one complete inverse to the simulated tree, rejecting partial results."""
    if len(text("rev-list", "--parents", "-1", sha).split()) != 2:
        sys.exit("Only single-parent commits can be undone here.")
    flags = ("--no-ext-diff", "--no-textconv", "--no-renames", "--binary", "--full-index")
    delta = git("diff", *flags, sha, sha+"^")
    if not delta:
        sys.exit("This change has no files to undo.")
    # A nearby independent edit may have changed the context of a hunk.
    merged = scratch("apply", "--cached", "--check", data=delta, probe=True) is None
    if merged:
        scratch("apply", "--cached", "--3way", data=delta)
    else:
        scratch("apply", "--cached", data=delta)
    names = ("--name-only", "--no-renames", "-z")
    expected = git("diff", *names, sha, sha+"^")
    if scratch("ls-files", "-u") or scratch("diff", "--cached", *names, base) != expected:
        sys.exit("The change overlaps later work or is partly undone. Review it manually.")
    if merged:
        delta = scratch("diff", "--cached", *flags, base)
    return delta, merged


def simulate(commits, order, head, plan):
    """Carry each result into the next step without writing to the real index."""
    with tempfile.TemporaryDirectory() as work:
        # Keep simulated trees and blobs out of the repository's object store.
        objects = Path(work) / "objects"
        (objects / "info").mkdir(parents=True)
        source = Path(text("rev-parse", "--git-path", "objects")).resolve()
        (objects / "info" / "alternates").write_text(str(source) + "\n")
        env = dict(os.environ, GIT_INDEX_FILE=str(Path(work) / "index"),
                   GIT_OBJECT_DIRECTORY=str(objects))

        def scratch(*args, data=None, probe=False):
            result = subprocess.run(["git", *args], env=env, input=data, capture_output=True)
            if result.returncode:
                if probe:
                    return None
                sys.stderr.buffer.write(result.stderr)
                sys.exit("Could not undo this change cleanly. The original index is unchanged.")
            return result.stdout

        scratch("read-tree", head)
        base = head
        for step, name in enumerate(order, 1):
            if plan:
                print(f"Checking {step}/{len(order)}: {name}", flush=True)
            delta, merged = inverse(commits[name][0], base, scratch)
            if step < len(order):
                base = scratch("write-tree").decode().strip()
        return delta, merged


def main():
    parser = argparse.ArgumentParser(description=__doc__, epilog=(
        "plan KEY previews every required undo in order on a clean branch. "
        "Only undo KEY changes the checkout, one commit at a time."))
    parser.add_argument("action", choices=("list", "show", "check", "plan", "undo"), nargs="?", default="list")
    parser.add_argument("key", nargs="?")
    args = parser.parse_args()
    head = text("rev-parse", "HEAD")
    commits = history()
    if args.action == "list":
        for name, (sha, subject, needs) in commits.items():
            suffix = " [needs " + " ".join(sorted(needs)) + "]" if needs else ""
            print(f"{sha[:10]}  {name:28} {subject}{suffix}")
        return
    if args.key not in commits:
        parser.error("Choose an active change by name using 'list'.")
    sha, subject, _ = commits[args.key]
    if args.action == "show":
        sys.exit(subprocess.run(["git", "show", sha]).returncode)
    # git apply silently skips files outside the current subdirectory.
    os.chdir(git("rev-parse", "--show-toplevel").rstrip(b"\n"))
    plan = args.action == "plan"
    users = [k for k, (_, _, needs) in commits.items() if args.key in needs]
    if users and not plan:
        sys.exit("Other changes still require this one: " + ", ".join(users))
    if text("--no-optional-locks", "status", "--porcelain") or not text("branch", "--show-current"):
        sys.exit("Start on a named branch with a clean index and working tree.")
    for state in ("MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply", "sequencer"):
        if Path(text("rev-parse", "--git-path", state)).exists():
            sys.exit("Finish the current Git operation first.")
    order = undo_order(commits, args.key) if plan else [args.key]
    if plan:
        print("Proposed undo order: " + " -> ".join(order), flush=True)
    delta, merged = simulate(commits, order, head, plan)
    if not plan:
        git("apply", "--check", "--index", data=delta)
    if text("rev-parse", "HEAD") != head or text("--no-optional-locks", "status", "--porcelain"):
        sys.exit("The checkout changed during review. Retry with a clean branch.")
    if plan:
        print("All steps apply cleanly. Nothing changed. Review and test each undo.")
        return
    if args.action == "check":
        method = "Three-way reverse patch" if merged else "Reverse patch"
        print(f"{method} applies cleanly: {args.key}. Rebuild and test after undo.")
        return
    git("apply", "--index", data=delta)
    print(text("commit", "-m", 'Revert "' + subject + '"', "-m", f"This reverts commit {sha}.",
               "-m", f"Undo-Change: {args.key}"))


if __name__ == "__main__":
    main()
