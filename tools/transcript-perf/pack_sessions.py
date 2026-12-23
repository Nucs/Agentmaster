"""Pack the chosen test sessions (each transcript plus its <sid>/ folder: subagents, tool results) into one zip.

The zip keeps the layout under ~/.claude/projects, so the guest unpacks it straight into its own
C:\\Users\\<user>\\.claude\\projects and Claude Code's (and Agentmaster's) readers find every file where they expect it.
Usage: pack_sessions.py <out.zip> <project/sid> [<project/sid> ...]
"""
import os
import sys
import zipfile

ROOT = os.path.expanduser("~/.claude/projects")


def main():
    """Write the zip named by argv[1] with every session named after it; print each one packed and the zip's size.

    Raises:
        FileNotFoundError: a named transcript does not exist (nothing after it is packed; the zip stays incomplete).
        ValueError: a session argument has no "/" between its project and its id.
    """
    out = sys.argv[1]
    with zipfile.ZipFile(out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for ref in sys.argv[2:]:
            project, sid = ref.split("/", 1)
            transcript = os.path.join(ROOT, project, sid + ".jsonl")
            z.write(transcript, arcname=f"projects/{project}/{sid}.jsonl")
            folder = os.path.join(ROOT, project, sid)
            if os.path.isdir(folder):
                for base, _dirs, files in os.walk(folder):
                    for name in files:
                        full = os.path.join(base, name)
                        rel = os.path.relpath(full, os.path.join(ROOT, project))
                        z.write(full, arcname=f"projects/{project}/{rel}".replace("\\", "/"))
            print("packed", ref, flush=True)
    print("zip bytes", os.path.getsize(out))


main()
