# Logging and observability

Every trace goes through `AppendStateLog(fileLeaf, line)` (`AgentMaster/ClaudeSpawn.cpp`; thread-safe,
best-effort) into one of three files in the active profile. Each record is prefixed at that chokepoint
with a local-time `[HH:MM:SS.mmm]` stamp (only at a line boundary, so a partial line is never split).

## How a line is written

`AgentMaster/LogAppender.h` (header-only Win32, UI_THREAD.md §20i: item 5 of §20j) keeps ONE append handle per log
file while its lines come:

- **A line is one write into the file cache:** 2.6 µs measured on the owner's PC, against 132 µs for the open, write
  and close per line it replaces (most of that the open and the close, where an antivirus looks at the file). The line
  is in the file when the call returns, as before: a crash or a kill of the process loses nothing. The lock is held
  only for that write; the UTF-8 conversion runs before it, and an open, a close and the path check run outside it.
- **Atomic appends:** the handle has `FILE_APPEND_DATA` without `FILE_WRITE_DATA`, so the kernel puts every write at
  the end of the file. The writers that append this way never overwrite one another's records: every appender (the
  EXE has its own, and another process such as the CLI or a harness child too), the updater's `[update]` and the
  installer's `[install]` lines (`FILE_APPEND_DATA` per line). The C runtime's append mode, used before, seeks to the
  end and then writes, so two writers at the same moment could write at the same offset. ⚠ One writer still appends
  that way: the conversation-hold gate's PowerShell (`[conv-hold]`, two lines per held start; .NET's `FileMode.Append`
  writes at the end it found when it opened), so a record of ours landing between its open and its write can be
  overwritten — rare, and as before.
- **Readers while it is held:** the handle shares reading, writing and deleting, so every reader that itself lets
  others write reads the file at any time: the C runtime, Python, `Get-Content`, MSYS `cat` / `grep` / `tail`, VS Code,
  `CopyFile` / `Copy-Item`, the e2e driver, the install's tail (`[IO.File]::Open` with `ReadWrite, Delete`). Explorer
  can delete or rename it. ⚠ A reader that refuses to share writing (.NET's `File.ReadAllText` / `File.OpenRead`, whose
  default is `FileShare.Read`) is refused while ANY writer holds the file — Windows' sharing rule, which no share mode
  of the writer can lift. A new reader of the logs opens them shared for writing.
- **Closed after 250 ms of quiet** (`kIdleCloseMs`) by a thread-pool timer: production's hooks.log (a 3.9-hour run of
  0.8.0.21) is then held about 2 % of the time, and 6.8 % of its lines open the file again (2 s would hold it 10.6 %
  of the time for 4.8 %).
- **A rename or a delete while it is held:** each run of the timer (every 250 ms while lines come) checks that the
  file's path still names the handle's file (volume + file id; and the handle's delete-pending flag); when it does not,
  the handle is closed and the next line starts the file again at its path. Until then lines go to the renamed (or
  deleted) file.
- **One appender per module:** in TerminalApp.dll, `AppendStateLog` and the startup timer (`StartupTiming.h`'s
  `[startup]`, `[path-guard]`, `[tabrow]` … lines) share one (`LogFiles::SharedAppender()`); the EXE's startup timer
  has its own. The shared appender is created at the first line and never destroyed, so a line written during the
  process's teardown still finds it.
- **Failures lose the line, silently:** no folder (the profile not resolved yet), a refused open, a failed write
  (retried once through a fresh open), no memory. This is the logging path: nothing in it may log (§ *Exception
  forensics*, the last bullet).
- Tested by `TestLogAppender` (`tests/tests_log_appender.cpp`, on real files): the stamps, the readers while held, the
  idle close, a rename and a delete noticed while lines keep coming, two appenders' records from two threads all whole.

## The files

- **`hooks.log`:** the hook event stream (`[SessionStart]`, `[UserPromptSubmit]`, `[Stop]`, …), the
  engine's mechanism tags, and the `[nav]` user-intent trail. The EXE-side writers — the updater's
  `[update]`, the portable installer's `[install]`, the startup notes `[path-guard]`, `[taskbar-badge]`,
  `[taskbar-frame]`, `[startup-hang]`, and the auto-hiding tab row's `[tabrow]` (on / off, held out / released, each
  reveal with its reason, each hide, a caught failure: TAB_STRIP.md *Auto-hiding the tab row*) — append here too.
