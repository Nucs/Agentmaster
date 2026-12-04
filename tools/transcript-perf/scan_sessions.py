"""Rank Claude Code transcripts by size, turns and recorded edits, to pick test sessions for the Diff tab.

A "turn" here is a top-level user prompt the user typed (a `user` line whose content is the person's text, not a
tool result, not a sidechain, not a command echo).  An "edit" is an Edit / MultiEdit / Write / NotebookEdit tool_use.
Prints the top sessions by edits among those with at least MIN_TURNS turns, plus the biggest files overall.
"""
import json
import os
import sys

ROOT = os.path.expanduser("~/.claude/projects")
MIN_TURNS = int(sys.argv[1]) if len(sys.argv) > 1 else 50
EDIT_TOOLS = {"Edit", "MultiEdit", "Write", "NotebookEdit"}


def scan(path):
    """Count one transcript's typed prompts, recorded edits, Bash calls and lines; a line that is not JSON is skipped.

    Args:
        path: the transcript (.jsonl) to read, whole, line by line.

    Returns:
        (turns, edits, bash, lines).

    Raises:
        OSError: the file cannot be opened or read (the caller reports it and goes on).
    """
    turns = edits = bash = lines = 0
    with open(path, "rb") as f:
        for raw in f:
            lines += 1
            # Cheap prefilters: most lines are assistant/tool traffic.
            if b'"type":"user"' not in raw and b'"tool_use"' not in raw:
                continue
            try:
                obj = json.loads(raw)
            except Exception:
                continue
            t = obj.get("type")
            if t == "user" and not obj.get("isSidechain") and not obj.get("isMeta"):
                msg = obj.get("message") or {}
                content = msg.get("content")
                if isinstance(content, str):
                    if not content.startswith("<command-") and not content.startswith("<local-command"):
                        turns += 1
                elif isinstance(content, list):
                    texts = [c for c in content if isinstance(c, dict) and c.get("type") == "text"]
                    results = [c for c in content if isinstance(c, dict) and c.get("type") == "tool_result"]
                    if texts and not results:
                        turns += 1
            elif t == "assistant":
                msg = obj.get("message") or {}
                for c in msg.get("content") or []:
                    if isinstance(c, dict) and c.get("type") == "tool_use":
                        name = c.get("name")
                        if name in EDIT_TOOLS:
                            edits += 1
                        elif name == "Bash":
                            bash += 1
    return turns, edits, bash, lines


def main():
    """Scan every transcript of 2 MB or more under ~/.claude/projects and print the two rankings (see the module comment).

    A file that cannot be read is reported on stderr and left out; nothing is written anywhere.
    """
    rows = []
    for proj in os.listdir(ROOT):
        pdir = os.path.join(ROOT, proj)
        if not os.path.isdir(pdir):
            continue
        for name in os.listdir(pdir):
            if not name.endswith(".jsonl"):
                continue
            path = os.path.join(pdir, name)
            try:
                size = os.path.getsize(path)
            except OSError:
                continue
            if size < 2_000_000:
                continue  # a 50-turn working session is never this small
            try:
                turns, edits, bash, lines = scan(path)
            except Exception as exc:  # unreadable file: report and go on
                print("skip", path, exc, file=sys.stderr)
                continue
            rows.append((size, turns, edits, bash, lines, proj, name))
    print("== sessions with >= %d turns, by edits ==" % MIN_TURNS)
    for r in sorted((r for r in rows if r[1] >= MIN_TURNS), key=lambda r: -r[2])[:25]:
        print("%7.1f MB  turns=%4d edits=%5d bash=%5d lines=%6d  %s/%s" % (r[0] / 1e6, r[1], r[2], r[3], r[4], r[5], r[6]))
    print("== biggest files ==")
    for r in sorted(rows, key=lambda r: -r[0])[:15]:
        print("%7.1f MB  turns=%4d edits=%5d bash=%5d lines=%6d  %s/%s" % (r[0] / 1e6, r[1], r[2], r[3], r[4], r[5], r[6]))


main()
