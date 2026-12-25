# Agentmaster CLI (`agentmaster <verb>`)

> Make the fleet **queryable from the commandline** — list every window, tab and session, and
> introspect any one of them deeply enough that an AI agent understands *what is going on inside a
> tab* without ever seeing the UI. Plus a small, reversible **control** surface (`restore` /
> `archive`).

This is the textual twin of the Manager UI: the Triage Board, the per-tab overlay, and the Auto
Testing queue, rendered as JSON (for agents) or a compact human table. It is built to **always
work** — app running or not — by reading the *same persisted + OS-observable state the Fleet
Observer already trusts*, never by depending on a live process to answer a query.

Related: [`DESIGN.md`](DESIGN.md), [`OBSERVER.md`](OBSERVER.md) (the pull model this reuses),
[`SESSIONS.md`](SESSIONS.md) (the on-disk `~/.claude` map + `TranscriptStore`),
[`STATE.md`](STATE.md), [`PROFILES.md`](PROFILES.md) (per-install state dir the CLI resolves).

---

## 1. The constraint that shapes the transport

Three facts decide the architecture:

1. **The app exe is GUI-subsystem.** `Agentmaster.exe` (the GUI binary — the alias target's forward; named `WindowsTerminal.exe` pre-rename) cannot write
   to the caller's stdout — the shell does not wait on a GUI child, so any `AttachConsole` output
   races the next prompt. This is *why* `wt.exe` never returns query output. A queryable CLI must be
   a **console-subsystem** binary. (Since 2026-10-23 the app exe still answers a CLI
   call that reaches it, by starting that console CLI on the caller's handles: §2a. Callers that
   wait for a GUI program get the full answer there.)
2. **Single-instance handoff is one-way.** `acquireMutexOrAttemptHandoff` (`WindowEmperor.cpp`) sends
   `WM_COPYDATA` then `TerminateProcess`es — there is **no response channel** back to the caller.
3. **State is split.** The live `SessionRegistry` + `ProcessObserver` tables are in-process only —
   but the engine's primitives are **pure C++ and already standalone** (`ProcessInspect` reads PEBs,
   `TranscriptStore` reads conversations, `Persistence` reads the fleet store `sessions.db` (read-only; `FleetDb.cpp`) / `windows/*.json`).
   The test harness links them with no app. So most of "what's going on" is reconstructable
   **without** the app running.

## 2. Transport: overload the alias shim (minimal, always-works)

The execution alias `agentmaster.exe` / `agentmasterdev.exe` already targets the tiny **`wt` launcher
shim** (`src/cascadia/wt/shim.cpp`), not the GUI — it just `CreateProcessW`s `Agentmaster.exe`
and exits. Defterm/COM handoff targets `Agentmaster.exe` *directly* (manifest `com:ComServer`),
so it is untouched by anything we do to the alias. The shim is the seam.

**Change:** the alias-target launcher is `/SUBSYSTEM:CONSOLE` and decides by the command line (§2d has the whole rule):

```
wmain:
  the CLI's call? → exec agentmaster-cli.exe on THIS console, wait, return its exit code     # CLI
  else            → CreateProcessW(Agentmaster.exe, <forward argv verbatim>) detached          # GUI (unchanged)
```

- A verb invoked **from a shell** attaches to the existing console → synchronous, ordered stdout
  (the shell waits for a console child). No flash.
- The **only** no-console caller of the alias is our own `reopen` `ShellExecute`, where no human is
  watching a console; a one-line `GetConsoleProcessList()==1 → FreeConsole()` guard removes even that
  sub-perceptible flash before forwarding.
- Start-menu / taskbar / `shell:appsFolder` activate the `App` entry directly (not the alias);
  defterm uses the COM server directly. Neither regresses.

The forward path stays **byte-for-byte** the default for everything that is not the CLI's, so the
launch path, single-instance handoff, and defterm are preserved. The launcher delegates verbs to a
separate **`agentmaster-cli.exe`** (console; links only the pure-C++ `AgentMaster/*.cpp`) so engine
deps never load on a plain window launch.

The rule lives in ONE header-only file, `AgentMaster/CliDispatch.h`, which the shim and the app exe both
include (§2a), and the CLI too for its list of verbs: add a new verb there, and all three know it.

## 2a. The app exe answers a CLI call too (unpackaged installs; 2026-10-23)

**The incident (2026-10-23).** Two `agentmaster show a77419cf` calls from a Claude session put two
"Agentmaster — profile in use" dialogs on the user's screen. An install of v0.8.0 for all users was
in `C:\Program Files\Agentmaster` (made 2026-10-22), and its folder is on the machine PATH, which
Windows searches before the user PATH that holds the package's `agentmaster` alias. So `agentmaster`
found `Agentmaster.exe`, the app itself. An unpackaged copy has a single-instance identity of its own
(the exe-path hash in `WindowEmperor::HandleCommandlineArgs`), so it did not hand the command line to
the running package: it started a SECOND app on the user's profile, which stopped at the
profile-in-use warning. A Yes would have run two instances on one profile, and the app would then
have read `show a77419cf` as a new tab's command line. Every unpackaged install whose folder is on
PATH behaves the same: the per-user install (`~\.agentmaster\bin`), the one for all users, and a
portable folder someone added (PROFILES.md §2b).