- **`autorunner.log`:** the Prompt Queue Runner's scheduler — `[send]` (accepted for delivery, not yet
  delivered), `[send-deferred]`, `[advance-skip]` (why the queue did not move; change-deduped per
  session), `[plan-done]`, `[stop-on-error]`, `[pause-all] on|off`, `[enter-retry] <id> press k/3`,
  `[enter-retry-giveup]`.
- **`scanner.log`:** the PULL reconciler — every `[recon-*]` synth (`recon-run`, `-stop`, `-stop-idle`,
  `-stop-hold`, `-block`, `-block-presence`, `-resume`, `-resume-presence`, `-subagent`, `-error`,
  `-error-release`, `-cutoff`, `-dormant`), `[decay-waiting]` and the transcript watcher's `[watch]`.
- **Both hooks.log and autorunner.log:** every verdict that pauses a runner or changes its mode —
  `[lost-send]`, `[merge-detected]`, `[send-reclaim]`, the terminal `[send-verify] … FAILED` and the
  box-not-visible `[send-verify] … HELD`, `[interrupt-hold]` / `[interrupt-resume]`.
- `forwarder-errors.log`: the hook forwarder's own drops (no session id, no pipe, a dead pipe's connect
  timeout) — lines that never reached the bridge.
- **`voice.log`:** the Telegram voice notes' engine (MESSAGING.md §21.43, [VOICE.md](VOICE.md) §6.6) — `[voice]` the
  worker's start, readiness, idle end and stop, and one line per transcription (the audio's length, the engine's and the
  whole time, the vocabulary's size, the other engines' hearings, every respelling, the correction's time and outcome —
  `(changed)`, `(unchanged)` or `FAILED after N ms: <why>`), and a correction the guard refused with the start of the
  model's answer; `[voice-worker]` the worker's own stderr line by line (a Python traceback, a model download's progress).
  The service's side of each note is in hooks.log (`[msg] … voice note …`).
- **`harness\logs\<conversation>-<yyyy-MM-dd>.jsonl`, DEBUG MODE ONLY:** the AI search's conversation log (SESSIONS.md
  §9.17, `SessionSearchLog`) — every request of `sessions-search` (the Sessions page, the side panel) and `telegram-search`
  (the Search topic) written down whole as JSON lines: the request, the model's plan, every tool call with its arguments
  and its WHOLE result, the shown sessions with their whys, the reply, each request's time, tokens and cost. Not an
  `AppendStateLog` file: one JSON object per line, no `[HH:MM:SS]` stamp (each line has `at` and `t`), one file per local
  day, 30 days kept. Off outside debug mode (`Profiles::IsDevOrDebugPackage()`): the lines hold the user's words.
  `tools/ai-search-eval/review_log.py` reads them back.

## hooks.log's three layers

