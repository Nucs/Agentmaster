# Agentmaster — Claude Code Hooks Bridge

Session **state** (Idle / Running / Waiting-for-you / Needs-approval / Error / Done) is
derived from **Claude Code hooks**, not by parsing the terminal. Hooks are the authoritative
**PUSH** path: low-latency and exact, where the Ink TUI's redraw stream is neither
(Correctness Rule #1/#7 — "state is hook-derived, never screen-scraped").

This is the floor's *fast* layer. Beneath it sit two **PULL** layers that never set state on
their own: the `SessionScanner` transcript-tail reconciler (a backstop that synthesizes a
`Stop` from the on-disk transcript) and the **Fleet Observer** (out-of-band PEB/transcript
survey — see [`OBSERVER.md`](OBSERVER.md)). The observer *enriches* facts but **NEVER** writes
`SessionState` (Rule #13); hooks remain authoritative for state. A hooked session and an
un-hooked one converge on the same record — the difference is latency.

## Session correlation

When the Manager spawns a session it sets two environment variables on the child `claude.exe`
(`ClaudeSpawn.cpp` — `BuildClaudeSpawn`, via `AppendManagedClaudeEnv`):

```
CCMGR_SESSION_ID=<guid>     # == Claude's own --session-id  (the correlation key)
CCMGR_HOOK_PIPE=\\.\pipe\agentmaster.<pid>   # where to post (the live bridge)
```

`CCMGR_SESSION_ID` is the GUID passed to claude as `--session-id`, so for a session's **first**
conversation the hook payload's `session_id`, the wire `sessionId`, and the `SessionInfo.id` in
the registry are **one value**. The forwarder resolves the id **payload-first**: the hook
payload's `session_id` (Claude's *current* conversation) → else `CCMGR_SESSION_ID` (the
launch-time fallback, and the only id a session we did **not** launch has when its payload lacks
one). Payload-first is load-bearing because Claude's conversation id can **diverge** from the
launch id — `/resume` (into another conversation) and `/clear` switch the active `session_id`
(a `/compact` does **not**: it is in-place, same id + same file — see *Compaction*), while the env
(and the cmdline `--session-id`) stay **pinned at spawn**. Env-FIRST
stranded such a session: every post-divergence hook fed the dead launch id, which owns no
transcript of its own, so the missed-`Stop` reconciler (it reads a terminal `stop_reason` from
the transcript tail) could never release it — it stuck in the last mis-attributed state (a
permission `NeedsApproval` that never cleared, or `Idle` while the real conversation ran). For a
normal spawn the first conversation's payload id == our `--session-id` == the env, so this is a
no-op until a real divergence. `cwd` rides every record as a secondary key (the `M` working
directory).

For sessions the Manager did not spawn (a hand-typed `claude` in a `+` tab), two discovery
fallbacks make it self-wire:
- **Pipe:** if `CCMGR_HOOK_PIPE` wasn't inherited, the forwarder reads `<profile>\bridge.json`
  (`{ "pid", "pipe" }`, written by `WriteBridgeDiscovery` at engine start) to find the live bridge.
  The discovery path is baked into the generated forwarder per-profile (`BuildForwarderScript(stateDir)`) —
  a hardcoded `~/.agentmaster` literal would route a dev-profile session's hooks to the release
  instance's bridge (Rule #15).
- **Adoption key:** the forwarder echoes `$env:WT_SESSION` as the wire's **`tabToken`** field, so
  the app can match the hook back to a live ConPTY (`ITerminalConnection::SessionId()`) and bind a
  stdin injector — promoting an observed session to full observe **+ control** (Rule #9).

> ⚠️ **The hook fast-path is degraded for `+`-tab claudes.** WT regenerates a `+` tab's child env
> from the registry (`til::env::regenerate`), dropping the runtime-only `CCMGR_*` vars and the PATH
> shim — so a bare `claude` typed there fires **zero** hooks. A Manager-*Launched* session is
> unaffected (it sets env explicitly via `spec.env`). This degradation is *why* the Fleet Observer
> exists: it keys binding on the roster correlation, not on the shim/pipe env (Rule #13).

### Built-in commands that move a conversation — background sessions, `/branch` (2026-11-18, NOT BUILT yet)

The whole picture (Claude Code 2.1.322's daemon, which command does what, what Agentmaster does about each) is
OBSERVER.md §21. What it means for the hooks:

- **A Claude Code BACKGROUND session's hooks carry no `tabToken`.** `/fork <task>` (fleet on), `/background` (`/bg`)
  and `/subtask` run conversations in Claude Code's daemon; its jobs inherit the tab's environment (our `CCMGR_*`,
  `AM_SESSION`, `AM_LINK*`, and our `--settings` through the job's `respawnFlags`) EXCEPT `WT_SESSION`. So the wire's
  `tabToken` is empty and the hook adoption can bind nothing: such a SessionStart makes a live, untitled `external`
  record and, since 2026-11-18, fans out to no window (`OnHookEvent`: it only logged `[bind-try] … token=` and
  `[adopt] … observe-only (no tabToken)` in each). The Fleet Observer places the record: a tab whose claude shows the
  job binds it (its WT_SESSION stamped by the observation), a job no tab shows gets a card of its own, a daemon spare's
  placeholder is forgotten, and a record nothing runs any more is retired (OBSERVER.md §21c).
- **`/branch [name]`** writes a copy of the conversation and switches the SAME claude to it: a SessionStart with
  source `fork` (`kHookSourceFork`) and the tab's token, which re-homes the tab like a `/clear`. `OnHookEvent` gives the
  new record `DeriveForkTitle` of the other record holding that ConPTY ("gaprush" → "gaprush (fork)"), while its title
  is empty or still the folder name the bind derived (`SessionInfo::titleDerivedAtBind`, set by
  `_BindClaudeSessionToTab` — the observer can bind first). A `[branch]` line says so. No `continuedFromId`: the copy
  holds the history itself (every line carries `forkedFrom`), so the summary needs no extra link.
- **`/cd <path>`** keeps the session id (the transcript moves to the new folder's project): nothing to follow.

### Nested claudes — a claude that an agent runs never takes the tab (2026-12-22, NOT BUILT yet)

**What happened.** An agent's Bash tool can run a claude of its own (`claude -p "…"`, a script that asks a model). That child
inherits everything that marks the tab: `WT_SESSION`, `CCMGR_HOOK_PIPE` and, through the PATH shim, our `--settings`. So its
hooks looked exactly like the tab's own, and its `SessionStart` read as "this tab's claude switched conversation". The tab was
re-homed: the parent was marked closed while it kept working, its title, note, side panel pin and Telegram topic went to the
child, its queue could no longer be delivered, and a restart reopened the child. Nothing undid it, because the parent's process
never changed, and only a changed pid revives an archived record. Production's log of 2026-10-21 holds 14 such runs; 13 took the
tab, eight of them within 50 minutes in one tab. It happened again on 2026-12-22, while this fix was being tested.

**What tells the two apart** is the process that ran the hook, so the bridge reads it (`HooksBridge.cpp`):
`GetNamedPipeClientProcessId` names the forwarder, and `ResolveHookSender` (`ProcessInspect.cpp`) walks up its parents
(`NtQueryInformationProcess`, no Toolhelp snapshot, well under a millisecond, read as soon as the client connects, because the
forwarder exits right after its write). `JudgeHookSender` (pure) takes the nearest `claude.exe` above it as the sender, and notes
whether another one stands above that. The walk ends at Agentmaster's own process, and at a parent YOUNGER than its child (a
reused id). The answer travels on `HookMessage` (`claudePid`, `claudeStartUnixMs`, `insideAnotherClaude`), never on the wire.

**The rule** (`SessionRegistry::_DropNestedClaudeHook`, the first thing `OnHookEvent` does). The registry remembers the claude that
runs each tab (pid + start, from every hook it accepts), and judges in this order:

1. The sender could not be read: nested only when this session was judged nested in this tab before. Otherwise handled as before
   senders were read. A run's last `SessionEnd` often comes from a process that is already gone.
2. The sender is the tab's own claude: never nested, whatever conversation it names. `/clear`, `/resume` and `/branch` keep the
   process, so they re-home the tab as always.
3. The tab's own claude still runs, and the sender is another, younger one: **nested**. The hook is dropped whole: no record, no
   card, no topic, no state change, no token written. An OLDER sender is the real host instead (a claude never starts before its
   parent), so a nested run whose hook came first cannot keep the tab.
4. The tab's own claude has ended: the new one takes the tab over (the user typed `claude` again).
5. No hook of the tab's own claude was seen yet: nested when the process tree shows a claude above the sender AND the tab already
   has another live session.

One `[nested-claude] dropped …` line per run in `hooks.log`. A nested run with `--resume <an existing session>` is dropped too,
so it can neither move that record's state nor write this tab's token on it.

**Limits.** A nested claude that is started detached, after its parent claude ended, takes the tab over like a typed one (rule 4).
The Fleet Observer still counts the child as a claude under the tab, as it did.

**Tests:** `tests_nested_claude.cpp` (`TestNestedClaudes`): the chain, every rule, the unknowns, and real processes over the real
pipe (copies of `cmd.exe` named `claude.exe`: the outer sends its SessionStart, runs an inner one, then sends a prompt).

## Transport

There is **no JSON on the wire** and no network. One hook invocation produces one **UTF-8,
newline-terminated, TAB-separated** record posted to a **local named pipe** the app hosts
(`\\.\pipe\agentmaster.<pid>`, `HookPipeName()`). Keeping the wire format flat means the native
bridge needs no JSON dependency; the **PowerShell forwarder** — which *does* have
`ConvertFrom-Json` — parses Claude's hook JSON from stdin and emits the few flat fields.

- **Forwarder:** `agentmaster-hook.ps1` (authored by `BuildForwarderScript`, written by
  `MaterializeSharedHookFiles` with a UTF-8 BOM). Pure-ASCII PowerShell that decodes everything it
  reads as UTF-8 (see *Encoding* below), best-effort throughout — any failure is
  swallowed so a hook never breaks the Claude turn. A bounded `Connect(1000)` means a stale
  discovery file fails in ~1 s rather than stalling the turn; with the app running the local pipe
  answers in <50 ms.
- **Bridge:** `HooksBridge` (`HooksBridge.{h,cpp}`) — a named-pipe server (`Start`/`Stop`/`_Worker`,
  4 worker instances) created in `Engine.cpp` with `SessionRegistry::OnHookEvent` as its sink;
  it logs `[engine] bridge listening on \\.\pipe\agentmaster.<pid>` at startup. **Exactly one
  bridge per process** (M9 `SharedEngine` — the `<pid>` pipe is unambiguous *because* there is one
  bridge shared by every window).

### The wire line

```
event \t sessionId \t cwd \t isQuestion \t permission \t tool \t tabToken \t prompt \t ts \t source \n
```

| # | Field | Notes |
| --- | --- | --- |
| 1 | `event` | `SessionStart` / `UserPromptSubmit` / `Notification` / `Stop` / `SubagentStop` / `PreCompact` / `PostCompact` / `SessionEnd` |
| 2 | `sessionId` | Claude's **current** conversation id (payload `session_id`; == `--session-id` == `CCMGR_SESSION_ID` until `/resume`/`/clear` diverge it — `/compact` keeps it) (**required**) |
| 3 | `cwd` | the session's working directory |
| 4 | `isQuestion` | `1`/`0` — set on `Stop`: did the agent's last message end in `?` (question-guard) |
| 5 | `permission` | `1`/`0` — a `Notification` requesting tool permission (vs. an idle notice) |
| 6 | `tool` | associated tool name, when applicable |
| 7 | `tabToken` | the hosting `WT_SESSION` GUID (for adopting a hand-typed `claude`) |
| 8 | `prompt` | **escaped**; set ONLY on `UserPromptSubmit` (so the Prompt Queue records *every* message a session got) |
| 9 | `ts` | the hook's **fire time** (unix ms, UTC) — the event-ORDERING key (see *State machine*) |
| 10 | `source` | the payload's own **discriminator**: `SessionStart` `source` (`startup`/`resume`/`clear`/`compact`/`fork`), `Pre/PostCompact` `trigger` (`manual`/`auto`), `SessionEnd` `reason` (`clear`/`resume`/`logout`/`prompt_input_exit`/`other`); empty otherwise. Validated to a `[A-Za-z0-9_-]{0,32}` token (else empty — `SanitizeWireSource`, mirrored in the forwarder) because the state machine compares it LITERALLY (see *Compaction*) |

Fields 1–2 are required; the rest are optional (a tolerant parser accepts older/edge forwarders
that omit the tail). `cwd`, `tool`, and `tabToken` are assumed free of TAB/newline (true for
Windows paths, Claude tool names, and a plain `WT_SESSION` GUID). The **`prompt`** is the
one field that can carry TAB/newline, so it is **escaped** — `\` → `\\` first, then tab/CR/LF →
`\t \r \n` — by **both** the forwarder and `BuildWireLine`, and un-escaped on parse. The
PowerShell escape (`-replace '\\','\\'` first, then the whitespace replaces) must mirror
`WireEscape` byte-for-byte; this is the one seam the C++ tests can't cover (verify with a parity
check — see Gotchas in `CLAUDE.md`).

The trailing **`ts`** is the hook's **fire time** (`[DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()`,
stamped FIRST in the forwarder — before the stdin read and the Stop path's transcript work — and
mirroring C++ `NowMs()`). It exists because hooks are independent fire-and-forget processes whose
arrival order is NOT their fire order: the `Stop` forwarder tails the transcript before connecting,
so turn N's `Stop` can land *after* turn N+1's `UserPromptSubmit` — the ordered state machine
(below) uses `ts` to detect that. Appended LAST deliberately: an old 8-field line parses with
`ts == 0`, and an old parser ignores the extra field — both skew directions across a deploy stay
compatible. `ts == 0` also keeps a non-numeric / overlong value out (the parser is digits-only +
bounded). A `ts == 0` parse never reaches the state machine as 0: the bridge stamps the line's
ARRIVAL time instead (`HooksBridge.cpp`, both dispatch paths — DELIVERY.md §13). A missing `ts` from
a current forwarder means a truncated or garbled delivery, and a 0 would DISABLE the stale-Stop and
too-fast-Stop checks below (both are gated on `ts != 0`) — the ea1dc3dd double-send. Arrival can only
overstate the fire time, so a suspect event errs toward reading stale, the self-healing direction. The canonical format + the
(de)serializers live in **`HookWire.h`**: `BuildWireLine` / `ParseWireLine` / `WireEscape` /
`WireUnescape` — shared verbatim by the bridge and the unit tests so the format has one source of
truth.

The **10th field `source`** follows the same append-LAST rule: a 9-field line (an older forwarder)
parses with `source == ""` and takes the historical, source-blind path, and a 9-field parser ignores
it. The forwarder used to throw the payload discriminator away — which is why a compaction's
`SessionStart` was indistinguishable from a real (re)start (it demoted a running turn to `Idle`;
see *Compaction*).

### Encoding — every text the forwarder reads is decoded as UTF-8 (the Hebrew-prompt fix)

Claude writes the hook payload to the forwarder's stdin as **UTF-8 JSON**. The forwarder used to
read it with `[Console]::In.ReadToEnd()`, which Windows PowerShell decodes with the **console's
input code page** — the OEM page of the ConPTY the hook runs under (437, 862, …). Every non-ASCII
character in a prompt therefore reached the bridge as mojibake: `שלום` arrived as `╫⌐╫£╫ò╫¥`, an
em dash as `ΓÇö`, an emoji as four junk characters. Measured over the release fleet: **481 of 1014**
non-ASCII `Typed` rows were garbled, **405** of them recorded **twice** (the garbled push row + the
scanner's correct transcript twin, which the dedupe could not match), and no non-ASCII prompt's push
echo could ever match the prompt we had sent (the pull-echo carried those deliveries alone).

Now (`BuildForwarderScript`, pure ASCII still):

- **stdin** is read through `New-Object System.IO.StreamReader([Console]::OpenStandardInput(),
  (New-Object System.Text.UTF8Encoding($false)))` — the raw stream, decoded as UTF-8 explicitly. The
  console's code page is **never** changed (`[Console]::InputEncoding = …` would re-code-page the
  console SHARED with claude and its shell). The old `[Console]::In` read survives only as the
  fallback when the stream read throws.
- **bridge.json** and the **transcript tail** (the `Stop` path's question test) are read with
  `Get-Content -Encoding UTF8` — both files are BOM-less UTF-8, which Windows PowerShell would
  otherwise read in the ANSI code page.
- The **wire line** was already written as UTF-8 bytes (`[System.Text.Encoding]::UTF8.GetBytes`),
  and the bridge decodes UTF-8 (`HooksBridge.cpp` `Utf8ToUtf16`) — unchanged.
- The **script file** is written with a **UTF-8 BOM** (`MaterializeSharedHookFiles`). Windows
  PowerShell 5.1 — what `powershell -File` runs — decodes a BOM-less `.ps1` in the ANSI code page,
  and the script embeds this profile's paths (the bridge.json discovery fallback + the drop log).
  Under a non-ASCII Windows user name (a Hebrew one, say) those literals parsed garbled and the
  discovery fallback looked in a folder that does not exist — the hook was dropped. Measured on
  Windows PowerShell 5.1 with the pre-fix script: *no delivery at all* from a Hebrew-named profile
  folder; with the fix, delivered intact.

Verification (no build needed): extract the script from `ClaudeSpawn.cpp`, write it with and
without the BOM, run it under `powershell -File … -Event UserPromptSubmit` with a Hebrew/emoji
payload on stdin, and capture the wire line on a throwaway pipe served by a second PowerShell —
the pre-fix script delivers cp437 mojibake, the fixed one the exact prompt. `TestForwarderEncoding`
(`tests_invisible.cpp`) pins the script shape + the BOM on disk. The prompt text itself then goes
through the invisible-character compare key before any echo match (`DELIVERY.md` §15).

## Hook invocation — exec form, timeouts, the Stop fast path

**The 2026-09-25 report: "hooks at end and launch go till timeout".** Three things made a forwarder
run slow, and claude WAITS on most of them (`SessionStart` before the first prompt, `UserPromptSubmit`
before the prompt is sent, `Stop` before the turn ends, `PreCompact` before compacting):

1. **Claude runs a shell-form hook through its shell, and on Windows that shell is Git Bash.** A
   non-interactive bash sources `$BASH_ENV` before it runs anything. On this machine that is the
   user's `~/.claude/bash-env.sh`, which rebuilds a cache every 30 minutes: measured **0.2–0.7 s warm
   and 6–15 s on a rebuild**, paid by every forwarder run. Claude's own hook records in the
   transcripts show it: a **SessionStart of 11.6 s** (2026-09-23 04:23) and a **Stop of 15.3 s**
   (2026-09-23 15:01), both with `bash-env.sh: line 81: …/.env-cached-win-…: No such file or
   directory` in their stderr (the cache-miss branch).
2. **SessionEnd gets 1.5 s in total.** Claude (≥ 2.1.74) gives the whole SessionEnd phase 1.5 s
   unless some SessionEnd hook declares a longer `timeout`; then it takes the largest, capped at
   60 s (`CLAUDE_CODE_SESSIONEND_HOOKS_TIMEOUT_MS` overrides both). Nothing declared one, so a
   forwarder behind a Git Bash start was cancelled mid-flight, and so were the user's own
   SessionEnd hooks.
3. **The Stop forwarder re-read the transcript.** It parsed up to 60 JSONL lines of the tail on
   every turn end, only to learn whether the last assistant text ends in `?`.

**The fix** (`ClaudeSpawn.{h,cpp}`):

- **Exec form** (`BuildHooksSettingsJson`'s `execHost`). Claude Code 2.1.139 added a hook `args`
  array: with it, `command` is spawned **directly, with no shell**. Each forwarder hook is now
  `"command": "<System32>\WindowsPowerShell\v1.0\powershell.exe", "args": ["-NoProfile",
  "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", "<forwarder>", "-Event", "<Event>"]`.
  No bash, no `BASH_ENV`, no quoting (every argument is its own JSON string, so a profile path with
  spaces needs nothing). The host is Windows PowerShell 5.1 by full path (`ResolveHookHostExe`),
  measured the quickest steady start for the forwarder: ~0.21–0.40 s, against pwsh 7's
  ~0.29–0.69 s. The forwarder is written for 5.1 anyway (its BOM and ASCII body exist for 5.1's
  parser). The PowerShell 7 sessions run in (`FindPowerShell7`) is the fallback on a Windows without 5.1.
- **The version gate** (`SelectHookExecHost`). An older claude does not know `args`: it would run
  `command` through its shell with **no arguments**, and the forwarder would never see its `-File`.
  So exec form is written only when the resolved native `claude.exe` carries a PE FileVersion
  ≥ 2.1.139 (`ReadClaudeFileVersion`, a data-only map, ~1 ms even on the 240 MB binary; this fleet
  runs 2.1.282.0). The verdict is cached per (path, size, last-write time), because the native
  installer replaces `claude.exe` in place on update. An unreadable version or no PowerShell host
  keeps the classic shell form, which every Claude Code version runs. hooks.log records each
  decision once: `[hooks] claude 2.1.282 -> EXEC-form hooks via C:\WINDOWS\system32\…\powershell.exe`
  (or `SHELL-form hooks (…)`).
- **Per-hook timeouts, in both forms.** `kHookForwarderTimeoutSeconds` (**10 s**) on every hook. The
  forwarder's own worst case is a PowerShell start plus its bounded 1 s pipe connect; before, the
  bound was claude's 10-minute default. SessionEnd carries `kSessionEndHookTimeoutSeconds` (**5 s**),
  which lifts the 1.5 s phase budget. ⚠ That budget is **shared**: it is also the new ceiling for
  the user's own SessionEnd hooks. They used to be cut at 1.5 s, and a slow one can now delay
  claude's exit by up to 5 s.
- **The Stop fast path** (`BuildForwarderScript`). Claude Code ≥ 2.1.47 puts the final assistant
  text in the Stop payload (`last_assistant_message`), so the question flag comes from it and a
  modern Stop never touches the transcript. The 60-line tail scan survives only when the field is
  absent (an older claude). An empty string is a real "no text" answer and stays `isQuestion=0`.

**Who writes the file, and why it is always the right form.** `hooks-settings.json` is ONE file per
profile, shared by every managed session **and** by every hand-typed claude that reaches it through
the PATH shim. Each claude snapshots it when it starts. All three writers pass the resolved
`claude.exe` (`Engine::claudeExePath`):

- engine init, now **after** `ResolveClaudeExe`. It used to run first with no launcher known, which
  could only mean shell form;
- every spawn (`BuildClaudeSpawn` / `BuildClaudeRestartSpec`);
- the cog's Save (`TerminalPage.AgentEngine.cpp`), which re-materializes the file.

The one mismatch left is a PATH claude **older than 2.1.139** beside a newer resolved `claude.exe`,
which would read the exec-form file and lose its hook events. The pull floor (the scanner + the
observer) still carries its state.

**Measured A/B** (this machine, warm `BASH_ENV` cache, 6 runs each; one Stop delivered end to end to
a throwaway pipe):

| Form | Range | Median |
| --- | --- | --- |
| Shell form (`bash -c "powershell … -File …"`, what every forwarder run paid) | 0.79–1.32 s | 0.97 s |
| Exec form (5.1 spawned directly) | 0.31–0.52 s | 0.36 s |

The shell form's cold case, a cache rebuild, is the 6–15 s above; the exec form has no cold case.
Even the warm shell form sits near SessionEnd's 1.5 s budget, which any extra load pushes it past.

**Verifying it:**

- hooks.log's `[hooks]` line names the form;
- `hooks-settings.json` shows `"args"` arrays;
- Claude's own records in a transcript (`attachment` lines of type `hook_success` / `hook_cancelled`,
  with `durationMs`) show the forwarder's real run time.
- **Without a build** — the *Encoding* recipe:
  1. Extract the `PSHOOK` script from `ClaudeSpawn.cpp`: it is **two adjacent raw-string pieces**
     (MSVC's 16,380-byte per-literal limit, C2026), so concatenate ALL of them in file order. Point
     its two placeholders at a scratch folder.
  2. Write it with a BOM and run it exec-form: `powershell.exe -NoProfile -NonInteractive
     -ExecutionPolicy Bypass -File <it> -Event Stop` with `CCMGR_HOOK_PIPE` naming a throwaway pipe
     served by the test.
  3. Check the wire line. A `last_assistant_message` ending in `?` gives `isQuestion=1`; a statement
     or an EMPTY field gives `0`, even beside a transcript that ends in a question (the field wins).
     With NO field, the transcript fallback answers. A Hebrew question decodes intact.

`TestHookInvocation` (`tests_spawn_sched.cpp`) pins the version gate, the PE read, both JSON shapes
with their timeouts, the fast path's position ahead of the tail scan, and the materializer's
shell-form fallback.

**Not ours to change:** the user's own hooks in `~/.claude/settings.json` (a SessionEnd pair that
starts `powershell -Command "node …"` and a PowerShell script, both in shell form, without
`-NoProfile` or a `timeout`) still pay Git Bash + `BASH_ENV` + a PowerShell profile load. The same
exec-form shape is their fix.

## Events consumed

The materialized `hooks-settings.json` (`BuildHooksSettingsJson`) registers the forwarder for
**eight** events:

| Hook | Meaning | Effect in Agentmaster (`NextSessionState`) |
| --- | --- | --- |
| `SessionStart` | session began (or resumed / cleared / compacted — the wire `source`) | create/confirm `SessionInfo`, state → `Idle` (an at-rest Waiting/NeedsApproval is kept; `source=compact` keeps a `Running` turn `Running` and leaves the turn accounting alone) |
| `PreCompact` | a compaction is starting (`trigger` manual/auto) | state → `Running`; opens the **compaction window** (`SessionInfo::compactingSinceUnixMs`) — see *Compaction* |
| `PostCompact` | the compaction's summary is in | closes the window; `manual` → `WaitingForInput` (no `turnComplete`); `auto` → unchanged (the turn continues). A prompt typed DURING a manual compaction is queued by claude and fires its `UserPromptSubmit` only after this hook, so the session reads Waiting for a moment before going Running (see *Compaction*) |
| `UserPromptSubmit` | a prompt was submitted (by user or by us) | state → `Running`; record the prompt in the Prompt Queue; recognize + suppress the echo of a prompt **we** injected (idempotency) |
| `Notification` (permission) | tool-permission prompt | state → `NeedsApproval`: the queue holds (never an auto-send into a permission prompt) until you answer in the terminal. Nothing auto-approves — `ApprovalPolicy` is a persisted placeholder no code evaluates. A plain idle notice leaves state unchanged |
| `Stop` | main agent finished the turn | a real, non-stale turn-complete → `WaitingForInput` + the Prompt Queue Runner advance (`RequestAdvance` → `DecideAdvance`); a stale, too-fast or type-ahead `Stop` keeps the state (see *State machine*); carries `isQuestion` (the last assistant text ends with `?`) for the question-guard |
| `SubagentStop` | a subagent finished | informational only (state unchanged) |
| `SessionEnd` | session ended | state → `Done` (never ready, so nothing is auto-sent; an unrecovered API-error tail still turns it into `Error`) |

**`PreToolUse` / `PostToolUse` are defined in the protocol but intentionally NOT registered**
(`HookEvents.h`): the session is already `Running` between `UserPromptSubmit` and `Stop`, and
hooking every tool call would spawn a forwarder *per tool* (latency). `ParseHookEvent` /
`NextSessionState` still handle them (both → `Running`) so they can be enabled later for activity
heartbeats or `PreToolUse`-based auto-approval, but the shipped config does not emit them.

## State machine

`NextSessionState(current, msg)` (`HookEvents.h`) is **pure** — it depends only on the current
state and the incoming event, so the single most correctness-critical piece is unit-tested
standalone. It encodes Correctness Rule #1 — "waiting" is three distinct states, and only a clean
`Stop` (or a manual compaction's `PostCompact`, which hands the session back) produces
`WaitingForInput`:

```
SessionStart      -> Idle             # but Waiting/NeedsApproval stay; source=compact keeps Running; source=resume keeps Error
UserPromptSubmit  -> Running
Pre/PostToolUse   -> Running          # if ever enabled (not registered today; the scanner synthesizes PostToolUse)
Notification      -> NeedsApproval if permissionRequest, else unchanged
Stop              -> WaitingForInput  # if isQuestion, the question-guard (M7) keeps the next prompt Pending
SubagentStop      -> unchanged
PreCompact        -> Running          # any trigger, any state (see Compaction)
PostCompact       -> WaitingForInput if trigger=manual, else unchanged
SessionEnd        -> Done
Unknown           -> unchanged
```

**The ordered layer — `NextSessionStateOrdered(current, msg, turns)`** (`HookEvents.h`, applied by
`OnHookEvent`; `TurnAccounting` lives on `SessionInfo.turns`, transient). The base machine is pure
on (state, event) and cannot see two real-world facts, both of which used to leave a session
showing `WaitingForInput`/`Idle` for an ENTIRE turn (the "second turn never shows Running" bug):

- **Stale `Stop`** — hooks are independent processes; the `Stop` forwarder does transcript work
  first, so turn N's `Stop` can arrive after turn N+1's `UserPromptSubmit` and would flip the
  Running turn back to `WaitingForInput`. A non-quiescent `Stop` whose wire `ts` predates the
  newest `UserPromptSubmit` (`turns.lastPromptUnixMs`) is **stale**: state is kept, and its
  question bit + Prompt Queue Runner advance are suppressed (it described an older turn).
- **Type-ahead** — Claude Code fires `UserPromptSubmit` at **Enter-time** for a prompt typed while
  a turn is still running (measured live: 21 `UserPromptSubmit` vs 4 `Stop` on one heavy session),
  queues it, then consumes the queued batch as the next turn with **no further hook**. A
  `UserPromptSubmit` landing while `Running`/`NeedsApproval` increments `turns.queuedPrompts`; the
  next non-quiescent `Stop` **consumes** the batch (`queuedPrompts -> 0`) and stays `Running` —
  no `turnComplete`, so Prompt Queue Runner does not inject into the already-starting turn (Rule #1's one
  prompt per turn).
- **Too-fast `Stop`** (`kMinRealTurnSpanMs`, 2 s — DELIVERY.md §9) — a non-quiescent `Stop` whose
  `ts` is less than 2 s past the newest prompt's `ts` is treated as stale too: state kept, no
  question bit, no advance. A turn's `Stop` can fire twice. The duplicate's slow forwarder can stamp
  its `ts` just AFTER the next prompt's `UserPromptSubmit`, beating the strict stale test and reading
  as a 15 ms "turn-complete". No real turn completes that fast: the fastest trivial turn in the
  incident corpus took 3.4 s.
  - It is checked after the type-ahead branch, so a batch consume, which legitimately lands close
    behind its prompt, stays floor-free.
  - A genuinely sub-2 s turn self-heals, because the scanner's quiescent `Stop` is exempt.
- **Only a PROMPT-CARRYING `UserPromptSubmit` counts** (DELIVERY.md §10) — an empty-prompt one moves
  the state to `Running` but never stamps `turns.lastPromptUnixMs` and never counts as type-ahead.
  Real hooks were measured trailed by late EMPTY twins (~0.5–2.6 s, no transcript message). Their
  late stamp floor-suppressed the next real `Stop`, and a twin landing mid-turn made that `Stop` read
  as a batch consume. The scanner's `recon-run` synth is empty by design and takes the same
  state-only path. Every `UserPromptSubmit` logs one `[ups]` line naming its disposition (echo
  consumed / recorded as Typed / noise / EMPTY).
- **Quiescent `Stop`** — the scanner's synthesized missed-Stop (`HookMessage::quiescentStop`,
  never on the wire) comes from a ≥2 s-quiet transcript whose tail carries a **terminal**
  stop_reason (`IsTerminalStopReason`: `end_turn` / `stop_sequence` / `max_tokens` / `refusal`
  — gated on `end_turn` alone, a turn ended any other way stayed Running forever), so it is
  authoritative "idle NOW": it always lands `WaitingForInput` and zeroes the accounting,
  regardless of `ts` or a recorded type-ahead (consumed or canceled by then). The synthesized
  `Stop` now also fires on a **user-interrupt** tail (`IsUserInterruptMarker` — Esc kills a turn
  with no clean `Stop`, and the marker clears the stop_reason) and from **`NeedsApproval` as well
  as `Running`** (`ShouldSynthesizeStop`), so an approved/answered session whose post-turn `Stop`
  was dropped is released to `WaitingForInput` instead of stranding in `NeedsApproval`.
- **Blocked-on-user (synthesized `NeedsApproval`)** — an UNANSWERED **interactive** tool_use
  (`AskUserQuestion`, surfaced by `ParseTranscriptDelta`'s `toolName` + `IsInteractiveTool`) on a
  quiescent transcript is the agent waiting for *you*, not working — so `ShouldSynthesizeBlockedOnUser`
  synthesizes a permission-style `Notification` → `NeedsApproval` (`[recon-block]`), from `Running`
  only (idempotent). A pending **non-interactive** tool (a long `Bash`) stays `Running`. A
  `ToolResult` marker (the question was answered) or a new prompt clears the block; the turn's
  terminal/interrupt tail then exits it (above).
- **The tail is judged only once the cursor has CAUGHT UP** (the 2026-09-25 stall, release
  0.6.8.11, session `d1f3f198`). Every reconciler above reads *latest-wins* tail facts folded
  from a byte cursor that reads at most `kScanMaxDeltaBytes` (1 MiB) per pass. The read gate
  used to be `size != lastSize` alone, stamped after every read — capped ones included. So a
  read that stopped at the window left complete lines unread that no later pass looked at
  until the file grew again, and a **finished turn never grows its file again**. The live
  case: a restored 3.8 MB transcript got one chunk per append; the queued prompt the autorunner
  delivered 1 s after the dormant tab started was aborted by claude with **no assistant line
  and no `Stop` hook** (the prompt was put back into its box); the cursor froze on a two-day-old
  `stop_reason: tool_use`. `recon-stop` needs a terminal tail, and `recon-stop-idle` refuses a
  Running pending `tool_use`. So the session showed `Running` for 7+ hours while claude's own
  heartbeat read `idle`. The fix has three parts, all in `SessionScanner`:
  - **Read gate** (`ShouldReadTranscriptDelta`, pure): read when the size changed **or** the last
    read did not reach the stat'd end (a window-capped chunk, a failed open/seek/read, a short
    grown re-read). Steady state stays one stat and no read. This also makes the "next pass
    retries" promises of the `DecideDeltaNoNewline` grow path and the I/O-failure paths real.
  - **First-sight tail seek** (`FirstSightReadOffset` + `FirstCompleteLineStart`, pure): a fresh
    cursor (restore / resume / adopt / fork / truncation rewind) on a transcript bigger than one
    window starts at its last 1 MiB, aligned to the first complete line, instead of replaying the
    whole history. That window carries every latest-wins fact, so the facts are right on the first
    pass. The cost is the same ≤ one window per session the first pass always paid; the measured
    release fleet was 403 live transcripts / 1.3 GB, which the old replay would have parsed in
    full. A window that lies inside one >1 MiB final line falls back to the classic replay from 0,
    latched so it can never loop back to the seek. Tradeoffs: prompts older than the window are not
    back-filled as Typed rows (the push hooks recorded them live; the 200-row history cap would
    trim them anyway), and a recap buried deeper than 1 MiB waits for the next `away_summary`.
  - **Tail-current gate** (`ScanState::readReachedEnd`): while a backlog is unread, the tail-judging
    synths — `recon-error`, `recon-error-release`, `recon-stop`, `recon-stop-idle`, `recon-block`
    and the lost-send verdict — hold, since the fold then describes a line mid-file (a false
    `Error` off a historical API error, a false turn-end off a historical `end_turn`, a false
    lost-send off a not-yet-read echo). The consumption-driven repairs (`recon-run`,
    `recon-resume`) and the heartbeat-driven ones (presence block/resume, `recon-subagent`) key on
    current facts and are not gated.

  Pinned by `TestTranscriptScan` (the pure gates, with the incident's exact sizes) and
  `TestScannerCatchUp` (a real scanner thread over staged transcripts: the incident, a >1 MiB
  append burst, the alignment fallback).
- **A prompt the transcript has not recorded yet holds every turn-end judgment** — the TURN-START
  RACE, found 2026-10-01; the shared predicate is `NewerPromptNotYetInTranscript`.
  - **How it happened.**
    - A prompt-carrying `UserPromptSubmit` sets `Running`, and every registry notify `Wake()`s the
      scanner (`Engine.cpp`), so a pass ran ~6 ms later (p90 83 ms).
    - Claude writes the prompt line only after its `UserPromptSubmit` hooks finish. The line's own
      `timestamp` is the submit time, but its bytes land ~0.2–0.5 s later.
    - So that pass saw the PREVIOUS turn's terminal stop_reason, a transcript quiet for minutes, and
      a heartbeat the ~2 s S-lane had not yet refreshed off `idle`: the exact missed-Stop shape.
    - `recon-stop` (or, after a no-op turn, `recon-stop-idle`) synthesized a Stop. The session read
      Waiting for ~220 ms until `recon-run` (logging "prompt hook missed/folded", though nothing was
      missed) or `recon-subagent` undid it once the prompt line landed.
    - A slash command was worse: its echo is not a turn event, so only the 20 s outlived-work
      promotion undid it.
    - Measured over the release log: 92% of 2026-10-01's false Waitings, about 29% of that day's
      prompts, and 1,840 over 97 days. The tab dot and the board card flipped; the toast was already
      masked by its 10 s minimum.
  - **The guard.** Hold while the newest prompt-carrying `UserPromptSubmit`'s stamp
    (`turns.lastPromptUnixMs`) is STRICTLY newer than the transcript's last write at this pass's stat.
    - The stamp is the forwarder's start time (`$ts` is taken before it reads stdin), so it precedes
      every byte claude can write for that prompt.
    - Strictly newer therefore means not one byte has landed since the submit, and every turn end in
      the tail belongs to an earlier turn.
    - A genuine missed Stop is never held: its end line was written after its own turn's prompt.
    - The hold ends the moment any byte lands.
  - **Where it applies.** `recon-stop`, `recon-stop-idle` and `recon-error` all go through the one
    predicate. Each re-checks it against the freshest record right before firing, because a prompt can
    arrive mid-pass while a still-pending missed Stop keeps the session `Running` on both sides of it.
    `recon-error` always had this guard (the 2b34b07f retry race), unbounded.
  - **Bounded by `kScanPromptLandingGraceMs` (30 s) after the prompt.** A submit claude never records
    (an Esc during the hook phase, or a re-submit before the first one took: 17 in 97 days) would
    otherwise hold `Running` forever, the d1f3f198 shape.
    - The bound covers the forwarder's own 10 s timeout and a slow user hook. Seen: a 15 s "cancel
      window" hook; a 35 s landing in the shell-form era.
    - When it expires the classic verdict runs, and its `[recon-stop]` line says "never reached the
      transcript".
    - `recon-error` shares the bound, so a never-landed retry re-asserts `Error` rather than letting the
      bounded `recon-stop` land Waiting on the errored tail first.
  - **The replay proof.** Over 97 days of the release log, 1,480 synthesized turn ends came under 2 s
    of a prompt (under 30 s for the idle path), where the guard is GUARANTEED to hold, since a
    quiescence floor of ≥ 2 s puts the last write before the prompt. 1,463 of them (98.9%) were false
    and undid themselves. The 17 genuine ones are delayed by at most the bound; every one inspected
    was a prompt that never reached the transcript.
  - **Evidence and tests.** Each prevented synth logs one `[recon-stop-hold]` line per prompt in
    scanner.log. Pinned by `TestTurnStartRaceGuard`: the truth table, plus a real scanner thread for the
    race, the landing, a genuine missed Stop, a never-landed prompt, and the no-op-turn race.
  - **Residual.** After a slash command's echo lands, the tail still reads the previous `end_turn`, so a
    heartbeat that reads `idle` for 2 s before the first assistant line could still release it.

Self-healing by construction: every applied `Stop` zeroes `queuedPrompts` (drift cannot
accumulate; a phantom `UserPromptSubmit` — e.g. a slash command that never starts an API turn —
costs at most one wrong-`Running` interval, which the scanner's quiescence reconciliation ends,
waiting out the prompt-supersession hold above first: until anything reaches the transcript, at
most `kScanPromptLandingGraceMs`),
`SessionStart`/`SessionEnd` reset the accounting (**except** `SessionStart(source=compact)`: the same
conversation — after an auto-compaction, the same TURN — continues, so wiping it would turn a queued
type-ahead batch's `Stop` into a false turn-complete), and a manual compaction's `PostCompact` consumes
a type-ahead count still standing when it ends, like a `Stop` does. In practice that count is 0:
claude holds a prompt typed DURING the compaction and fires its `UserPromptSubmit` only after
`PostCompact` (see *Compaction*). A `ts`-less line never reaches the machine as 0 — the bridge stamps
its arrival time (see *The wire line*). Only a `turnComplete` transition fires the `Stop`-seam
advance; the scheduler separately re-checks any at-rest session with queued work on every registry
change (see *Scheduler trigger*). The wire
`ts` also feeds `lastActivityUnixMs` (monotonic — a stale event can't regress the
WaitingForInput→Idle decay anchor, which real hooks previously never refreshed at all). The launch
seam additionally stamps a NEW session's or fork's anchor with its creation instant, so a just-created
card sorts at the top of MOST ACTIVE / MOST RECENT instead of the bottom (SIDE_PANEL.md §2); the
first real hook then overwrites it through the same monotonic max.

On any hook `OnHookEvent` also sets `s.hookWired = true` and `s.lastHookUnixMs` (provenance for
the observer — see below) and remembers the `tabToken` (the stable ConPTY identity it reconciles
against, kept fresh on *every* hook so it survives an in-session `/resume`). A `SessionStart` for
an id it doesn't know creates a minimal `external`, `live` record; any *other* event for an unknown
id is ignored (there is no connection to bind). The **adoption** handler then fires on **every**
`SessionStart` — not only when this call created the record — so the app can (a) bind a newly-seen
hand-typed `claude` and (b) **re-home** a tab whose claude switched conversation id via `/resume`
or `/clear` (the id changes, the `tabToken` does not); the reconcile is idempotent (an already-bound session
fast-returns). The successor record is minted by the adoption path, i.e. flagged `external` — but
when the conversation it replaced on that ConPTY was a **managed** one, the re-home clears the flag
(and carries `started`): provenance belongs to the ConPTY, not the conversation id. Left `external`,
a `/clear`ed managed tab was refused by **Deactivate** ("its ConPTY is the user's shell"), and the
dead-tab **Restart** fallback (which skips external records) resurrected the conversation from
*before* the `/clear` (`_BindClaudeSessionToTab`, logged `[rehome] <id> inherits MANAGED provenance`).

**The `/clear` link — what the summary's whole-conversation view follows (2026-10-03).** No transcript
records that a `/clear` successor continues the conversation it cleared, and a `/resume` switches the id
the same way while continuing nothing — the hook's discriminator is the only proof. A `/clear` fires
`SessionEnd` with `reason "clear"` for the old conversation and then, after those hooks finish,
`SessionStart` with `source "clear"` for the new id, both on the same ConPTY. `OnHookEvent` pairs them:
- the `SessionEnd(clear)` is remembered per ConPTY (`_recentClearEnds`: token → ended id, 2 min, ≤ 16,
  one per ConPTY) BEFORE the `[stale-end]` guard can drop the event;
- the `SessionStart(clear)` takes that entry (consumed: one `/clear` ends one conversation) and records it
  on the NEW record as `continuedFromId` + `continuedVia "clear"` — persisted in `sessions.json`, set once
  (the first writer wins), never cleared;
- when that `SessionEnd` was lost (a forwarder killed at its timeout), the fallback pairs with the ConPTY's
  OTHER record — live before archived, then the most recent hook. The exact pairing matters because a child
  `claude -p` a Bash tool or a hook ran inherits the tab's `WT_SESSION` and can hold a fresher hook on it.

Logged `[lineage] <new8> continues <old8> (/clear on ConPTY <wt>, paired by its SessionEnd(clear))` — or
`…no SessionEnd(clear) seen: paired by the ConPTY's other record)`. The summary panel then lists the cleared
conversation above the new one (TranscriptTurns.h `CollectConversationUpstream`, TAB_OVERLAY.md §13e).

**Retired hosts — the Deactivate/Restart unbind race.** Deactivate and Restart both REPLACE a session's
connection: a new ConPTY (new `WT_SESSION`) goes into the tab and the old one is closed. The old claude does
not vanish at once: it runs its close handling (its `SessionEnd` hook among it) for 1–5 s. Until the hosting
window republishes its tab roster (its ~2.5 s liveness probe), the Fleet Observer's full survey (every 2 s)
still finds that dying process under the **old** roster entry and reports it for the session with the
**old** token. `ObserveClaude` merged it, putting the dead ConPTY's token, pid and heartbeat back on the
record, and the liveness sweep, finding no pane holding that token, archived the session and unbound the
tab. Measured in the release `hooks.log`:
- 2026-08-26 22:05: "Deactivate ▸ Other Tabs" parked six tabs, and all six were `[liveness] dead -> archived`
  5 s later. The census showed the six old claudes still "rostered" under their old tokens.
- 4 of the 8 restarts in the log: each was archived 1.5–2.4 s after its `[restart]` line.

`SessionRegistry::RetireHostToken(session, oldToken)` closes it at the source. Both replacements call it
before re-stamping the record. From then on, for `kRetiredHostTokenTtlMs` (10 min), every observation and
every hook naming that (session, token) pair is dropped whole and logged `[retired-host]` (one line per token
for the observer's repeats). The retirement is per session, so the same token still speaks for any other
session. The older `[stale-end]` guard (a `SessionEnd` from a token that is no longer the record's) stays for
supersedes nobody retired explicitly, such as an in-session re-home.

### The pull reconcilers — every state the scanner synthesizes, and why each guard exists

The scanner feeds the one state machine the events the hooks missed, as synthesized `HookMessage`s, and
logs each in scanner.log under its tag. Claude's own heartbeat (`~/.claude/sessions/<pid>.json`,
pid-validated: a fact, Rule #13) is an input beside the transcript tail. Most guards below are
termination arguments: without them two synths would undo each other on every pass.

| Tag (predicate, `SessionScanner.h`) | Fires when | Lands |
|---|---|---|
| `recon-run` (`ShouldSynthesizeRunning`) | a live append (a primed cursor, a fresh write) with a non-terminal tail while the session reads Idle, WaitingForInput or Error: a prompt hook missed or folded, or a retry after an API error | Running (an empty `UserPromptSubmit`, state-only) |
| `recon-stop` (`ShouldSynthesizeStop`) | a terminal stop reason or a user-interrupt marker on a tail quiet ≥ 2 s, from Running or NeedsApproval | WaitingForInput (`quiescentStop`) |
| `recon-stop-idle` (`ShouldSynthesizeStopFromPresenceIdle`) | the heartbeat reads `idle` while the tail is neither terminal nor interrupted and holds no pending interactive tool: a turn that ended with no Stop hook and no terminal line | WaitingForInput (`quiescentStop`) |
| `recon-block` (`ShouldSynthesizeBlockedOnUser`) | an unanswered interactive tool_use (`AskUserQuestion` or a listed question tool, `IsInteractiveTool`; *Question tools* below) on a quiet transcript, from Running; its quiet clock ignores a `busy` heartbeat | NeedsApproval |
| `recon-block-presence` (`ShouldSynthesizeBlockedFromPresence`) | the heartbeat reads `waiting` (with its `waitingFor` detail), from Running or Idle | NeedsApproval |
| `recon-resume` (`ShouldSynthesizeResumed`) | NeedsApproval, and the agent kept working (a live append, no pending interactive tool, no interrupt, a non-terminal tail), or the answer line arrived (`answeredPendingQuestion`) | Running (`PostToolUse`) |
| `recon-resume-presence` (`ShouldSynthesizeResumedFromPresence`) | NeedsApproval, and the heartbeat moved from `waiting` to `busy` / `shell` on a tail that has not ended | Running |
| `recon-subagent` (`ShouldSynthesizeRunningFromExternalWork`) | Idle or WaitingForInput while side files are written or the heartbeat reads `busy` / `shell` | Running (`PostToolUse`) |
| `recon-error` (`ShouldSynthesizeError`) | the active leaf is an API-error line | Error |
| `recon-error-release` (`ShouldReleaseErrorOnLeafMove`, `ShouldReleaseStaleError`) | a rewind moved the leaf off the error's branch, or the tail shows no error | WaitingForInput |
| `recon-cutoff` (`ShouldSynthesizeCutOff`) | a turn that never finished and that no process can be running (*Cut-off turns*) | Error |
| `decay-waiting` (`ShouldDecayWaitingToIdle`) | WaitingForInput past `waitingForYouTimeoutMinutes`, read by the user (no Mark Unread), with no working heartbeat | Idle |

- **No pull path accepts `Done`.** An archived session is never reconciled.
- **Tool results:** a pending NON-interactive tool (a long `Bash`) keeps Running; only an interactive one
  blocks. `ParseTranscriptDelta`'s `ToolResult` marker is no run-repair turn event, so a bare tool result
  never lights Running; it counts only as the answer to a pending question, in NeedsApproval.
- **`recon-resume` and `recon-stop` are mutually exclusive** (the interrupt and terminal-tail guards). A
  resume is synthesized as tool activity (`PostToolUse`), never as a `UserPromptSubmit`, which would count
  a type-ahead prompt.
- **`recon-stop-idle`'s floor depends on the state.** NeedsApproval waits `kScanPresenceIdleQuiescenceMs`
  (5 s, longer than the 2 s stop quiescence, to outlast the ~2 s heartbeat refresh). A Running turn waits
  `kScanPresenceIdleRunningQuiescenceMs` (30 s) and is never released while its tail holds a pending
  (non-empty, non-terminal) stop reason: an API-retry pause mid-turn is no turn end, and a turn that just
  started already reads `busy`. `PresenceIsAtRest` is `idle` only (`waiting`, `shell` and empty excluded).
- **A question has three belts, because each one alone fails.** A session parked on an `AskUserQuestion`
  must enter NeedsApproval and leave it the moment the user answers. (1) The heartbeat: claude rewrites its
  presence file at every status change (its mtime equals `statusUpdatedAt`), with no transcript needed.
  (2) The answer line (a `ToolResult` that clears a non-empty pending interactive tool). (3) `recon-block`
  and the real `Notification` / `Stop` hooks. Hooks can drop, and a pending question's `tool_use` line can
  stay unwritten for 10+ minutes, so `recon-block` alone could leave a question showing Running. The first
  belt to fire wins; the others are no-ops through the one state machine. A listed question tool (an MCP tool
  such as `AskUserHtmlQuestion`) has neither the heartbeat nor a hook, only the transcript: *Question tools*
  below.
  - `recon-block-presence` never fires from WaitingForInput: `recon-stop` can fire from NeedsApproval on a
    stale terminal tail and land Waiting, so a persistent `waiting` heartbeat would flap NeedsApproval ⇄
    Waiting on every pass. Waiting is a "needs you" state already.
  - `recon-resume-presence` needs the `waiting` → `busy` / `shell` EDGE (`ScanState::presenceWasWaiting`),
    never "busy while NeedsApproval": the latch keeps it from undoing a NeedsApproval whose block never set
    `waiting`. Whether a permission prompt sets `waiting` is unverified (`skipPermissions` auto-approves
    them); the latch is right either way.
  - Releasing on the answer makes "answered → a short reply → the turn ends" pass through Running, an edge
    that would ring the flash ring again. `ShouldSuppressAnswerBlipFlash` (`kFlashMinRunSpanAfterAnswerMs`,
    3 s) suppresses exactly that: a Running entered from NeedsApproval that ends in Idle or Waiting after an
    observed span under 3 s. A longer run after the answer still rings.
- **API errors.** Claude Code writes a synthetic assistant line (`model:"<synthetic>"`, top-level
  `isApiErrorMessage:true`, an `apiErrorStatus`) for a rate or usage limit, "Prompt is too long", a 4xx /
  5xx, a dropped or overloaded connection, an unknown model, an auth failure or a context overflow. The flag
  is the signal, never the text ("API Error:" is not always there). The line's stop reason
  (`stop_sequence`) looks terminal, so `recon-error` is checked before `recon-stop`. No hook carries an
  error: the scanner is the only source of Error (`Notification{apiError=true}`). The message and status go
  on the card (`SessionInfo::errorMessage` / `errorStatus`), and `stopOnError` pauses the session's runner until the
  session works again (the ERROR HOLD, DELIVERY.md §22).
  - **The active leaf:** after an error Claude Code appends bookkeeping (a `system/turn_duration` child of the
    error, an `away_summary`) and moves the `last-prompt` leaf marker onto it. The scanner keeps the error's
    descendant frontier (`ScanState::errorBranchUuids`, fed by `ParseTranscriptDelta`'s `Kind::Node` lineage
    events; `ApiErrorIsActiveLeaf`), so that forward move still reads as the error, and only a rewind to a leaf
    off the frontier releases it.
  - **A retry is race-proof:** its `UserPromptSubmit` can set Running while a pass in flight still parsed the
    error tail. `recon-error` holds on `NewerPromptNotYetInTranscript` (bounded at
    `kScanPromptLandingGraceMs`, 30 s: a retry that never reached the transcript re-asserts Error), and
    `recon-run` accepts Error, so the pull side recovers too. A retry that fails again writes a new error line,
    which moves the tail past the prompt's stamp.
  - **`Done` never vetoes Error.** `Done` means only that `SessionEnd` fired, and Claude Code fires it when it
    aborts a conversation fatally and stays up (an unknown `--model`: the error line, `SessionEnd`, then a live
    input box asking for `/model`). An unrecovered error tail outranks the label; the move `Done` → Error rings
    no toast and no flash ring, and restores the recovery edge, since `recon-run` accepts Error.
  - **Never Error:** a tool failure (`tool_result.is_error`: Claude usually goes on), a process crash (Done), a
    Codex session (its rollout records no error).
- **External work keeps a session Running.** A subagent streams to a side file
  (`<project>/<id>/subagents/agent-<agentId>.jsonl`, `isSidechain:true`, linked to the parent's `Agent`
  tool_use by `<agentId>.meta.json`'s `toolUseId`) while the parent transcript stays quiet. Two signals mean
  "still working": the newest write among `<id>/subagents/*.jsonl` and `<id>/tool-results/*`
  (`ProcessInspect::SubagentActivityUnixMs`; files are enumerated, because Windows does not bump a folder's
  mtime when a child file grows) and the heartbeat `busy` / `shell` (`PresenceIsWorking`; `PresenceIsBusy`
  and `PresenceIsAtRest` stay the narrow turn predicates). Both feed the quiescence clock (a fresh side write
  counts as a transcript write; a working heartbeat forces the quiet time to 0), so no quiescence synth demotes
  a working session, and a working heartbeat blocks the Waiting → Idle decay.
  - **Inside a turn** `recon-subagent` needs a non-terminal tail, and its side-file arm a write within
    `kScanSubagentFreshMs` (15 s): a subagent's last write lands just before the parent's `end_turn`, and
    `busy` lingers a tick after a real Stop, so a finished turn never bounces back to Running on that residue.
  - **Work that outlives the turn** (a teammate writing `subagents/agent-a<name>-*.jsonl` for hours after the
    lead's `end_turn`, a `run_in_background` agent, a shell job on the `shell` status) means Running. External
    activity newer than the parent's last write by more than `kScanExternalWorkGraceMs` (20 s,
    `static_assert`ed above the 15 s flush of a subagent dying after an Esc) promotes even on a terminal or
    interrupted tail, and `recon-stop` holds on the same expression (`externalWorkOngoing`), so promotion and
    demotion never alternate. A real Stop then reads Waiting for at most one scanner tick before the promotion
    (the flash ring clears on the move back to Running). When the work quiets (side files 15 s stale, the
    heartbeat off `busy` / `shell`), `recon-stop` settles the session.
  - `TranscriptTimesIn` folds the newest side-file write into `convLastActivityUnixMs` (the "active … ago"
    timing); `convApiActivityUnixMs`, which the ⚡ cache hint reads, does not.

### Question tools — a listed tool that waits for the user reads Needs approval (2026-11-14, NOT BUILT yet)

**The request (2026-11-14).** Some tools ask the user something and wait, like `AskUserQuestion`, and should
show "Needs approval" while they run; the user lists them in the settings; the owner's own MCP
`AskUserHtmlQuestion` is one. That tool (`mcp__ask-user-html-question__AskUserHtmlQuestion`, served by the
ask-user-html-question mod) opens a browser window and a band above the prompt and waits for the pick, often for
minutes, while the session read **Running**. Answering it from Telegram is the next phase (INTERACTIVE_TOOLS.md).

**What Claude Code shows while such a tool waits** (measured 2026-11-14 on Claude Code 2.1.322: this design
session's own 8-minute question, with a watcher polling its transcript and heartbeat every 100 ms, plus the
production `hooks.log`):

| Signal | During the question |
|---|---|
| The transcript | the call's `tool_use` line landed 0.2 s after the question opened (Claude Code writes an assistant message's lines when its stream ends); nothing else until the answer, whose `tool_result` landed the moment the user answered |
| claude's heartbeat (`~/.claude/sessions/<pid>.json`) | `busy` the whole time, never `waiting` (that is AskUserQuestion's own status) |
| Hooks | one `Notification`, from the mod's `$.ui.notify`: its text is the question, with no permission word, so the state stays; no `PermissionRequest` (the mod's `tool.check` lets its tool run without a prompt) |

So AskUserQuestion's three belts (*A question has three belts*, above) saw nothing. The heartbeat said `busy`, no hook
said "permission", and `recon-block`, which had the call's line, held: a `busy` heartbeat forces the quiet clock to 0.

**What counts** (`QuestionTools.h`, pure apart from one process-wide list):
- **AskUserQuestion is built in,** always, whatever the list says.
- **The list** is the cog's Claude tab, QUESTION TOOLS (`AppSettings::questionTools`, SETTINGS.md *Claude*): one
  pattern per line, a full tool name or one with `*` for any characters, anchored at both ends and case-sensitive
  (`QuestionToolGlobMatch`), built from letters, digits, `_`, `-` and `*` (the characters Claude Code leaves in a tool
  name); `#` starts a note. Shipped default: `mcp__ask-user-html-question__AskUserHtmlQuestion`. A `settings.json`
  without the key gets it (presence-gated, the `launchModels` idiom); a cleared box stays cleared.
- **The lexer** (`LexQuestionToolsText`) is one rule set for the box's border and status line AND what the engine
  applies. Refused (red): any other character, a line of nothing but `*` (every tool call would read Needs approval),
  a line longer than 256 characters. Skipped (amber): AskUserQuestion itself, a repeat, a line past the 64th pattern.
  Applied with a remark (amber): a pattern that also matches one of Claude Code's own working tools (Bash, Read, …).
- **One list per process** (`SetQuestionToolPatterns`, an atomic `shared_ptr` swap): the engine installs it at init,
  before the scanner's first pass, and the cog's Save installs a changed one at once (`ApplyQuestionToolsSetting`,
  which logs `[question-tools] <reason>: …` in hooks.log on the first install and on every change, naming the tools).
  A process that never installs one judges by the shipped default. The CLI installs its profile's list at its start
  (`ApplyProfileQuestionTools`).

**How it is detected: from the transcript only** (the owner's choice; a `PreToolUse` / `PostToolUse` pair matched
to the listed tools, ~0.4 s of background PowerShell per call, was offered and declined).
- `IsInteractiveTool` (SessionScanner.h) is `IsQuestionTool`, so the parser's interactive tool
  (`TranscriptEvent::toolName`) and `recon-block` follow the list.
- **The quiet clock.** For a LISTED tool `recon-block` reads `questionQuietForMs`: the parent + subagent fold
  WITHOUT the `busy` override; a compaction still forces it to 0. There `busy` IS the call waiting. The session reads
  NeedsApproval about 2 s after the call's line lands (`kScanStopQuiescenceMs`), with the toast and the flash ring of
  any Running → NeedsApproval, and the Prompt Queue Runner holds (Rule #1).
  - **Only under the heartbeat that saw the call open** (`ScanState::pendingCallUnderWork`): the fold records whether
    claude's heartbeat read working (`busy` / `shell`) when the call's line arrived, and any pass that reads it not
    working clears the record. A call left behind by a claude that died (a cut-off turn) is read with no live
    heartbeat, so a resumed claude's `busy` while it loads — 16.7 s before its first line, measured on a cut-off
    resume — is its own work, and the session is not shown blocked on the old question.
  - **AskUserQuestion keeps the classic clock, bit for bit:** its live heartbeat reads `waiting` (not working, so the
    clocks are equal anyway), and its call line is written only once answered, so a pending one under `busy` is a
    stale line and stays Running as before.
- **A list change reaches a call that is already open.** The parser keeps every tool_use name
  (`TranscriptEvent::toolUseNames`), the scanner keeps the latest assistant line's (`ScanState::pendingToolUses`,
  cleared by a tool result or a human line, like `pendingInteractiveTool`) and re-judges them at the start of every
  pass (`FirstInteractiveToolName`). A tool added while its call waits blocks on the next pass, with no new line; a
  tool removed stops blocking a new call at once.
- **The exits are AskUserQuestion's.** The answer's `tool_result` → `recon-resume` (`answeredInteractive`) →
  Running. An Esc → the tool's error result and the interrupt marker → `recon-stop` from NeedsApproval, once the
  heartbeat leaves `busy` → WaitingForInput, never through Running (`recon-resume` refuses an interrupted tail). The
  turn's own end → `recon-stop`. While the question waits nothing pulls it back to Running: `recon-resume` refuses a
  pending interactive tool, `recon-resume-presence` needs a `waiting` → `busy` edge this heartbeat never makes, and
  `recon-subagent` starts only from Idle / Waiting.
- **Reach:** every open session at once, also one started before the list changed (no hook carries the list) and an
  adopted claude: the transcript is all it takes.

**Elsewhere:**
- The CLI (`agentmaster sessions`, `show`): a `busy` heartbeat over a pending call of a LISTED tool derives
  NeedsApproval (`DeriveState`), the way `recon-block` reads it; a pending AskUserQuestion under `busy` stays Running.
  A one-shot read has no `pendingCallUnderWork`: for the seconds a resumed claude loads over a call a dead claude left,
  the CLI says NeedsApproval where the app says Running.
- The summary's "last user msg" clock counts the answer to a listed tool like an AskUserQuestion answer
  (`AnalyzeSessionTranscript`, through `IsInteractiveTool`). Its analysis is cached by the transcript's stamp, so a
  list change reaches an unchanged transcript at its next write; the kept incremental analysis
  (`IncrementalTranscriptAnalysis`, TAB_OVERLAY.md §13e) remembers the list its lines were judged by and starts over
  from the first line when it changed.

**Limits:**
- The latest assistant line wins, as for AskUserQuestion: a question call followed by another tool_use block (a
  later line) is not seen, and a parallel call's result clears it.
- The first ~2 s of a question read Running, and a question answered within them never reads NeedsApproval (the
  settle window that keeps a quick answer from flickering).
- The session database (`agentmaster-sessiondb.exe`, off by default) still knows only AskUserQuestion.
- Telegram does not answer a listed question tool yet (the next phase).

**Tests:** `TestQuestionTools` (tests_transcript.cpp): the glob, every lexer verdict, the list and its default, the
parser; then end to end on a real scanner thread with a `busy` heartbeat: (a) a listed question → NeedsApproval,
(b) a pending Bash stays Running, (c) a list change reaches an open call with no new line, (d) the answer →
Running, (e) an Esc → WaitingForInput with no Running in between, (f) a call read with no live heartbeat and then a
new `busy` stint (a resumed claude) stays Running, (g) a pending AskUserQuestion line under `busy` stays Running.
`TestAppSettings` (tests_persistence.cpp): the presence-gated key and its verbatim round trip.

### Cut-off turns — a turn that a shutdown cut off reads Error (2026-10-09, NOT BUILT yet)

**The incident (release 0.6.8.18, session `c47e90a2`, 2026-10-09, local times).**

| Time | What happened |
|---|---|
| 17:29:25 | The session started a turn (`Running`). |
| 17:34:55 | Its last transcript line before the crash: a tool result. |
| 17:37:57–17:39:12 | The app died without a close. |
| 17:41:35 | The app was reopened. The record was normalized `Running` → `Idle` (`RestoredSessionState`), and the restore re-armed the autorunner (`Full`). |
| 17:58:51 | The user opened the tab, so `claude --resume` started. |
| 17:58:53 | The resumed claude appended a synthetic assistant line, `No response requested.`, with the terminal stop reason `stop_sequence`. |
| 17:59:32 | The autorunner sent the next queued prompt (its 40 s status settle had passed). |

`Idle` is a ready state, and nothing in the engine could say "this turn did not finish". The queue went
past a turn that had been cut off.

**What the transcript shows.** A turn is in flight at the tail when the last turn line is one of these:
- a tool result with no assistant line after it;
- an assistant line that does not end the turn (`tool_use`, or a null stop reason);
- a human prompt with nothing after it.

In a live session that is normal: the turn is running. It is a **cut-off** only when no process can be
running that turn.

**What Claude Code writes when it resumes such a conversation** (read from the 2.1.291 bundle and checked
against the 4,407 local transcripts):
- For a tail **user** line (a tool result or a prompt) it appends the placeholder assistant line
  `No response requested.` (model `<synthetic>`, not an API error). About 167 such lines exist locally: 29
  after a real tool result, 16 after a repair tool result, 59 after the meta line below, 18 after a human
  prompt, 12 after a user interrupt marker, 28 after a local-command line, and a few others.
- For a tool call that never returned it can append a repair tool result (`[Tool call interrupted…`,
  `toolDenialKind: interrupted`), followed by the placeholder (the 16 cases above).
- In some modes it appends a meta user line, `Continue from where you left off.` (`isMeta`, which the
  scanner's parser skips).
- For a tail **assistant** line it can also write nothing at load (session `2e09f4f8` on the same day: its
  tail stayed an unanswered tool call after the resume).
- With `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` it then **continues the turn by itself**. Its heartbeat reads
  `busy` at once. Its first transcript line lands only when the first content block is complete (16.7 s on
  session `9aa2cb78`).
- It can mark a turn that a shutdown aborted with a top-level `interruptedByShutdown: true`, on the tool
  result and on the `[Request interrupted by user]` marker. No local transcript has such a line yet.

None of the lines that claude writes at load is progress of the turn.

**The rule** (`SessionScanner.h`, pure: `ClassifyCutOffTurn`).

The fold (`SessionScanner::_readDelta`) keeps `ScanState::openTurn`: the kind of line the turn in flight
stopped on. A terminal stop reason, an API-error line and the user's interrupt marker close it. The
placeholder line does **not** close it. A fork that has not run a turn of its own
(`SessionInfo::forkParentId` still set) is never cut off, because its tail was copied from the source.

| The tail | Cut off when |
|---|---|
| A tool result, or an unfinished assistant line | ONE of: the tab is dormant (`ScanSessionIsDormant`); the placeholder line arrived while the turn was open; the turn was seen open while the tab was dormant (`ScanState::openTurnSeenDormant`, which carries the verdict across the moment the tab starts); the restore-time hint |
| A bare prompt | ONLY the restore-time hint |
| Any tail with claude's `interruptedByShutdown` flag | Always |
| A closed tail | Never |

A started tab with an open turn and none of these evidences has a turn that is **running**. That is the
common case.

**Why a bare prompt needs the hint.** A user who presses Esc before any reply leaves exactly the tail that
a crash a few seconds after a submit leaves. Eight tabs of the release fleet sat on such a tail on
2026-10-09, some for weeks, and a resumed claude writes its placeholder after both.

**The restore-time hint** is `SessionInfo::midTurnAtRestore` (transient). `RestoredSessionState` throws
away the fact that a turn was in flight, so the four seams that apply it to a Claude record remember the
fact first (`RestoredMidTurnFlag`): the `sessions.json` load, the restored launch, "Restart session" and
"Deactivate". It is set for `Running`, `NeedsApproval` and `Error`. `Error` counts so that a cut-off
session, which persists as `Error`, is found again after a second restart. `SessionRegistry::OnHookEvent`
clears the hint the moment the session is `Running`. The hint itself is never saved; a session that no
run started between two app starts keeps its fact in `SessionInfo::busyAtAppRestart`, which the next
load folds back into the hint (PERSISTENCE.md §14 *A busy session no run started*).

**The synth.** `ShouldSynthesizeCutOff` fires from `Idle`, `WaitingForInput`, `NeedsApproval` and `Done`,
never from `Running`. It holds while a just-submitted prompt has not reached the transcript (the shared
turn-start guard), and it has no quiescence floor, because the verdict rests on evidence and not on a
quiet file. The scanner sends a `Notification` with the engine-internal `HookMessage::turnCutOff`:
- `NextSessionState` lands `Error`. The Error card shows `kTurnCutOffErrorMessage`, with no HTTP status.
- It is not a turn completion (no advance, no question guard), and `IsApiTurnEvidence` answers false, so
  it never lights the "still cached" hint.
- The check runs before `recon-stop`. After the placeholder line the tail carries a terminal stop reason,
  and `recon-stop` would hand a session that is `NeedsApproval` over a dead turn back as "Waiting for you".
- The triage "Move to Idle / Done" dismisses it (`errorDismissed`). The placeholder line is not a turn
  event, so opening the tab does not undo the dismissal.

**How the session leaves Error.**
- The user's next message: a real `UserPromptSubmit` → `Running`.
- Fresh assistant lines: `recon-run`, which accepts `Error`. Its log line says
  `(the cut-off turn resumed — Error -> Running)`.
- claude's working heartbeat: `recon-subagent` now accepts an Error **that stands for a cut-off turn**
  (`ShouldSynthesizeRunningFromExternalWork`, `cutOffErrorStanding`). With the auto-resume variable set,
  this is what shows `Running` about 2 s after the tab starts, as before. An API-error Error is not
  promoted this way.

A pass that finds the session `Running` drops the resume-time evidence, so the next at-rest moment of the
new turn (a permission prompt, a turn that wrote nothing) is not read as a cut-off.

**A resume keeps Error.** `SessionStart` with `source == "resume"` no longer resets `Error` to `Idle`. The
reset opened a gap in which the session read ready, and in which a resumed claude whose heartbeat reads
`busy` while it loads was promoted to `Running` for 30 s (measured on `c47e90a2` at 18:37:14, with a false
"completed" toast at the end). Because that reset also cleared a stale Error, the scanner now releases one
itself: `ShouldReleaseStaleError` moves a session from `Error` to `WaitingForInput` when the tail shows
neither an API error nor a cut-off turn.

**What it means for the autorunner.** `Error` is not a ready state, and the `stopOnError` backstop
(default ON) pauses that session's autorunner until the session works again: its turn goes on by itself, or the
user sends a message (DELIVERY.md §22). Until 2026-12-25 it stayed Paused until the user re-armed it, so every
restart of the app left the runner of each session it had cut off standing still. With `stopOnError` OFF the queue
resumes after the cut-off turn has run and finished.

**Behavior changes to know.**
- "Deactivate" and "Restart session" on a session that is mid-turn now leave it in `Error`. Both end the
  claude that ran the turn.
- A restored or parked tab whose turn was blocked on a permission prompt or a question reads `Error`, not
  `NeedsApproval`. That prompt died with its process (the stale Needs-approval of a parked tab).
- A session that was cut off before this rule existed, and whose record already read `Idle`, is found at
  the next start when its tail is a tool result or an assistant line. A bare-prompt tail from before the
  rule is not found (no hint was recorded).

**Not covered.**
- A managed Codex session (a rollout records no such state).
- A fork whose first action is a local slash command, when its source was mid-turn, in a window where the
  fork's `forkParentId` was already cleared. It can read `Error` until its first message.
- A dismissal is not persisted, so a dismissed cut-off with a tool-result tail reads `Error` again after an
  app restart (an API error does the same).

**Logs.** `scanner.log`: `[recon-cutoff] <id> (the last turn stopped on a tool result and never finished;
the tab is dormant, so no process can be running it) Idle -> Error`, and `[recon-error-release] <id> (the
tail shows no error any more -> Waiting)`. `autorunner.log`: `[stop-on-error] paused <id>`, and `[stop-on-error]
resumed <id> (Off -> Full: the session is out of Error)` once the turn goes on.

**Tests.** `TestCutOffTurn` (`tests_transcript.cpp`): the state machine, `RestoredMidTurnFlag`, the parser,
the pure rules, the registry, and thirteen staged sessions on a real scanner thread — the incident, its
three ways back to `Running`, and every shape that must not read as a cut-off (a live turn, a bare
prompt, a fork, a user interrupt, a dismissed card).

### API-error turns — a resume continues a turn that an API error ended (2026-10-17, NOT BUILT yet)

**The incident (release 0.6.8.21, session `0391efeb` "char plan", 2026-10-17, local times).**

| Time | What happened |
|---|---|
| 18:16:37 | A turn started (`/np-function Finish this…`). |
| 18:56:48 | After 40 min it died: `API Error: Connection lost mid-response. The response above may be incomplete.` The scanner set `Error` (`[recon-error]`). |
| 18:57:48 | "Restart session". The resumed claude sat idle at the error. |
| 19:02:49 | A fork (`d60d22df`). It sat idle too (a fork writes no transcript of its own until its first turn). |
| 19:02:59 | A second restart: idle again. |
| 19:03:20 | The user typed the command again, and the work went on. |

**What the transcript held** (the tail of `0391efeb.jsonl`):
- a tool result and a `total_tokens_reminder` attachment;
- the half-streamed response: a thinking row and a text row ("I write the batch-1 benchmark twins…"), one
  `message.id`, with the stop reason `end_turn` that the client wrote for the cut stream;
- the synthetic error row: `model "<synthetic>"`, `isApiErrorMessage: true`, `error: "server_error"`,
  `truncatedAfterOutput: true`, no `apiErrorStatus`;
- its `system/turn_duration` child, `cost-state` lines, and a `last-prompt` marker naming the turn_duration row.

**What Claude Code 2.1.291 does when it resumes a conversation** (read from its bundle; the functions
`PMt` / `bfo` / `EMt` and the loader `aAn`):
- The loader picks the **active leaf**: the last `last-prompt` line's `leafUuid` when that row exists. A
  marker with `explicit: true` holds until a transcript row follows it. A marker without it is overridden
  by a later row that descends from it. Then the loader walks up to the first user / assistant row.
- The classifier walks back from that row. It skips `system` and `progress` rows, and it skips every
  **API-error row** (`isApiErrorMessage`) except a refusal, a DLP denial and a safety-monitor block (`EMt`
  / `xfo`). The first other row decides:

  | Row | Verdict |
  |---|---|
  | an assistant row | the turn is complete: nothing happens |
  | a tool result | `interrupted_turn` |
  | a human prompt | `interrupted_prompt`: the prompt is sent again |
  | a meta row, a compact summary | complete |

- For `interrupted_turn` it appends a meta user row, `Continue from where you left off.`. With
  `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` (the user's `~/.claude/settings.json`, set 2026-10-09; since 2026-11-06,
  NOT BUILT, also Agentmaster's shipped Global env default for every managed claude, ENV_VARS.md §8 v3) it sends
  it at once.
- The last message must be younger than `CLAUDE_CODE_RESUME_INTERRUPTED_TURN_MAX_AGE_MS` (5 days on this
  machine). A skipped API-error row has its own bound (that variable, then a server flag, then 6 h). The age runs
  from the LAST MESSAGE, not from the claude's death, so a turn that waited days on a question before a restart
  never continues: a reopened window's tab that was busy when Agentmaster went down starts with the bound lifted
  (PERSISTENCE.md §14 *Claude Code's age bound*).
- A marker with `rewound: true` makes the next resume treat its leaf as the user's own rewind and NOT
  continue (`rewindAnchorUuid`).

So an error **before** any output already resumes by itself. An error **mid-response** never does: the
classifier stops at the half-response's assistant row and calls the turn complete.

**The fix: one appended line, nothing deleted.** `AgentMaster/ApiErrorRewind.{h,cpp}` appends

    {"type":"last-prompt","lastPrompt":"…","leafUuid":"<the user row below the failed response>","explicit":true,"sessionId":"…"}

This is the line Claude Code's own rewind (Esc Esc) writes, without `rewound`. The loader then takes that
row as the active leaf. The half-response, the error and everything hanging off it stay in the file on a
dead branch. The classifier sees a tool result (or a prompt), and the resumed claude continues the turn by
itself. Proven on a throwaway session before any code was written: with the incident's exact shape, a
resume did not continue; after the line, the next resume wrote `Continue from where you left off.` and the
reply. Appending instead of deleting means no rewrite of a 60 MB file, no chain that can break, and an
undo by one more line.

**⚠ The timing rule: append only while no claude runs the conversation.** Claude Code registers
`process.on("exit")` → `reAppendSessionMetadata`, which appends a non-explicit `last-prompt` naming the
process's own leaf. The claude that ran the failed turn holds the error branch as its leaf. Measured: a
line appended while such a claude lived was followed, at its exit, by its own marker, which put the error
branch back. Hence:
- `RewindApiErrorTail` refuses while any live claude's heartbeat (`~/.claude/sessions/<pid>.json`,
  pid-validated by `PresenceRowMatchesProcess`) names the conversation.
- `ProcessExitWait` opens handles on those processes BEFORE the seam tells them to close, so a recycled
  PID cannot fool the wait.

**The planner** (`PlanApiErrorRewind`, pure; it reads the last 256 KiB, then 16 MiB, then the whole file up
to 256 MiB, only while it needs more):

| Verdict | When | Result |
|---|---|---|
| `NotApplicable` | the tail holds no `"isApiErrorMessage":true` (one byte scan, no JSON); the active branch ends in a real message; the conversation went on after the error (since 2026-12-15, NOT BUILT, never because of a local command, a `!` line or a resume's transcript-only notice: those asides are stepped over, *Interrupted turns* → *The asides*); an already rewound file | nothing |
| `Rewind` | the active branch's end — past the asides after the error — is an API-error row; above it only the failed response's own rows (one `message.id`), bookkeeping rows, earlier error rows, Claude Code's `Continue from where you left off.` rows and asides typed during the turn, down to a user row | the marker line (and, since 2026-12-24, NOT BUILT, two notes under a lost row that would come back below it: *Interrupted turns*, situation D) |
| `RefusalError` | the error is a refusal, a DLP denial or a safety-monitor block | never retried |
| `UnknownShape` | two different responses above the error with no user row between, an error at the root | left alone |
| `NeedMoreHistory` | the walk left the bytes read | read more |
| `TornTail` | the file does not end with a newline | nothing appended |

The target is the nearest user row. Its kind goes to the log: `tool result`, `prompt`, `meta`, `compact summary` or
`local command` (since 2026-12-15: the aside a response answered). Whether a resume goes on from it is the resume
classifier's answer since 2026-12-24 (NOT BUILT; *Interrupted turns* → situation D, *Where a take-back ends*), no longer the
kind's: it does from a tool result, a prompt, a skill's text or the note under a picture (both `meta`), and the output of a
`!` line a response answered; it does not from another meta row (a slash command's expanded text), a compaction summary, a
local command. Where it does not, the error is still taken back, but neither the questions nor the automatic restart promise
a continuation (`ApiErrorRewindPlan::continues`, `ApiErrorTakeBackContinues`).

**The seams** (`TerminalPage.AgentSessions.cpp`; each reads `AppSettings::resumeApiErrorTurns` fresh):

| Seam | What it does |
|---|---|
| "Restart session" (`_RestartManagedSession`, resume only) | Plans while the old claude still runs. When a rewind is due it opens the holders, swaps the new connection in WITHOUT `Start`, and `_StartAfterApiErrorRewind` waits for the holders off the UI thread (at most `kApiErrorRewindExitWaitMs`, 15 s), appends, then starts the connection on the UI thread — only while it is still `NotConnected` (a closed tab or a second restart has closed it). A timeout or a failure still starts it, un-rewound. A claude in ANOTHER tab running the same conversation (OBSERVER.md §20) skips the hold: this restart cannot end it. |
| "Deactivate" (`_DeactivateManagedTab`, resume only, state `Error` or `midTurnAtRestore`) | Plans before the swap, then `_RewindApiErrorAfterExit` waits for the parked claude's exit and appends. A tab woken before that has a live claude, and the append refuses rather than race it. |
| A restored resume (`_LaunchClaudeSession` with a `restored` record: window restore, Sessions-page "Resume here", a reopened closed session) | `_RewindApiErrorBeforeRestore` appends synchronously before the connection is built, only for a record whose state is `Error` or whose `midTurnAtRestore` is set, so a 600-tab window restore reads no transcript for a healthy tab. |
| A fork answered "Fork uninterrupted" or "Fork interrupted" (2026-11-06, NOT BUILT: `ForkTurnChoice::TakeBackAndContinue` / `TakeBackAndInterrupt`, `_TakeBackStopForFork`) | Appends to the SOURCE's transcript right before the fork's launch, a live source claude ALLOWED (`RewindApiErrorTailForForkSource`), launches the fork with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` and starts it in place one Low-priority tick later (`_StartForkSoonAfterTakeBack`); "Fork interrupted" also arms the fork stop watch, whose ONE Esc leaves a regular interrupt where the error was. HOOKS.md *Interrupted turns*, situation B. |
| The automatic restart after a cut-off response or a temporary API failure (2026-11-08, in production 0.8.0.12; the whole cut-off family and the temporary failures 2026-11-10; one series for 6 hours, the heal that wakes the rest, the carried draft, the badge and the card 2026-11-25, NOT BUILT: `_RestartAfterConnectionLost`) | A session whose turn died on a response Claude Code cut off — "Connection lost mid-response", "The response stopped arriving", every "… The response above may be incomplete." and "… Try again." stream cut — or on a temporary API failure that outlived Claude Code's own retries ("… This is a server-side issue, usually temporary …", "API Error: Overloaded", "Repeated 529 Overloaded errors", "Connection error.", …) is restarted by its hosting window as "Restart uninterrupted" — the Restart row above with `LetTurnContinue` — with no question and no tab switch, once the transcript gate agrees: a series of restarts after 30 s, 1, 2, 4, 8, then every 10 minutes, for 6 hours. *Connection lost mid-response — the automatic restart*, below. |

Since 2026-11-06 (NOT BUILT) the restart's rewind is ASKED about when the restart is interactive: the restart question
(situation B, *Interrupted turns*). BOTH answers take the error back as above and add `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1`
to the new claude's environment (a settings file that sets the switch still wins); "Restart interrupted" then arms the fork
stop watch, whose ONE Esc stops the continuation, so the turn waits with Claude Code's own `[Request interrupted by user]` in
place of the error (the user's rule: "interrupted keeps but replaces error with regular interrupt"). A restart nobody asked
about (Telegram's ▶ Reactivate, a restart with no dialog presenter) still takes it back as the table says.

**The scanner needs no change.** The marker moves the active leaf off the error branch, so
`ShouldReleaseErrorOnLeafMove` releases `Error` → `WaitingForInput`; the resumed claude's
`Continue from where you left off.` turn then lights `Running` (`recon-run` / the working heartbeat).

**Left as it is.**
- A refusal, a DLP denial, a safety-monitor block.
- A fork of an errored session nobody asked about (a programmatic fork, a fork whose question could not be shown): the
  fork reads the SOURCE's tail and waits at the error. Since 2026-11-06 an interactive fork asks (situation B), and both its
  answers take the error back in the source's file (the table's last row).
- A turn older than Claude Code's own age bound (5 days here): rewound, but not continued.
- An error that will repeat (a prompt too long, an invalid model): the resume fails again, as a manual
  retry would.
- `CLAUDE_CODE_RESUME_PROMPT` (a custom continuation text) is not followed (not set on this machine).
- Codex (no such rows in a rollout).

**Logs** (hooks.log): `[api-error-rewind] <sid8> restart: rewound past "API Error: Connection lost
mid-response…" (server_error, <ts>) — 2 half-response row(s), 0 earlier continue row(s), 1 row(s) after it
— to <target8> (tool result); line at byte N; the resumed claude continues the turn (waited N ms for 1
claude process(es))`. `NOT rewound — <why>` and `FAILED — <why>` lines, and `restart: the held connection was
closed meanwhile …`. A healthy session logs nothing.

**Tests.** `TestApiErrorRewind` (`tests_rewind.cpp`): the planner on every shape above (the incident, an
error before output, a prompt's first response, a resume that died again, hook attachments after the
error, a meta target, refusals, a conversation that went on, a user rewind, idempotence, a cleared
conversation, a torn line, two responses, a short window vs the whole file), the marker line (Claude Code's
keys and order, no `rewound`, Hebrew + emoji), and the append on temp files (one line at the old end, a
second run writes nothing, untouched torn / healthy / refusal files, the window widening). The live
behavior — Claude Code continuing after the line, and the exit re-stamp — was measured on a throwaway
session with the ConPTY driver (skill `claude-wrap-ConPTY`); the app's seams are not yet run live.

### Interrupted turns — the restart and fork questions (2026-10-22; the restart of a turn that would go on, 2026-11-06; the asides after a stop, 2026-12-15; a cut-off turn Claude Code no longer sees, 2026-12-24, NOT BUILT)

**The request** (the user, 2026-10-22): "When restarting a session and user has interrupted the session, ask
user if he/she would like to uninterrupt (we edit the session transcripts on disk before restart). This is
supposed to allow automated continuation when the session opens. A fork that is in the middle of a run should
be prompted if to fork as interrupted or uninterrupted and thus user chooses if agentmaster should lock the tab
and press esc once the tab starts running as its supposed to be stopped from the auto resume."

**What Claude Code 2.1.291 does with an Esc** (read from its bundle, then measured):
- Esc mid-turn writes a user row whose whole text is `[Request interrupted by user]` (`VS`, during a reply) or
  `[Request interrupted by user for tool use]` (`gu`, during a tool call — under it the "The user doesn't want to
  proceed with this tool use …" results Claude Code writes for the calls it cut).
- Its resume classifier (`bfo` → `_Mt`) counts such a row as a FINISHED turn. Only the same row with
  `interruptedByShutdown: true` (written when a claude is shut down mid-turn — a Restart, an app close) is
  continued. So a restarted session waits at the user's Esc, and so does a fork of it.
- ⚠ An Esc BEFORE any output writes no row at all: the prompt goes back into the input box, the transcript ends
  at the prompt, and the next resume SENDS IT AGAIN by itself (probe e5). Agentmaster cannot tell that tail from
  a turn a crash cut off (*Cut-off turns*: a bare prompt), so it asks nothing there — not fixed.

**The live probes** (`tools/interrupt-probe/`: the real `claude.exe` 2.1.291 on a ConPTY against the e2e mock,
`tools/e2e-spike/mockllm.py`, in a scratch `CLAUDE_CONFIG_DIR`; zero API traffic; re-run them after a Claude
Code update — the kit's README says what to change when a result moves):

| Probe | Shape | Without the line | With the line |
|---|---|---|---|
| e1 | Esc during a reply (streamed text, then `VS`) | resume: no request | the prompt sent again (`interrupted_prompt`) |
| e2 | Esc during the FIRST tool call (`gu` over a rejected result) | no request | the whole turn again, 3 requests |
| e2' | Esc during the SECOND tool call | no request | `Continue from where you left off.` from the first call's result, 2 requests |
| e3 | fork of a source waiting on its 2nd request | — | the fork went busy 4.9 s after launch, request at 6.0 s; one Esc → `Continue…` + `VS` |
| e3b | fork of a source inside `sleep 40` | — | busy 5.5 s, request 5.9 s: the fork RE-RAN the call (Claude Code drops a call with no result and continues) |
| e4 | the e3 fork, uninterrupted later | — | the line stepped over the fork's own `Continue…` row: continued |
| e5 | Esc before any output | the prompt is resent by itself | — |

The fork's heartbeat (`~/.claude/sessions/<pid>.json`) named the fork's own id and read `busy` at the first sign
of the continued turn in every fork probe. The continued turn fires NO `UserPromptSubmit` hook.

**The rewind — the API-error rewind's line, aimed past the interrupt** (`PlanInterruptRewind`,
`AgentMaster/ApiErrorRewind.{h,cpp}`; one parse — `ParseBranch` — now serves both rewinds and the classifier):
from the active leaf down to the interrupt, step over the asides (since 2026-12-15, NOT BUILT: *The asides* below);
from the interrupt row up, step over bookkeeping rows, the interrupted reply (ONE `message.id`), transient API-error
rows, Claude Code's own `Continue from where you left off.` rows, asides typed during the turn, and — for `gu` — the
cut batch's results between the interrupt and the reply. The first other user row is the target; the line is
`{"type":"last-prompt","lastPrompt":…,"leafUuid":"<target>","explicit":true,"sessionId":…}` (never `rewound`).

| Verdict | When |
|---|---|
| `NotApplicable` | no `[Request interrupted by user` bytes in the tail (one scan, no JSON); the branch ends elsewhere (past the asides); a SHUTDOWN interrupt (Claude Code continues it); the conversation went on (a typed prompt, a prompt command, a reply — never an aside); already rewound |
| `Rewind` | the target is a prompt (resent), or a row the resume classifier goes on from: a tool result; since 2026-12-24 (NOT BUILT) also a skill's text, the note under a picture, the output of a `!` line a reply answered |
| `WouldNotContinue` | the target is any other meta row (a slash command's expanded text), a compaction summary, a local command's echo (a boundary command, or a `!` line under the older caveat), or a tool result the user denied (all "doesn't want to" results, `backgroundedByTurnAbort`, `toolDenialEndsTurn` in its batch) — a rewind would only hide the reply, so nothing is offered |
| `UnknownShape` | two replies above the interrupt, a refused response, an earlier interrupt, the root, a parent cycle |
| `NeedMoreHistory` / `TornTail` | as the API-error planner's |

**The asides — what you ran after the stop (2026-12-15, NOT BUILT).** The user's report: session `5e141ead`
(TraderLab-options, Claude Code 2.1.322) showed `Interrupted · What should Claude do instead?`, then `/login` →
`Login interrupted`; four Restarts (06:44:14, 06:44:23, 07:45:12, 08:46:00) each logged `[restart-question] 5e141ead not
asked: the turn is finished (local command: the branch ends at a local command)` and resumed a claude that waited —
"it was supposed to be able to remove login as-well to be able to clear interrupte as login is a non-agent command but a
UI command that doesn't touch the agent. We need that and others fixed".
- **Why it failed.** Claude Code writes a local slash command as USER rows: a `<local-command-caveat>` meta row ("The
  command below was run directly in Claude Code, not sent to you as a request …"), the `<command-name>` echo and its
  `<local-command-stdout>` / `-stderr>` output. Both planners judged the first user / assistant row of the active branch,
  which was the echo's output, so the interrupt planner said "the branch ends elsewhere" and the classifier "local command".
  The first restart then added a second hider: its claude's "Background shell command didn't finish before the previous
  session ended" notice, a transcript-only task notification (`queueTranscriptOnly`) under the stdout.
- **The census** (every transcript on this PC with a user interrupt or an API error: 1,137 files; the method and the
  numbers are in the commit message). After an Esc or an API error the user ran: local commands as user rows (`/login`, `/model`, `/config`,
  `/add-dir`, `/autocompact`, `/context`, `/plugin`, `/reload-plugins` — whose output is a `system/local_command` row in
  2.1.322 —, `/effort`, `/status`, `/compact`, `/clear`), `!` shell lines (`<bash-input>` + `<bash-stdout>`, mostly
  January–February 2026), prompt commands (no caveat; their meta expansion is the echo's child, then the model answers:
  `/np-function`, `/compress`, `/commit-now`, `/goal`, …), and restart notices alone after an Esc (`aa493be7`). Branches whose
  ACTIVE end is such a run today (what a Restart meets): `/login` ×2 (one is `5e141ead`), `/config` ×2, `/model` ×2, `/plugin`
  ×2, `/context` ×1, `/clear` ×1 (a boundary: it stays as it is), `!` lines ×19, a restart notice alone ×1, a lone caveat ×1.
  The older strata wrote display-only commands (`/status`, `/btw`, `/resume`, `/doctor`, …) as `system/local_command` rows,
  which every walk treated as bookkeeping all along.
- **The rule** (`IsAsideRow`, `WalkBranchEndPastAsides`, `ApiErrorRewind.cpp`): an ASIDE is a user row that is a local
  command's caveat, echo or output, a `!` line or its output (`<bash-input>`, `<bash-stdout>`, `<bash-stderr>` — never
  `<bash-notification>`, a background shell's wake), or a transcript-only task notification. Both planners walk from the
  active leaf over bookkeeping rows and asides to the branch's real end, which must be the interrupt / the API error; a
  real message written after it still means the conversation went on. On the way up from the stop, asides typed DURING the
  turn are stepped over to the turn's own user row — unless a reply sits right above them (or nothing does): then the reply
  below them ANSWERED them (a `!` line), the lowest aside is the target (`local command`), and the resume classifier says
  whether a resume answers it again: a `!` line's output, yes (since at least 2.1.322); under the older caveat, no, and nothing
  is offered. A command typed between two rows of ONE reply (same `message.id`) is stepped over.
- **Never an aside:** an echo whose command ends or moves the conversation (`IsConversationBoundaryCommand`: `/clear`,
  `/reset`, `/new`, `/compact`, `/resume`, `/rewind`, `/branch`, `/fork`, `/bg`, ASCII case ignored, in either form — a user
  row or the older strata's `system/local_command` row), a prompt command (an echo with a meta child that is not a caveat:
  `EchoExpandedIntoPrompt`), a task notification that starts a turn, a typed prompt, a reply, a tool result.
- **Named, by the user's pick of 2026-12-15** (`AskUserHtmlQuestion` on `!` lines: "Drop it, named"): the take-back
  moves the asides onto the dead branch with the stop, so the continued turn does not see them (a `!` line's output
  included). The plans carry `asideRows` (every aside stepped over, notices included) and `asides` (what the USER ran
  after the stop, oldest first: `/login`, `!git status`); `DescribeAsidesForQuestion` (`InterruptedTurns.h`) lists them
  ("/login ×2 and /model", five distinct at most, "…, and 2 more"), and the questions say where they go:
  `UninterruptQuestionBody` and `ForkInterruptQuestionBody` inside the uninterrupted answer (only it takes the stop
  back), `ApiErrorTurnQuestionBody` before both answers (both take the error back; a fork's source keeps them). Telegram's
  questions (MESSAGING.md §21.37) carry the same sentence, shortened.
- **What changes for each seam** (all through the two planners): the first restart question is asked for `5e141ead`'s
  tail and its "Restart uninterrupted" continues from the last tool result; situation C's fork question likewise; an API
  error followed by `/login` — the sign-in family's usual course — is taken back by a Restart, a Deactivate, a restored
  resume, situation B's questions and the automatic restart's transcript gate (which said "the transcript's active branch
  no longer ends in an API error" before). The classifier is unchanged: Claude Code itself continues nothing from a
  local-command tail, so the third question still reads such a tail as finished.
- **Logs:** the rewind lines gain `, N row(s) beside the conversation (/login)` (absent with no asides), and `[nav]
  restart-question <sid8> (the turn the user interrupted, continues from a tool result; after it: /login)`.
- **Tests** (`tests_rewind.cpp`, `TestInterruptAsides`, `TestApiErrorAsides`, `TestTurnQuestionTexts`): `5e141ead`'s
  exact shape (planned onto the tool result, 4 aside rows, `/login` named, the classifier waits before the line and
  continues after it, idempotent, its first restart's notice-less tail too), a `!` line, `/reload-plugins` with a
  system-row output, three commands in a row, a lone caveat, a stderr output, a notice alone; never: a prompt after the
  command, a prompt command (also as an explicit leaf), `/compact`, `/clear`, `Resume` capitalized, the older strata's
  `/resume` (and its `/status`, still bookkeeping), a wake notification, `<bash-notification>`, a real message on another
  branch; inside the turn: a `/model` while the reply streamed, a command between two rows of one reply, a reply that
  answered a `!` line; the API-error side: the sign-in error behind `/login` (and the automatic restart's gate says
  Restart), a `!` line, a prompt after `/login`, `/compact`, a response that answered a `!` line (the gate says Restart;
  WouldNotContinue under the older caveat); the words of every question with and without asides.

**The restart question.** `_restartPaneConnection` (the tab menu's "Restart session", the `restartConnection`
action, a dead pane's Enter) and the Manager's Restart ask first when the pane hosts a managed CLAUDE session whose
plan is `Rewind` (`_UninterruptQuestionFor`): "Restart a session you interrupted?" — **Restart interrupted** (the
default: a habitual Enter must never make an agent run a turn the user stopped) / **Restart uninterrupted** / **Cancel**
(no restart). Since 2026-11-06 (NOT BUILT) its words and button places are the other two questions' — interrupted =
Primary + default, uninterrupted = Secondary (`_UninterruptChoiceFromDialog`, the one mapping of both askers); it read
"Continue the interrupted turn?" — **Continue the turn** / **Keep it interrupted** before. The text quotes the prompt that
would be resent, and says when `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` is not simply on (below).
- Asked WHERE THE USER CLICKED: the tab menu in the hosting window (`_AskUninterruptThenRestart`); the Manager's
  restart of a session another window hosts in the Manager's window (`_AskUninterruptThenFanOut`), which hands the
  ANSWER over — the engine's restart sink now carries a `RestartTurnChoice` (`Engine.h`), so the hosting window
  never asks twice; a Telegram restart in the topic (MESSAGING.md §21.37).
- "Restart uninterrupted" = `_RestartManagedSession(…, Uninterrupt)`: it plans AGAIN (the file moves while a dialog is
  up), and when the rewind is still due it opens the old claude's `ProcessExitWait`, swaps the new connection in
  WITHOUT `Start`, adds `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` to the new claude's environment, and
  `_StartAfterInterruptRewind` waits for the old claude's exit (its exit re-stamps the interrupt as its leaf — the
  API-error rewind's TIMING rule), appends the line (`RewindInterruptTailForSession`), and starts. A failure or a
  timeout still starts the claude, with the turn kept interrupted. A claude of the same conversation in ANOTHER tab
  skips the line (this restart cannot end it).
- The switch: a settings file's `env` outranks a process environment, so the restart can only SET it when no
  settings file decides (`ResolveClaudeAutoContinue`: managed policy > the project's `settings.local.json` >
  `settings.json` > the user's `settings.json` > the launch's env > Agentmaster's env; `AutoContinueAtRestart`).
  Off in a settings file: the interrupt is still taken back, and the user's next message continues the turn (the
  dialog says so). This machine sets it on in `~/.claude/settings.json`; since 2026-11-06 (NOT BUILT) Agentmaster ships it
  ON for every install as a Global env default (`CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1`, ENV_VARS.md §8 v3 — seeded once,
  a deleted line stays deleted), so a managed claude continues a cut-off turn by itself without the user's own settings.

**The fork question.** Every INTERACTIVE fork goes through `_ForkAskingAboutRunningTurn` (the tab menu's "Fork
session…", Ctrl+Shift+D, the board / tree / side-panel card menus, the Sessions page's row menu
— its background open preserved — and detail pane and Resume/Fork dialog, the launch bar's and the "+" card's
Fork). Since 2026-12-25 (NOT BUILT) that opens the FORK DIALOG for every Claude fork (AI_TITLES.md §14: an optional first
message, the title, the model, the preset), and the question is a part of it, right above the buttons; a source with nothing
to ask about shows Fork and Cancel alone. Before, the question was a dialog of its own and a fork with none started at once.
It asks when `AssessForkContinuation` says so: a Claude source with a transcript, the switch ON where the
fork runs (with it off, a fork only prepares the continuation and waits), and either the source's tail is one a
resume continues (`ClassifyResumeContinuation`) or the source is Running / NeedsApproval right now (a running
session's tail changes every second). "Fork a session in the middle of a turn?" — **Fork interrupted** (the
default: two sessions running one turn side by side is what a stray Enter must not cause) / **Fork uninterrupted** /
**Cancel**. The text names a tool call the fork would run again. The question is judged when the dialog opens and AGAIN when it
is answered, if the source changed meanwhile (its state, or its transcript's size and time): the dialog may stand open for
minutes while its source works. A turn that began in between is asked about then, with everything typed kept; when the one
asked about has ended, there is nothing left to stop or to go on with, and the fork starts at rest whichever button was
pressed. A fork from disk is asked about its missing folder BEFORE the dialog (FOLDER_GATE.md). Telegram asks in its topic. The AI search's fork tool
(the Sessions page, the side panel and the Telegram Search topic) refuses until the model passes the user's answer (its
`turn` argument, below). Since 2026-11-06 (NOT BUILT) it is also asked when the source's turn was STOPPED — by an API error
(situation B) or by the user's own Esc (situation C), both below — with the same buttons.

**The restart of a turn that would go on — the third question (2026-11-06, NOT BUILT).** The user's request: "When we
fork or restart a session, we have (in one of those) a dialog asking if we want interrupted or uninterrupted — 1. make
sure its for restart session asks too 2. make sure telegram supports the choosing when forking". A Restart resumes the
conversation in a new claude, and Claude Code continues an unfinished turn by itself: a RUNNING turn the restart's own
shutdown cuts (Claude Code writes that interrupt with `interruptedByShutdown`, which it continues), a call in flight, a
turn a crash cut off. Before this, such a restart asked nothing and the turn simply went on.
- **When it asks** (`AssessRestartContinuation`, `ApiErrorRewind.{h,cpp}` — the fork rule on the conversation the restart
  actually resumes, decided like `BuildClaudeRestartSpec`: the session's own transcript; else, for a never-messaged fork,
  its source's (the re-fork); else a fresh start that continues nothing): a managed CLAUDE session whose claude was started,
  `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` ON where it runs, and either the turn runs right now (Running / Needs approval — for a
  re-fork also its source's) or the resumed tail continues (`ClassifyResumeContinuation`). Only when the FIRST question
  has nothing to ask: a tail that ends in the user's own interrupt is a finished turn to Claude Code's resume, so a restart
  meets either the first question or this one, never both.
- **The dialog** (`_RestartTurnQuestionFor` → `_BuildRestartTurnDialog`, `TerminalPage.AgentTurns.cpp`): "Restart a session
  in the middle of a turn?" (`RestartTurnQuestionBody`: the title, running or stopped, the tool call that would run again
  or the prompt sent again) — **Restart interrupted** (the default, as in the other two questions: across all three an Enter
  pressed by habit leaves the agent waiting) / **Restart uninterrupted** / **Cancel** (no restart). Asked where the user
  clicked, like the first question: the tab menu's restart, `restartConnection` and a dead pane's Enter in the hosting
  window (`_AskBeforeRestartIfInterrupted` → `_AskRestartTurnThenRestart`), the Manager's restart of a tab another window
  hosts in the Manager's window (`_RestartClaudeSession` → `_AskRestartTurnThenFanOut`, the answer handed over through the
  restart sink), a Telegram restart in the topic (MESSAGING.md §21.37). A pane that hosts another session by the answer (an
  in-session `/resume`) restarts without it.
- **The answers** (`RestartTurnChoice`, appended after `Ask` so 0–2 keep their meaning): **Restart interrupted** =
  `StopContinuedTurn` — `_RestartManagedSession` restarts as before, then records the stop intent on the session
  (`SessionInfo::stopForkedTurn`, the fork's PERSISTED flag: it means "stop the turn the next start continues", whatever
  made the session, so an app closed before the Esc leaves the next start watched too) and arms the SAME fork stop watch
  on the new connection (seam `restart interrupted`): the tab is locked, ONE Esc goes the moment the restarted claude's
  heartbeat says busy, the intent is cleared once a start would continue nothing (the Esc's own interrupt row is a finished
  turn). **Restart uninterrupted** = `LetTurnContinue` — restarts as before, and clears a stop intent a fork carried (the
  user lets the turn run).
- **Not asked:** a Codex session, a parked tab (a restart has nothing to restart there), the switch off (the restarted
  claude only prepares the continuation and waits), a finished turn, a session with no transcript (fresh). ▶ Reactivate of
  an errored or exited session (Telegram) restarts with `KeepInterrupted` and never asks: it starts the session again on
  purpose.

**Situation B — a turn that died on an API error (2026-11-06, NOT BUILT).** The user's request, on session `cd34ab6c`
stuck at "API Error: Server error mid-response. The response above may be incomplete.": "I want restart/fork to also be
able to tackle this error as part of interrupted/uninterrupted choice. removing this error on a starting tab should
auto-continue". That transcript's tail (2.1.310): a tool result, a THINKING-ONLY half-response, the error row (`error:
"server_error"`, `truncatedAfterOutput`, `streamCutCause`) and its `turn_duration`. A half-response that holds text or a call
is a FINISHED turn to Claude Code's resume (`None`, "reply"): situation A asks nothing, a fork waits at the error, and only the
API-error take-back (*API-error turns*) lets anything continue. One of THINKING alone, as here, is stepped over with the error
(measured on 2.1.322 and 2.1.355, 2026-12-24: the resume goes on by itself), and the question is still asked as B, ahead of A
(`partialRows` > 0), because the user should hear about the error and the new claude starts without it. The compiled planner,
run read-only on the real file: `Rewind` onto the tool result `62d92b21`, 1 half-response row, the take-back continues.
- **When it asks** (`AssessRestartContinuation` / `AssessForkContinuation` with `considerApiError` =
  `AppSettings::resumeApiErrorTurns`, after situation A said no): the conversation the restart resumes (own / re-forked
  source) or the fork's source ends in an API error whose take-back lands on a row Claude Code continues from
  (`ApiErrorTakeBackContinues`) — whatever the switch says, because "uninterrupted" sets it for that
  one start (a settings file that turns it OFF still wins: the take-back happens and the next message continues; the
  question says so). The setting off = no API error is taken back anywhere = nothing offered.
- **The dialogs** (`ApiErrorTurnQuestionBody`): "Restart a session whose turn stopped on an API error?" / "Fork a session
  whose turn stopped on an API error?", the error quoted, the same buttons and default (interrupted).
- **The user's rule for the two answers** (2026-11-06, a follow-up: "uninterrupted button is supposed to clear and interrupted
  keeps but replaces error with regular interrupt. A restart session (and fork session) that picks uninterrupted removes error
  and interrupt so auto-resume works"): BOTH answers take the error back; "uninterrupted" lets the continuation run,
  "interrupted" stops it with ONE Esc, so the turn ends in Claude Code's own `[Request interrupted by user]` instead of the
  error — a later restart then meets the first question, and its "uninterrupted" continues the turn.
- **Restart uninterrupted** (`LetTurnContinue`): the restart's own API-error rewind (resume: the held Start, the old claude's
  exit, the line) PLUS `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` in the new claude's environment, so it continues by itself; a
  never-messaged fork's RE-FORK takes its source's error back instead (`RewindApiErrorTailForForkSource`). The API-error plan
  now runs BEFORE the connection is built (`_RestartManagedSession`), so the switch can ride its environment.
- **Restart interrupted** (`StopContinuedTurn`): the same take-back and switch (an answered question's `answeredTurnQuestion`
  in `_RestartManagedSession`), then the stop intent and the fork stop watch (seam `restart interrupted`) exactly as for a
  turn that would go on: the restarted claude starts the continuation, and the watch's ONE Esc stops it. A take-back that was
  skipped (another tab's claude runs the conversation, `resumeApiErrorTurns` off) leaves the error: nothing runs, and the
  watch ends at its idle settle.
- **Fork uninterrupted** (`ForkTurnChoice::TakeBackAndContinue`, both fork seams): `_TakeBackStopForFork` appends the
  line to the SOURCE's transcript right before the launch — the ONE append made beside a live claude: a
  `--fork-session` fork has no file until its first turn and reads its source's once, at its start; Claude Code's
  `--resume-session-at` (which could start it at an earlier row) is honored in print mode only ("Ignored outside print mode",
  2.1.310); the source's live claude never re-reads its file, and its exit re-stamps its OWN leaf, which only the source's own
  next resume reads — so the source stays exactly where it was. The fork launches with the switch
  (`_LaunchClaudeSession`'s `extraEnv`) and is started in place one Low-priority tick later (`_StartForkSoonAfterTakeBack`),
  so a background fork (the Sessions page, a phone, the AI search) continues now, while the source's file still carries the
  line. ⚠ A dormant fork that starts only after the source's claude exited would read the source's re-stamp and wait at the
  error (the in-place start makes that window ~1 s).
- **Fork interrupted** (`ForkTurnChoice::TakeBackAndInterrupt`): the same take-back, switch and in-place start, PLUS the fork
  stop watch (the persisted `stopForkedTurn`, the lock, ONE Esc), armed BEFORE the in-place start — so the fork's branch ends
  in a regular interrupt instead of the error. (`ForkTurnTakesBack` / `ForkTurnArmsStopWatch`, `InterruptedTurns.h`, are the
  seams' one rule: take back for both take-back values, the watch for `Interrupted` and `TakeBackAndInterrupt`.)
- After a fork's take-back the source's tail reads as a continuable tail, so the NEXT fork of it gets situation A (Claude
  Code continues by itself) — the stop watch then answers "interrupted".
- Telegram asks both (MESSAGING.md §21.37); the AI search's fork tool maps its `turn` answer to the take-back (SESSIONS.md
  §9.14). Every pass-through of a decided answer (another window's request, the Telegram launch) goes through
  `ForkTurnChoiceForLaunch`, so a new answer reaches all of them.

**Situation C — a fork of a turn the USER interrupted (2026-11-06, NOT BUILT).** The same follow-up: "A restart session (and
fork session) that picks uninterrupted removes error and interrupt so auto-resume works". The restart of such a turn is the
first question; a fork of it asked nothing and waited at the interrupt (a user interrupt is a FINISHED turn to Claude Code's
resume, so situation A says no).
- **When it asks** (`AssessForkContinuation` with `considerUserInterrupt`, after A and B said no; every interactive seam passes
  true — the PC's `_ForkTurnQuestionFor`, Telegram's `_askForkTurnBeforeLaunch`, the AI search's facts): the source's tail is
  the user's interrupt and the restart's own planner (`PlanInterruptRewindForSession`) says `Rewind` — whatever the switch says.
- **The dialog** (`ForkInterruptQuestionBody`): "Fork a session you interrupted?" — the prompt that would be sent again quoted,
  or "from the last step that finished"; the switch's three states as in B.
- **Fork uninterrupted** (`TakeBackAndContinue`): `_TakeBackStopForFork` finds no API error, so it takes the interrupt back in
  the SOURCE's file (`RewindInterruptTailForForkSource` — the interrupt planner's line, appended beside a live source claude like
  B's), launches with the switch and starts the fork in place: it sends the prompt again or continues from the last finished step.
- **Fork interrupted** = a plain fork (`Uninterrupted`): the interrupt is a regular one already, so the fork waits at it; no
  watch (nothing would run).
- After the take-back the source's tail reads as a continuable tail (the prompt sent again): the next fork gets situation A.

**Situation D — a cut-off turn Claude Code no longer sees: THE BURIED TURN (2026-12-24, NOT BUILT).** The user's report: "The
resume here via restart session did not work: 6c43a7ab-437e-4a5f-a0a3-d3afe076ded8" (Claude Code 2.1.355). The PC had gone
down hard four times that day (Windows started at 16:05, 18:31, 19:02 and 19:31, each after an unclean stop).
- **What happened** (local times). 18:45:51, after a start of Agentmaster: the tab woke and went on with its cut-off turn.
  Claude Code wrote its own meta row `Continue from where you left off.`, Claude asked a question (18:46:01), and two minutes
  later Agentmaster and its claudes ended again with the question open. The next starts (19:20, 19:33) resumed a claude that
  waited, and the user's Restart (20:45:53) logged `[restart-question] 6c43a7ab not asked: the turn is finished (meta: the
  branch ends at a meta row)` and did the same.
- **Why.** Claude Code writes that meta row BEFORE it goes on, a reply's rows only when one of its messages has ended, and an
  open question's row only with the answer. A stop inside the first message leaves the conversation ending at the meta row, and
  a resume waits there: it is a finished turn to Claude Code, and so it was to the classifier here. In the transcripts of 30
  days on this PC, 10 of 218 such rows never got a reply.
- **Other rows bury a turn the same way:** a local command typed over it (`e1aada0a` and `6efb4353` had stood under a
  `/reload-plugins` since 2026-12-15), Claude Code's filler reply `No response requested.`, a thinking row whose response never
  came. The user's own interrupt does not: that turn was stopped on purpose, and nothing here starts it again. (A filler reply
  on top of an interrupt still keeps the FIRST question from being asked: 1 of 789 transcripts, left as it is.)
- **⚠ The rewinds' line alone does not free it: the loader puts the row back.** Claude Code does not judge the chain of parents
  above the row a `last-prompt` line names. Its loader builds a LIST from it (read in 2.1.322's bundle: `A7t`, `pWo`, `mye`,
  `dWo`; measured on it and on 2.1.355) and the resume judges the end of that list. Into the list go, besides the chain: the
  other rows of every response on it and their results (parallel calls); for a response that called a tool, every DEAD-END
  chain of side rows (an attachment, a system row but `compact_boundary`, a meta user row without a result) that hangs from the
  response, its results or a side row of the batch; and the bookkeeping rows below the named message. The lost meta row is such
  a dead end: it comes back to the end, and the resume waits at it again, with a plain marker and with an explicit one.
- **What the loader leaves out is a dead-end row with TWO rows below it** (it does not choose between them). So the take-back
  CLOSES each lost row with two notes and then writes the rewinds' line, in one append (three lines, ~1.4 KB):

  ```text
  {"parentUuid":"<the lost row>",…,"type":"system","subtype":"informational","content":"Agentmaster: nothing had answered the row above when the turn was taken up again from the step before it.",…}
  {"parentUuid":"<the lost row>",…,"type":"system","subtype":"informational","content":"Agentmaster: this second note keeps Claude Code from putting that row back at the end of the conversation.",…}
  {"type":"last-prompt","lastPrompt":…,"leafUuid":"<the message the turn goes on from>","explicit":true,"sessionId":…}
  ```

  The lost row and its notes are then no longer part of the loaded conversation: the user does not see them, the model never
  gets them, nothing is deleted. ⚠ One note is not enough (the row comes back, note and all). Where nothing would come back (a
  command, the filler, a thinking row on top) the marker is written alone. Two other ends work too and were not taken: a faked
  shutdown interrupt and a faked reply under the lost row, because the Prompt Queue Runner's hold, the Telegram topic and the
  background-work wake would read them as real ones.
- **The planner** (`PlanBuriedTurn`, `ApiErrorRewind.{h,cpp}`) stands on the classifier: Claude Code first (a tail it goes on
  from is left alone), then the leaf itself with what comes back closed, then down past the rows that hide, asking the
  classifier again above each. The first row it goes on from is the target. Any other row ends the walk: nothing to take back.
- **It is situation A made true again, not a new choice.** With `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` on, a cut-off turn goes on
  by itself; so does one that lies under something. Only with the switch on, therefore, and asked in A's words
  (`RestartTurnQuestionBody`, `ForkTurnQuestionBody`; what the user ran over the turn is named, since it goes with it).

  | Seam | What it does |
  |---|---|
  | "Restart session" (`_RestartManagedSession`) | the third question ("Restart interrupted / uninterrupted"), then for EVERY answer, and for a restart nobody asked about, the lines once the old claude has exited: the held Start of the API-error rewind (`TakeBackBeforeNextStart`). "Interrupted" needs them too: the stop watch's Esc has to meet a running turn. |
  | "Deactivate" (state Error, Running, Needs approval, or `midTurnAtRestore`) | the lines after the parked claude's exit, so the tab goes on when it is entered |
  | A restored resume (`_RewindApiErrorBeforeRestore`; state Error or `midTurnAtRestore`) | the lines before the connection is built: the restore wake's tabs go on |
  | A fork, a never-messaged fork's re-fork | both answers take back what hides the turn in the SOURCE's file (`TakeBackAndContinue`, `TakeBackAndInterrupt`; `TakeBackBuriedTurnForForkSource`), beside a source claude at rest. ⚠ Refused beside one that works: its next rows hang from the hidden end, and a kill before it named its leaf again would leave them on a dead branch. |
  | Telegram, the AI search's fork tool | the same questions and tokens (MESSAGING.md §21.37, SESSIONS.md §9.14) |
- **Where a take-back ends** (`EndTakeBackAt`, shared by the API-error and the interrupt planner). Both end at a step too, so both
  ask the same two things: would a lost row come back below the target (it is closed in the same append), and does a resume go
  on from there at all (the classifier's answer, not the row's kind). A skill's text and the note under a picture are meta rows
  a turn does go on from; before, an API error or an Esc right under one was "not continued": 2 of 77 stops in 30 days.
- **Measured** (`tools/interrupt-probe/buried_probe.py`, the README there): 71 shapes on 2.1.355 and on 2.1.322, each resumed as
  it is and taken back; Claude Code did what the classifier said in every one, and no note reached the model. Copies of the
  five sessions that stood like this on 2026-12-24 waited 40 s as they were, and went on about 4 s after their start once
  taken back.
- **Limits.** A turn older than Claude Code's age bound still waits (the restore wake lifts the bound: PERSISTENCE.md §14). A
  fork of a source that works on its continuation right now waits. Claude Code older than 2.1.322 was not measured.

**The switch ships with Agentmaster (2026-11-06, NOT BUILT; the user: "Check if env var for auto resume is coming with
agentmaster").** It did not: on this machine it worked only through the user's own `~/.claude/settings.json`. Agentmaster now
seeds `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` once into the Global env (ENV_VARS.md §8 v3), so every managed claude — a restore
wake, a Reactivate, a Restart, a fork — continues a cut-off turn by itself. The questions still add it to their one start
(for a user who deleted the line), and a Claude Code settings FILE that sets it off still wins over every environment.

**The classifier** (`ClassifyResumeContinuation`) mirrors what Claude Code's resume does with a conversation: 2.1.291's `bfo`
first, 2.1.322's and 2.1.355's rules since 2026-12-24 (NOT BUILT). It judges the end of the LIST the loader builds from the
active leaf (`LoadConversation`, situation D), not of the chain of parents.
- **From the end up:** system / progress rows, transient API errors, queued task notifications and a thinking row whose response
  never said anything are stepped over. A call with no result is DROPPED and named (the restarted claude or the fork runs it
  again), with the text and thinking rows of its response. Any other assistant row = finished.
- **A user row there:** a compaction summary, a user interrupt, a local command, a meta row, a denied / backgrounded tool result
  = finished. A tool result, a shutdown interrupt, a `!` line's output (not under the older caveat) continue the turn. With a
  dropped call on the way, a summary, a local command and a meta row continue it too.
- **A meta row that came with a step** (`turnCompanion`, or `sourceToolUseID`: a skill's text, the note under a picture) is
  judged by the result or the prompt it belongs to.
- **A plain prompt** is sent again; with anything under it (its own attachments, a picture's note, an API error) it is continued.
- **An attachment at the end** continues from the first user row above it (even a meta one) unless a reply comes first.
- A leaf from Claude Code's own rewind (`rewound: true`) = none.
- **The bytes read** are 256 KiB, then 2, 16 and 256 MiB. A window that holds no row of the conversation asks for the next one:
  2.1.35x writes a request's last message as one `api-request-blob` line after the last row, up to 280,828 bytes here, and the
  first window used to be read as "nothing there" by all of the planners.
- Not mirrored: the special tool cards (`vMt`), a max-turns ending, the `n` flag of `MR(n)`, the age bound.

**The fork stop watch** ("Fork interrupted", and since 2026-11-06 "Restart interrupted"; `TerminalPage.AgentTurns.cpp`,
the pure rule `DecideForkTurnStop` in `AgentMaster/InterruptedTurns.h`):
- The intent is PERSISTED on the fork (`SessionInfo::stopForkedTurn`, `sessions.json`) — or on a session restarted with
  "Restart interrupted" —, and the watch is armed at every seam that gives the session a NEW connection: the fork launch, a
  restored launch (window restore, Sessions "Resume here"), Restart (a "Restart uninterrupted" answer to either restart
  question clears the intent instead), Deactivate.
- The tab is locked read-only as soon as the watch sees its control (a read-only the user set is never touched);
  the KEYBOARD is blocked, our own write is not.
- Dormant (a background tab not visited yet): a 1 s timer, unbounded. Started: a 100 ms timer — the claude.exe under
  the connection's shell is found once (a Toolhelp snapshot at most every 400 ms), then ITS heartbeat file is read
  (`ReadSessionPresenceForPid`, pid-validated by `PresenceRowMatchesProcess`).
- Heartbeat `busy` or `waiting` (or, with no heartbeat, the registry's Running / NeedsApproval) → ONE Esc written into
  the fork's connection. Still running 1.5 s later → another, at most 3, then GAVE UP (logged; the user presses Esc).
  Idle with the input box on screen for 6 s, or 45 s after the start with no turn → nothing to stop.
- At the end the lock is released; a fork-carry fill (the source's unsent prompt, PENDING_INPUT.md §11) that the watch
  held is re-anchored so the continued turn it stopped is not read as "the user drove the fork"; the intent is kept
  only while the fork's next start would still continue a turn (its own transcript, else its source's — a fork with
  no transcript re-forks; a hidden turn counts, since that start takes back what hides it).
- ⚠ A fork taken while its source RAN A TOOL re-runs that call (probe e3b): the Esc lands within one 100 ms tick of
  the heartbeat, which stops a long call, but a call that finishes in that window has run.
- A tab torn out into another window ends the watch ("gone"); the intent stays for the next start.
- **A fork's first message waits for all of this** (the fork dialog's MESSAGE box, 2026-12-25, NOT BUILT; AI_TITLES.md §14c).
  When the fork goes on with its source's turn, the message never rides the command line, where Claude Code would take it INTO
  the turn it is still continuing. `ForkMessageWaitsForTurn` decides: always with the stop watch, whose Esc would otherwise cut
  the message's own turn off, and whenever the fork continues the turn by itself; never for a plain fork of an interrupted
  source, nor with the switch off, where nothing starts by itself. The message stands at the front of the fork's queue, and the
  paste pump holds it (`OpeningMessageMustWait`, `SessionOpening.h`) while the stop watch works, while the turn runs, and for up
  to 45 s after the start for a turn that has not begun. The question's words say so ("…then sends your message", "…then gets
  your message"). A turn that ends in a question of its own leaves the message in the queue for the user to send.

**Logs** (hooks.log): `[interrupt-rewind] <sid8> restart: took back the interrupt during a reply (<id8>, <ts>) — 1
interrupted-reply row(s), 0 cut tool result(s), … — to <target8> (prompt); line at byte N; the restarted claude sends
the prompt again (waited N ms for 1 claude process(es))`, `… not offered — <why>`, `NOT taken back — <why>`;
`[fork-question] <sid8> not asked: <why>`; `[fork-stop] <sid8> armed (fork) …`, `… started …`, `… its claude is pid N`,
`… heartbeat: idle -> busy (N ms after start)`, `… Esc pressed (1/3) …`, `… stopped: …; the tab is unlocked; the stop
intent is cleared`; `[nav] restart-question` / `restart-answer <sid8> -> uninterrupt | keep-interrupted | cancelled`,
`[nav] fork-question` (its question shown: `… (it came up while the dialog was open)` for one the answer brought up) or, since
2026-12-25, `[nav] fork-dialog <src8> (<where>)` (nothing to ask), then `fork-answer` (`-> fork (<choice>)` with nothing to
ask) and `fork-dialog close (<why>)`. The third question: `[restart-question] <sid8> not asked: <why>` (every restart of a
Claude session that does not ask it), `[nav] restart-question <sid8> (the turn runs | stopped mid-turn: <tail>; re-forks its
source; re-runs <tool>)`, `[nav] restart-answer <sid8> -> stop-continued-turn | let-turn-continue | cancelled`, `[fork-stop]
<sid8> restart: the user chose "Restart interrupted" — the stop intent is recorded on the session` then `[fork-stop] <sid8>
armed (restart interrupted)…`, and `… restart: the user chose "Restart uninterrupted" — the stop intent is cleared`.
Situation B: `[nav] restart-question <sid8> (an API error: server_error)`, then for either answer the restart's
`[api-error-rewind] <sid8> restart: rewound past "…"` line, and for "Restart interrupted" the third question's
`[fork-stop] <sid8> restart: the user chose "Restart interrupted" — the stop intent is recorded on the session`, `armed
(restart interrupted)`, `heartbeat: idle -> busy`, `Esc pressed (1/3)`; Telegram's `remote telegram /restartsession <sid8> ->
restart interrupted | restart uninterrupted (an API error)`. The fork's `[nav] fork-question <src8> (<origin>; an API error:
server_error | the user's interrupt)`, `fork-answer <src8> -> fork uninterrupted (take-back-and-continue) | fork interrupted
(take-back-and-interrupt | uninterrupted)`, `[api-error-rewind] <src8> fork: rewound past "…" … (claude pid N still runs the
source: it never re-reads its file, …)` or, situation C, `[interrupt-rewind] <src8> fork: took back …`, or, for neither, the
buried turn's line (below); `[nav] fork-start <fork8> started in
place (the source's stop was taken back: the turn goes on now)`; the done line's words (`ForkTurnNavSuffix`): `(fork
interrupted)`, `(fork uninterrupted, after the take-back of the source's stop)`, `(fork interrupted, after the take-back of the
source's stop: a regular interrupt replaces it)`; a re-fork restart's `[api-error-rewind] <src8> restart re-fork of
<sid8>: …`.
Situation D: the questions' `[nav]` lines read `(stopped mid-turn: tool result, hidden)`; then `[buried-turn] <sid8> restart |
deactivate | restore | fork: the cut-off turn is reachable again — past 1 "Continue from where you left off." row(s) that never
got a reply (the last at <ts>), 2 row(s) beside the conversation (/model), to <target8> (tool result); the marker, and two notes
under each of 1 row(s) that would come back, at byte N; the restarted claude continues the turn`; `NOT taken back — <why>; the
turn stays hidden under …`; `no cut-off turn is hidden at the end of the conversation`. A healthy session logs nothing. An
API-error or interrupt line that closed rows says so after its byte: `, after two notes under each of 1 lost row(s) that would
have come back`.

**Tests.** `TestInterruptedTurns` (`tests_rewind.cpp`): the planner on the probes' shapes and every refusal, the
classifier, the switch's precedence on scratch settings files, the session front doors (a scratch
`CLAUDE_CONFIG_DIR`), `DecideForkTurnStop`'s table and the dialogs' words; since 2026-11-06 also
`AssessRestartContinuation` on the same scratch config dir (a call in flight asked; a finished turn only while it runs; no
transcript and no source = fresh; a never-messaged fork's re-fork decided by its source's tail and state; a source with no
transcript; the switch off), the two new choices' values and log words, and `RestartTurnQuestionBody`'s words. The fork
tool's `turn` guard: `TestTabsServer` (`tests_tabtools.cpp`). Situation B: the real thinking-only shape (the classifier's
`None`; neither question without `considerApiError`; both with it, the error quoted, also with the switch off; a re-fork offers
the source's take-back), the fork's take-back beside a LIVE holder (a heartbeat of the harness's own process with its exact
`procStart`: a resume's rewind refuses, `RewindApiErrorTailForForkSource` appends one line and names the holder; a second
one writes nothing; the next fork then reads situation A), the take-back values' numbers and words, `ApiErrorTurnQuestionBody`'s
three switch states (interrupted = take-back + Esc; with the switch off, no Esc), and the fork tool's B refusal and mapping
(`uninterrupted` → `TakeBackAndContinue`, `interrupted` → `TakeBackAndInterrupt`). Situation C: not asked without
`considerUserInterrupt`; asked with it (onto the prompt, also with the switch off); `RewindInterruptTailForForkSource` beside a
live holder appends one line and names it while a resume's rewind refuses; a second one writes nothing; the next fork reads
situation A; `ForkInterruptQuestionBody`'s three switch states; every fork question's words with a first message, and
`ForkMessageWaitsForTurn` over the answers (2026-12-25, not run); the fork tool's C refusal and mapping (`uninterrupted` →
`TakeBackAndContinue`, `interrupted` → a plain fork). The rules `ForkTurnTakesBack`, `ForkTurnArmsStopWatch`,
`ForkTurnChoiceForLaunch` and `ForkTurnNavSuffix`; the first question's words by its buttons' names. The shipped switch
(ENV_VARS.md §8 v3): `ApplyEnvDefaults` at every version (`tests_spawn_sched.cpp`), and `ResolveClaudeAutoContinue` reading it
on through the spawn env. Every new check was proven able to fail by a planted-defect run (the watch rule, the B mapping, the
v3 entry, C's assessment). Situation D (2026-12-24): `TestMeasuredTails` (every tail shape the live probe
measured, under a step and under an attachment), `TestLoadedConversation` (what the loader puts back, and what two rows below
keep out), `TestBuriedTurnPlanner` (the five real sessions' shapes, the three lines member for member, one note alone refused by
the mirror, the walk's limits, short windows), `TestWhereTheRewindsEnd` (the API-error and the interrupt take-back on ten
targets, each checked by classifying the text they append), `TestBuriedTurnSeams` (the questions, a live holder, the fork
source at rest and at work, the switch off, the log's words) and the fork tool's mapping (`TestTabsServer`). 77 planted bugs, all
caught. The live behavior was measured with the
probes above (`tools/interrupt-probe/interrupt_probe.py`), and then the COMPILED planner, linked into a probe from
the harness's objects (`rewind_probe.exe`, `build_rewind_probe.bat` + `cpp_probe.py`), was run on transcripts the
real claude wrote: an Esc during a reply (planned to the
prompt, appended; the resume sent it again) and an Esc during the second tool call (planned to the first result past
one cut result; the resume wrote `Continue from where you left off.` and finished the turn); the classifier read a
live source inside `sleep 40` as `ContinuesTurn`, dropped `Bash`. The app's dialogs, the fan-out and the stop watch are
not yet run live.

### Connection lost mid-response — the automatic restart (2026-11-08, in production 0.8.0.12, dev 0.0.1.44 and v0.8.2-prerelease; every cut-off response and every temporary API failure 2026-11-10; keep healing until it works 2026-11-25 and a failed sign-in 2026-11-26, both in v0.10.0 and production 0.8.0.24; background work at the error — continue in place 2026-12-21, NOT BUILT)

**The request** (the user, 2026-11-08): "Lets add self healing for error "● API Error: Connection lost mid-response. The
response above may be incomplete." by restarting session as uninterrupted automatically. As soon as this error state is
detected, we shall restart the tab automatically (without switching to it and without opening a prompt asking for interrupted
or uninterrupted restart)". The session that prompted it, `d42f0aea` ("foodie duplicates", production window 0, tab 603),
had sat 52 minutes at the error.

**What Claude Code writes** (2.1.310, read from its bundle and from 11 such rows on this PC). When the stream dies after
output began, Claude Code finalizes the half-streamed reply and appends the synthetic row
`{"type":"assistant", … "text":"API Error: Connection lost mid-response. The response above may be incomplete.", …
"error":"server_error", "truncatedAfterOutput":true, "isApiErrorMessage":true, "streamCutCause":"stale_connection"}`. The
text is the same for the cut causes `stale_connection`, `network_down`, `stream_truncated` and a `stream_suspended` that was
not a sleep; 2.1.282 / 2.1.291 wrote it without `streamCutCause`, and `truncatedAfterOutput` is absent when the cut reply held a
tool call.

**Every cut-off response, not only that one (2026-11-10).** The user, two days later: "● API Error: The response stopped
arriving. The response above may be incomplete." — session `0c947da9` ("ai searchcancel and copy prompt", production window 0,
tab 648) "is now stuck and did not self heal": the first version matched `Connection lost mid-response` only, and the scanner's
`[recon-error]` at 19:46:28 was ignored without a log line. Its tail: a tool result, a THINKING-ONLY half-response, then the
stream watchdog's row (`streamCutCause:"watchdog"`, `truncatedAfterOutput:true`) after 5.5 minutes of silence. The same code
path writes one row per way the stream died, each leaves the claude waiting at the error the same way, and the same restart
heals each, so the match is now the whole family (`IsCutOffResponseError`; the feature, its setting key
`autoRestartOnConnectionLost` — public since v0.8.2-prerelease — and this section keep the first error's name). The texts, all
read from 2.1.310's bundle:

| After output began ("… The response above may be incomplete.") | Before any output ("… Try again.") |
|---|---|
| Connection lost mid-response · The response stopped arriving (the watchdog) · Server error mid-response · Part of the response never arrived · The response stream was malformed · Your computer went to sleep mid-response | Connection lost before a response was produced · The response stalled before a response was produced · Part of the response never arrived and no response was produced · The response stream was malformed and no response was produced · Your computer went to sleep before a response was produced |

The match is a case-insensitive search for `The response above may be incomplete` — the very sentence Claude Code's print mode
tells a partial result by (`result.endsWith("The response above may be incomplete.")`) — or `mid-response` (the three
mid-response texts, should the sentence ever go), `before a response was produced` or `no response was produced`. Only API-error
rows are ever asked, so Claude Code's unrelated "may be incomplete" messages (a download, IDE detection) cannot meet it. A cut
before any output has no half-reply to take back: the take-back lands on the tool result or the prompt with nothing to step
over, and the resume sends the turn again — the claude waited at that error all the same.

**Temporary API failures too (2026-11-10).** The user, the same day: "Search claude code for other variants of errors we
should recover from, also consider accepting part of the message and not exact message". What Claude Code 2.1.310 does
(read from its bundle):

- **It retries a failed request by itself first** and writes an error row only when it gives up: 10 retries by default,
  `CLAUDE_CODE_MAX_RETRIES` clamped to 15 (so Agentmaster's shipped `50000` means 15), a 529 three times; delays of seconds
  growing to half a minute, so the row lands after minutes. A Retry-After longer than a minute is not waited for. The
  unattended mode `CLAUDE_CODE_RETRY_WATCHDOG=1` (Claude Code's own remote sessions) retries for up to 6 hours instead; it is
  undocumented, and Agentmaster does not set it.
- **Its own `/goal` feature retries the same errors itself** — its turn classifier (`wm`): overloaded, `server_error`, a row
  marked `apiErrorIsTransient`, an unclassified error, an unreadable tool call → "retry" after 1, 5 and 15 minutes (+0–20 %),
  three times, then "Goal paused after 3 automatic retries"; rate and usage limits, a rejected request → "pause"; sign-in,
  billing, verification, a missing model, a context limit → "stop".
- **A session left on such a row waits forever**, like a cut-off one, and the same "Restart uninterrupted" continues it (the
  take-back lands on the prompt or the tool result; nothing was produced).

So the automatic restart heals two KINDS of API error (`ClassifyAutoRestartError` → `AutoRestartErrorKind`) — three since
2026-11-26: a failed sign-in is the third (*A failed sign-in*, below):

| Kind | What Claude Code writes (2.1.310's templates and real rows on this PC) | When |
|---|---|---|
| **CutOff** | the stream cuts above (`IsCutOffResponseError`) | at once |
| **SignIn** (2026-11-26) | "Not logged in · Please run /login", "Please run /login · API Error: 401 …" / "… 403 …", "Login expired", "OAuth token revoked", "… another Claude Code process is refreshing it …" (`kSignInFailurePhrases`) | once the shared Claude login changed, paced 30 s … 30 min |
| **Transient** | "… This is a server-side issue, usually temporary — try again in a moment." (every 5xx: "500 Internal server error", "529 Overloaded", "502 Bad Gateway") · "Repeated 529 Overloaded errors. The API is at capacity — this is usually temporary." · "Internal server error" / `{"type":"api_error","message":"Internal server error"}` (older) · "Overloaded" · "Server is temporarily limiting requests (not your usage limit) · Rate limited" · "Request rejected (429) · this may be a temporary capacity issue." · "Connection error." · "Connection dropped (ECONNRESET)" · "Connection lost" / "… while your computer was asleep" · "Connection closed before the response finished" · "Connection refused — a firewall or proxy may be blocking it" · "Connection to the API was lost (EPIPE). This is usually temporary" · "Unable to connect to API (ECONNREFUSED)" · "Can't reach the API server" · "No internet route" · "The socket connection was closed unexpectedly" (older) · "Request timed out" · "No response from API (waited 5m) …" · "Stream idle timeout - no chunks received" (2.1.220–2.1.291) · "The model returned an empty response (retry also failed)." · "The model's tool call could not be parsed (retry also failed)." | after a back-off |

**The match is by PHRASES, never the exact message:** case-insensitive ASCII words anywhere in the text
(`kTransientFailurePhrases`: "server-side issue", "usually temporary", "overloaded", "internal server error", "connection
error", "connection dropped", "request timed out", "no response from api", …), so another prefix, a JSON body around them, a
status in front or a changed tail still match. **The HTTP status counts too:** the row's `apiErrorStatus`
(`SessionInfo::errorStatus`), else the three digits right after "API Error: " in the text (`HttpStatusInErrorText`): 408 and
every 5xx are temporary whatever the words (`IsTransientHttpStatus`); a bare 429 is not (a usage limit is a 429 too).

**Never restarted, checked FIRST** — anything that needs the user, even when its text also carries a "temporary" phrase
("Unable to connect to API: SSL certificate verification failed") or a sign-in phrase ("Your organization has disabled API key
authentication · Run /login to sign in …"):

- the words of `kAutoRestartNeverPhrases`: a usage or session limit ("hit your"), "extra usage", "usage credits", "spend
  limit", "credit balance", billing, "api key", "verification", "/model" ("Opus is experiencing high load, please use /model to
  switch to Sonnet" — a model choice is the user's), "safeguards" (a refusal), "content filtering", "prompt is too long",
  "context window", "output token maximum", "autocompact", "certificate", "ssl error";
- (2026-11-26) the sign-in words of every OTHER error, `kAutoRestartSignInNeverPhrases` — "/login", "log in", "sign in",
  "authentication", OAuth, "credentials" (a cloud provider's credentials, an organization's sign-in rule, an apiKeyHelper) —
  checked right AFTER the failed sign-ins (`kSignInFailurePhrases`, which name /login themselves); they sat in
  `kAutoRestartNeverPhrases` until then;
- a 4xx status but 408 and 429 (`IsUserActionHttpStatus`: a bad request, a missing model, a prompt too large — the same
  request would be refused again), except on a failed sign-in (a 401 / 403 of its own);
- every wording no list knows. The lists only ever ADD a restart for words they know.

The rule order is `ClassifyAutoRestartError`'s: never-phrases → None; a failed sign-in → SignIn; the other sign-in words and a
user-action status → None; a cut-off response → CutOff; a temporary phrase or status → Transient; anything else → None.

**Keep healing until it works (2026-11-25; in v0.10.0 and production 0.8.0.24).** Production session `bd8f5806` ("AsmSdk comfort", KvNode) stopped on
`API Error: Overloaded` (`apiErrorStatus` 529, `error:"unknown"`) at 06:54:04. Claude Code 2.1.322 gave up after 3 tries in 13 s:
it obeys the API's `x-should-retry: false` (its SDK's `shouldRetry`), which the API sets on Overloaded while it sheds load, so
even `CLAUDE_CODE_RETRY_WATCHDOG=1` — set in the user's own `~/.claude/settings.json` — did not keep it retrying in place (2.1.322's
changelog: "Fixed Claude Code retrying requests the API marked not to retry … in unattended retry mode … indefinitely"). The
1-minute restart (06:55:08) met Overloaded again 36 s later, the held Error toast was shown, and the 5-minute one (07:00:11)
healed it — while nothing on screen said a restart was coming: the user opened the tab at 06:59:32, saw only the error, and
reported "This session got stuck at this error but did not self recover". Session `3c9c2455` ("asmfoundation wasm") hit the same
error 31 s later and was never restarted: an unsent draft (`TODO: release`) held it with no end. The user asked for a design
"that will self heal from this error by restarting" and picked, in an AskUserHtmlQuestion of that day:

| Question | The user's pick |
|---|---|
| How long to keep restarting | "Doubling, for 6 h" — "Like you said but every 10 min is the max we wait between tries and also 10% jitter to not overload machine if many tabs are" |
| Where a waiting restart shows | "Tab badge countdown", "Telegram card", "Toast only at give-up" — "BUT only one toast of the same error type can be created in 5m (others are no-op if was within recent 5m)" (not chosen: the side-panel and board card line, the tab dot's orbit) |
| An unsent draft | "Carry the draft" — "Always, safely" |
| Many sessions, one outage | "Heal wakes the rest" |

**The schedule — one SERIES per stretch of trouble** (`ConnectionLostRestart.h`, `AutoRestartBackoffMs`): 30 s, 1, 2, 4 and
8 minutes, then 10 minutes for every later restart (`kAutoRestartStepsMs`; the last step is the cap, `kAutoRestartMaxWaitMs`).
Each wait is SHORTENED by the session's own share for that step, 0–10 % (`AutoRestartJitterPercent`: an FNV-1a hash of the id
and the step, never a random draw — the gate is pure and re-judged every tick), so 10 minutes stays the longest wait and a
fleet's restarts spread over up to a minute at the cap. A cut-off response's FIRST restart of a series still runs at once; every
later one, of either kind, waits its step. The wait runs from the Error episode's start (`SessionInfo::stateChangedAtUnixMs`).
- **The series** (`AutoRestartSeriesFor`, the ledger's `NoteRestart`): a new Error episode CONTINUES the series of the
  session's newest automatic restart when it began less than 10 minutes after it (`kAutoRestartSeriesGapMs`: a continuation
  that met the outage again 36 s later continues it; a session that worked longer than the longest step has recovered, and
  its next error starts a new series at 30 s). The step is the restarts the series already made.
- **The ceiling:** no restart starts later than 6 hours after the series' first error (`kAutoRestartSeriesMs` — the ceiling of
  Claude Code's own unattended retry mode). Then the registry gate GIVES UP (`ConnectionLostRestartGate::GiveUp`), and the
  session waits in Error for the user with one toast. This replaces the budgets of 2026-11-08 (3 in 30 minutes for a cut-off
  response) and 2026-11-10 (3 in 60 minutes, after 1, 5, 15 minutes, for a temporary failure); "never twice for one error row"
  stays.
- **A heal wakes the rest** (`ConnectionLostRestartLedger::NoteHeal`, `FleetHealUnixMs`, `ClaimWakeSlot`): when a session the
  automatic restart restarted gets a REAL reply back — a transcript assistant row with usage, newer than its restart
  (`SessionInfo::lastRealReplyUnixMs`, the scanner's quiet mirror; never the synthetic error row) — every other session waiting
  on an API error the restart heals, whose Error episode began before that reply, restarts at its slot of the app's wake queue
  instead of at its own step: one by one, 10 s apart (`kAutoRestartWakeGapMs`), in the order the gates claim slots. A woken
  restart is a step of its series. Simulated over 61 outage lengths (20 sessions, a 2-hour outage): 235 restarts as with own
  steps only, and every session back +3:50 after the API answers on average (+4:42 at worst) instead of +16:46 (+18:24); one
  probe per step would have cost 31 restarts but +13:25 (+21:13) — the design pages of that day.
- **The draft is carried, always** (`_CaptureDraftForAutoRestart`): an unsent draft no longer holds the restart. Right before
  the restart the box is read LIVE (`_ReadInputBoxProbeForSession`, 1,000 rows: a readable empty box carries nothing; an
  unreadable one, no box drawn or a menu over it falls back to the draft the last scan recorded); after the swap the draft goes
  back on the record (the restart seam's one eager clear undone) and into the session store, and the type-back types it into
  the new box once the continued turn has come to rest (`_ArmDraftRestore`'s **AutoRestart lane**, `DraftFillOrigin::AutoRestart`:
  its pasted text from the paste journal, a LIVE resolve like a fork's; ONE fill, Resume's recipe, never sent, read back to
  check; a placeholder it cannot resolve is never re-typed as a label). Regardless of `restoreDraftOnResume` (the user's
  "Always"). The lane exists because the Resume lane's hands-off latch (`RestoredDraftSessionTakenOver`: a turn in flight, or
  transcript activity after the arm) reads the continuation the restart itself starts as "someone drives the session" and would
  drop the draft for good. Instead it WAITS: while the restart's outcome is watched (until the new claude draws, the pane still
  shows the OLD screen with the old box and its draft, which a read would take for the user's own text), while the session
  works (Running, an approval dialog), and while a delivery or a draft swap owns the box; its settle (1.5 s) and its 10-minute
  cap count only the time at rest. A turn that ran over the fill marks it (`PendingDraftRestore::ranAfterInject`): an empty box
  at rest then means the text was sent or cleared, and it is never typed again. While the entry is armed the scan holds the
  memory (the 3 dots stay), and the restart gate holds the series' next restart ("a draft fill … owns the input box"): a
  continuation that dies again gets the draft typed back into its box at the error first, and the next capture reads it there.
  **Safely:** a box whose live text differs from the last scan's draft means the user is typing right now
  (`_AutoRestartBoxChanging`, both through `NormalizePromptTextForCompare`): the gate HOLDS ("you are typing in its input box")
  until it settles, at most 30 s an episode (`kAutoRestartTypingHoldMaxMs`, so a box the scan reads differently from the probe
  can never hold it forever).
- **The plan is published on the record** (`_PublishAutoRestartPlan`; transient `SessionInfo::autoRestartDueUnixMs`,
  `autoRestartTry`, `autoRestartSeriesEndUnixMs`, `autoRestartHold`): written through the notifying Update only when it changes
  (once per step, never per tick), cleared when no restart waits. The tab badge's restart row (TAB_OVERLAY.md) and the Telegram
  card (MESSAGING.md §21.62) render it.
- **Restart now and Stop** (`_AutoRestartNow` / `_AutoRestartStop`; the badge's ⟳ / ✕, Telegram's 🔁 / ✋ through
  `kAutoRestartNowAction` / `kAutoRestartStopAction`): Restart now skips the rest of the wait once
  (`ConnectionLostRestartFacts::restartNow`; a hold still holds, the transcript gate still reads); Stop declines this Error
  episode (`userStopped`: "you stopped the automatic restart of this error"), forgets the series (`EndSeries`) and shows no
  toast; a later error, after the user's own action, starts a new series.
- **Toasts** (the user's "toast only at give-up"): no Error toast while a restart is planned — the Running → Error toast is held
  in every phase that will still restart (Judging, Waiting, Held, Restarted) and DROPPED when the restart heals or the series'
  next try follows; the one toast comes when the automatic restart gives up (`_AutoRestartGiveUp`: the 6 hours, a transcript-
  gate refusal, a refused restart, a lost read): "Stopped restarting by itself after N tries: Overloaded (529). It waits for
  you." (`AutoRestartGiveUpToastText`). A decline (the switch off, an adopted tab, …) shows the held toast as before; the user's
  own Stop shows none. **The throttle** (the user's "only one toast of the same error type can be created in 5m"): every Error
  toast — a give-up, a released one, a plain Running → Error — passes the app-wide `ErrorToastThrottle` by error type
  (`ErrorToastTypeKey`: "http 529" for the row's or the text's status, else the first line lowered with its digits folded);
  another of the same type within 5 minutes (`kErrorToastThrottleMs`) is a no-op (`[notify-throttle]`).
- **The runner give-back** follows the series (`ShouldGiveRunnerBackAfterSeries`): the stop-on-error pause is recorded at the
  series' first error, but a series often heals on a later episode (`bd8f5806` healed on its second restart), so a pause of any
  episode of the healed series comes back. Until 2026-11-25 only the healed episode's own pause did, so a runner paused by the
  first error stayed paused after a heal on the second restart. Since 2026-12-25 this is a belt: the scheduler gives the mode
  back as soon as the session is out of Error, whoever healed it (DELIVERY.md §22).
- **Why a restart, not Claude Code's own retries:** its in-place retry cannot heal this error (the API says not to retry, and
  2.1.322 obeys — even in its unattended mode), and its fallback model (`--fallback-model`) would change the session's model. A
  later, fresh request is what heals: the restart's continuation is exactly that.

**A failed sign-in (2026-11-26; in v0.10.0 and production 0.8.0.24).** The user: "13d69ce6-bae2-450c-8b8e-1ca3a3111723 this session has reached an
error state we don't support with auto recover system, "Not logged in · Please run /login" … we should also try to auto recover
from this but with 30m delay top cap and same scale like now". Production session `a2dad9de` ("cloud container requirements";
`13d69ce6` is the user's fork of it) stopped mid-turn at 18:49:26.275 on `{"text":"Not logged in · Please run /login",
"error":"authentication_failed","isApiErrorMessage":true,"failedResponseHadNoToolCall":true}` (no `apiErrorStatus`); the
shared login file `~/.claude/.credentials.json` was rewritten 146 ms LATER (18:49:26.42); the registry stamped the Error at
18:49:28.9; the user's own "Restart uninterrupted" at 18:50:21 healed it at once (`[api-error-rewind] … rewound past "Not logged
in · Please run /login" (authentication_failed …)`). Every text naming /login was a never-phrase, so the gate ignored it
without a line. This PC's transcripts hold the family's other shapes too: "Not logged in · Please run /login" ×7 in 3 sessions
within 3 minutes (2026-07-22, 2.1.217), "Please run /login · API Error: 401 Invalid authentication credentials" ×2 (2026-06-20,
2.1.183, `apiErrorStatus` 401) and "Please run /login · API Error: 403 Unable to verify organization membership." (2026-08-24,
2.1.225, 403), all `authentication_failed`.

- **How Claude Code keeps its login** (2.1.322's bundle): on Windows the OAuth tokens live in `<CLAUDE_CONFIG_DIR | ~/.claude>\
  .credentials.json`, shared by every claude.exe of the user, and a claude tracks the file by its MODIFICATION TIME — before
  each request it compares the time with the one it last loaded and reloads the login when it moved (`if (mtime !==
  lastCredentialsMtimeMs) { … reload }`). A /login in any tab, or one claude refreshing the token, rewrites the file for all of
  them; a claude whose request raced such a rewrite (a torn read, a token rotated under it) shows "Not logged in" while the
  file already holds a good login, and a fresh claude reads it. Its changelog: "Fixed jobs exiting with `Not logged in` when
  another terminal or host signs in again to the same account and organization on the same home". The texts (its error
  mapper): `Not logged in · Please run /login` (a 401 or a request sent without credentials), `Please run /login · API Error:
  <status> <message>` (another first-party 401 / 403), `OAuth token revoked · Please run /login`, `Login expired · Please run
  /login`, `Login reached its time limit · Please run /login`, `Authentication required · Sign in again to continue` (cloud
  sessions), `Could not refresh your login because another Claude Code process is refreshing it (or exited mid-refresh) · Try
  again in a minute; …` (`server_error`), and the print-mode twins (`Failed to authenticate: OAuth token revoked …`, `… OAuth
  session expired and could not be refreshed`, `Failed to refresh OAuth token: another Claude Code process is refreshing it …`).
- **The user's picks** (an AskUserHtmlQuestion of that day): the whole **/login family**; **"a sign-in wakes them"**; **"6 hours,
  as now"** — and a note: "Can we instead of restart, detect how claude code keeps track of login and just monitor for state
  change, no reading anything important. This will be better that continous restarts".
- **The kind** (`AutoRestartErrorKind::SignIn`, `kSignInFailurePhrases`): "not logged in", "please run /login", "login
  expired", "sign in again to continue", "login reached its time limit", "oauth token has expired", "oauth token revoked", "oauth
  token has been revoked", "oauth access token has been revoked", "oauth session expired", "another claude code process is
  refreshing it", "invalid authentication credentials" — deliberately NARROW: a text where a sign-in is only part of another
  remedy (an API key, an organization's setting, a cloud provider's credentials) stays the user's. Checked after the never-
  phrases (a sign-in text that also names a limit or billing stays the user's) and before the 4xx rule (these rows are 401 /
  403).
- **The login decides** (`JudgeSignInLoginChange`, the user's note): the window reads the login file's write time — metadata
  only (`ClaudeLoginFileWrittenUnixMs`, `GetFileAttributesExW`; the file is never opened, no token is read) — and a restart is
  tried only when the login CHANGED since the failing claude loaded it: written within a minute before the Error episode began
  or any time after it (`kSignInRaceWindowMs`: the token race — the scanner stamps the episode seconds after the row; a2dad9de's
  write came 146 ms after its row), or after the series' newest automatic restart (the restarted claude loaded the login at its
  start, so only a later write is new to it). While it has not, the gate HOLDS — "for a sign-in — run /login in any tab (the
  Claude login has not changed since it failed)" (`kSignInHoldReason`), shown on the badge and the Telegram card with no
  countdown, the toast still held: a login that stays broken costs NO restarts.
- **A sign-in wakes them** (the user's pick): a write more than 15 s after the episode began (`SignInLoginWakes`,
  `kSignInWakeSettleMs`: the user's /login in any tab, another Claude Code's refresh) gives the session its slot of the app's
  wake queue (`ClaimWakeSlot`, 10 s apart) INSTEAD of its step, even a step already passed — so a fleet held for a sign-in
  restarts one by one, never every claude.exe in one tick. The slot is keyed by the EPISODE, so the further writes of a refresh
  storm keep it; the restart spends it; the next episode, begun after that write, is never woken by it again. ⚠ The settle: a
  write within seconds of the error may be the FAILING claude's own save of a refreshed token (a2dad9de's came 146 ms after its
  row); it counts as a change, so the pace restarts it, but a wake on it would restart a session whose login keeps failing that
  way as fast as the wake queue allows, for six hours.
- **The user's scale paces it** (`kAutoRestartSignInStepsMs`): 30 s, 1, 2, 4, 8, 16, then 30 minutes (each up to 10 % shorter
  per session, `kAutoRestartSignInMaxWaitMs` the cap) is the LEAST wait between two tries of a login that keeps changing without
  healing (a refresh refused again) — and the whole schedule when the login cannot be watched (no file: signed out, or a
  login kept elsewhere), as the user first asked. Its first try waits its 30 s too (only a cut-off response's first restart
  runs at once). The series' gap stays 10 minutes (it is measured from a restart to the next error, which a restarted claude
  whose login still fails writes within seconds).
- **6 hours, as now:** past them the gate gives up ("the automatic restart has watched the Claude login for 6 hours and the
  sign-in still fails") with the one give-up toast; a sign-in after that does not restart it.
- **Restart now** (the badge's ⟳, Telegram's 🔁) skips the wait for a sign-in as well as the step: the user asked for a restart.
- **Limits:** the file is found through Agentmaster's own environment (`ClaudeCredentialsFilePath`: `CLAUDE_CONFIG_DIR`, else
  `%USERPROFILE%\.claude`), like the transcripts (`ClaudeProjectsDir`): a session whose per-folder env or preset points
  `CLAUDE_CONFIG_DIR` elsewhere keeps its login there, unwatched (its file may also not exist → the pace alone). A Claude Code
  that keeps its login in another store (2.1.322 probes a versioned store when one is configured) reads as unwatched too.

**Background work at the error — continue in place (2026-12-21, NOT BUILT).** The user, right after the healing series shipped:
"What if we have a shell running?" — a turn that dies on an API error this feature heals while a shell it started in the
background (`run_in_background`, a Monitor watch) or a background agent still runs. A restart ends that work with the claude.exe
that owns it.

- **What the code did** (read from Claude Code 2.1.322's bundle and this PC's data). Its heartbeat is `status = isLoading ||
  delegatedActive ? "busy" : "idle"`, then `"idle"` plus a running `local_bash` task reads `"shell"` (`delegatedActive`: a running
  `local_agent` / `remote_agent` / `in_process_teammate` / `local_workflow`) — after the turn died as before it. The scanner's
  quiet-tail synths stand down under either (`quietForMs = 0`), recon-error included, so such a session read **Running** over a
  dead turn: no Error, no plan, no toast, no 6-hour ceiling; the gate's own background-work hold was reachable only in a race. 18
  healable API errors on this PC came while a background shell had been started; 10 provably ran at the error, and in 7 of them
  the shell's own completion notice — Claude Code delivers it as a turn of its own, a fresh request — was answered, 0 to 35
  minutes later (`9ad57a4c`, 2026-11-27 19:57: cut off while a coverage run and a CI watch ran, no `[recon-error]`, no
  `[auto-restart]` line; 61 s later the notice's turn went on). A shell that never ends (a dev server, a watcher, `tail -f`) left
  the dead turn there with no sign.
- **The user's picks** (an AskUserHtmlQuestion of that day): **"Continue in place"** — never end the work: the same claude gets
  "Continue" through the session link, a fresh request on the series' own schedule — with a **judge**: "Spawn sonnet 5.5 to decide
  (judge) if the bash is expected to end in the next few minutes or is background and can just be restarted. sonnet 5.5 will be
  given transcript and the full bash it is judging. based on the judgment we decide if we should restart or not as we don't want
  to interrupt nothing."
- **The detection** (`SessionScanner.cpp`, `ApiErrorSettleQuietMs`): recon-error's 2-s settle reads the PARENT transcript's own
  quiet — not the subagent side-file fold, not the working-heartbeat override; only the compaction window still stands it down.
  An API-error row at the active leaf is positive proof the turn died (Claude Code writes it only once it gave up). Every other
  synth keeps the heartbeat's hold: a FINISHED turn with a shell running still reads Running.
- **The judge** (`BackgroundWorkJudge.{h,cpp}`, once per Error episode, on a thread of its own; `[auto-restart-judge]` lines):
  1. *Which work runs* (`ReadLiveBackgroundWork`): every background launch in the transcript (a tool result with
     `toolUseResult.backgroundTaskId`, an async agent's `agentId`, a Monitor's `taskId`) with no end — a task notification with
     a final status (completed / failed / killed / stopped) in a user line, a queue-operation or a `queued_command` attachment,
     Claude Code's resume-time "… didn't finish before the previous session ended", a `TaskStop` / `KillShell` call — launched
     after the running claude.exe started (its pid's creation time, 5 s slack: older work died with an earlier claude). The read
     widens 2 → 8 → 32 MiB while the heartbeat reads `shell` and no shell is named.
  2. *No model needed* (`PreJudgeBackgroundWork`): `busy` (an agent, teammate or workflow — always work) or a live agent ->
     MustNotInterrupt; a `shell` heartbeat with no shell named -> MustNotInterrupt; nothing live -> Restartable.
  3. *The shells*: one hidden `claude -p` — Sonnet 5.5 (`kBackgroundWorkJudgeModel`), effort low, AI titles' clean recipe, the
     system prompt in `<profile>\auto-restart-judge\system.txt` — reads the conversation's last 3 turns (Compact, 24K
     characters at most) and each shell's FULL command, how long it ran and the end of its output (40 lines, escapes stripped),
     and answers JSON per shell: `restartable` (runs until stopped, loses nothing when started again: a dev server, a watcher,
     a log tail), `ends-soon` or `long-job` (finite work — never restartable, however long it runs); doubt picks a finite verdict.
     Each verdict is cached per session and shell for the process (512 at most).
  4. *The verdict* (`CombineShellJudgments`): Restartable only when every live shell is judged restartable; a finite shell, a
     missing verdict, a failed call, a timeout (90 s; the window gives up waiting after 150 s) -> MustNotInterrupt.
- **The gate** (`DecideConnectionLostRestart`, after the typing and box holds, before the login watch and the back-off):
  background work with no verdict yet HOLDS ("judging its background work (would a restart interrupt it?)" — Restart now does not
  skip it); Restartable -> the restart, as for any session (the resumed claude's own "didn't finish" notice tells the model what
  stopped); MustNotInterrupt with a live session link -> method `ContinueInPlace` on every Wait and Go (the series' schedule, its
  6 hours, Restart now — "Continue now" — and the heal that wakes the rest are the restart's); MustNotInterrupt with no link
  (bundled mods off, a Claude Code older than 2.1.322, a link that refused this episode's continuation) -> a hold "for its
  background work to end …", never a restart: the work's own completion notice is then the retry, and a failure of that turn is a
  new episode with nothing left running.
- **The continuation** (`_ContinueInPlaceAfterApiError`): its transcript gate is `DecideContinueInPlaceFromPlan` (the same tail
  read; no take-back, so only: the error is still the turn's end, it is one this feature heals, the row was not tried yet). The
  session link's `submit` (the background-work wake's own command) sends "Continue" as agentmaster-link's prompt, with
  `ContinueInPlaceContext` as the system-reminder: the error, the try's number, that Claude Code was NOT restarted because the
  named work still runs, "continue where it stopped; a cut-off reply is picked up without repeating it". Nothing is ended,
  restarted or typed (the box and its draft are untouched). The try is noted in the ledger once the mod answered, at the send's
  own time; the outcome watch (the restart's rules) waits for that answer. A submit not taken (an old mod, a dropped prompt, a
  lost link, 30 s with no answer) marks the link down for the episode: the gate then holds for the work.
- **The words**: the badge's row "⟳ continues by itself in 0:27 · try 2 · …" / "⟳ continuing now", its button "⟳ Continue now",
  its tooltip; the Telegram card's "🔁 Continues by itself at 07:00 · …" and 🔁 Continue now (answer `continuing`, toast
  "Continuing it now, in place - its background work keeps running."); the give-up toast "Stopped continuing by itself after N
  tries: …" (`SessionInfo::autoRestartInPlace`, transient, published with the plan).
- **Logs**: `[auto-restart] <sid8> judging its background work before anything goes (claude's heartbeat: shell)…`,
  `[auto-restart-judge] <sid8> must not be interrupted: Bash "Run the dev server" (b1): restartable — a dev server; Bash "Run the
  tests" (b2): ends-soon — a test run (claude-sonnet-5-5, 6123 ms)`, `[auto-restart] <sid8> background work judged … — a restart
  would interrupt it: it continues in place …`, `waiting 30 s before the continuation in place: … — automatic try 1 of its series
  … — no restart: its background work keeps running (…)`, `[nav] auto-continue-begin` / `auto-continue-done`, `healed: the API
  answered the continuation (running) N s after the continuation in place`, `the continuation in place did not go (…): it waits
  for its background work to end instead`.
- **Limits**: the in-place continuation keeps a cut-off response's partial reply in the conversation (a running claude cannot be
  rewound — as when the user types "continue"); `$.prompt.submit` at an API-error rest is Claude Code's queued-prompt path (the
  same one the 7 completion-notice turns above took), not yet run on the bench. A session whose claude is not ours to drive
  (adopted) is still declined. Tests: `TestBackgroundWorkJudge` (`tests_bgjudge.cpp`), including the settle on a real scanner
  thread under `shell` and `busy`.

**What happens now.** The window that hosts the session's tab answers the restart question itself — "Restart uninterrupted",
`RestartTurnChoice::LetTurnContinue` (situation B of *Interrupted turns*: the take-back line once the old claude exited, plus
`CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` for the new claude) — so the turn simply goes on. No dialog, no tab selection, no
window brought forward. The pure rules are `AgentMaster/ConnectionLostRestart.h`; the glue is `TerminalPage.AgentTurns.cpp`
("the AUTOMATIC RESTART after a lost connection"). Four steps:

1. **The registry gate** (`DecideConnectionLostRestart`, no I/O) on every registry change of a session the window hosts —
   the tab-dot drain calls `_EvaluateConnectionLostRestart` BEFORE the dot and its toast — and on every liveness tick
   (`_SweepConnectionLostRestarts`):

   | Verdict | When | What happens |
   |---|---|---|
   | Ignore | not a live Claude session hosted here; not in an unacknowledged Error; an error the restart does not heal (`ClassifyAutoRestartError` → None: it needs the user, or its words are unknown); a DORMANT tab (its own start takes the error back: the restore and Deactivate seams do, and the shipped switch continues it) | nothing, nothing logged |
   | Decline | the switch is off (`autoRestartOnConnectionLost`); an ADOPTED session (its ConPTY is the user's shell: a restart would replay the shell); `resumeApiErrorTurns` off (a restart could not take the error back); a recorded stop intent (`SessionInfo::stopForkedTurn` — "Fork interrupted" / "Restart interrupted": "uninterrupted" is the answer the user did not give); the user's own Stop (2026-11-25: the badge's ✕, Telegram's ✋ — `userStopped`) | logged once per Error episode; the session waits for the user, as before (a toast a wait held shows now — none after the user's own Stop) |
   | GiveUp (2026-11-25) | the series has gone on for 6 hours since its first error (`seriesOver`) | `_AutoRestartGiveUp`: the track settles, the plan is cleared, the one give-up toast (throttled) |
   | Hold | the user TYPING in the box right now (2026-11-25: `draftTyping`, at most 30 s an episode — an unsent draft itself is carried, no longer a hold); the box owned by a delivery, the draft swap, a draft type-back or the fork stop watch; background work (claude's heartbeat `busy` / `shell`, or its subagent / tool-result side files written within 15 s) while the JUDGE's verdict on it is out (2026-12-21: "judging its background work (would a restart interrupt it?)"; *Background work at the error*, below), or work that must not be interrupted when no session link can continue it in place ("for its background work to end …"); then (2026-11-26) a failed sign-in whose Claude login has not changed since it failed (`JudgeSignInLoginChange` → Unchanged: "for a sign-in — run /login in any tab …", skipped by Restart now) | logged once per reason; restarted (or continued in place) once the reason passes; the plan shows the hold; the toast stays held |
   | Wait | the series' step (`ConnectionLostRestartFacts::backoffMs`: `AutoRestartBackoffMs` of the series' count — a failed sign-in's own pace —, or an earlier wake slot; a sign-in after a failed sign-in's episode began: its slot alone) has not passed since the Error episode began (`errorAgeMs`) — skipped once by Restart now (`restartNow`) | the track is `Waiting`, logged once with the time left and the try's number; the plan shows its due time; the liveness sweep re-judges it every tick and restarts it once the step passed; the Running → Error toast stays held |
   | Go | anything else | the transcript gate (the plan reads "restarting now") |

   The checks run in that order: a decline stays a decline whatever holds, a series past its 6 hours gives up whatever holds, a
   hold or a decline comes before the wait (the restart's own pacing), and a session out of Error is never logged.
   An Error EPISODE is identified by `SessionInfo::stateChangedAtUnixMs` (the registry's stamp of the Error entry), so the
   window reads the transcript at most once per episode.
2. **The transcript gate** (`DecideConnectionLostRestartFromPlan`), on one tail read off the UI thread
   (`_JudgeConnectionLostRestart`: `PlanApiErrorRewindForSession`, then back on the UI thread the registry gate AGAIN on a
   fresh record):

   | Verdict | When |
   |---|---|
   | `restart` | the planner says `Rewind`, the active error is one the restart heals (`ClassifyAutoRestartError` on the plan's text, with the registry's HTTP status only when the registry's text is that very row: `SameApiErrorText`), the take-back lands on a tool result or a prompt (`ApiErrorTakeBackContinues`), the error row is new, the kind's budget is left |
   | `nothing-to-take-back` | the active branch no longer ends in an API error (a retry, a rewind, a take-back already written) |
   | `not-taken-back` | the planner leaves the error alone: a refusal, an unknown shape, a torn last line |
   | `not-this-error` | the transcript's active error is one the restart does not heal |
   | `would-not-continue` | the take-back lands on a meta row or a compaction summary |
   | `already-restarted` | the previous automatic restart of this session was made for this very error row — it did not take it back (another tab's claude runs the conversation, the old claude outlived the 15 s wait), so a second one would fail alike |

   (`over-budget` — 3 restarts in 30 or 60 minutes — is gone since 2026-11-25: how many restarts a stretch of trouble gets is
   the series' 6 hours, the registry gate's GiveUp, judged on a fresh record right before this gate.) Every refusal but
   `nothing-to-take-back` (the session moved on by itself: no toast) is a give-up (`_AutoRestartGiveUp`, its one toast).

   The memory of restarts is one process-wide ledger (`SharedConnectionLostRestartLedger`, wall clock, in memory only): per
   session the last error row and its series (`AutoRestartHistory`: the newest restart's time, the series' first error and
   its count), noted BEFORE each restart runs (`NoteRestart`); for the app the newest heal and the wake queue.
3. **The restart** (`_RestartAfterConnectionLost`): the session's OWN pane — the one whose connection's `WT_SESSION` is the
   record's `tabToken`; without a match only a tab with a single terminal pane — then `_RestartManagedSession(pane,
   LetTurnContinue)`. ⚠ Never `_RestartClaudeSessionLocal`: it restarts the tab's ACTIVE pane and falls through to the upstream
   shell restart for an unmanaged one, so in a split tab whose focused pane is the user's shell it would restart that shell.
   The pane must also resolve to this session (`_ManagedSessionForConnection`), and a never-started control is refused (the
   `_restartPaneConnection` guard). While it runs, `_connectionLostRestartInFlight` makes `_PromptPresetLaunchError` record a
   preset's refusal instead of showing "This preset can't start", and only a NEW connection on the pane counts as restarted
   (`[restart-blocked]` and a refused preset return "handled" without a swap).
4. **The watch** (`_CheckConnectionLostRestartOutcome`, `DecideConnectionLostRestartOutcome`): after the restart the session
   passes through Idle (the restart's normalization), maybe Error again (the error stays the active leaf until the take-back
   line is written, and the scanner asserts it anew — expected, never a failure), Waiting (`[recon-error-release]`) and Running
   (the continuation). Since 2026-11-25 (`DecideConnectionLostRestartOutcome(live, state, turnEnded, ran, realReply, since)`):
   **Healed** = a REAL reply came back after the restart (`SessionInfo::lastRealReplyUnixMs`), or a turn ended after the
   restart out of Error (`SessionInfo::turnEndUnixMs` newer than the restart: only a real Stop or a terminal reply line stamps
   it, and the old claude's hooks are dropped once retired — a continuation answered faster than a scan, measured with the e2e
   mock in flows/06 INT-01); a heal wakes the rest. **Continuing** = Running / NeedsApproval with no reply yet (a request in
   flight, or Claude Code retrying in place — flows/05 STA-04 E6's "running the whole time"): watched on, no confirm window
   while it runs. **Not healed** = the continuation ran and the session is in Error again (`ranSinceRestart`: decided at
   once), a turn that ended in Error, or 2 minutes (`kConnectionLostRestartConfirmMs`) with nothing running; the window then
   opens the NEW episode's track at once (so the same drain's Running → Error toast is held by it) — the series' next step.
   **Ended** = it ran and came to rest out of Error with no reply (the user's Esc): the track goes, nothing failed, nobody is
   woken. Until 2026-11-25 Running alone counted as healed, so a continuation whose request met Overloaded again was "healed"
   and its next error read as a new stretch of trouble.

**The Error toast waits for the outcome.** The Running → Error completion toast of a session whose track will still restart —
judging, waiting for its step, held, or restarted (2026-11-25) — is HELD on the track (`_HoldToastForConnectionLostRestart`,
called by `_EvaluateAgentNotification` right before it would fire): dropped when the restart heals the session and when the
series' next try follows; replaced by the give-up toast when the automatic restart gives up; shown — with the session's state at
that moment, through `_FireAgentCompletionToast` and its cog switches, focused-tab skip, duplicate guard and the Error toast
throttle — only when the gate declines (not after the user's own Stop). So a long outage shows one toast, when the series gives
up, and an outage that stops a whole fleet one per 5 minutes (the throttle).

**The queue is given back.** The scheduler's stop-on-error backstop paused an Auto runner when the API error put the session
in Error. It records what it took and in which Error episode (`AutorunnerState::stopOnErrorPausedMode` /
`stopOnErrorPausedEpisodeMs`). Since 2026-12-25 the scheduler itself gives the mode back, on the change that takes the session out
of Error (the ERROR HOLD, DELIVERY.md §22), so what follows is a belt. A HEALED restart gives that mode back (`ShouldGiveRunnerBackAfterRestart`: the
same episode, the runner still Off, a real mode taken). `ClearInterruptHold` — called by every mode decision: the user's pick
on the badge, the Manager or Telegram, every other engine pause, an interrupt hold's resume — forgets the record, so the
give-back never undoes a choice made after the pause. An interrupt hold's Off is never recorded.

**The setting.** `AppSettings::autoRestartOnConnectionLost` (default ON; the cog's Sessions tab, under "Continue a turn that
ended in an API error"), read live from each window's settings copy. Off: the session waits at the error, as before.

**Logs** (hooks.log; the wording since 2026-11-25): `[auto-restart] <sid8> waiting 30 s before the restart: the wait before
the next automatic restart (the API failed again just now) — automatic restart 1 of its series (it keeps trying for 6 h after the
series' first error, at most 10 min apart) ("<title>" stopped on "API Error: Overloaded")`, then `no longer waiting (…)` (`— you
pressed Restart now`), `[auto-restart] <sid8> a temporary API failure: "<title>" stopped on "…" — reading its transcript to
restart it uninterrupted (try 1 of its series)` (`a cut-off response: …` for the other kind); `[notify-hold] <sid8> running ->
error (… no toast unless the automatic restart gives up)`; `[nav] auto-restart-begin <sid8> (a temporary API failure: error row
<uuid8>, taken back to the tool result <target8>; automatic restart 1 of its series; carrying an unsent draft of N chars)`, the
restart's own `[restart] claude <id> (resume)` and `[api-error-rewind] <sid8> restart: rewound past …`, `[auto-restart] <sid8>
carries the unsent draft across the restart (read from the live box, chars=N, journal=N paste(s))` and the type-back's
`[draft-restore] <sid8> armed: the unsent draft the automatic restart carried will be typed back once the continued turn comes to
rest (chars=N)` (later, once that turn rests: `remembered draft typed back into the input box (…) - NOT submitted, verifying`
and `draft RESTORED + VERIFIED in the input box (…)`, or `the box is empty after a turn ran over the carried draft (it was sent,
or cleared) - not typed again`), `[nav] auto-restart-done <sid8> (restarted in place, uninterrupted …)`; `[auto-restart] <sid8>
healed: the API answered the continuation (running) N s after the automatic restart; its held Error toast is dropped (held N s);
every other session waiting on an API error restarts now, 10 s apart; the Prompt Queue Runner is back to Full (…)` (and
autorunner.log's `[auto-restart] <sid> runner back to Full`); `NOT healed: … — the series' next try follows; its held Error toast
is dropped`; `let go: the continued turn came to rest (…) N s after the automatic restart, with no reply`; `[auto-restart] <sid8>
gives up: the automatic restarts have gone on for 6 hours and the API still fails — after N automatic restart(s) the session
waits at the error for you (…)` and `[notify] <sid8> the automatic restart gave up (http 529)`, or `[notify-throttle] <sid8> …
not shown: a toast of the same error type (http 529) showed within the last 5 min`; the buttons: `[auto-restart] <sid8> Restart
now: the user skips the rest of the wait`, `… Stop: the user takes this error over — no automatic restart, no toast`, `…
Telegram's Restart now -> restarting`, `[nav] auto-restart-now (tab badge) <sid8> -> held`. Refusals: `[auto-restart] <sid8> not
restarted: <why>`, `waiting before the restart: <why>`, `not restarted yet: <the wait> (N s left)`, `not restarted now: <why>`,
`not restarted (nothing-to-take-back): …`, `let go: the Error episode ended …`, and `[notify-release] <sid8> the held running ->
error toast is shown as <state> after N s: <why>` (a decline). A failed sign-in (2026-11-26): `[auto-restart] <sid8> waiting
before the restart: for a sign-in — run /login in any tab (the Claude login has not changed since it failed) ("<title>" stopped
on "Not logged in · Please run /login")`; `waiting 27 s before the restart: the wait before the next automatic restart (the
Claude login changed around the error) — automatic restart 1 of its series (it watches the Claude login for 6 h after the series'
first error and restarts when it changes, its tries paced up to 30 min apart) (…)`; `waiting 8 s before the restart: its turn
after a sign-in (the Claude login changed: the waiting sessions restart one by one, 10 s apart) — …`; `… (the Claude login file
cannot be watched: the sign-in pace alone)`; `[auto-restart] <sid8> a failed sign-in: "<title>" stopped on "…" — reading its
transcript to restart it uninterrupted (try N of its series)`; `gives up: the automatic restart has watched the Claude login for
6 hours and the sign-in still fails — …`.

**Tests.** `TestConnectionLostRestart` (`tests_rewind.cpp`): the cut-off family's match (every text above, an older wording,
"mid-response" without the sentence; HTTP errors, usage limits, refusals and unrelated "may be incomplete" messages not
matched); `TestAutoRestartClassifier`: every cut-off text a CutOff, 27 temporary failures from the bundle and this PC's rows a
Transient, 30 texts None — 27 errors that need the user (the certificate ones with "Unable to connect to API", "use /model",
"/login" with a 401 in the text, the usage limits, a 400 JSON body, a 429 "Rate limit exceeded", …), Agentmaster's own
cut-off-turn text, an unknown wording and an empty one — case and position free,
the status rules (a 5xx / 408 makes an unknown wording temporary, a bare 429 does not, a 4xx vetoes a temporary phrase, a 5xx
never delays a cut-off response), `HttpStatusInErrorText`, `SameApiErrorText`, the back-off ladder and its per-session share;
`0c947da9`'s watchdog shape and a cut before any output through the transcript gate; every Ignore / Decline / Hold / Wait / Go
case of the registry gate and their order (a draft or the switch off before the back-off, a cut-off response never waits); the
transcript gate on the 2.1.310 shape of `d42f0aea` (dummy text), on a 529 after Claude Code's retries (restarted onto the prompt,
its own 60-minute budget, never twice for one row), on an unknown wording with and without the row's 503, and on every refusal;
the outcome rule (the held start's Error, the fast continuation, a continuation that failed, the confirm window); the give-back
rule with `ClearInterruptHold`; the ledger's two windows to the millisecond (a note keeps what the hour still counts). `TestInterruptHold` (`tests_spawn_sched.cpp`): the scheduler's
record, a repeated observation, the user's pick forgetting it, the interrupt hold recording nothing. `tests_persistence.cpp`: the
setting's round trip and its absent-key default. Every new check was proven able to fail by two planted-defect runs (the budget,
a decline turned into a hold, the outcome rule, the record, the forgetting, the stop intent, the failed continuation). The real
transcript of `d42f0aea`, read by the compiled planner (a probe linked from the harness objects; nothing written): `Rewind`
onto the tool result `3df489fc` past a 2-row half-response, `restart`, then `already-restarted` for a second attempt. The app's
seams (the drain, the restart, the toast, the watch) are not run live yet: flows/06 INT-12 lists the checks.
**The 2026-11-25 checks** (the same suite, which those of the budgets and the 1/5/15 ladder gave way to): the schedule (30 s, 1,
2, 4, 8, 10 minutes; every wait its step at most 10 % shorter, never longer than 10 minutes; a share per session and step that
differs between sessions and between steps; a cut-off response's first restart at once, a later one paced); the series (an error
36 s after a restart continues it, one at 10 minutes starts a new one, its count and first error), the 6-hour ceiling to the
millisecond; the gate's new verdicts and their order (the user's Stop before the give-up and every hold, the give-up before a hold
and a wait, typing holds while a draft alone no longer does, Restart now skips only the wait); this morning's `bd8f5806` shape
through the transcript gate (`API Error: Overloaded` after a tool result, with and without the row's 529) and a 26th restart not
refused there; the outcome (Continuing while it runs without a reply, Healed on a reply even when a new error follows, NotHealed
at once when it ran and is in Error again, Ended for an Esc); the series' runner give-back; the ledger (the series continued and
started over, the user's Stop forgetting it, one heal per restart and never one older than it, the wake queue 10 s apart,
idempotent per heal, never in the past, a slot spent by the restart, a new heal's new slot); the toast throttle (the type by status,
digits folded, 5 minutes to the millisecond, a clock that went back, a full map forgetting only expired types) and the words (the
label, the countdown, the badge's two lines, the give-up toast). `TestTranscriptScan` (`tests_transcript.cpp`): a real reply's
own timestamp, never an error row's, a `<synthetic>` line's or a usage-less one's. `TestAutoRestartTelegram`
(`tests_messaging_card.cpp`): who has a plan, the card's line (a clock time that a second later reads the same, the hold escaped),
its place under the error, 🔁 Restart now · ✋ Stop in place of 🔄 Restart Session (with the picture button too), the verbs' data
within 64 bytes, the window actions' words, every answer's toast. Not run live yet: the badge's row and countdown, the carried
draft's type-back, the give-up and throttled toasts, the wake across windows, Telegram's buttons (flows/06 INT-12 phase 8).
**The 2026-11-26 checks** (a failed sign-in, the same suite): `TestAutoRestartClassifier` — 21 sign-in texts a SignIn (this PC's
rows of 2.1.183 / 2.1.217 / 2.1.225 / 2.1.322 and 2.1.322's bundle, interactive and print mode, any case), a 401 / 403 never
vetoing one, a never-phrase still winning in the same text, and 8 more texts None (an API key, an organization's sign-in rules,
a disabled or past-due subscription, AWS credentials, an apiKeyHelper, OAuth not allowed for an organization); the sign-in pace (30 s, 1, 2,
4, 8, 16, 30 minutes; every wait its step at most 10 % shorter, never past 30 minutes; its first five steps the other kinds'
own; no restart at once; 27–30 minutes past its last step), the cap per kind, the series' gap still 10 minutes, the schedule
words; `TestSignInLoginWatch` — a2dad9de's race (written 2.5 s before the episode's stamp) a change, the minute's window to the
millisecond, an hour-old login unchanged, a sign-in after the error a change, no file unwatched, after a restart only a later
write a change (one write never loops), the wake's 15-s settle to the millisecond (a write within it, or none, never wakes);
`TestSignInRegistryGate` — a2dad9de's first try waits its 30 s then goes, a write 3 s after the episode a change paced by its
step and never the wake, an unchanged
login holds for a sign-in hours after its step (naming /login), Restart now skips that hold, the other holds come first, the
6 hours give up in the sign-in's words, the switch declines and a dormant tab is ignored as for any kind, a sign-in's wake waits
for its slot and says so, a failed restart's unchanged login holds while a later write lets the next try go at its step, an
unwatched login walks the pace, a cut-off response ignores the login facts; the transcript gate on a2dad9de's row shape
(`authentication_failed`, no status, after a tool result: taken back onto the tool result, restarted, never twice) and on a 401
"Please run /login" row; the words (the badge tooltip of a temporary failure word for word the 2026-11-25 text, a sign-in's
naming the login watch, its pace and the draft; the label "Not logged in"; the hold line leading with /login). Not run live yet:
flows/06 INT-12 phase 9.

### Background work a restart stopped — the wake (2026-12-04, NOT BUILT)

**The request** (the user, 2026-12-04): "We have a new reason a session did not continue. sometimes a session will go idle
while a background shell is running and when agentmaster restarts or just that tab restarts or even forks, it will fail because
that shell no longer runs. '● Background shell command didn't finish before the previous session ended' is what i see, when a
session restarts (excluding forks) how do we recover from these".

**What Claude Code does** (2.1.322, read from its bundle). A turn can end while background work it started still runs — a
`run_in_background` Bash call (`toolUseResult.backgroundTaskId`), a Monitor watch (`toolUseResult.taskId`; Claude Code counts
it as a shell), a background Agent (`toolUseResult.agentId`, `isAsync`) — and the model waits for that work's completion
notice, which wakes it (`shouldQuery` true). A restart ends the work with the claude.exe that owns it: at its exit the stopped
claude enqueues a `killed` notice per task (`Background command "<description>" was stopped`, with `<output-file>`) that it
never delivers. The resumed claude's load (`j2t` → `gve`) finds every task with no completion record and, for shells (`Ri`),
workflows (`Mi`) and agents it cannot restart from disk (`Vn`; the disk-resumable ones it restarts itself, "was restarted after
the previous session ended"), queues a task notification whose summary is `ot(x)` = "`<x>` didn't finish before the previous
session ended" (one per task, or one aggregate past one shell / 20 agents, with an `__orphan_summary__:<kind>` scan marker), as
a `queue-operation` enqueue line in the transcript — with **`shouldQuery: false`**. Nothing wakes the model: once the session is
idle the notice is written transcript-only (a user line, `origin.kind` `task-notification`, `queueTranscriptOnly`) and waits for
the user's next message. A resume that CONTINUES a turn (CLAUDE_CODE_RESUME_INTERRUPTED_TURN) absorbs it instead.

**The evidence** (`orphan_scan.py` over every transcript on the PC, 2026-12-04): 56 such notices; in 20 of them the turn had
ENDED while the work ran (the user's case). On the 12-04 production swap, `abbe55db` (proxmox) had ended its turn with "The
background watcher will bring me back then to insert the table" over a Bash wait loop; after the swap it sat idle with the
notice. `e31c68f7` (AsmSdk, `gh run watch`) waited 6.5 h for the user's "Keep preparing", `a6fb831f` (OptunaSharp) 17.6 h for
"Kindly complete", `b6edbce7` (TraderLab) 27.8 h.

**The user's picks** (the design questions of 2026-12-04): wake it with a prompt (their note: "Resume"); only for work its LAST
turn waited on; the tab's Restart keeps today's "Restart interrupted / uninterrupted" question with its answers mapped; and for
the words, "consider system-reminder (see online if user can send one)".

**How a system-reminder gets in** (read from the mod API's types, then proved live): a mod's `$.prompt.submit({ text })` starts a
turn of its own once the session is idle, which the model reads as "The agentmaster-link plugin sent a message:\n<text>\n\nThis
is how Claude Code surfaces a prompt a plugin submits between turns — it starts this turn in the user's place." (never as the
user's words). A plugin's own `prompt.submit` hooks never see its own submission ("every hook but the calling one"; the test kit
showed the `context` never attached), but the CLASSIC `UserPromptSubmit` event fires for every prompt, a plugin's included, and
a mod's `classic.UserPromptSubmit` hook may answer `additionalContext`, which Claude Code hands the model as
`<system-reminder>\nUserPromptSubmit hook additional context: …\n</system-reminder>` and never shows the user. The live check
(the claude-code-debug bench: a real claude.exe 2.1.322 in a ConPTY, a scripted fake Messages API, a fake session link): the
mod answered `isSubmitted: true` in 81 ms; the next request carried exactly those two blocks; the screen showed "Resume" and never
the context.

**What Agentmaster does** (`BackgroundWorkWake.{h,cpp}` the reading, `TerminalPage.AgentBgWake.cpp` the watch, agentmaster-link
0.2.0's `submit` the send; `AppSettings::wakeAfterStoppedBackgroundWork`, default ON, the cog's SESSIONS tab):

1. **The arm.** Every start a window makes on a session's OWN conversation arms a watch (`_ArmBackgroundWorkWake`): the
   launch path's resume (`_LaunchClaudeSession` with a transcript: a reopened window's tab, a Sessions-page / AI-search resume,
   Telegram's reactivate — seam `resume`), `_RestartManagedSession`'s resume (Restart session, the automatic restart, the
   banner's Enter — seam `restart`) and `_DeactivateManagedTab`'s parked resume (seam `deactivate`). Never a fork or a re-fork
   (the notices would be the SOURCE's, whose claude may still run the work: the user's "excluding forks"), an attach, or a fresh
   conversation; never a restart answered "Restart interrupted" (`StopContinuedTurn`) or a session with a recorded stop intent
   (`stopForkedTurn`) — "Restart uninterrupted" (`LetTurnContinue`), the first question's "uninterrupted", and every restart
   nobody asked about arm. A dormant tab's watch waits APART (`_bgWakeDormant`: a reopened window arms one per Claude tab, ~700
   in production's fleet, and the liveness tick never walks them) until its control starts the connection
   (`_BgWakeNoteStarted`, from `_TrackSessionStartedOn`), which starts its clocks and hands it to the sweep; a Restart's starts
   at the arm. A second arm of a session replaces the first wherever it waits; a read still in flight for the first is dropped
   by its generation (a send that went out still gets its log line).
2. **The read** (the liveness tick, `_SweepBackgroundWorkWakes`; one atomic load per tick while no watch has started — no UI
   hop). A started watch reads the transcript on a worker, only when the file grew: its last 256 KiB plus everything the file
   grew since the watch's first read — so what the new claude writes after its notice (a continued turn's lines run to
   megabytes) never pushes the notice out of reach —, then 2 / 8 / 32 MiB until the last turn's first prompt is in the window.
   `PlanBackgroundWake`: (1) the first stopped-work notice enqueued at or after the start
   (less 5 s) marks the new claude — none: wait, up to 3 minutes after the start (a resume that stopped nothing ends here, with
   no log line); (2) after it, an assistant line, a queue `remove` or a `queued_command` attachment of the notice means a turn
   ran, a real prompt means the user took over (also one stamped after the notice but written ABOVE it: Claude Code's writes
   reach the file out of order now and then — 12-01's `d200c5ad`); (3) before it, the last conversation line says how the last
   turn ended: the user's Esc keeps it stopped, a tool call or result in flight, a shutdown cut, an API error or an unanswered
   prompt is another feature's (Claude Code's continuation, the cut-off reader, the automatic restart); (4) the last real prompt
   starts the last turn — task notifications (the model's own work waking it), meta lines (Claude Code's "Continue from where
   you left off."), command echoes and the compact summary do not; a previous wake (a plugin prompt) does; (5) the notices'
   tasks launched after it (a tool result carrying the id, or the notice's `<tool-use-id>`) are the wake's — none: older work,
   left for the user's next message.
3. **The send.** With a Wake verdict the watch waits (15 minutes at most) for the session to REST — Idle or Waiting-for-you for
   3 s, no delivery holding its box, its session link live (Running or Needs approval re-reads: a typed prompt ends the watch) —
   then a worker reads once more and, still Wake, sends the link command `submit` `{text: "Resume", context: [...]}`
   (`BackgroundWakeContext`: what restarted it, each stopped task with its tool, description, id and output file — from its
   launch's result or the stopped claude's own exit notice —, and "check what each one got done, start again in the background
   whatever your work still waits on, carry on; if none of it is needed, say so briefly and stop"). The mod submits "Resume" and
   attaches the context (above).
4. **The log** (`[bg-wake]` in hooks.log): "the restart stopped background work its last turn waited on (Bash "Wait …"
   (beohybq90)) [resume]: "Resume" goes once the session rests", then "woke it: "Resume" sent through its session link … (N ms)",
   or "not woken (<verdict>): <why> (stopped: <ids>)", "not woken: the session link no-link (its claude runs without the
   agentmaster-link mod …)", "… is older than 0.2.0 and knows no submit", "… did not rest … within 15 min".

**Not covered**: a dormant tab of a reopened window whose session was NOT busy at the restart (state Waiting / Idle) is woken
only when the user enters it (the restore wake starts only busy tabs: PERSISTENCE.md §14) — a session idle-waiting on background
work normally reads Running (`recon-subagent`), so it is woken. Work the last turn started and left running that is not a wait
— a docs server, an emulator — wakes the session too: a launch does not say whether the turn waits on it, so the context leaves
the call to the model ("start again whatever your work still waits on … if none of it is needed, say so briefly and stop"). A
claude without the agentmaster-link mod (bundled mods off, Claude Code older than 2.1.322) is never woken (logged). The
Telegram mirror shows the wake's turn like any prompt ("Resume").
The restart question's text stays "Restart a session in the middle of a turn?" for a session that is Running only because of
background work (the user's pick).

**Tests**: `TestBackgroundWorkWake` (tests_bgwake.cpp, 58 checks: the notices, the user's 12-04 case end to end, every rule
that keeps a session asleep, the kinds, the windows and the file reads, the context, the command, the mod's answers); the mod's
own kit (`claude plugin test`, 16 tests: the submit's context through `classic.UserPromptSubmit`, a refusal, a submit without
text; the negative control on 0.1.0 fails exactly those). Live: flows/06 INT-13 (not run yet).

**The real resumes** (2026-12-04: `BackgroundWorkWake.cpp` compiled as is into a probe, run over every resume on this PC that
wrote such a notice, each transcript cut where it stood a minute after its resume): 59 resumes. 14 woken, each a turn that had
ended waiting on its own work — `gh run watch` and "wait until … finishes" loops (`abbe55db`, `e31c68f7`, `a6fb831f`,
`5bdc4ebd`, `12e53a2b`), Monitor watches of e2e, install and benchmark runs (up to 8 in one turn), a background agent, and twice
work that was no wait (a docs server, an emulator: above). Not woken: 30 where a turn ran by itself (a continued turn absorbed
the notice), 6 where a prompt came first, 4 the user had interrupted, 4 whose work predated the last turn, 1 cut mid-step;
none left waiting. Before the reach-back of the read (step 2), 15 of them stayed waiting: what the new claude wrote after the
notice had pushed it out of the 256-KiB window.

### Transcript watcher — the scanner's change feed (ReadDirectoryChangesW)

**The 2026-09-25 finding: the scanner thread used ~35% of a core.** On the release instance (~60 live
sessions, 203 project folders, 1,348 registry records) it burned 10,535 s of CPU in 12.8 h. A 19.5 s
stack walk (`tools/livesample.exe walk`, 300 samples, 6.89 s of CPU = 35.3% of a core) put:

| Share of samples | Where |
| --- | --- |
| 28.3% | `ResolveClaudeTranscriptPath` |
| 6.0% | `SubagentActivityUnixMs` |
| 3.0% | `_readDelta` |
| ~60% | waiting between passes |

Every pass (300 ms while anything runs) did this for every live session:

- stat the transcript;
- enumerate the session's `subagents/` + `tool-results/` side folders;
- for a session with **no transcript yet** (launched, never prompted), probe **every** project
  folder for `<id>.jsonl`.

Each pass also deep-copied the whole registry (`Snapshot()`), archived records included.

**The watcher** (`TranscriptWatcher.{h,cpp}`) is ONE `ReadDirectoryChangesW` watch on the PARENT
folder, `<claude config>\projects`, with `bWatchSubtree = TRUE`. That single handle covers every
project folder, transcript and side file below it. Filter: file name + dir name + size +
last-write. Overlapped I/O into a 256 KiB buffer (64 KiB on a network share). From the records it
keeps three things:

- **an index** `sessionId → transcript path`: one full enumeration at start, then incremental.
  - ADDED / RENAMED_NEW index a file; REMOVED / RENAMED_OLD drop it.
  - A MODIFIED for a file the index never saw indexes it (a missed ADDED is recovered, not dropped).
  - A project folder's REMOVED / RENAMED_OLD drops everything in it, since the system reports only
    the folder, never its children.
  - A folder ADDED or renamed IN is enumerated.
  - When one id exists in two folders, the pick is the case-insensitively smallest path, the order
    the legacy NTFS walk met its first match in.

  The classification (`ClassifyProjectsRelativePath`) mirrors `ResolveClaudeTranscriptPath`'s rule:
  any `<proj>\<name>.jsonl` direct child is a transcript named by its stem, and
  `<proj>\<id>\subagents|tool-results\…` is side activity of `<id>`.
- **per-session change sequences**: one for the transcript, one for the side folders.
- **an epoch** that bumps on every full re-index (start, a buffer overflow, a lost and re-opened
  watch). Sequences never go backwards across a re-index (`ClearPaths` bumps them), so a scanner
  can never mistake a new file state for one it already saw.

Its callback is the scanner's `Wake()`, coalesced to one per 100 ms, so an append becomes a pass
at once instead of on the next tick.

**The process-wide index** (PRESSURE_POINTS.md §6). The scanner PUBLISHES its watcher
(`PublishProcessTranscriptWatcher`, withdrawn in `Stop()` before the watcher goes; a shared lock
keeps a reader from ever being inside a destroyed watcher) and installs ClaudeSpawn's lookup
(`SetTranscriptIndexLookup(&LookupProcessTranscriptIndex)`). Two resolvers then read it:

- `ResolveClaudeTranscriptPath` takes only a **Found** from the index; an Absent (or no index)
  still walks, so every `""` it returns is the walk's verdict, which launch decisions (resume or
  fresh, re-fork, retiring a record) rely on.
- `LookupClaudeTranscriptPath`, the FAST lookup, trusts the healthy index both ways: for readers
  that ask again and again (a Telegram topic waiting for its first transcript, the inferred-folder
  color scan). Its `""` can be milliseconds behind a just-created transcript.
- `ProcessTranscriptStamp(id)` hands any reader the session's change sequences: the Telegram
  follow stats a topic's transcript only when its sequence moved (`kFollowResyncMs`, 30 s, the
  belt).

The index lists a project folder whose pattern reaches MAX_PATH in the extended-length form, so it
holds every transcript the walk finds.

**The audit** (`kTranscriptWatchAuditMs`, every 10 minutes while healthy): the watcher re-lists
every project folder (the full index's own walk, `ListAllTranscripts`; 31–47 ms on ~5,200
transcripts) and compares the listing with its index (`DiffTranscriptAudit`). A disagreement is
only a suspect: `kTranscriptWatchAuditConfirmMs` (5 s) later, after the notifications queued
meanwhile were applied, each suspect is probed again and the index corrected only where disk and
index still disagree, one `[watch] audit: …` line each (a probe that fails for any reason but "not
there" removes nothing). Its clocks run on every turn of the event loop, so a stream of appends
cannot starve it. It replaced a per-session cross-check that walked every project folder once a
minute for each session without a transcript (87 sessions × 311 folders ≈ 450 probes a second on
the 2026-12-04 fleet) and never once logged a miss in weeks of `scanner.log`.

**What the scanner does with it** (`SessionScanner::_reconcileSession`):

- **Resolve from the index.** A healthy index answers from memory, and an empty answer is
  authoritative: the transcript's creation arrives as a notification. The belt against an index
  bug is the watcher's **audit** (below). With **no** healthy watcher the classic walk still runs,
  but backed off to once per 3 s per unresolved session (`kScanResolveRetryMs`) instead of every
  pass.
- **Skip the stat and the side walk for a cold, unchanged session.** A session is **HOT**
  (`ScanNeedsFreshTail`) while its tail can demote it — `Running`, `NeedsApproval` — or while a sent
  prompt awaits its echo (the lost-send verdict must read the echo line).
  - A hot session keeps the classic per-pass stat.
  - Everything else reuses the cached size and last-write time until the watcher reports a change
    or the epoch moves (`ShouldRefreshTranscriptStat`), with a 30 s resync as the belt
    (`kScanColdResyncMs`).
  - The side-folder walk follows the same rule (`ShouldRefreshSideActivity`), with a 1 s belt for
    hot sessions (`kScanHotSideRefreshMs`, well inside the 2 s stop quiescence it feeds).
  - The watcher's stamp is taken **before** the stat, so a change landing mid-pass bumps the
    sequence again and the next pass re-reads.
- **Snapshot only the live sessions**, as SHARED lean records (`SessionRegistry::SharedLiveForScan`,
  PRESSURE_POINTS.md §6). Every use in the pass only ever looked at `s.live`. The registry keeps one
  immutable lean copy per live record and copies a record again only after a write (`Record::Mut`,
  which every write path must go through: the compiler enforces it), so an unchanged record costs
  a pointer, not a copy. The reconcile still runs for every live session every pass. The cursor
  cleanup runs only when a session left (`_scan` holds more entries than there are live sessions).
- **Keep passes ≥ 100 ms apart** (`kScanMinPassGapMs`), even when woken. Registry notifies (every
  hook of every session) and watcher batches used to chain passes back to back. The adaptive
  cadence (300 ms Running / 2.5 s idle) is unchanged.

**Why a cold session can safely trust the cache.** Claude writes its transcripts and side files the
way the watch sees best: open, append, close. Measured on this machine, the notification lands
~0.4 ms after the close, for transcripts and nested `subagents\` files alike. A writer that held its
handle open without flushing would produce no records until it did. That is what the hot per-pass
stat and the 30 s resync cover. A cold session's reconcilers only PROMOTE on new lines, so a late
record can delay them but never make them act wrongly.

**Failure modes.** The scanner then polls as it always did:

- No projects folder yet, or an access error: the watcher is unhealthy and retries every 5 s
  (`kTranscriptWatchRetryMs`). scanner.log gets `[watch] cannot watch … (err N)`, once per outage.
- A buffer overflow (0 bytes / `ERROR_NOTIFY_ENUM_DIR`): the watcher re-arms first, then re-indexes
  everything. More than `kTranscriptWatchMaxOverflowStreak` empty reads in a row mean the watch no
  longer delivers changes, so it is closed and re-opened after the back-off instead of re-indexing
  in a loop.
- The watched folder deleted or renamed: the read fails, and the watcher re-opens after the
  back-off.
- Stop: cancels the pending read and **waits** for it (`CancelIoEx` + `GetOverlappedResult(TRUE)`)
  before the buffer is freed. The kernel may write into it until the cancellation completes.

scanner.log also records every full index: `[watch] watching <root> (subtree): N transcripts in M
project folders indexed in T ms`.

Pinned by `TestTranscriptWatcher` (`tests_transcript.cpp`):

- the pure classification and index bookkeeping;
- the refresh gates and the hot predicate;
- a live watcher on a scratch tree: the initial index, a new folder + transcript, an append, a
  nested side file, a delete, a folder rename;
- a missing root, which stays unhealthy and stops at once.

### Forwarder-side enrichment

Two fields are computed in the forwarder, not just relayed:

- **`isQuestion`** (on `Stop`): set `1` when the turn's final assistant text, trimmed, ends with
  `?`. The text comes from the payload's `last_assistant_message` (Claude Code ≥ 2.1.47 — see *Hook
  invocation*); only when that field is absent does the forwarder tail the transcript
  (`$j.transcript_path`, last ~60 lines) for the last `assistant` text message. This feeds the
  **question-guard**: Prompt Queue Runner **Holds** the next queued prompt rather than auto-answering
  a clarifying question.
- **`permission`** (on `Notification`): set `1` when the notification `message` matches
  `(?i)permission|approve|allow|grant` — distinguishing a blocking tool-permission prompt from an
  idle notification.

## Compaction

A `/compact` (manual) or an auto-compaction is **in-place**: the SAME session id, the SAME `.jsonl`.
Read from the installed Claude Code 2.1.280 bundle and measured over the 429 compact boundaries in the
193 compacted transcripts on this machine, one compaction is:

1. `PreCompact` hook (`trigger` = `manual` | `auto`; an auto-compaction fires **mid-turn**).
2. The summarization API call — **1–3+ minutes** (`durationMs` up to 313 s measured) during which
   **nothing is written to the transcript**, whose tail still shows the previous turn's terminal
   `stop_reason`.
3. A `system/compact_boundary` line: `parentUuid: null` (the post-compaction chain starts here),
   `logicalParentUuid` = the last pre-compaction message (occasionally one never written to disk),
   `compactMetadata{trigger, preTokens, postTokens, durationMs, …}`.
4. The `isCompactSummary` user line ("This session is being continued…", parented to the boundary; its
   text names the session's OWN transcript — "read the full transcript at: `<self>`.jsonl").
5. Manual only: the `/compact` command echo + `<local-command-stdout>Compacted</local-command-stdout>`.
6. `PostCompact` hook, then `SessionStart(source="compact")`.

Newer writers add **partial compactions** that keep messages verbatim —
`compactMetadata.preservedSegment{headUuid, anchorUuid, tailUuid}` / `preservedMessages{uuids, allUuids}`:
an auto-compaction writes the preserved **tail** after the summary (a child of it); a "summarize from
here" compaction keeps the **early** messages (its logical parent + preserved list name them) and
summarizes the middle (`messagesSummarized`, `userContext`). And a legacy resume (Claude Code ≤ 2.1.147)
**re-appended the whole history** verbatim — the same uuids again (6 transcripts on this machine).

### State — the compaction window

- **`PreCompact` → `Running`** (any trigger, any state — an `Error` "Prompt is too long" answered with
  `/compact` is working again) and it **opens the window**: `SessionInfo::compactingSinceUnixMs` = the
  hook's fire `ts` (transient). `PostCompact` closes it, and so does anything that proves it over or moot:
  the trailing `SessionStart`, `SessionEnd`, a `Stop` (a real one cannot overtake the `PreCompact` that
  follows it — claude awaits a `Stop` hook before it runs a queued `/compact`), or an API-error synth (a
  failed compaction). A `UserPromptSubmit` does NOT close it: no submit proves the summarization is
  over, and a prompt the user types meanwhile is held by claude until the compaction ends anyway
  (its hook fires after `PostCompact` — see below).
- **The scanner holds while the window is open** — `CompactionInFlight` (`SessionScanner.h`, pure) forces
  the quiescence clock to 0, standing down every quiescence-gated synth together (recon-stop, the
  presence-idle release, recon-block, recon-error, the error release). It ends on the closing hook,
  claude's own `idle` heartbeat ≥ 5 s into the window (`kCompactionPresenceSettleMs` — a cancelled or
  failed compaction fires no `PostCompact`; the settle keeps the stale pre-compaction `idle` from
  releasing it), or the 15-minute cap (`kCompactionHoldMaxMs` — a lost closing hook).
- **`SessionStart(source="compact")` keeps a `Running` turn `Running`** and leaves the turn accounting
  intact. It used to reset to `Idle` — proven live on NumSharp `a3d777bf`: 10 overnight auto-compactions,
  each logging `[SessionStart] … state=0` then `[recon-subagent] Idle -> Running` — and `Idle` is READY to
  the Prompt Queue Runner, so a queued prompt could be delivered into the continuing turn.
- **`PostCompact(manual)` → `WaitingForInput`** without a `turnComplete` (no question-guard, no Stop-seam
  advance); the flash ring / toast then tell a user who switched away that the compaction finished.
  **A prompt typed DURING the compaction** is not counted as type-ahead, contrary to what this doc
  used to say. Measured on Claude Code 2.1.280 (session `b5ba0337`, 2026-09-25; local times, UTC+3 —
  the transcript itself stores UTC):
  - claude QUEUES the prompt: the transcript records a `queue-operation` enqueue at Enter (11:13:23.750)
    and a dequeue as the compaction ends (11:16:34.733);
  - its `UserPromptSubmit` fires only at the dequeue, after `PostCompact`: `PostCompact` at 11:16:34.568
    landed `WaitingForInput`, and the prompt's `UserPromptSubmit` at 11:16:35.206 landed `Running`.

  So the session reads Waiting for ~0.6 s between the two — a blip the scanner's `recon-subagent`
  can also cover (presence `busy`). `PostCompact` still consumes a type-ahead count standing when it
  ends (a belt for a claude that counts at Enter), but here that count is 0. That at-rest blip is one
  reason an automatic send waits out the STATE SETTLE hold (DELIVERY.md §16) rather than firing on
  Waiting.
- **`PostCompact(auto)`** keeps the current state (the turn continues). Before the window existed, a
  manual `/compact` at rest read `Waiting`/`Idle` for the whole compaction (its echo is written only
  afterwards).
- ⚡ **cache hint**: neither `PreCompact` nor `PostCompact` is API-turn evidence (`IsApiTurnEvidence`) — the
  summarization replaces the prefix, so the next request's cache is cold.

### Context size after a compaction

The boundary's `compactMetadata.postTokens` IS the context the compaction left. The scanner folds it into
`SessionInfo::contextTokens` when the boundary is the chunk's last context-bearing line
(`TranscriptParse::compactPostTokens`), and the Sessions sidecar's Ctx does the same
(`ClassifyTranscriptLine` → `TranscriptStats::contextTokens`; sidecar `ctxv` = `kSidecarCtxVersion` 2
rebuilds a pre-fix sidecar once). Before, the card kept the pre-compaction size (e.g. `ctx 991k`) until the
next assistant line — after a manual `/compact` at rest, the user's next prompt.

### Display — the live branch crosses compactions

`ActiveBranchUuids` (`TranscriptStore.cpp`) — behind the summary panel, the copied Transcript + Followup,
titles and prompt lists — walked `parentUuid` only, so it stopped at every boundary and hid the whole
conversation before it: **99.2%** of the pre-compaction typed prompts on this machine. It is now an upward
search over a multi-edge graph — every occurrence's `parentUuid`, plus, at a compaction root, edges to
every preserved message it names, to its `logicalParentUuid`, and to the **pre-boundary leaf** (the node
written after the last leaf marker, else that marker's leaf — the one edge that reaches a "summarize from
here" middle). Measured: **11.0%** remain hidden, 225 of those 233 hang off a live node (genuine
rewinds), and no prompt the old walk kept is dropped. The display readers also skip a uuid's re-appended
copy (first occurrence wins), so the legacy re-append files list every message once.

The analyzer's **Messages** (`SessionSummary::userMsgs`, the ▸ jump list) stay the CURRENT segment
(restarted at each on-branch boundary, full reads only); the earlier segments (`previousSegments`) and the
earlier SESSIONS of the conversation are listed above them by the summary's whole-conversation view, numbered
straight through (TAB_OVERLAY.md §13e). Every other field — Files,
Skills, Tasks, the duration's start, the plan-parent link — spans the whole session, and the plan-parent
link comes from the TRUE first prompt (before, the first on-branch prompt after a compaction was the
summary, whose "read the full transcript at: `<self>`.jsonl" named the session itself).

### Why auto-compaction stopped (2026-07 → 2026-09) — not an Agentmaster bug

`~/.claude/settings.json`'s `autoCompactWindow` / `autoCompactEnabled` were added in the `~/.claude`
repo's `c2b4753` (2026-07-12) and removed a day later in `9d4ce72`; with the 1M-context model the
threshold then sat near the full window, so no session auto-compacted from week 28 to week 38. The
user's `/autocompact` restored both keys on 2026-09-23 — as an **uncommitted** edit in that repo at the
time of writing, so a checkout/reset there would bring the outage back.

## How a session gets the hook config

- **Manager-Launched** (`BuildClaudeSpawn`): claude is spawned with
  `--settings <~/.agentmaster/hooks-settings.json>` plus `CCMGR_SESSION_ID` / `CCMGR_HOOK_PIPE` in
  `spec.env`. The settings file (`BuildHooksSettingsJson`) carries the eight hook blocks **and** the
  cog's optional Claude-session settings (`model`, `includeCoAuthoredBy`, `permissions.defaultMode`)
  — each emitted only when it differs from Claude's default, so an all-defaults config stays
  byte-for-byte the prior hooks-only file.
- **Hand-typed `claude`** (a `+` tab): a transparent **PATH shim** (*The claude shim*, below) adds our `--settings`, then runs
  the real claude. Combined with the
  `bridge.json` pipe-discovery and the payload `session_id` fallback, a bare `claude` self-wires —
  **when** it inherits our process env. See the degradation caveat above; the Fleet Observer is the
  reliable detection/bind path that needs none of this.

### The claude shim — `claude` typed in a tab (its quoting and its permission switch, 2026-12-22, NOT BUILT yet)

`MaterializeClaudeShim` (engine start) writes `<profile>\shim\claude.cmd` for cmd and PowerShell and an extensionless `claude` for
Git Bash, and puts the folder first on the process PATH. Each runs the claude PATH would have found without it
(`ResolveRealClaude`), with `--settings <ours>` in front of the caller's arguments. A caller's own `--settings` wins: then nothing
is added.

- **The permission switch.** The shims also pass `--dangerously-skip-permissions`, as they always did, unless
  `AppSettings::shimSkipPermissions` is off (Settings ▸ Sessions ▸ "Skip them for a claude you type in a tab too", default ON). It
  is a setting of its own: `skipPermissions` is about the sessions Agentmaster starts. It lives in a file the scripts look for,
  `<profile>\shim\skip-permissions.on`, so a Save never rewrites a script. cmd reads a running batch file again after every
  command, and a rewrite under a claude that has run for hours would make cmd go on somewhere in the new text. A missing file
  means "ask", so a write that failed fails to the safe side.
- **The arguments are never read twice.** The first script put `%*` between quotes of its own (`set "AMARGS=%*"`), which turns
  every quoted argument inside out: a prompt's `|`, `&` and `>` ran as commands (`claude -p "x & del y"` ran `del y`), and delayed
  expansion ate the text between two `!`. Now the copy is made without quotes, delayed expansion is on for one line only, and
  `%*` stays the last thing on each run line. `endlocal` in front of the run drops the script's variables, so claude starts in the
  caller's own environment. A claude that is itself a `.cmd` (npm) is entered without `call`: `call` reads the line a second time
  and changes `^` and `%`.
- **Folders with foreign letters.** cmd reads a script in the console's code page, so `C:\Users\José\…` spelled out names nothing.
  `%USERPROFILE%`, `%LOCALAPPDATA%` or `%APPDATA%` stands for the folder when one of them covers it. Only a path none of them
  covers (a claude in `D:\Программы`) is read under `chcp 65001`, and the console gets its own code page back before anything runs.
- **Never a shim for the real claude.** An Agentmaster started from inside a tab inherits a PATH with a shim on it.
  `ResolveRealClaude` skips every `claude.cmd` that carries the words `Agentmaster managed-claude shim`, this install's and
  another one's, or a shim would call itself without end.

**Limits, which belong to every `.cmd`:** `%NAME%` in a prompt is expanded by cmd, and PowerShell hands a prompt that holds both a
`"` and an `&` to cmd without quotes. Typing the full path of `claude.exe` avoids both.

**Tests:** `tests_claude_shim.cpp` (`TestClaudeShim`) RUNS the scripts in the real cmd, both PowerShells and Git Bash, with the
harness itself standing in for claude: ten awkward prompts, plain, foreign and odd folders, npm's `claude.cmd`, the exit codes, the
switch, and the PATH lookup. ⚠ Check a change here by running it: reading the first script showed none of its faults.

## Workspace trust — how a session gets past the startup modal

Before any of the above can happen, claude has to actually **reach its prompt**. On an untrusted
working directory it doesn't: it blocks on a modal —

```
 Accessing workspace:  C:\Users\ELI
 Quick safety check: Is this a project you created or one you trust? ...
 ❯ 1. Yes, I trust this folder
   2. No, exit
```

**An unattended ConPTY tab cannot answer that**, and the failure is silent-by-design in our UI: the
session submits no prompt ⇒ fires no `UserPromptSubmit` ⇒ writes no transcript ⇒ has **no
conversation id**. The Fleet Observer can therefore only classify it as a
[§11d](OBSERVER.md) *correlated-but-no-transcript* claude — the dim `○ claude · unlinked` observe
badge. No Triage card, no state dot, no Prompt Queue Runner, and a `/handover` content injection is
typed straight into the menu. It reads like "tabs don't auto-activate; every one needs a manual
click", which is why it looks like an Agentmaster bug and is not one.

### What claude actually gates on (2.1.220, read from its own bundle + PTY-verified)

```
trusted  =  env CLAUDE_CODE_SANDBOXED (bool-coerced: 1/true/yes/on)
         || sessionTrustAccepted            // IN-MEMORY only: non-interactive -p, background-agent
                                            //   mode, or accepting the dialog this run
         || backgroundAgentMode
         || ~/.claude.json  projects[<key>].hasTrustDialogAccepted === true
                                            //   for the cwd's key OR ANY ANCESTOR of the cwd
```

`<key>` = the **git toplevel** of the cwd (else the cwd), `path.normalize`d, `\` → `/`, no trailing
separator, **case-sensitive**. The whole step is additionally skipped by the internal **`CLAUBBIT`**
env var. Even when trusted the dialog *re-appears* if the workspace has project-scoped allow-rules /
`additionalDirectories` that are still un-granted — unless that **exact** key is trusted.

Three things that are **not** true, each of which cost time to establish:

- ⚠ **`--dangerously-skip-permissions` does NOT skip it.** The permission mode is never consulted by
  the trust gate. Our own comments claimed the opposite for a long time (`the dialog block is gated
  on mode !== "bypassPermissions"`); launching the flag in an untrusted dir on a real PTY shows the
  dialog. Corrected in `ClaudeSpawn.cpp`, `SessionModels.h` and `CLAUDE.md`.
- There is **no `settings.json` / managed-policy knob** — the CLI's entire trust-related string table
  was enumerated. Seeding the key is what Claude Code itself prints as the remedy.
- Accepting in your **home directory never persists**: the accept handler branches
  `if (isHomeDir) setSessionTrustAccepted(true) /* memory */ else persistProjectFlag()`. Since an
  empty `defaultLaunchDir` falls back to `%USERPROFILE%`, that is our worst case — it re-asks on
  *every* launch, forever.

### What we do — `EnsureClaudeWorkspaceTrusted` (`ClaudeSpawn.{h,cpp}`)

A shared spawn **prelude** (`PrepareManagedClaudeWorkspace`) runs from the three **launch seams**
in `TerminalPage.AgentSessions.cpp` — `_LaunchClaudeSession` (fresh launch / resume / fork /
restore / window-restore / handover), the `/handover-here` in-place spawn, and the in-place
restart — so every path seeds the workspace *before* the process starts. Gated on
`AppSettings::trustWorkspaceOnLaunch` (Settings cog → Sessions → **"Trust the working directory
automatically"**, default **ON**; OFF ⇒ `~/.claude.json` is never touched).

⚠ It is deliberately **NOT** called from the spec builders (`BuildClaudeSpawn` /
`BuildClaudeRestartSpec`), where it originally lived. Those are pure: they *describe* a launch and
must never write to `~/.claude.json`. Folding a config write into a builder meant anything that
merely built a spec mutated the user's global config — the standalone test harness builds specs for
FAKE directories with a default-constructed `AppSettings` (`trustWorkspaceOnLaunch` defaults **ON**),
so every `run-m5-tests.bat` seeded a phantom trusted project (`K:/work/api`) into the developer's
REAL `~/.claude.json` and took Claude's config lock while a live claude might be writing. Keep the
builders pure; seed at the seam.

It writes `projects[<repo-or-dir>].hasTrustDialogAccepted = true` — and it is a **surgical splice,
never a re-serialize**. That is a hard requirement, not a preference: this file holds the user's
oauth account, ~60 project entries and float stats, and `Json.h` prints numbers through `%g`
(6 significant digits), so a parse/reprint round-trip would silently truncate `lastCost` /
`lastFpsAverage`. `SpliceWorkspaceTrust` (pure + unit-tested) uses `Json.h` only to **validate** and
to escape the key, and edits the raw text with a string/brace-aware scanner (strings skipped as
units, so a brace inside a member *name* can't unbalance the walk):

| on disk | action |
| --- | --- |
| flag present, `true` | **no write at all** — the steady state after the first launch |
| flag present, `false` | replace that value token in place |
| entry present, no flag | insert after the entry's `{`, reusing the surrounding indentation |
| no entry | insert one under `projects` |
| no `projects` at all | add it as the root's first member |

Guarantees, in the order they matter: an empty / unparseable / non-object config is **refused, never
rebuilt** (the `Updater.h` no-clobber rule — an empty file would race claude's own first write); the
spliced text is **re-parsed and re-read as trusted** before anything is written; it writes **only**
when the flag is missing or false (once per workspace, ever); it takes **claude's OWN config lock**
(`~/.claude.json.lock` — proper-lockfile's atomic-`mkdir` primitive, so `CreateDirectoryW` is the
same lock), re-reads **inside** it, and writes atomically; contention is bounded at 12 × 25 ms and
**skips** the seed if claude holds the lock (fail-open — the dialog shows once more, next launch
retries); a lock abandoned by a killed process is broken only far past proper-lockfile's own 10 s
staleness horizon; and the whole entry point is `try`-wrapped to `LogSwallowedException` (Rule #18)
with "not trusted" as the recovery, so a failure costs one click and never the launch. Steady-state
cost at the launch seam is one ~1 ms read; only the first launch in a workspace can wait at all.

Keying the **repo** (nearest `FindGitRootForDir`, else the dir) is what claude does natively, so one
entry covers every subdirectory. A git *worktree* answers itself here while claude's canonical key
answers the main repo root — harmless, because the worktree is still an **ancestor** of the cwd,
which is the second thing claude's gate checks.

Traces: `[trust] pre-trusted <key>` / `[trust] skipped <key> (claude holds the config lock)` /
`[trust] skipped <key> (config unreadable or unspliceable: <path>)` / `[trust] FAILED to write …`.

### Verifying it (the PTY probe)

The dialog is interactive-only, so a piped run can never reproduce it (`-p` and a non-TTY stdout
both mark the session non-interactive, which trusts it outright). Drive a **real** pty:

```python
from winpty import PtyProcess          # pip install pywinpty
p = PtyProcess.spawn([r"%USERPROFILE%\.local\bin\claude.exe", "--model", "sonnet"],
                     cwd=r"<a directory with no trusted ancestor>", dimensions=(45, 160))
# read for ~15 s, then look for "Quick safety check" in the output
```

Use a directory whose **ancestors** are untrusted too (check `~/.claude.json` — e.g. `K:/source` is
trusted, so nothing under it will ever prompt).

**In the deployed app**, the check is: Launch a session into a folder that has never been trusted
(the fastest is a brand-new folder under `%TEMP%`, or simply the **home dir** — the historical worst
case). Expect:

1. the tab goes straight to claude's prompt — no "Quick safety check" screen, no keypress needed;
2. `hooks.log` gains `[trust] pre-trusted <key>` **once** (subsequent launches in that workspace log
   nothing — the already-trusted path writes nothing and takes no lock);
3. `~/.claude.json` gains exactly `projects["<repo-or-dir>"] = { "hasTrustDialogAccepted": true }`,
   with every other entry byte-identical;
4. the session binds normally — Triage card, state dot, autorunner — instead of sitting as
   `○ claude · unlinked`.

Toggling **Settings → Sessions → "Trust the working directory automatically"** OFF must restore the
old behavior exactly (no write, dialog returns). A `[trust] skipped …` line is not a failure — it
means claude held its config lock, or the config could not be parsed; the seed retries next launch.

⚠ If you isolate the test with `CLAUDE_CONFIG_DIR`,
be aware it also relocates the **user-memory root**, which reclassifies `~/.claude/CLAUDE.md`'s
`@imports` as *project* external includes and raises a second, unrelated dialog ("Allow external
CLAUDE.md file imports?"). That is a harness artifact — with the real config all live project entries
have both of its keys `false` and it never fires.

## Scheduler trigger (see IMPLEMENTATION.md / M7, `Scheduler.cpp`)

```
onHook(sid, ev):
  s = registry[sid]
  Stop (a real, non-stale turn-complete): s.state = WaitingForInput; RequestAdvance(sid)
  Notification(perm):   s.state = NeedsApproval      // "needs you" — never the queue
  any registry change:  OnObserved(s) -> RequestAdvance(sid) when s is live, started (or adopted),
                        injector-bound, autorunner on, Idle/WaitingForInput, with Pending work

DecideAdvance(s)                                     // Scheduler.h — pure; first match wins
  global pause / mode Off (incl. the interrupt hold)       -> hold
  session not open, or its tab dormant (claude not started) -> hold         // the DORMANT-TAB gate — DELIVERY.md §17.2
  state not in {Idle, WaitingForInput}                     -> hold          // Rule #1: Idle is also "ready"
  human typed < 1.5 s ago                                  -> hold          // pauseOnHumanInput — no feeder yet, inert
  maxAutoSends / delivery gate open / box NoBox or menu    -> hold
  our previous send not picked up yet (< 30 s)             -> hold          // the pickup guard
  no Pending prompt                                        -> PlanDone
  manual gate / last message was a question                -> hold          // stays Pending, never parked in Held
  status or queue changed < 40 s ago (the later of both)   -> timed hold    // STATE SETTLE — DELIVERY.md §16
  < 20 s since our previous automatic send                 -> timed hold    // send spacing — DELIVERY.md §13
  Full (shown "Auto"; the only sending mode since 2026-10-09) -> mark Sent atomically (Rule #4), then
                                                              SubmitPrompt: delivery gate + verified paste (DELIVERY.md)
```

Advances fire on **two** triggers — the `Stop` seam *and* observed changes (`OnObserved`) — so a
freshly launched / just-resumed session sitting `Idle` (which never emits a `Stop`) still starts
consuming its queue. The pickup guard holds it to one prompt per turn. A timed hold (the settle
window, the send spacing) re-decides on its own through the scheduler's deferred re-advance when it
runs out, so a quiet session still moves.

## Files

All under the **ACTIVE PROFILE** dir (`AgentmasterStateDir()` — default `%USERPROFILE%\.agentmaster\`
for the release package + unpackaged runs, `%USERPROFILE%\.agentmaster-dev\` for the dev package;
resolved once at startup — see [`PROFILES.md`](PROFILES.md)). Deliberately *not* `%LOCALAPPDATA%` —
MSIX virtualizes a packaged app's LocalCache, but the external `claude.exe` resolves the real path;
they must agree — see Gotchas in `CLAUDE.md`:

| File | Written by | Purpose |
| --- | --- | --- |
| `agentmaster-hook.ps1` | `MaterializeSharedHookFiles` | the PowerShell forwarder Claude invokes |
| `hooks-settings.json` | `MaterializeSharedHookFiles` | the `--settings` config wiring the eight hooks (exec form for claude ≥ 2.1.139, each with its `timeout` — see *Hook invocation*) |
| `bridge.json` | `WriteBridgeDiscovery` | live-bridge discovery (`{ pid, pipe }`) for the shim |
| `forwarder-errors.log` | the forwarder | local trace of a hook delivery that never reached the bridge (no sid / no pipe / a dead-pipe connect timeout) — otherwise invisible, since the bridge-side `hooks.log` only sees lines that arrived |
| `shim/claude.cmd`, `shim/claude` | `MaterializeClaudeShim` | the transparent `claude` PATH shim (*The claude shim*) |
| `shim/skip-permissions.on` | `SetClaudeShimSkipsPermissions` | while it exists, the shims pass `--dangerously-skip-permissions` |
| `hooks.log` | engine | runtime traces (`[engine] bridge listening …`, `[hooks] claude <ver> -> EXEC-form hooks …`, `[SessionStart]`, `[Stop]`, …) |
| `scanner.log` | `SessionScanner` + `TranscriptWatcher` | the PULL reconciler's traces (`[recon-*]`, …) and the watcher's (`[watch] watching …`, `[watch] cannot watch …`, `[watch] audit: …`) |

**Outside the profile** — the only two files we ever touch, both under Claude's own config, both
additive and both gated:

| File | Written by | Purpose |
| --- | --- | --- |
| `<claude-config>/commands/handover*.md` | `EnsureShippedCommandFileIn` | the shipped `/handover` family definitions (create-if-absent + SHA-256-gated upgrade; a user-edited file is never touched) — see [`COMMANDS.md`](COMMANDS.md) §6 |
| `~/.claude.json` (one flag) | `EnsureClaudeWorkspaceTrusted` | `projects[<repo-or-dir>].hasTrustDialogAccepted = true`, so the startup trust modal never parks a managed tab — see *Workspace trust* above; surgical splice, once per workspace, cog-gated |
