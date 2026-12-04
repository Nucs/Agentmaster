# perfwatch: what Agentmaster costs the PC, measured over hours, read-only

Tools to answer "what are Agentmaster's pressure points: what bloats its memory and commit, what burns its CPU,
what does it write to disk" on the user's REAL machine, without stopping or slowing the app. Built for the
3-hour audit of 2026-12-03 (production 0.8.0.19, 4 windows, 1,193 tabs); its findings are in
[`doc/agentmaster/PRESSURE_POINTS.md`](../../doc/agentmaster/PRESSURE_POINTS.md).

Python 3.8+, standard library only; run every script with `python -I` (nothing beside it is imported). No admin.

## The workflow

1. **Sample for hours:** `python -I sampler.py <out.jsonl> --hours 3.1` (in the background). Every 30 s one
   `NtQuerySystemInformation` call snapshots every process: each Agentmaster instance's WHOLE tree (the GUI, its
   ConPTY hosts, shells, `claude.exe`, MCP servers, the voice worker, the jobs sessions start) split by role, the
   GUI's counters and per-thread CPU, system commit / RAM / kernel pool, disk free. Every second a lighter scan
   records each new process (parent > child, command line) so short-lived ones are counted. Every minute the
   profiles' key files are stat'ed (sizes, mtimes = rewrites); every 5 min the kernel pool by tag and the object
   type census (the Token leak); every 15 / 30 min the profiles' and `~/.claude`'s size by folder. The GUI is never
   suspended or read; files are only stat'ed. The sampler's own cost: ~40-80 ms of CPU per 30-s tick.
2. **Summarise:** `python -I analyze.py <out.jsonl> [--exclude-session <claude pid>] [--from HH:MM --to HH:MM]`
   prints the system trend and token-leak rate, each tree's commit and roles, CPU and I/O by role, the GUI's
   counters, I/O rates and its busiest threads, which profile files are rewritten how often, the process-birth
   rate by kind, the Claude sessions' heartbeat states with the commit they hold, and the folder sizes. Pass the
   pid of the `claude.exe` running the measurement so its own sampler and experiments leave the dev tree.
3. **What the GUI's commit IS:** `python -I vadmap.py <pid>` walks the address space (VirtualQueryEx, no pause)
   and splits the committed bytes into heap segments / heap large blocks / thread stacks / other private
   allocations grouped into size families / mapped files / pagefile-backed sections / images. If the heap is
   the bulk, continue with [`tools/leakhunt`](../leakhunt/README.md): `snapdump` (a PSS snapshot, ~0.1 s pause),
   `heapcensus` (vftable census), `segheap.py` (live blocks and classes). Then `blockkinds.py <dump> <blocks.tsv>
   <segheap.py>` says what the vftable-less blocks are (text, pointer structures, numbers) and which strings
   fill them.
4. **The kernel token leak:** `python -I tokleak.py count` (Token objects vs handles), `tokleak.py suite`
   (which workload leaks: MSYS bash command execution does, ~2.5-4 tokens per command), `tokleak.py statusline
   <transcript>` (one Claude Code statusline render: ~14 tokens).

## Files

| File | What it is |
|---|---|
| `sampler.py` | the multi-hour sampler (JSONL record kinds: fast, proc, birth, thread, files, slow, folders, claude, error) |
| `analyze.py` | the summary of a capture |
| `vadmap.py` | a live process's commit by region kind, heap segment, stack and allocation family |
| `blockkinds.py` | what a dump's vftable-less heap blocks hold, by size |
| `tokleak.py` | Token objects per workload (the kernel token leak's cause) |
| `lagmine.py` | a profile's historical UI waits (hooks.log's `[ui-latency]` lines, 1 s+ and 100 ms+) attributed to the tags and `[nav]` actions logged inside each: `python -I lagmine.py <profile>\hooks.log out.tsv` |
| `walrate.py` | what a live SQLite store writes (KB a minute, commits a minute), counted from its `-wal` file's frames without opening the database: `python -I walrate.py <profile>\messaging\telegram\state.db-wal 240` |

## Traps met while building these

- **The GUI's I/O counters include pipes and sockets**, and its reads come in bursts: a 30-s mean of
  `ReadTransferCount` says little; `analyze.py` prints the window's total and the sampler's rows keep every
  30-s delta. Disk WRITES are best attributed by the files' rewrite counts (a whole-file rewrite of 1.1 MB, four
  times a minute, is the Telegram bot's `state.json`).
- **`SystemExtendedProcessInformation`'s `Win32StartAddress` reads 0** for these threads on 26200; name the
  busy threads with `tools/stacksnap.exe top <pid>` instead (it needs the build's PDBs: a build-server layout
  has none - fetch its `symbols-zip`; a worker2 build `x…` needs the site's API when the local `amb.exe` predates
  worker2).
- **Kernel token counts wobble by +-100 within seconds** and climb ~3-5/s from the whole machine: measure a
  workload against an idle control window of the same length (tokleak.py does), never against a single
  before/after pair. Calibrating first mattered: every token, packaged or not, costs ~4 `SeAt` pool allocations,
  so the SeAt/Toke ratio says nothing about which processes leaked.
- **A heap dump of the GUI holds the user's environment** (API keys included: every tab keeps a copy) and their
  transcripts: write it to Q:, never print block contents unmasked, delete it when done.
- `check-docs.py` (the documentation hook) skips the session scratchpad: check a script after copying it into
  the repo, by feeding the hook's JSON payload on stdin.