1. **The hook event stream:** the push state machine's input, one line per hook.
2. **Mechanism tags**, each carrying the ids involved: `[fork]`, `[resume]`, `[restore-fresh]`,
   `[restore->refork]`, `[rehome]`, `[spawn]`, `[launch-fail]`, `[launch-blocked]`, `[archive]`,
   `[teardown-archive]`, `[codex-*]`, `[adopt-*]`, `[pending]`, `[notify]`, `[update]`, `[trust]`,
   `[transcript]`, `[cmd]`, `[cmd-fire]`, `[cmd-expire]`, `[persist-fail]`, `[persist-read-fail]`, `[persist-guard]`,
   `[persist-shadow]`, `[migrate]`, `[observer]`, `[activity]`,
   `[orphan]`, `[orphan-reap]`, `[close-successor]`, `[unread]`, `[taskbar-badge]`, `[tags]`, `[harness]`,
   `[ai-search]`, `[sessdb]`, `[msg]`, `[teams]` (the Teams connector, TEAMS_CHANNEL.md: its start and stop, every change
   of who posts / edits / reads / reacts (`[teams] routing: …`), the sign-in code, a Graph refusal as `[teams] <purpose>
   HTTP <status> <code>: <message>` — never a token or a URL —, a thread made, a history replayed, a write given up, a
   reply written while closed), `[render]`, `[tab-size]`, `[strip]`, `[deactivate]`,
   `[retired-host]`, `[restore-wake]`, `[api-error-rewind]`, `[interrupt-rewind]`, `[fork-stop]`, `[auto-restart]` (the
   automatic restart after a cut-off response or a temporary API failure: its gates, a temporary failure's back-off, the
   restart, healed / not healed — HOOKS.md *Connection lost mid-response — the automatic restart*), `[notify-release]` (a
   toast that restart held, shown after all), `[link]` (the session link's server: `listening on 127.0.0.1:<port>`, each
   tab's mod saying `hello`, `not started: …`; MOD_LINK.md §14 — a link's token is never written), `[btw]` (a side
   question's way: the in-session fork's outcome with its cache use, or the headless fork's answer, model and child;
   MESSAGING.md §21.56.6), `[keep-awake]` (the app-wide Keep Awake: every real mode change with the surface that made it,
   the hold's start and end, a power request Windows refused; AGENT_MANAGER.md *Keep Awake*);
   - **the UI thread's health** (every window shares one UI thread, so these speak for all of them): `[ui-stall]` (the
     watchdog: a window's UI lane silent for 20 s or more, its rescue and restart ladder — Engine.h) and `[ui-latency]`
     (the latency monitor, UI_THREAD.md §19, `UiLatency.h`: an engine thread sends a no-op message to each UI thread every
     50 ms and times the answer, which is about the least a key press waited then. A minute that kept input waiting
     100 ms or more writes one line — `[ui-latency] UI thread <tid>, the last 60 s: input waited 100 ms or more N times
     (250 ms or more: …, 1 s or more: …), <sum> s in all, the longest <ms> ms; each wait in ms @ seconds before this
     line: <ms>@<s> …; <n> checks` — and a wait of 1 s or more also writes `… kept input waiting <ms> ms (answered just
     now)` at once (10 a minute at most; `did not answer for 10000 ms or more` for a check that timed out). A quiet minute
     writes nothing, and `monitor armed` marks its start. The waits' offsets show a periodic stall as a period);
   - **delivery forensics:** `[ups]` (one per UserPromptSubmit: echo consumed / recorded as Typed / noise
     / EMPTY), `[pull-echo]`, `[gate]`, `[draft-swap]`, `[draft-fork]`, `[draft-restore]`,
     `[send-verify]`, the verified presser's `[enter-retry]`, `[delivered]` (bytes that reached the
     ConPTY, against autorunner.log's `[send]`), `[advance-dropped]` (a turn completed in a process with
     no advance handler: never the app);
   - **the window-restore story**, one trace per `windowId`: `[window-claim]` / `[window-fresh]` →
     `[rehome-begin]` (every tab ref by session id + the focus target) → per tab `[rehome] window <id>
     resume|skip <sid>` (a skip carries its reason) → `[rehome] window <id> resumed=N shells=M skipped=K held=H`;
     `[window-save]` is the change-gated saved tab set and `[reopen]` the "Reopen Windows (N)" dispatch.
     PERSISTENCE.md §16 (HELD TAB REFS): a skip the restore keeps in the record ends in `— HELD in the record`.
     The causes are `(the launch made no tab — see the line above)`, whose line above is the `[launch-blocked]` or
     `[launch-fail]` that says why; `(unknown — fleet not loaded / pruned) — HELD … sessions.json could not be used at
     this start`; and `skip shell #<n> (its saved actions could not be read)`. `held=H` counts them, and
     `[rehome] window <id> let go of held tab ref(s) whose session has a tab again; N still held` marks one that came
     back. A restore without a transcript logs `[restore-fresh] <sid> … (no transcript: a fresh conversation under the
     session's own id)`: the id is kept.
3. **`[nav]`, the user-navigation audit trail** (`LogNav(msg)` writes `[nav] <msg>`; `ShortId(id)` is the
   8-character id). `grep '\[nav\]' hooks.log` reconstructs the user's journey.

## The [nav] trail

- **Begin/end pairing:** every action that launches or tears down a process logs a BEGIN before the work
  and an END after it, so a begin without its end pinpoints a crash or hang mid-action. The END of a
  creating action carries the new managed id, resolved from the created tab (`_ClaudeSessionForTab`), so
  a resume or fork that fell back to fresh reports the new id. A blocked launch (no native `claude.exe`)
  still logs its `…-done (blocked …)`.
- **Paired funnels:** `fork-click` ↔ `fork-done new=… from=…` (the Sessions page's fork) ·
  `fork-managed-begin` ↔ `fork-managed-done` (a live session's fork) · `resume-click` ↔ `resume-done` (or
  `resume -> jump` when already open) · `open-new {claude,codex}` ↔ `… done` · `adopt-{external,codex}` ↔
  `… done` · `restart-begin` ↔ `restart-done` · `handover-begin` ↔ `handover-done new=… from=…` (and the
  `handover-here` / `handover-standby` twins) · `close-begin` ↔ `close-done` · `sessions-page open-begin` ↔
  `shown` · `reopen-windows-begin` ↔ `…-done` · `close-all begin tabs=N managed=M` ↔ `close-all done` ·
  `deactivate-begin` ↔ `deactivate-done` · `tab-drag-begin` ↔ `tab-drag-end`.
- **Other covered actions** (user-driven, never per tick; ~52 sites):
  - **Sessions page:** `search` (the query + active scopes + fast count, then `search-done content=N`),
    `select` (row click and Up/Down, tagged `via=name/dir | content | browse`), `favorite on/off`, `hide` /
    `unhide`, `sessions-page close (back)`, `sessions ai …`.
  - **Cross-cutting:** `activate` (local or the cross-window fan-out), `rename` (the Explorer and the
    tab-strip sync, the latter only on a real change).
  - **Teams** (TEAMS_CHANNEL.md §7.5, §8): `remote teams queue <sid8> chars=N`, `remote teams /steer … -> sent | queued
    first`, `remote teams esc | /enter | deactivate | screen | restart | wake <sid8> -> asked the hosting window`,
    `remote teams emoji <sid8> -> <action>`, `remote teams <kind> <sid8> -> <action>` (a watched reply's emoji),
    `remote teams unqueue <sid8> -> removed | not waiting`. A reply that waits (§15.9): `remote teams queued <sid8> -> its
    reply was edited: the prompt has the new words (chars=N) | its reply was edited into a command: refused, the prompt
    keeps its words | its reply was deleted: out of the queue | its reply was deleted (the prompt no longer waits)`,
    `remote teams movefirst <sid8> -> first in the queue | not waiting`, `remote teams sendnow <sid8> -> its words go by
    /steer's path | not waiting`, `remote teams /queue <sid8> -> listed`; and in autorunner.log the scheduler's `[pre-send]
    <sid> a remote prompt's message was deleted or edited in its connector (telegram | teams): the queue changed, the plan
    decided again`. A new session from a new post (§9.1): `remote teams new post
    <post id> -> folder step (N folders) | model step (N choices) | window step (N windows)` for a step that is asked;
    `-> folder | model | window taken by its default`, `-> the default folder is gone: its default ended | the default
    folder did not answer | the default model is gone from the menu: its default ended | the default window is closed:
    its default ended` for a step that a default decides; `-> the next pick of its <step> step is kept for <period>`,
    `-> folder picked | model picked (<target>) | window picked`, `-> not a folder: <folder> | the folder did not answer:
    <folder>` for the owner's picks; `-> not opened: the PC can start no session now | not opened: teamsInbound allows no
    words from Teams`, `-> deleted: its step ends | its step was deleted: the step ends`. Then the launch's begin and
    end, `remote teams new session <sid8> dir=<folder> [model=<target>] [window=<name>] -> asking a window` and `remote
    teams new session <sid8> -> opened; the post is its thread | opened; it has a thread already | no window took it |
    <RemoteLaunchResultName>` (a begin without an end: the answer never reached the tick). The legend's commands
    (§9.2): `remote teams /defaults -> shown`, `remote teams /defaults stop <step | all> -> ended | none was set`,
    `remote teams /status (the legend) -> shown`. 📜 (§8): `remote teams allscreen <sid8> -> drawing <level>[+diffs][+last]`, and its `[teams] conversation pictures of
    <sid8>: …` line (parts posted of drawn, rows and rows left out, KB, the drawing's time, a failure). 🔀 (§8): `remote teams
    fork <sid8> -> not asked: <why> | asked (<situation>) | asking a window (<ForkTurnChoiceName>) | no window took it | opened
    <new sid8> [(fresh)] | <RemoteLaunchResultName>`, and the answer to its question as `remote teams fork <sid8> -> pick | no`.
    `/newsession`: `remote teams newsession <sid8> dir=<folder> [model=<id>] -> asking a window`, then `remote teams newsession
    <sid8> -> opened <new sid8> | no window took it | <RemoteLaunchResultName>`. 🔎 Search (§9.3): `remote teams search -> asked
    (turn N, M chars) | answered (N sessions) | failed | cleared`, `remote teams search pick <n> <sid8> -> open already | resume
    asked | no window took it`, `remote teams search emoji <n> -> not the newest answer` (a number emoji on an answer
    whose rows are gone; one on the newest answer logs the pick's own line), `remote teams search resume <sid8> ->
    <RemoteLaunchResultName>`, and `[teams] posting the Search thread's root`. Claude's questions (§15.12): `remote teams question <sid8> -> <action>[ (too late) | (not a
    question of this run)]` for an emoji on a question's reply, `remote teams question <sid8> -> typed reply taken | not
    taken`, `remote teams question <sid8> -> answered | cancelled[ (too late)]`, and the dialog's own lines `[teams] <sid8>
    question <n>: shown in its thread (N question(s)[, no alert: …]) | decision handed to the hook (N of M question(s)
    answered, B bytes | cancel) | TOO LATE (…)[: it was answered in Telegram first] | answered from Teams | answered in
    Telegram | ended (<why>)` — counts and sizes only, never the owner's words. The card's raw Enter (§15.9): `remote teams
    enter-key <sid8> -> asked the hosting window`, then `-> pressed (it met: prompt | empty | menu | no-box | unknown) |
    not-running | not-claude | busy | failed`, or `-> held (…)`, `-> repeated (…)`, `-> no-answer (…)` with no window asked.
    The conversation hold (§15.12): `[teams] <sid8> conversation hold: notice queued (its tab waits; a live claude, pid
    N, runs the conversation; gate process N)`, `[teams] <sid8> conversation hold: a stale HELD file removed (its gate
    process N ended)`, `[teams] conversation hold: the notice <message id> is watched no longer (its hold ended)`, a GO
    file that could not be written with its Windows error, and `remote teams start-anyway <sid8> -> started (gate
    process N) | not waiting | failed`. The automatic restart's two emoji: `remote teams auto-restart-now |
    auto-restart-stop <sid8> -> asked the hosting window`, then `-> restarting | continuing | held | stopped |
    nothing-planned | failed`, or `-> nothing-planned (the record has no plan)`, `-> closed`, `-> no-answer (…)` with no
    window asked. `/retitle`: `remote teams /retitle <sid8> -> queued[ with a wish (N chars)] | refused:<why> | renamed |
    kept`, and `[teams] <sid8> retitled from Teams in N ms | retitle from Teams kept the title: <why>`. `/note`:
    `remote teams /note <sid8> -> shown | usage | written | line added | removed | nothing to remove | refused:store`,
    and `[teams] <sid8> note written, N chars[, cut at the cap] | removed (/note)` — the size, never the text. `/btw`:
    `remote teams /btw <sid8> chars=N -> queued[ (asked anyway)] | asked:cold-cache | refused:<why>`, `remote teams /btw
    <sid8> -> usage (N in the thread) | answered:link | answered:headless | failed | refused:no-conversation`, `remote
    teams /btw clear <sid8> -> cleared N | failed`, `[teams] <sid8> btw thread cleared from Teams (N exchange(s) |
    failed)`, `[teams] <sid8> btw from Teams answered via <way> in N ms (N chars, #n[; cache read N, written N])`,
    `[teams] <sid8> btw from Teams: no answer via <way> in N ms: <why>` and `[teams] <sid8> btw answer not kept in the
    btw thread (its file could not be read or written)` — never the question or the answer.
    The cog and the PC (§15.3, §15.4, §15.10): `[nav] teams-find-channels (cog)`, then `[teams] channel list: N
    channel(s) in N team(s) by app | azure-cli[, N team(s) left out]`, or `[teams] channel list: <why there is no
    list>` — counts only, never a team's or a channel's name; `[nav] teams-take-over (cog)` beside the service's
    `remote teams take over -> asked at the PC`; and `[teams] nothing can read the channel any more: told at the PC (a
    notification)`, once per loss, beside the channel's own `… told under the legend`.
  - **Prompt Queue:** `queue`, `queue-pop`, `send-now` (delivered or rolled back), `autorunner -> Off|Full`,
    `pause-all`, `template-save`, `template-apply` (one session, or every session in a folder with the
    count), `compose pull-draft`.
  - **Navigation:** `tab-focus` (gated on `Initialized`), `tab-swap` (a tab's conversation changed in
    place: `/clear`, `/resume`), `manager select-external`, `manager-page …`, `home-button jump-back ->
    <sid8>` / `home-button click ignored …`, `jump-to-prompt`, `notify-click`, `tab-move`,
    `tab-send-to-window`, `session-menu <verb> <scope> <sid8>`.
  - **Lifecycle and windows:** `mark-unread`, `move-out`, `manager bring-to-front`, `new-window`,
    `pane-split` (gated on `Initialized`), `duplicate-tab`, `tab-color <sid8> -> <#hex|reset> (individual)`
    / `tab-color dir=<dir> -> …`, `tag add` / `tag remove` / `tag delete` / `tag recolor`.
  - **Close and quit decisions:** `close-cancelled <sid8>`, `close-confirm <sid8> (favorite & close |
    unfavorite & close)`, `close-all cancelled …`, `window-close cancelled|confirmed|-> close ALL windows
    (quit requested)`, `quit cancelled|confirmed (closing all windows)`, `deactivate-idle-ask` /
    `deactivate-idle-answer` and `deactivate-waiting-ask` / `deactivate-waiting-answer` (the two
    Deactivate ▸ state items' "This window / All windows" question).
  - **Clipboard and shell:** `copy <field>` (the one `CopySessionField` chokepoint behind every copy menu;
    each Transcript level adds a `[transcript] <sid8> copy <level>: chars=N rendered in Xms` line or the
    reason nothing was copied; Current Prompt adds a `[pending] … copy current prompt: live|remembered
    chars=N` line or `nothing`), `copy auto-testing-prompt <sid8> (auto|typed)`, `open-path`.
  - **Transcript view:** `transcript-show <sid8> [codex] (from <menu>)`, `transcript-level`,
    `transcript-copy`, `transcript-refresh`, `transcript-close <sid8> (<reason>)`, beside the
    `[transcript] <sid8> show <Level>: chars=N blocks=M rendered in Xms` line.
  - **Settings:** `settings-save` (skipPerms / model / autorunner / claudeExe), `settings-reset tab=…`,
    `profile-change <from> -> <to>`, `check-for-updates`, `update-prerelease -> on/off`,
    `reset-hidden-sessions`; the cog opened IN PLACE (SIDE_PANEL.md §2i *Settings over the tab*; `<origin>` = `side
    panel` | `tab row menu` | `launcher`): `agentmaster-settings open over the tab (from the <origin>)` ↔ `closed over the
    tab (opened from the <origin>)`, `agentmaster-settings on the agent manager page (from the <origin>)`,
    `agentmaster-settings parked on the agent manager page, still open (<why>)`, and `sessions-page close
    (agentmaster-settings from the <origin>)` when the Sessions browser made way.
- **The fork chain reads:** `[nav] sessions fork-click row=…` → `[sessions-page->fork] source=…` →
  `[fork] <new> (forked from <source>)` → `[nav] sessions fork-done new=<new> from=<source>`.
- **Deliberately not logged:** prompt-queue micro-edits (move / delete a Pending row), opening the cog,
  the summary panel's toggles, the transcript view's folds / Expand all / line-wrap toggle, path-picker
  navigation, and pure view filters (sort column, scope, time window, row-filter facets; the active
  scopes ride the `search` line).
- **Census gating:** the observer's `[observer] census` re-logs only when Agentmaster's own fleet changes
  (the set or the identifying facts of its claudes) or every 5 min, never for external churn.

## Silent failures surfaced

- A launch that built no tab logs `[launch-fail]` (the Claude and Codex null-pane returns); a failed state
  write logs `[persist-fail]` (the `WriteAllUtf8` chokepoint behind `sessions.json`, the window records,
  templates, `dir-colors.json`, …).
- A state file that exists but cannot be read logs `[persist-read-fail] <path> could not be read (error …)`, once
  per 30 s episode (`ReadStateFileUtf8`); before 2026-10-26 a failed open read as an empty file without a word.
  The guard before every state-file replace logs `[persist-guard]`: a copy kept (`kept a copy of <path> as
  <name>.could-not-read-<stamp> (<reason>)`), a replace refused (`<path> NOT replaced: …`, once per 30 s), and the
  startup snapshot when `sessions.json` could not be used (`… the workspace as it was is kept in <profile>\recovery\
  <stamp> …`). PERSISTENCE.md §15.
  Since PERSISTENCE.md §16 a `[persist-read-fail]` also marks its file, so the save that follows the lock's end logs the
  `kept a copy` line with the reason "Agentmaster could not use it when it started". The Telegram bot's state file logs
  `[msg] state.json could not be used (<why>); the previous copy (state.json.prev) was used, and state.json is kept aside
  before it is next written`, or `… and no previous copy could be read: starting with no topic map; …`. Its WINDOW HOLD
  logs `[msg] window hold: N topic(s) kept because a window holds their session's saved tab, which its restore could not
  make (PERSISTENCE.md 16)` whenever N changes.
- State files across versions (PERSISTENCE.md §17):
  - **The version-change snapshot**, written by WindowEmperor through `Startup::Note`, with a `version-change state
    snapshot` phase line: `[migrate] Agentmaster changed from <a> to <b> at this start. The state files were copied into
    <profile>\backups\<stamp> <a> to <b> first (N file(s), the session store copying in the background)`, or `[migrate] This
    was the first start of an Agentmaster build that keeps state backups …`, or `… The state snapshot FAILED: <why>`.
  - **The older-writer repair:**
    - `[migrate] state files copied into <folder> before the repair (…)`, once per run;
    - per repaired file: `[migrate] <file>: an older Agentmaster saved it without N member(s) it does not know; put back
      from <shadow> (<path> ×<count>, …)`;
    - a repair that could not be written: `[migrate] <file>: an older Agentmaster dropped N member(s) this build can put
      back, but the repaired file could not be written …`.
  - **A newer format, never written:** `[persist-guard] <file> NOT written: its format (version N) is newer than the one
    this build writes (version M), so a newer Agentmaster wrote it; …` (once per file per process), and for the tag files
    `[persist-guard] <file> NOT written: it holds JSON that is not this version's tag list / color map (a newer Agentmaster's
    format?) …`.
  - **A shadow that could not be written:** `[persist-shadow] could not write <shadow> (error …): an older Agentmaster's
    save of <file> could not be repaired from it; …` (once per file per process).
  - **The updater's refusal of a locked `settings.json`** (an `[update]` line in hooks.log): `settings-write REFUSED (settings.json exists but
    could not be read — choice not persisted; the file keeps every setting)`.
- A profile map (`~\.agentmaster.profiles`) that exists but cannot be read at startup logs `[profile] <map> could not be
  read (Windows error N): this run opens the default profile <dir>; no saved profile choice was changed` — written by
  WindowEmperor from `Profiles::StartupProfileNote()`, since the bootstrap runs before the profile (the log's home) exists.
  An MSIX removal that kept the package's own files logs `[install] kept the package's own files in …`, and one that could
  not logs `package … NOT removed: its own files could not be kept first (…)`. PROFILES.md §2d.

## Exception forensics (Rule #18)

- A `catch (...)` runs after the unwind, when the throw-site stack is gone, so a process-wide vectored
  exception handler (`InstallThrowStackCapture`, `ClaudeSpawn.{h,cpp}`) captures each MSVC C++ throw
  (`0xE06D7363`) at raise time: ≤ 64 frames and a tick into a per-thread 4-entry ring (lock-free,
  allocation-free, capture-only, always `EXCEPTION_CONTINUE_SEARCH`). A coroutine's stored exception
  re-raised at `co_await` captures again while the older entries keep the original throw.
- **Two reporters, one chokepoint** (`LogSwallowedExceptionCore`):
  `Agentmaster::LogSwallowedException(L"<context>")` for the plain-C++ engine (which also compiles in the
  test harness and the CLI) and `AgentLogCaughtException(context)` (`AgentCatchLog.h`) for the
  TerminalApp layer, which also classifies `winrt::hresult_error` (hr + message),
  `wil::ResultException` and `std::system_error` by rethrowing (RTTI is off repo-wide). Both are
  `noexcept` and throttled ~2 s per context (failing open, with a `[suppressed N earlier repeat(s)]`
  count).
- `AgentCatchLog.h` installs `AgentWilFailureLogger`, the `wil::SetResultLoggingCallback` sink for
  `TerminalApp.dll` (wil state is per module), so every `CATCH_LOG` / `LOG_*` / fail-fast there logs
  `[wil] <kind> hr=… at <file>:<line> … ret=Module+RVA`.
- `InstallAgentExceptionTrace()` installs both once per process at engine init
  (`[exc] exception forensics installed …`).
- Frames log as `Module.dll+0xRVA` (ASLR-stable): a hooks.log line can be symbolized later against that
  build's PDBs, e.g. `./.claude/skills/debug-dumps/scripts/diasym.exe <TerminalApp.pdb> 0x22B0F9` (the PDB
  must match the build that wrote the log).
- Shape: `[exc] _ObserverProbe: swallowed winrt::hresult_error hr=0x8001010E msg="…" tid=0x1586C (no
  crash)`, then `[exc]   throw#0 (age 2ms, 31 frames): TerminalApp.dll+0x22B0F9 …`.
- ⚠ The catches on the logging path itself stay bare (`LogSwallowedException` → `LogSwallowedExceptionCore`
  → `ExcLogThrottleAllow` / `CaptureRecentThrowStacksText` → `FormatAddressModuleRva` → `AppendStateLog`
  → its appender (`LogAppender.h`, the idle close's thread-pool timer included) → `AgentmasterStateDir`):
  logging from them would recurse, and the appender holds a non-recursive mutex, so it would deadlock first.
  Each is marked `⚠ DELIBERATELY BARE`: `ClaudeSpawn.cpp`'s under one `LOGGING-PATH RECURSION RULE` block,
  the appender's (and the startup timer's writer in `StartupTiming.h`) where they stand. The classifier's
  terminal `catch (...)`, which records `"unknown exception"`, is not one of them.
