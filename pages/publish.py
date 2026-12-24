#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Eli Belash
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Agentmaster - publishes the project's web pages: the COMMITTED folders of pages/ become the gh-pages branch, which GitHub Pages serves.

  python pages/publish.py            says what would change, and changes nothing
  python pages/publish.py --push     publishes it, and waits until the site shows it

A published page serves every installed Agentmaster at once, older ones too (pages/README.md), so what goes out is a commit, never the
working files, and only the folders named in SITE. The branch is built from git's own objects: the checkout, its index and the current
branch are not touched, so other work in the same folder goes on undisturbed.
"""
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

# What the site holds. A folder that is not named here (the tests, this script) is never published.
SITE = ("voice2text",)
BRANCH = "gh-pages"
REMOTE = "origin"
# The project's own repository: a checkout whose "origin" is another one (a fork, or Windows Terminal itself) publishes nothing by mistake.
REPOSITORY = "Nucs/Agentmaster"
ADDRESS = "https://nucs.github.io/Agentmaster/"
# GitHub needs about a minute from a push to a changed site; much longer means that its build failed.
PATIENCE_S = 300

ROOT = Path(__file__).resolve().parent.parent


def git(*args, given=None):
    """Runs git in the repository.

    :param args: The command and its arguments.
    :param given: Bytes for its standard input (None = nothing).
    :returns: What it printed, without the last line break.
    :raises SystemExit: When git fails, with what it said: every step after it would work on something else than meant.
    """
    r = subprocess.run(["git", "-C", str(ROOT), *args], input=given, capture_output=True)
    if r.returncode:
        sys.exit(f"git {' '.join(args[:2])} failed: {r.stderr.decode('utf-8', 'replace').strip()}")
    return r.stdout.decode("utf-8").rstrip("\n")


def site_tree():
    """Builds the site's folder tree out of the last commit.

    :returns: The tree's object name.
    :raises SystemExit: When a published folder has uncommitted changes: what goes live must be found in the history afterwards.
    """
    changed = git("status", "--porcelain", "--", *(f"pages/{folder}" for folder in SITE))
    if changed:
        sys.exit(f"Not committed yet, so not published:\n{changed}")
    # .nojekyll: without it GitHub runs the files through Jekyll, which leaves out everything whose name starts with "_".
    entries = [f"100644 blob {git('hash-object', '-w', '--stdin', given=b'')}\t.nojekyll"]
    entries += [f"040000 tree {git('rev-parse', f'HEAD:pages/{folder}')}\t{folder}" for folder in SITE]
    return git("mktree", given=("\n".join(entries) + "\n").encode("utf-8"))


def published():
    """The commit the site shows now.

    :returns: Its name, with its objects fetched; "" when nothing was ever published.
    :raises SystemExit: When the remote cannot be asked.
    """
    line = git("ls-remote", REMOTE, f"refs/heads/{BRANCH}")
    if not line:
        return ""
    git("fetch", "--quiet", "--no-tags", REMOTE, f"refs/heads/{BRANCH}")
    return line.split()[0]


def shown(path, want):
    """Whether the site shows a file as it was published.

    :param path: The file, from the site's root.
    :param want: Its bytes.
    :returns: True when the site answers with exactly these bytes.
    """
    request = urllib.request.Request(f"{ADDRESS}{path}?{time.time_ns()}", headers={"User-Agent": "pages-publish", "Cache-Control": "no-cache"})
    try:
        with urllib.request.urlopen(request, timeout=20) as answer:
            return answer.read() == want
    except (urllib.error.URLError, OSError):
        return False  # not there yet, or no connection for a moment: the caller asks again


def main():
    """Shows, and with --push publishes, what the last commit's pages change on the site.

    :returns: The exit code: 0 = published, or nothing to do; 1 = pushed, but the site does not show it yet.
    :raises SystemExit: For anything that keeps it from being published.
    """
    extra = [a for a in sys.argv[1:] if a != "--push"]
    if extra:
        sys.exit(f"Unknown: {' '.join(extra)}\n\n{__doc__}")
    where = git("remote", "get-url", REMOTE)
    if REPOSITORY.lower() not in where.lower():
        sys.exit(f'"{REMOTE}" is {where}, not {REPOSITORY}')
    tree, before = site_tree(), published()
    if before and git("rev-parse", f"{before}^{{tree}}") == tree:
        print(f"{ADDRESS} already has everything")
        return 0
    print(git("diff-tree", "-r", "--stat", before, tree) if before else git("ls-tree", "-r", "--name-only", tree))
    if "--push" not in sys.argv:
        print("\nNothing was changed. --push publishes it.")
        return 0
    source = git("rev-parse", "--short=9", "HEAD")
    commit = git("commit-tree", tree, *(["-p", before] if before else []), "-m", f"pages: {', '.join(SITE)} as of {source}")
    # No force: when somebody published in between, git refuses, and the next run starts from what they published.
    git("push", "--quiet", REMOTE, f"{commit}:refs/heads/{BRANCH}")
    print(f"pushed {commit[:9]} to {BRANCH}; waiting for the site")
    waits = {f: (ROOT / "pages" / f).read_bytes() for f in git("ls-tree", "-r", "--name-only", tree).splitlines() if f != ".nojekyll"}
    end = time.monotonic() + PATIENCE_S
    while time.monotonic() < end:
        waits = {f: b for f, b in waits.items() if not shown(f, b)}
        if not waits:
            print(f"{ADDRESS} shows it")
            return 0
        time.sleep(5)
    print(f"Still not shown after {PATIENCE_S} s: {', '.join(waits)}. Look at the repository's Pages settings and its last Pages build.")
    return 1


if __name__ == "__main__":
    # line_buffering: the wait for the site takes a minute, and a log of it must show each line when it happens.
    sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
    sys.exit(main())
