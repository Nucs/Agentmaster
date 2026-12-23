# transcript-perf: how long the transcript overlay takes on a huge session, and where the time goes

The kit behind [`doc/agentmaster/TRANSCRIPT_PERF.md`](../../doc/agentmaster/TRANSCRIPT_PERF.md) (2026-12-04, the owner's
"On worker2 measure how long it takes to load a diff of a 50+ turns session … find all hotspots with huge sessions"). It
times real opens of Show Transcript in a disposable Windows desktop (the claude-desktops fleet), records WPR CPU traces
around them, and turns a trace into a symbolized text profile on this PC. Nothing here touches the owner's own instances.

Its sibling [`tools/xaml-comptree-probe`](../xaml-comptree-probe/README.md) rebuilds the Diff tab's page alone in a XAML
island, to test a remedy without building the app.

## The workflow

1. **Pick sessions** (this PC): `python -I scan_sessions.py 50` ranks every transcript of 2 MB or more under
   `~/.claude/projects` by its recorded edits among those with at least 50 typed prompts, and lists the biggest files.
2. **Pack them**: `python -I pack_sessions.py <out.zip> <project>/<sid> …` zips each transcript with its `<sid>\` folder
   (subagents, tool results) under `projects/…`, ready to unpack into the guest's `%USERPROFILE%\.claude`.
   ⚠ Transcripts hold the owner's work: put them only in a desktop made for the measurement, and delete it (with its
   persist folder) afterwards.
3. **A desktop**: `create_desktop(name, os="windows", host="worker2", memory_gb=16, cpus=8, width=1920, height=1080)`.
   Put the build's portable zip into its persist folder (on worker2 straight from the build store:
   `ssh worker2 'pct pull 903 /srv/buildserver/store/builds/<id>/Agentmaster_0.0.1.0_x64.zip <persist>/apps/am-portable.zip'`,
   then `chown -R 100000:100000`), the sessions zip beside it (`scp`), and `guest\*.ps1` into `<persist>\perf\`.
4. **The guest** (`run_command`): unpack the build to `C:\amx`, REMOVE its `.portable` marker (no install question, no
   update check: the e2e provisioning's recipe), unpack the sessions into `C:\Users\Docker\.claude`, launch
   `Agentmaster.exe` with `AGENTMASTER_PROFILE=C:\amprof`, maximize the window, turn the side panel's **Closed** list on
   and wait until it says the session index is complete. A never-opened session's closed card opens its transcript on a
   click (no Claude Code needed in the guest).
5. **Time opens**: write a queue (`guest\queue.example.txt`: `<key> <level> <label> [etw] [timeout]`) to `C:\perf\queue.txt`
   and start `guest\batch.ps1` hidden; it runs `guest\run.ps1` once per line and logs headline numbers to
   `C:\perf\out\batch.log`. Each run writes `<label>.txt`: the click → overlay → first "Laying out" (the off-thread render
   landed) → "… rendered in" (every block built) times, the UI thread's CPU over the run, the memory after it, every
   status text with its time, the hooks.log lines the run wrote, and - for the run after a big one - how long closing the
   previous view froze the window (WM_NULL pings). With `etw`, the run sits inside `wpr -start CPU -filemode` and the
   compressed trace lands in `Z:\perf\etl\`.
6. **Profile a trace** (this PC): copy the `.etl` out (`scp worker2:<persist>/perf/etl/<label>.etl Q:\etl-traces\`) and run
   ```
   dotnet run etlprof.cs -- Q:\etl-traces\<label>.etl Q:\etl-traces\reports\<label> [--top-threads 3] [--tid T]
          [--focus "HWCompTreeNodeWinRT::UpdateTreeChildren"] [--focus-depth 5] [--from S --to S]
   ```
   (the unpacked .NET 10 SDK: `Q:\tools\dotnet-10.0.404\dotnet.exe` with `DOTNET_ROOT` set to its folder). The report gives
   each thread's CPU, then per chosen thread a 1-s timeline, the hottest functions by self and by inclusive time, the
   hottest modules, the innermost frame of OUR code under each sample, and per `--focus` function its own per-second CPU
   (a cost that grows with the work done shows here) and the callee chains below it. Symbols: the build's own PDBs
   (`--sym`, default `Q:\buildserver\out\x20261204-2\symbols` - fetch another build's with `amb fetch <id> --kind
   symbols-zip`) and Microsoft's public server through `Q:\etl-sym` (the first run downloads ~1 GB of PDBs for the images
   Agentmaster loads; later runs take ~30 s).
7. **A close's profile**: with a big view open and built, `guest\close-trace.ps1 -Label <name>` records a trace around one
   backdrop click that closes it.
8. **Who calls a hot function**: `python -I callers.py <report>.<tid>.folded.txt "<function>" [depth] [rows]` sums the
   caller chains above it (the analyzer's `--focus` shows the callees below). It is how the close's
   `CMultiParentShareableDependencyObject::RemoveParent` was traced to `CFrameworkElement::ResetReferenceFromChild`: every
   line letting go of the shared brushes.
9. **The other measurements** on a built view: `guest\scroll-test.ps1` (real wheel notches, the UI CPU per notch),
   `guest\click-freeze.ps1` (a click on a header button - the ↵ wrap toggle by default - and the freeze it causes);
   `guest\sequence.ps1` is the 2026-12-04 run's last steps in one go.

## Files

| File | What it is |
|---|---|
| `scan_sessions.py` | ranks local transcripts by size, typed prompts, recorded edits and Bash calls |
| `pack_sessions.py` | zips chosen sessions (transcript + `<sid>\` folder) for a guest |
| `guest\run.ps1` | ONE timed open: writes the tab to open at into the profile's settings.json, clicks the session's closed card, follows the overlay's status by UI Automation, optionally inside a WPR trace; measures the previous view's close first |
| `guest\batch.ps1` | runs a queue of `run.ps1` lines, skipping finished ones, logging headline numbers |
| `guest\queue.example.txt` | the queue of the 2026-12-04 measurement |
| `guest\close-trace.ps1` | a WPR trace around one close of a built view |
| `guest\scroll-test.ps1` | real wheel notches over a built view: the UI thread's CPU per notch and a WM_NULL after each |
| `guest\click-freeze.ps1` | one click on a header button (the ↵ wrap toggle by default) and the freeze it causes |
| `guest\sequence.ps1` | the 2026-12-04 run's last steps in one go (a traced giant render, a rebuild, scroll, wrap off / on, a traced close) |
| `callers.py` | the caller chains of one function in an analyzer's folded-stacks file |
| `guest\uia-listener.ps1` | an assistive UI Automation client (structure, property and focus events on the whole window) to run beside a timed open |
| `etlprof.cs` | the trace analyzer: a .NET 10 file-based app over Microsoft.Windows.EventTracing.Processing.All 1.12.10 |
| `NuGet.config` | nuget.org for the analyzer (the repository's root NuGet.config clears it and puts packages on K:) |

## Traps (each cost a failed run)

- **Never search the UI Automation tree of a window holding a built transcript, and never search for something absent.**
  `FindFirst(Descendants, …)` that finds nothing walks the whole tree through XAML's quadratic sibling walk (UI_THREAD.md
  §16); one started right after a big Diff view closed ran for 10+ minutes holding ~35 % of the UI thread. `run.ps1`
  searches only right after its click, while the overlay is up and its body empty, keeps whether the overlay is open in a
  file (`C:\perf\overlay-open.flag`), caches the cards' spots (`C:\perf\cards.json`) and closes by a backdrop click.
- **A UI Automation hit test does not reach into the XAML island:** `AutomationElement.FromPoint` answers the top-level
  window.
- **PowerShell 5.1 + `2>&1` on a native command + `$ErrorActionPreference = 'Stop'`** turns the command's stderr (wpr's
  "no recording") into a terminating error; the hidden run died with no trace. The wpr calls run under `Continue`, and
  `run.ps1` writes any terminating error into its result file (`trap`).
- **`powershell -File` binds an array argument as its first element only**: pass lists as one separated string.
- **The settings document is `{"writer":…,"version":1,"settings":{…}}`**: a top-level `transcriptOverlayLevel` is kept as
  residue and read by nothing; `run.ps1` rewrites the first occurrence (the one inside `settings`).
- **The same open varied 120–224 s on worker2** (the one traced run was the fast one; WPR does not change the timer
  resolution, 15.625 ms either way): time each case at least twice.