**The fix.** `wWinMain` (`WindowsTerminal/main.cpp`) first calls `CliDispatch::TryRunCliCall`,
before the architecture check, COM, the single-instance hand-off, the install question and the
profile. A CLI call (§2's rule, from the shared header) runs the `agentmaster-cli.exe` beside the
exe with the caller's arguments unchanged, waits, and exits with its exit code. The app is never
started for a CLI call: when the CLI cannot be started, one line on the caller's error handle says
why, and the exit code is 1 (the shim's value). Any other command line starts the app as before.

Where the CLI's output goes (`PlanCliLaunch`; the app exe owns no console of its own):

| The caller | The CLI's output | Creation flags |
|---|---|---|
| passed standard handles and has a console (bash, Python, Node, a redirect or a pipe in a terminal) | the caller's handles | none: the shared console |
| passed handles and has no console (pythonw, a scheduled task) | the caller's handles | `CREATE_NO_WINDOW` |
| has a console and passed no handles (cmd.exe, PowerShell's own console) | that console, through inheritable `CONIN$` / `CONOUT$` | none |
| neither (the Run box, a shortcut) | a console window of the CLI's own, closed when it ends, like the package's launcher started the same way | `CREATE_NEW_CONSOLE` |

**Who waits** (measured 2026-10-23 with a GUI-subsystem stand-in built on the header and a fake
CLI that exits 42). bash (Git Bash, Claude Code's Bash tool), Python's `subprocess`, Node and
`cmd /c` wait for the GUI exe and get the output and the exit code, also through a redirect, with
quoted arguments kept. An interactive cmd.exe does not wait, and PowerShell waits only when the
output is piped on: `& agentmaster show x | Out-String` waits, while a plain call and
`$o = & agentmaster show x` return at once with no output and no `$LASTEXITCODE` (the CLI still runs
and writes to the console). `agentmaster-cli <verb>`, the console CLI in the same folder on PATH, has no
such limit. The table's last row was not run live: it would open a window on the user's screen.

**`agentmaster.com`** (2026-12-25). The portable zips ship the console launcher a second time under that
name (`build/scripts/New-UnpackagedTerminalDistribution.ps1`). cmd.exe and PowerShell look for a `.com`
before the `.exe`, so there `agentmaster <verb>` runs a console program: it waits, the output can be
captured, the exit code arrives (tried with a copy made by hand in a Windows desktop; no zip built with
the script's change was tried yet). bash and `CreateProcess` callers still find the `.exe`, which waits for the CLI as
above. The zip's manifest lists the file, so an install made from an older zip gets it with its next update, and an
uninstall removes it.

## 2b. Every dialog is echoed to the command's console (2026-10-23)

**Why.** In the §2a incident the "profile in use" dialog appeared on the user's screen, and the
Claude session that typed the command read nothing about it in its output. The user's request of
2026-10-23: every dialog Agentmaster opens is also written to the console of the command that
started the process, so a command that makes a dialog appear says so where it ran.

**What a dialog prints.** Before the dialog shows: its title, its text line by line, its choices.
Once it is answered: the answer. Every line starts with `[agentmaster dialog] `, so a reader (an
agent, `grep`) finds these lines among the command's output:

```
[agentmaster dialog] opened: Agentmaster — profile in use (Agentmaster.exe, pid 1234, waits for an answer on the desktop)
[agentmaster dialog] | The profile
[agentmaster dialog] |
[agentmaster dialog] |     C:\Users\<user>\.agentmaster
[agentmaster dialog] |
[agentmaster dialog] | is already in use by another running Agentmaster instance (...)
[agentmaster dialog] | choices: Yes | No (default)
[agentmaster dialog] answered: Agentmaster — profile in use: No
```

- A **task dialog** (the update prompt, the install question) lists each button (`button: Update now
  (default)`; a command link's note follows a dash), each option (`(o) Remind me next restart
  (default)`, `( ) Remind me in 3 days`), its check box (`[x]` / `[ ]`), its collapsed details and its
  footer links as text plus URL. The answer names the button, the option and the check box
  (`answered: Agentmaster: Postpone; option: Remind me in 3 days`). A progress dialog answers `closed`.
- A **file or folder picker** prints its title and `choices: pick a folder | Cancel`, and answers
  `chosen: <path>` or `cancelled`.
- A **UAC prompt** our code asks for (the install for all users, its uninstall, PROFILES.md §2b)
  prints `opened: User Account Control` with what the rights are for, and answers `approved`,
  `declined` or `refused: a policy forbids this account to elevate`.
- A dialog that could not open answers `not shown (...)`. One dialog's echo is cut at 8,000
  characters with a marker: a pipe nobody reads blocks its writer once it is full.

**Where the lines go: the caller sink** (`AgentMaster/CallerSink.h`). `wWinMain` captures it right
after the CLI check (§2a), before the first dialog can open. The first of three sources that exists
wins:

1. **The launcher's hand-over.** The package's alias runs the console launcher (`wt/shim.cpp`), which
   starts `Agentmaster.exe` and exits at once, so the app cannot find the caller by itself. The
   launcher names the caller's sink in `AGENTMASTER_CALLER_SINK`. A pipe or a file on stderr is passed
   as one inheritable duplicate (`handle:0x…`, the only handle in the start's
   `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`, so nothing else is inherited, as before). A console is passed
   as up to 8 processes attached to it, the launcher's parent first (`console:<pid>,<pid>…`). The app
   reads and removes the variable at once, so no child of the app ever sees it.
2. **The standard handles the caller passed** (`STARTF_USESTDHANDLES`): stderr, else stdout, but only
   a handle this process really inherited (`HANDLE_FLAG_INHERIT` set, a pipe, a disk file or a
   character device).
3. **The parent's console**, attached for each write: `AttachConsole(parent)`, `CONOUT$`,
   `WriteConsoleW`, `FreeConsole`, with a Ctrl+C / Ctrl+Break handler for those milliseconds, so a key
   pressed in that console cannot end the app.

A pipe or a file gets UTF-8, a console gets `WriteConsoleW` (right in any console code page). Every
handle the sink keeps is a private, non-inheritable duplicate, and a console sink holds a
`SYNCHRONIZE` handle on each process it may attach through, accepted only when that process is older
than the app, so a reused process id can never receive the text.

**How long.** The sink belongs to the command, not to the app: `WindowEmperor` releases it where the
startup ends (before the message loop). A dialog still open then keeps it (`CallerSink::Hold`) until
its answer is written. Kept longer, a caller that reads the pipe to its end (bash `$(...)`, Claude
Code's Bash tool) would wait for the whole life of the app.

**A command line handed to the running app.** When another instance already runs, the new process
hands its command line over (`WM_COPYDATA`) and exits, and a dialog that line causes (Windows
Terminal's `--help` / `--version` box, a command-line error) opens in the RUNNING app. The sender
creates a small named section (`Local\AgentmasterHandoffReply-<pid>-<tick>`, 64 KB) and names it in
the payload as an optional fifth field. The receiver writes the dialog's title and text into it
before its `WM_COPYDATA` handler returns, and the sender echoes it, with a line saying the running
app shows the dialog and that its answer is not reported. An older receiver ignores the field, and
nothing is echoed.

**Enforced.** No code calls `MessageBoxW`, `TaskDialog`, `TaskDialogIndirect` or `IFileDialog::Show`
directly: it calls the wrappers in `AgentMaster/DialogEcho.h` (`ShowMessageBox`, `ShowTaskDialog`,
`ShowTaskDialogIndirect`, `ShowFileDialog`, `ShellExecuteWithEcho`). The m5 test
`TestDialogEchoCoverage` scans every `.cpp` / `.h` under `src\cascadia` of the checkout it was built
in, with comments and string literals stripped, and fails on a direct call. It also fails on any
other Win32 dialog family (the common file / folder / color / font / print dialogs, the shell's
message boxes, resource dialogs, the credential prompts): none is used today, and a first use needs a
wrapper. Two files are allowed, each with its reason: `DialogEcho.h` (the wrappers) and upstream's
`WinRTUtils\inc\Utils.h` (the settings editor's file picker, opened only from the running app's UI).
A dialog Agentmaster draws ITSELF — a window class and a modal loop of its own, like the update prompt
window (UPDATER.md *The prompt window*) — makes no Win32 dialog call the scan could find: it runs
through `ShowCustomDialog`, which echoes the description it is given (the update prompt passes its
TaskDialog twin's, `DescribeTaskDialog`, plus a line for the release notes) and the answer in words.
The scan cannot enforce this one; review does.

**What is echoed.** Every Win32 dialog of the app exe's startup: the architecture mismatch box, the
portable copy's install question, its progress dialog, its errors, the uninstall confirmation and
"Nothing to uninstall here", the profile picker and its folder browser, "profile in use", the update
prompt, "Reopen your N previous windows?", Windows Terminal's `--help` / `--version` / command-line
error box, and the UAC prompt of the install or uninstall for all users.

**What is not echoed, and why.**

- **The running app's own UI**: every dialog it opens after the startup, such as the hourly update
  prompt and the XAML dialogs inside a window (the settings load warnings, the close and quit
  confirmations, the Sessions page's questions, the Settings cog). They open after the startup
  released the sink, so no command waits on them. The Settings cog's message boxes and pickers go
  through the wrappers too, but `TerminalApp.dll` keeps its own copy of the sink state (an inline
  function's static is per binary) and never captures one.
- **UAC prompts that helper processes ask for**: `elevate-shim.exe` (upstream's helper that opens a
  tab whose profile asks for administrator rights; the running app starts it after the startup) and
  the update script's own elevation (`am-update.ps1`, after the app quit).
- **A caller with nothing to write to**: the Run box, a shortcut, our own reopen `ShellExecute` (no
  console and no handles). A caller that discarded stderr (`2>nul`) gets what it asked for.
- **A console caller that does not wait** (an interactive cmd.exe, PowerShell's own console): the
  lines still reach its console, after its next prompt.

**Measured** (2026-10-23, the probe kit `tools/dialog-echo-probe`: a GUI stand-in compiled on the
real headers opens REAL dialogs on a hidden desktop, `WinSta0\AgentmasterDialogProbe`, where each
answers itself; eleven checks, three runs, no failure):

- pipe caller: a message box, a task dialog with buttons, options and a footer link, a dialog still
  open when the release is requested, no dialog → no output;
- console caller: an interactive cmd.exe's way (no handles: the GUI attaches to its parent's
  console), a caller that passes the console's handles explicitly (a GUI process cannot use them:
  step 2 refuses them, and step 3 still lands in the console), and PowerShell 7 with the output piped
  on (stderr the console, refused; stdout PowerShell's pipe, which gets the lines);
- the REAL launcher shim (`wt/shim.cpp`, compiled by the kit) with a pipe caller and with a console
  caller, and `cmd /c <shim>`;
- no probe process left running.

The facts the design rests on, each measured with a probe:

- a `CONOUT$` handle opened while attached is dead after `FreeConsole` (error 6), so a console sink
  attaches for each write;
- a console handle passed to a GUI process is unusable (`HANDLE_FLAG_INHERIT` clear, file type 0,
  both write calls fail with error 6), also when the caller made it inheritable;
- cmd.exe passes its standard handles to its children by inheritance. PowerShell 7 passes none when
  the output is not piped on (like cmd.exe), and with `| Out-String` passes stdin and stderr as the
  console's handles and stdout as its pipe;
- under `cmd /c agentmaster ...` the launcher's parent, the cmd.exe, exits as soon as the launcher
  did, before the app writes. A hand-over naming that one process lost every line, hence the list of
  processes attached to the console.

## 2c. Help and the version go to the CLI (2026-10-31)

**The incident (2026-10-31).** §2a's "Agentmaster — profile in use" dialog came back, for
`~\.agentmaster-dev`. A Claude session in a dev tab ran `agentmaster sessions --instance dev --json` at
15:55. The dialog waited on the user's screen until 15:59, and the command then returned empty output
with exit 0. The all-users copy in `C:\Program Files\Agentmaster` was still v0.8.0, from before §2a's
fix. The name found that copy's `Agentmaster.exe`, which started as a second app on the profile the
tab exported (`AGENTMASTER_PROFILE`), held by the running dev instance. The user chose to keep that copy
and install on top of it: `tools\Install-Agentmaster.ps1 -Scope Machine -Version 0.8.1`, with one UAC
prompt; its PATH entry, Apps & Features entry and icons stayed. The same command then answered in
1.5 s.

**What was left.** With the all-users copy first on PATH, every first token that is not the CLI's
starts that copy as a second app, and "profile in use" opens before anything else. Most such lines are
launches (bare, `-w 0 nt`) and belong to the app. But `--help`, `-h`, `-?`, `/?`, `--version` and `-v`
are what anyone types to learn about a command, and the app answers each with a message box (Windows
Terminal's help or version box): in the running app through the package's alias, and after the profile
dialog through an unpackaged copy. The user's rule: no UI and no message boxes from the CLI.

**The rule** (`CliDispatch::IsCliCallFor(tail, callerReadsText)`):

- A verb or a CLI-only flag first is a CLI call whoever asks (§2).
- Help or the version first (`kHelpOrVersionTokens`) is a CLI call when the caller can read text. The
  match is exact: `-H` and `-V` are Windows Terminal's split-pane flags.
- The launcher shim reads "can read text" as a console it shares with its caller
  (`GetConsoleProcessList` > 1), or standard handles it really inherited (a pipe or a file). The app exe
  reads it from its launch plan: the caller's handles, or `AttachConsole(ATTACH_PARENT_PROCESS)`.
- A caller with neither (the Run box, a shortcut) keeps the app's box: a console the CLI opened for it
  would close before anyone read it.
- A help or version token that is not first (`agentmaster nt --help`) stays the app's: it asks the app
  for a new tab's help by name.
- `--archived` (the `sessions` filter, which the app's parser refused with an error box) is a CLI-only
  flag.
- Since 2026-12-25 the words `help` and `version` count too, and the token may stand in quotes (§2d).

**What the CLI prints.** `--help`, `-h`, `-?` and `/?` print the usage, which also says what goes to the
app. `--version` and `-v` print `agentmaster-cli schema 2` as before, then the app's
version when the CLI can tell it: the package's name and version when packaged, else `Agentmaster` and
the `.am-version` beside the exe (every portable zip and install ships one). The file is read with
Win32 calls, never an iostream: the first iostream creates the facet whose teardown ends a Debug build
of the CLI (§11).

**Measured** (`tools/cli-dispatch-probe`, 37 of 37 checks; the kit now also builds the REAL shim):

- From bash, from a file without a console and from a console without handles, through the GUI
  stand-in and through the shim, every help and version token was answered by the CLI.
- A caller with no console and no handles (`launcher none`, the Run box) got the app, through both.
- `-H`, `nt --help`, `-w new` and a capitalised verb still started the app (the last one is the CLI's since
  2026-12-25, §2d), and every earlier case passed unchanged.
- The CLI, compiled alone, answered `--version` and `-v` (with and without an `.am-version`), `/?`, `-?`,
  `-h` and `--help`, and still refused an unknown flag.
- Not run: a packaged CLI's version line (it needs a build).

## 2d. Which command lines are the CLI's: the whole rule (2026-12-25)

**The incident.** The user: "I think using am cli with 'show' doesn't work and other too". A plugin of theirs started the
alias with every argument in quotes, as programs do that quote whatever they pass on: `agentmaster "show" "--self" "--json"`.
The rule compared the first word as it stands in the command line, quotes included, so this was no CLI call: each one opened
a WINDOW with a tab that tried to run a program named `show`, and the caller read an empty output with exit code 0. It
happened 54 times in six days (2026-11-27 to 2026-12-03). On a clean Windows desktop with the newest build, 21 of 23 ways of
typing a request that is not exactly a lower-case verb first went wrong the same way: 14 opened a window, 7 a message box.

**The rule** (`CliDispatch::ClassifyTail`, then `IsCliCallFor` for the caller):

| The first word | A caller that reads text | The Run box, a shortcut |
|---|---|---|
| a verb in any case, in quotes or not; a flag only the CLI knows (`--json`, `--self`, `--last`, …) | the CLI | the CLI |
| `--profile <v>` or `--window <v>` (flags of both programs), and one of the above after them | the CLI | the CLI |
| help and the version: `--help -h -? /? --version -v` (exact), the words `help` and `version` (§2c) | the CLI | the app's box |
| a flag that neither program knows; a verb and its arguments inside one pair of quotes | the CLI, which says what is wrong (exit 2) | the app |
| a plain word that is no verb, no subcommand of the app and no program Windows finds: a typo | the CLI: `unknown verb`, exit 2 | the app |
| anything else: nothing, `-w …`, `nt …`, `-Embedding`, every flag of the app, a path, `cmd`, `wsl`, `a;b` | the app | the app |

- The word is read as the C runtime reads `argv` (`ReadArgument`), since that is how the CLI gets it. A Python copy of the
  rule agreed with the real runtime on 220 random command lines of quotes, blanks and backslashes.
- What the app can do something with stays the app's. Its subcommands and flags are lists in the header
  (`kAppSubcommands`, `kAppLongFlags`, `kAppShortFlags`), and `TestCliDispatch` reads `AppCommandlineArgs.cpp`: a
  subcommand or a flag declared there and missing in the lists fails the test.
- ⚠ "A program Windows finds" is asked with the caller's PATH. A program that only the app's own PATH holds is answered
  `unknown verb`; `agentmaster nt <program>` never asks.

## 3. Data sources: read from state that already exists

The Fleet Observer already proved the entire live picture is derivable **purely out-of-band** — PEB
(cwd/cmdline/model/effort) + transcript (conversation/title/branch/timing) + presence file
(busy/idle/waiting): "the always-correct floor beneath the lossy hook push" (OBSERVER.md). **The CLI
is that same survey, run one-shot from a separate process**, joined with the files the engine
already persists. It therefore depends on no live responder and **always works, app up or down**.

| The CLI reads… | from | freshness |
|---|---|---|
| sessions + queues + autorunner + titles | the fleet store `sessions.db`, read-only (`Persistence::LoadSessions` → `LoadFleetReadOnlyIn`; `sessions.json` on a profile the app has not migrated yet, SESSIONS_STORE.md) | ≤ 250 ms after a change; a close at once |
| tabs: order, window↔session, selected, geometry, lens | `windows/<id>.json` (`LoadWindowRecords`) | ≤750 ms debounce |
| which windows are open | `open-windows.json` (`LoadOpenWindows`) | at every open and close |
| whether an Agentmaster runs this profile | its instance mutex, opened and never created (`AppRunsProfile`) | live |
| conversation tail, last reply, prompts, branch | transcripts (`TranscriptStore` / `ProcessInspect`) | live to last flush |
| live process facts, model, effort, alive, external census | PEB (`ProcessInspect`) | live |
| derived state + busy/idle/waiting | transcript-tail + `sessions/<pid>.json` | live |

The app's own `SessionState` is in its fleet store within a second, so the CLI shows it while that app runs, beside the
**`derivedState`** it reads from transcript-tail + presence and the raw `presence` (§6). **P1 reads touch no engine code and need no IPC.**

> Future (optional, not P1): a live request/response query pipe on `SharedEngine` for zero-lag
> in-memory fidelity. Deliberately deferred — the state-only model is more robust and far smaller.

## 4. Control: ride the existing handoff (`restore` / `archive`)

`restore` re-launches an archived session as a live tab in a window; `archive` closes a live one.
Both are intrinsically **GUI actions in a window** — a CLI process cannot open/close a tab itself. So
control verbs **dispatch through the existing single-instance `WM_COPYDATA` handoff** rather than a
new pipe: the CLI hands the running Emperor an internal commandline —

```
agentmaster --am-restore <sessionId> [--window <id>]
agentmaster --am-archive <sessionId>
```

— which the Emperor recognizes and routes to the **existing seams** (`_RestoreArchivedSession` /
`_ArchiveAndCloseClaudeTab`). One-way is fine: the CLI **confirms by polling the disk** (`sessions.json`
flips `live`) with a timeout, consistent with its disk-based reads. App down ⇒ a clear "start
Agentmaster first" (you cannot restore into a window that does not exist). No new IPC, no control
sink, no `SessionInfo` change — a small additive intercept in commandline parsing + reuse of seams.

## 5. Command surface

```
agentmaster show <ref> | --self               # one session in full — the heart; --self = the one this command runs in
                 [--tail N]                   # its last N messages (default 8, 0 = none)
                 [--last [N] | --turn K]      # its N newest turns / Turn K instead, rendered like Copy ▸ Transcript (§5a)
                 [--minimal|--compact|--full|--max] [--no-agents] [--utc] [--wait [SECONDS]]
            sessions [--state S] [--dir D] [--archived]   # the sessions a claude runs; --archived: every saved one
            tabs [--window W]                 # every tab of every saved window (claude, codex, shells), the open windows first
            windows [--window W]              # the same; with --json also each window's Manager lens
            external                          # running claudes that this profile has no record of
            list [--state S] [--dir D] [--archived]       # windows, sessions, external in one answer
            restore <ref> [--window W]        # archived → live   (control; P2 — not built, §9)
            archive <ref>                     # live → archived   (control; P2 — not built, §9)
            search <words> [--dir D]          # every session on this computer, from the session database
            sql "<SELECT ...>"                # one read-only query over the database's views
            sessdb [status|stop|resync|rebuild]   # the session database service itself

global: --json  --profile <dir>  --instance dev|release  --help (-h -? /?)  --version (-v)
```

**What a value may be** (the pure rules are in `AgentMaster/CliRules.h`, `TestCliRules`):

- `--state`: `running`, `waiting` (`waiting for you`), `approval` (`needs approval`), `idle`, `error`, `done`, `archived`
  (`closed`), in any case and with any separators. It is compared with `state` (§6), the state the table prints. `archived`
  implies `--archived`.
- `--dir`: a part of the session's launch folder or of the folder it works in, with either slash. `.`, `..` and `.\x` are
  folders seen from here.
- `--window`: a part of a window's id or of the name the user gave it. No such window: exit 1.
- `--instance`: `dev` or `release` (`production`): the profile folder that install's user picked, else its default one.
  `--profile`: a folder that is there; the CLI does not create one.
- **What is wrong is refused, not read as "no filter"**: an unknown value, a missing or empty one, a flag the verb does not
  read (`tabs --state waiting`), a stray word (`sessions foo`), two flags that ask different things. One line on stderr says
  so, exit code 2, before anything is read. Before 2026-12-25 each of these answered some other question with exit code 0.

**`<ref>`** (`ResolveSessionRef`; the words after `show` are joined, so a title needs no quotes) is cleaned first: quotes,
braces and a trailing `…` go, a transcript's path stands for its session. Then, in any case:

1. the whole id;
2. a title that IS the reference (white space aside: the tables print a title on one line);
3. an id that starts with it, or a title that holds it.

Of several sessions at one step the only OPEN one is meant (one a claude runs, else one with a tab), and a line on stderr says
that a choice was made. A profile keeps every session ever closed, so the title of an open tab mostly has closed namesakes.
Two equally open ones are ambiguous: exit 1, and stderr lists the candidates, the open and the recent ones first. On the
user's 2,574 saved sessions this finds 47 of the 49 running ones by their exact title (the rule before: 40), 45 by the title
as the table cuts it (12), and all of them by an id in capitals (none). ⚠ The choice is for reading: a verb that changes a
session must take a single match only.

A reference that nothing in the profile matches may still be a conversation: one a claude runs now (another install's), or, for six
or more characters of an id, any transcript on this computer. Such a session is made up from its transcript: `managed: false`,
no queue, no state of the app's.

**`--self`** is the conversation the command runs in: that of the nearest `claude.exe` above it, else of the process Claude Code
names to its tool shells (`CLAUDE_PID`: a script run by its own bash breaks the chain of parents on Windows), both only when
that claude runs in this terminal tab; else the tab's (`WT_SESSION`). The tab alone, the rule before 2026-12-25, was wrong
inside a `claude -p` that an agent runs: it inherits the tab, so the answer was the session around it.

**Exit codes.** 0 answered · 1 no match, ambiguous, `--self` without a claude, a turn that is not there (§5a), or the
profile's saved sessions could not be read (what there is, is printed) · 2 usage · `show --wait` adds 3–6 (§5a).

**`--json`** is ASCII: every other character is its `\uXXXX` escape, which any JSON reader turns back. PowerShell decodes a
program's output with the console's code page, so UTF-8 titles arrived there as garbage. For a console the CLI switches to
UTF-8 and gives the console its own code page back when it ends.

**The session database verbs** (2026-10-15; [`SESSIONS_DB.md`](SESSIONS_DB.md) §8.3). `search`, `sql`
and `sessdb` are pipe clients of the profile's database service (`agentmaster-sessiondb.exe`, started when none runs;
`sessdb stop` never starts one). They read the database, not the live fleet, so they skip the fleet gather; they work
whether `AppSettings::sessionDbMode` is Off or not (a service started this way sweeps at its start, then answers).

- `search <words> [--dir D]` runs the database's `search` tool (20 rows, the last 90 days): one line per session (short
  id, last activity, why it matched — name / path / prompt / text — with the hit count, the title), its folder and
  branch, and its snippets with refs (`<id>:<line>`).
- `sql "<SELECT ...>"` runs the guarded read-only `sql` tool (200 rows, 2.5 s): tab-separated rows under a header. A
  statement that is not a SELECT, or a binder error, prints the database's message.
- `sessdb status` prints one `key: value` line per field (sessions, files, lines, blocks, terms, the file's size, the
  sweep and its progress, `coveredSince` while the first build runs, the write queue); `stop` asks the service to
  exit; `resync` sweeps and waits (up to an hour: a first build took 37 minutes on 3,600 sessions); `rebuild`
  re-derives the index from the stored lines.
- `--json` prints the service's result object as it came. Exit codes: 0, 1 (the service failed or answered an error),
  2 (usage: `sql` without a statement, an unknown `sessdb` sub-command).

(All reads are already offline-style — persisted + OS-observable state only — so there is no
distinct online mode; `--offline` is reserved for the day there is one: accepted, and without effect.)

### 5a. `show --last [N]`, `--turn K` and `--wait` (2026-11-27)

**Why.** The user's request of 2026-11-27: "I need am cli to be able to return last turn". `show --tail N` counts text
messages, so a chatty reply crowds the prompt out and a tool-only turn shows nothing; the whole
conversation was printable only by the skill's `transcript_turns.py`. The user picked (their answers to the design
questions): flags on `show`, not a new verb; `--last [N]` plus `--turn K`; the steps view as the default level; and
"`--turn 100` exits by whether the turn exists and prints the content; with `--wait` you get polling to a status event and
return or time out, the exit code accordingly".

**What prints.** `show` keeps its whole report and, in place of its CONVERSATION tail, prints the asked turns under a
heading (`LAST TURN · 58 turns in the conversation · default level`), then the Markdown exactly as Copy ▸ Transcript writes
it: the app's own renderer (`TranscriptTurns.cpp`, now compiled into `agentmaster-cli.exe`) with a turn selection
(`TranscriptTurns.h` `TurnsSelection`, `RenderTranscriptTurnsFileSelected`, which also reports `TurnsRenderFacts`: the turn
count and the entries printed).

| flag | prints |
|---|---|
| `--last` (or `--last-turn`, `--last 1`) | the newest entry: the turn running now, as far as it got, or the one that ended last |
| `--last N` | the newest N entries; an N past the conversation prints all of them ("Work before the first prompt" is an entry too) |
| `--turn K` | Turn K alone; numbers are the WHOLE conversation's (a fork's turns continue its parent's numbering) |
| `--minimal` · `--compact` · `--full` · `--max` | the level (one at a time); none = the steps view, the renderer's own default |
| `--no-agents` | without each spawned agent's entry |
| `--utc` | times in UTC |

- A selected render leaves out what describes the whole conversation: the "Session chain" block, the per-session headings,
  the notes before the first turn unless the first entry is printed, the notes after the last turn unless the last one is.
  `--last 1` prints exactly Telegram's 📜 All Screen ▸ Last Turn (`TurnsOptions::lastTurnOnly` is the selection "the newest
  one entry").
- **Put the ref right after `show`.** `--last` and `--wait` take their number OPTIONALLY, so only an all-digit token after
  them is eaten as it (`CliShowTurns::ParsePositiveCount`): `show --last kvnode` works, but `show --last 1234` reads 1234 as
  the count.
- Refused as usage errors (exit 2), before anything is read: these flags on another verb, `--last` with `--turn`, two levels,
  a level / `--no-agents` / `--utc` without `--last` or `--turn`, `--turn` without a number, and `--wait` with `--self` (this
  session's own turn runs until the command returns, so it could only time out).
- **Cost.** The render parses the whole conversation (the numbers need every turn; the chain walk reads the older
  transcripts of the project folder). Measured on an optimized build: a 181 MB transcript of 58 turns rendered in about 2 s
  on top of `show`'s own ~1.7 s; the reference script renders the whole of it at `--minimal` in 1.7 s.

**`--wait [SECONDS]`** (default 600, `0` = no limit, at most a week) polls the one session, once a second, until a STATUS
EVENT ends the wait (`CliShowTurns::DecideWait`), then prints the session as it is THEN (a fresh fleet gather):

| the derived state | ends the wait | exit |
|---|---|---|
| `WaitingForInput` / `Idle` | when no turn was asked, or turn K exists | 0 |
| `NeedsApproval` | always: nothing goes on without the user (also before K starts: its prompt cannot be sent) | 4 |
| `Error` | always (since 2026-12-25; it read as 0): the turn died on an API error and has no reply. Also before K starts: the runner stops on an error. The app may restart the turn by itself, so waiting again is fine | 6 |
| `Archived` (no claude runs it: closed, a dormant tab, its claude exited) | when no turn was asked, or turn K exists; a missing K keeps waiting (a resume may start it) | 5 |
| `Running` | only when turn K exists AND a later turn does (K is over) | 0 |
| — | the time ran out first | 3 |

- Each poll: the claude the fleet bound (alive, the same process by its creation time, its heartbeat row still naming this
  conversation: a `/clear` moves a claude away), else claude's heartbeat rows (`FindLiveClaudeOnConversation`), else the
  whole census at most every 10 s; then `DeriveState` over the transcript's tail. For `--turn K`, a cheap count (Minimal, no
  agents) only when the transcript changed, and while the session runs at most every 10 s.
- One stderr line when it starts waiting (`show: waiting up to 600 s for turn 59 of '<title>' to end (now Idle)`), one when
  it ends on anything but 0 (`show: timed out after 600 s: turn 59 has not started (58 turns so far) (now Idle)`); stdout
  stays the report. A poll may run past the limit by one count of the turns (about a second on a long chain).
- **Waiting for the reply to a prompt you queued:** `show <ref> --last --wait` returns at once while the session still rests
  (the Prompt Queue Runner waits 40 s at rest before it sends). Read the turn count first (`show <ref> --last --json` →
  `turns.turnCount`), then wait for the NEXT turn: `show <ref> --turn <count+1> --wait 900`.

**Exit codes.** 0 printed (or the wait ended on rest) · 1 no match, ambiguous, `--self` without a claude, or — without
`--wait` — the asked turn is not there (`--turn K` beyond the conversation, `--last` before any entry, no readable
transcript; stdout then stays EMPTY and the reason goes to stderr: `show: turn 999 does not exist: '<title>' has 58 turns`)
· 2 usage · with `--wait`: 3 timed out, 4 waits on you, 5 no claude runs it, 6 the turn failed (the report and whatever
exists of the turn still print).

**`--json`** adds two members beside `session` (schema 2 stays: nothing existing changed): `turns` = `{selection: "last" |
"turn", last | turn, level, agents, utc, rendered, found, turnCount, prePromptWork, shown: [29, 30, 31] (0 = the work before
the first prompt), markdown}` (`markdown` is "" when not `found`), and with `--wait`, `wait` = `{seconds, waitedMs, outcome:
"turn-ended" | "needs-you" | "no-claude" | "turn-failed" | "timed-out", state, exitCode}`. A `--turn K` that is not there still prints the
JSON (`found: false`), exit 1.

**Where the rules live.** `AgentMaster/CliShowTurns.h` (pure, header-only: the counts, the wait's verdicts, the exit codes
and names, the section heading; `TestCliShowTurns`); the selection in `TranscriptTurns.cpp` `Renderer::Document`
(`TestTranscriptTurnsSelection` pins it by cutting every golden: no selection = the golden byte for byte, `--last N` for
every N, `--turn K` for every K, at all 5 levels of all 11 fixtures); the polling in `agentcli.cpp`
(`RefreshSessionWatch`, `RefreshTurnsProbe`, `WaitForStatusEvent`).

- **`--profile` / `--instance`** retarget another install's state (release vs dev, or an explicit
  folder); default is the active profile resolved exactly as the engine resolves it.
- **`--self` alone** (`agentmaster --self --json`) is `show --self`. Any other flags without a verb are a usage error.

### The `show` payload (the "understand the tab fully" contract)

A render of the per-tab overlay + Prompt Queue + Triage card combined:

- **Identity / placement** — id, title, `kind` (claude / codex), workingDir (+ live PEB cwd), branch, `model` (of the newest
  reply; `/model` never changes the command line, which was read before 2026-12-25 and left it blank for every open
  session), effort, permissionMode; window (id + index, `windowOpen`), tab index, focused?, color; `linkState`: `linked` (its
  tab's claude runs it) / `external` (another claude does) / `dormant` (a tab whose claude has not started) / `archived`;
  the **runner** mode (`Off` / `Full` in `--json`, Paused / Auto for people).
- **State** — `state`, `appState`, `derivedState`, raw `presence` (§6); turn in flight? `turnCutOff`? The API error the last
  turn died on (`errorMessage`, `errorStatus`); created / last activity; pid.
- **Activity (what it's actually doing)** — message count, tool-call count, and **`filesTouched`**: the last 40 files its
  tool calls touched, the newest first. (`TranscriptStats::pathsAccessed` is in the order of the first touch and stops at
  512, so its head, printed before 2026-12-25, was what a long session had read on its first day.)
- **Conversation (the substance)** — `conversation`: the last *N* messages (`--tail N`, default 8), each what the user typed or a
  text Claude wrote; **`lastAssistantReply`** and **`lastUserPrompt`**, however long ago. They are read from the transcript's
  end backwards, as far as it takes (`ReadLastMessages`): the user's last message lay before the fixed 512 KB of the older
  builds in 37 of 46 open sessions, in one of them 89 MB before the end. A message typed while Claude worked counts (Claude
  Code writes it as an attachment), by the rule of the app's own summary (`SummaryPromptOfLine`). The pending tool is only
  its NAME (`AskUserQuestion`). Whole turns, with their tool calls, are `--last [N]` / `--turn K` (§5a); the reference
  renderer is `transcript_turns.py` in the user-local agent skill (§11).
- **Prompt Queue** — the full queue, each prompt `{label, text, status, origin (Autorun/Typed), gate, sentAt}`, the counts by
  status (`failed` and `skipped` included), and the runner's backstops (maxAutoSends / autoSendsThisRun / stopOnError /
  pauseOnHumanInput).

A conversation that is not in the queried profile's records (another install's, one typed by hand, an old transcript) gets the
**same view, made from its transcript** (§5 *`<ref>`*); only the queue and the runner are missing. The `external` census additionally
classifies each unmanaged claude's **`host`** — `windows-terminal` / `agentmaster-other` (a sibling install's session, by its
`AM_SESSION` GUID prefix) / `agentmaster-self` (one this same instance stamped) / `console` — so a
sibling instance's session is never mistaken for a truly-foreign one.

A **harness child** is never listed (2026-10-10): the headless `claude.exe` that an Agentmaster runs
for the Sessions page's AI search carries `AM_HARNESS=<name>` in its environment, and every verb's
process census skips it, like the app's own census does ([`SDK_HARNESS.md`](./SDK_HARNESS.md)
section 5). It is not a session and has no tab.

Default output is a compact human summary; `--json` (stable, `schemaVersion`-stamped) is the agent
mode.

## 6. Conversation binding + offline state derivation

**Binding a live claude to its conversation id** (most authoritative first), so a claude in a working
dir shared by *several* concurrent claudes is never mis-bound (Rule #14's hard case, which a one-shot
cwd→transcript guess gets wrong):

1. claude's **own presence self-report** (`sessions/<pid>.json`), matched by **PID** — pid-keyed, so
   it is immune to cwd density (the decisive signal; verified to fix `--self` in a 5-claude cwd);
2. an explicit `--session-id` on the command line;
3. `--resume <guid>`;
4. the cwd→transcript creation-time resolution (`ResolveSessionId`, the fragile fallback).

**State** (2026-12-25; `CliRules::ShownState`, `DeriveState`). Three members, so that no consumer has to trust one signal:

- **`state`** — the one to read, and what the tables print and `--state` compares. While an Agentmaster runs this profile and
  has the session's tab in an open window, it is the app's own state, which the app saves within a second of a change: only
  the app knows whether the user has SEEN a finished turn (Waiting for you, or Idle), and it keeps a session with work left
  in the background Running. Else it is the derived one, or `Archived` when no claude runs the session. One exception: the
  app's NeedsApproval over a question that nobody waits with any more (below) reads as derived.
- **`appState`** — what the app saved last, current or not (a session of this profile only).
- **`derivedState`** — what the CLI reads by itself, from two live, file-backed signals:

| Claude's heartbeat (`sessions/<pid>.json`) | the end of the transcript | `derivedState` |
|---|---|---|
| `busy` | an open call of a listed question tool (HOOKS.md *Question tools*) | NeedsApproval |
| `busy` | anything else | Running |
| `waiting` | — | NeedsApproval |
| `idle`, `shell`, none | the last turn died on an API error | Error |
| `idle` | — | Idle |
| `shell` | — (a command left in the background; Claude goes on by itself when it ends) | Running |
| none (a claude that writes no heartbeat, or is still starting) | an open question / an unfinished turn / an ended one | NeedsApproval / Running / WaitingForInput |
| no claude runs it | — | Archived |

- **The end of the transcript** is the last 128 KB, or 2 or 32 MB when that part holds no turn (one long tool answer can fill it).
- **A question nobody waits with** (`questionIsDead`): the transcript ends on an unanswered question, but the heartbeat says that
  Claude rests, or the question is older than the claude that runs now. After a restart Claude Code drops the question and
  writes nothing, so the app shows Needs approval until the next turn.
- **`turnCutOff`**: the last turn never ended and nothing works on it.
- `--wait` judges the derived state, with a session that only a background command keeps Running counted as resting: its turn
  has ended.

## 7. Profiles & multi-instance — **the binary targets its build type**

The release and dev packages install side by side, each with its own profile (`~/.agentmaster` vs
`~/.agentmaster-dev`). The CLI must target the *right* one without the user thinking about it. It does,
by a precedence ladder (highest first) — **so in normal use you never pass a flag**:

1. **`--profile <dir>` / `--instance dev|release`** — explicit override (cross-target on purpose).
2. **MSIX package identity (PACKAGED)** — a packaged `agentmaster-cli.exe` resolves via
   `GetCurrentPackageFamilyName()` → the dev exe lands on the dev profile, the release exe on the
   release profile. The alias you typed (`agentmasterdev` vs `agentmaster`) IS the explicit "which
   install" choice, so it **wins over any inherited `AGENTMASTER_PROFILE`** — the CLI clears the
   ambient env first, then lets `Profiles::ResolveProfileDir()` resolve by identity + the saved choice
   (so a Browse…-picked custom folder still wins; it lives in `.agentmaster.profiles` by identity).
   **Automatic, no flag, no hardcode.** (Verified live: `agentmasterdev list` → `~/.agentmaster-dev`
   even from a release-hosted shell.)
3. **Inherited `AGENTMASTER_PROFILE` env (UNPACKAGED)** — an unpackaged build run *inside* an
   Agentmaster tab inherits the app's exported profile, so it auto-targets that instance.
4. **Compile-time brand (UNPACKAGED, dev identity only)** — `-DAGENTMASTER_DEV`: an unpackaged
   dev-identity CLI that inherits no `AGENTMASTER_PROFILE` defaults to `~/.agentmaster-dev`.
   (Verified: `env -u AGENTMASTER_PROFILE` → dev.) Since 2026-10-23
   `agentmaster-cli.vcxproj` defines it only when `AgentmasterPackageIdentity` is not `Release`.
   Until then EVERY build carried it, so the release CLI of a portable copy, of the per-user install
   and of the install for all users read `~/.agentmaster-dev` (§11). Checked by evaluating the
   project without building it (`msbuild -getItem:ClCompile`): none of its 17 units gets the
   define with `/p:AgentmasterPackageIdentity=Release`, all 17 do without it. The property is a
   global one on the command line (`release.yml`, `Build-Agentmaster.ps1 -ReleaseIdentity`), so the
   package build passes it on to this referenced project.
5. **`ResolveProfileDir`, as the app beside it resolves it** — the exe folder's `profile.path`, a
   portable's `<exedir>\profile`, the home map, else the per-identity default (`~/.agentmaster`).
   The CLI ships beside the app exe in every layout, so it reads the app's profile.

All resolution is **headless-safe** (never shows UI). So: shipped → automatic by the **alias's
identity**; unpackaged dev build → automatic by brand; an unpackaged run in a tab → by inherited env.
The flags exist only to cross-target another install on purpose.

**Dispatch** (`shim.cpp`): §2d. A verb may stand after `--profile`, `--window` and the CLI's own flags.

**The all-users copy hands every call to the user's own install** (2026-10-22; PROFILES.md §2b
*A user's own install wins*). Windows puts the machine PATH before the user's, so on a PC with an install
for all users (Program Files) AND the user's own per-user install, a typed `agentmaster-cli` finds the
shared copy first, and a user without administrator rights cannot change that. Its first step, before it
reads anything (`InstallHandoff::ForwardCliToUserInstall` in `wmain`), runs the user's own copy's
`agentmaster-cli.exe` instead: the same arguments, the same console (the caller's startup info and
inherited standard handles, so `--json > out.json` and a pipe keep working), and its exit code passed
on. Only a shared copy forwards (`Profiles::IsMachineCopyIn`), and never to itself or to another shared
copy (the user's HKCU Apps & Features entry names the target); `AGENTMASTER_NO_HANDOFF=1` makes the
shared copy answer itself. When the user's copy cannot be started, this copy answers (a running CLI
beats none).

## 8. Build & packaging

- **`agentmaster-cli.exe`** — a new console-subsystem project (mirrors `wt.vcxproj`'s onecore shape)
  that compiles the pure-C++ engine units (`SessionRegistry` / `Persistence` / `ProcessInspect` /
  `TranscriptStore` / `SessionScanner` / `SessionSearch` / `ClaudeSpawn`) — **no WinRT, no
  `TerminalAppLib`** — and links `ole32 user32 oleaut32` (the `tests/` harness link set). Added to
  `CascadiaPackage` so it ships beside `Agentmaster.exe`.
- **Launcher** — `wt/shim.cpp` flips to console subsystem + the verb dispatch in §2.
- **The CLI-call rule** — `AgentMaster/CliDispatch.h` (header-only, plain Win32): included by the
  launcher (§2), the app exe's `main.cpp` (§2a) and the CLI; `TestCliDispatch` in the m5 harness covers it. The rules of
  the CLI's answers — `CliRules.h` (values, references, the shown state, ASCII; `TestCliRules`) and `CliShowTurns.h` (§5a) —
  are header-only and free of Win32.
- **Emperor** — the `--am-restore` / `--am-archive` commandline intercept (§4).
- **Standalone validation** — like the engine tests, `agentmaster-cli` compiles + runs via a `cl`
  one-liner (`AgentMaster/cli/_compile.bat`) for fast iteration without the package build.

## 9. Phasing & status

- **P1 — read (hybrid, standalone reader):** `show` / `list` / `sessions` / `tabs` / `windows` /
  `external` / `--self`. Zero engine edits. **Code COMPLETE + QA'd** (presence-authoritative binding,
  host classification, activity/files/last-prompt), and **shipped by the full package build**:
  `agentmaster-cli.vcxproj` (console; links the engine units) plus the console-subsystem, dual-mode
  `wt`/`wtd` shim (`shim.cpp` + `wt.vcxproj` `SubSystem=Console`), wired into `OpenConsole.slnx` +
  `CascadiaPackage.wapproj`, put `agentmaster-cli.exe` beside the GUI exe in both built layouts.
  **Live on both aliases**, each auto-targeting its own profile by package identity — verified
  2026-10-01: `agentmaster --json --version` (the release install, 0.6.8.13, from its Release layout)
  and `agentmasterdev --json --version` (the dev install) both answer `agentmaster-cli schema 2`.
  ⚠ That check proves less than it seems: `--version` and `--help` return before the CLI reads any
  file. On 2026-10-09 the DEV alias failed on every real verb, because the Debug build of the CLI
  ends with `0xC0000409` while the process exits (§11; first seen 2026-10-06). The release alias
  passes every verb.
  (History: it first went live on the dev alias through an in-place binary swap, before any full
  build had run.) The JSON envelope is `schemaVersion` **2** since the Auto Testing rename
  (2026-06-30: `autopilot` → `autorunner`, `autopilotDetail` → `autorunnerDetail`, `flightPlan` →
  `autoTesting`). Where its answers differ from the app's, and what it leaves out: §11.
- **P2 — control (designed + deferred):** the `--am-restore` / `--am-archive` handoff intercept +
  disk-poll confirm → `restore` / `archive`.
- **P3 — designed + deferred:** a `watch` event stream, and **prompt control** (`enqueue` / `send-now` /
  `set-autorunner`) so an agent can *drive* other sessions — higher-stakes (it injects prompts), so it
  is deliberately a separate phase. One piece of "watch" exists since 2026-11-27: `show <ref> --wait` waits
  for ONE session's next status event (§5a), by polling, with no stream.

## 10. Invariants (do not regress)

- **Reads never depend on a live responder** — only persisted + OS-observable state, so the CLI works
  app-up or app-down.
- **The CLI never writes to a shell's stdin** and never injects — it upholds the Observer's
  invisibility invariant (Rule #13). Control acts only through the app's own seams.
- **The forward (GUI-launch) path of the alias shim is unchanged** for every non-verb commandline —
  defterm (`-Embedding`), reopen (`-w -s`), and bare launch must all behave exactly as before.
- **A CLI call never starts the app**, from the shim or from the app exe itself (§2a), also when the
  CLI cannot be started; every other command line reaches the app exactly as before.
- **Help and the version never become a message box for a caller that reads text** (§2c): from a
  terminal, a script, a pipe or a file the CLI answers them; only the Run box and a shortcut get the
  app's box.
- **A command line that is a mistake is answered where it was typed** (§2d): a verb in quotes or in capitals runs, a typo or an
  unknown flag gets a line on stderr and exit code 2. Neither opens a window for a caller that reads text.
- **An answer never pretends** (§5): an unknown value, a flag the verb does not read, a profile folder that is not there and
  saved sessions that could not be read are said on stderr with an exit code other than 0, never answered with an empty list.
- **Every dialog goes through `DialogEcho.h`** (§2b), so it is echoed to the console or pipe of the
  command that caused it while the startup lasts; `TestDialogEchoCoverage` fails on a direct dialog
  call. The sink is released when the startup ends (or when the last echoed dialog was answered), so
  the app never holds the caller's pipe open.
- **One profile, resolved once, headless-safe** (Rule #15) — the CLI reads through
  `AgentmasterStateDir()`; it never shows UI and never re-homes state.

## 11. Known gaps

Where the CLI's answer differs from the app's, or leaves something out. The first list was made on 2026-09-29 while writing a
user-local agent skill over the CLI (`~/.claude/skills/am-agentmaster-cli`, not part of this repo), whose `am_inspect.py`
works around the gaps by reading what the CLI does not, and whose `transcript_turns.py` is the per-turn renderer §5 points to.
Re-check this list when `agentcli.cpp` changes, and drop a gap once it is fixed.

- **Not in the CLI at all:** unsent drafts, tags, favorites, notes; the pending question's text (only the tool's name); why a
  queued prompt waits, the global pause and the interrupt hold (memory of the running app, `[advance-skip]` in
  `autorunner.log`); hook provenance. `autorunnerDetail.autoSendsThisRun` is always 0: the counter is not saved.
- **Codex** (read from the code; no Codex tab was open to test). A managed Codex session is listed with what the app saved about
  it; its rollout is not read, its process not looked at (`linked` means only "its tab is open while the app runs"), and
  `external` lists claudes only.
- **`activity.userPrompts` misses a message typed while Claude worked** (`AccumulateTranscriptStats` counts `user` lines).
  `conversation` and `lastUserPrompt` have it.
- **A session that two installs know** (both profiles can hold one conversation): the presence heartbeat is shared, so each CLI
  sees the claude. The install whose tab it is says `linked`, the other `external`; while the other app is closed, its
  CLI cannot tell and says `linked`.
- **`host` is relative to the shell that asks.** (measured 2026-10-09) `agentmaster-self` means "launched by the Agentmaster that
  hosts the calling shell" (the shell's own `AM_SESSION`), not "by the install whose profile is queried". From a shell
  outside Agentmaster, every stamped claude reads `agentmaster-other`.
- **The default profile folder is still created** when it is missing (`ResolveProfileDir`, `AgentmasterStateDir`), the one thing
  the CLI writes; a folder named by `--profile` or `--instance` must exist (§5).
- **A Ctrl+C during a long `--wait` leaves the console at UTF-8**: the process ends without giving the code page back.
- **A bare `agentmaster` can find another install** than the one you mean: the machine PATH comes before the user's, so an install
  for all users hides the package's alias, and its unpackaged CLI reads the profile of the inherited `AGENTMASTER_PROFILE`
  (§7 step 3). `type -a agentmaster` (bash) or `where agentmaster` (cmd) shows which file the name finds;
  `--instance release|dev` picks the profile. (The user's PC had such a copy from 2026-10-22, §2a and §2c, until it was
  uninstalled on 2026-12-04: the name finds the package's alias there, checked 2026-12-25.)
- **A Debug build of the CLI once failed on every verb** (2026-10-06 to 2026-10-09, locally linked: `0xC0000409` in `exit()`, after the
  output). Control Flow Guard refused the call that destroys a `std::codecvt` facet, which exists as soon as a file is read
  through `std::ifstream`: the facet's vtable pointed at an incremental-link thunk missing from the image's guard table
  (`/INCREMENTAL /guard:cf`; the Release link has neither). Found with `procdump -e -ma -x <dir> <exe> windows` and the debug-dumps
  skill. The build server's Debug builds answered every verb (2026-11-27, dev 0.0.1.45); whether their link avoids the
  fault was not established. After a dev install that was linked here: `agentmasterdev windows > /dev/null; echo $?`.
- **No test covers `agentcli.cpp` itself**, only the rules it uses (`CliDispatch.h`, `CliRules.h`, `CliShowTurns.h`) and the engine
  units it links. Argument reading, `DeriveState`, `ReadLastMessages` and the JSON builders have none.
- **The Prompt Queue Runner is visible, not drivable** (§9, P3): no verb queues or sends a prompt, sets a mode or pauses.
- **`SessionSearch.cpp` and `ProcessInspect.Summary.cpp`** are linked for the engine's sake; no verb searches or summarizes with them.

**Fixed 2026-12-25** (written after a QA of the build `x20261225-2` on a clean Windows desktop and on the user's fleet; not compiled
and no test run yet, so this is what the code says, not what was measured): quoted and capitalised verbs, `--profile` /
`--window` first and typos opened windows (§2d) · "Waiting for you", errors and background work read Idle, a dead question
Needs approval (§6) · `model` was blank, `managed` always true · a dormant tab read `archived` · an exact title shared with closed
sessions, or an id in capitals, was not found (§5) · `lastUserPrompt` was missing in 42 of 49 open sessions, and
`filesTouched` listed the oldest files (§5 *The `show` payload*) · closed windows stood unmarked among the open ones, and
`tabs --window` filtered only with `--json` · unknown filter values answered an empty list with exit code 0, `--profile <typo>`
created the folder (§5) · `queueCounts` left out failed prompts · `--wait` answered 0 for a turn that had failed (§5a) · `--self`
inside a nested `claude -p` answered the session around it (§5) · PowerShell garbled Hebrew titles in `--json` (§5) · in an
unpackaged install PowerShell captured nothing (§2a) · the whole-fleet verbs searched every project folder once per session
(`sessions --archived --json`: 23 s for 2,574 sessions): they now list the transcripts once.
