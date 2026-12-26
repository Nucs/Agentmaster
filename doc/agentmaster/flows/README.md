# Agentmaster end-to-end flows — what the suite must prove

This folder is the **catalog of end-to-end flows** for the features of Agentmaster's recent releases — the
pre-releases **0.7.7** (2026-09-07), **0.7.9** (2026-10-11) and **0.7.10** (2026-10-14), and **0.8.0** (2026-10-22,
the stable that graduated the whole 0.7.x line; the 0.7.1–0.7.6 and 0.7.8 nightlies are folded into the release that
shipped them) — plus the features committed after 0.8.0 that no release holds yet (marked **NOT BUILT**). Each flow
states a behavior a user relies on, the phases it goes through, what must be true at each phase and how to check it,
and the edge cases around it.

It is the **what**. The **how** — the scripted model (`mockllm`) that makes Claude Code answer instantly with
whatever the prompt asks for, the disposable Windows 11 test desktop, the driver library, the runner and the lanes —
is [`../E2E_TESTING.md`](../E2E_TESTING.md). A flow here becomes one or more tests there; its phases are the test's
steps and its checks are the test's assertions.

Written 2026-10-23 from: the per-version changelogs of the four releases
(`.claude/skills/release-version/am_release_080_notes.draft.md` holds them all), the commits after `v0.8.0`
(0139d2eb8, 5bc91d3de, dd7b1fefc, 380e86d64, 4950ece21), every spec document under `doc/agentmaster/`, the project
CLAUDE.md, and the code wherever a document and the code disagreed (the disagreements are listed at the end).
The catalog started as a design; the section **The suite that runs these flows** below records the implemented
subset (67 tests on 2026-10-23, all green on a test build with that day's fixes). Other flows remain specifications,
not claims of automated coverage.
The shared reliability guard and dedicated crash/corruption/leak scenarios are separately planned in
[E2E_RELIABILITY.md](../E2E_RELIABILITY.md); its G/C/L/R scenario IDs do not add implemented flows to this table.

## Contents

| File | Area (code) | Flows | P0 / P1 / P2 | Phases | Edge cases | Known defects |
|---|---|---|---|---|---|---|
| [01-agent-manager-page.md](01-agent-manager-page.md) | The Agent Manager page, Home, jump back, zero-tab windows (MGR) | 7 | 4 / 2 / 1 (+1 NOT BUILT) | 29 | 22 | 1 (fixed in code) |
| [02-side-panel.md](02-side-panel.md) | The side panel, its cards, Sum, the + launcher, the AI search, the header's ⋯ menu (SP) | 10 | 3 / 3 / 1 (+3 NOT BUILT) | 51 | 37 | 2 (fixed in code; SP-K2 reclassified as a feature) |
| [03-prompt-queue-runner.md](03-prompt-queue-runner.md) | The Prompt Queue Runner (PQR) | 16 | 10 / 6 / 0 | 60 | 69 | 12 (4 fixed in code; PQR-K6 and PQR-K7 reclassified as accepted behavior) |
| [04-drafts-and-delivery.md](04-drafts-and-delivery.md) | Unsent drafts, the draft swap, the mail button, the fork carry (DRF) | 9 | 5 / 3 / 1 | 33 | 42 | — |
| [05-session-state.md](05-session-state.md) | Session state on every surface, through Claude Code's own events (STA) | 16 | 8 / 7 / 1 | 42 | 52 | 2 (STA-K2–K4 reclassified as accepted delays) |
| [06-interrupted-work.md](06-interrupted-work.md) | API-error rewinds, the restore wake, interrupted turns (INT) | 11 | 2 / 2 / 0 (+7 NOT BUILT) | 44 | 63 | — |
| [07-tabs-park-close-dock.md](07-tabs-park-close-dock.md) | Deactivate, Close, drag / dock, the strip, the + launcher, the auto-hiding tab row, quitting, several windows at start (TAB) | 13 | 5 / 2 / 3 (+3 NOT BUILT) | 62 | 45 | 4 (3 fixed in code; TAB-K2 reclassified as a feature) |
| [08-telegram-topics.md](08-telegram-topics.md) | Telegram: setup, topics, history, the mirror (TGT) | 11 | 4 / 6 / 1 | 37 | 25 | 2 |
| [09-telegram-card-and-control.md](09-telegram-card-and-control.md) | Telegram: the card, prompts, /steer, /enter, /commands, the screen (TGC) | 7 | 4 / 2 / 0 (+1 NOT BUILT) | 30 | 31 | 2 |
| [10-telegram-questions-and-menus.md](10-telegram-questions-and-menus.md) | Telegram: question cards, /add-dir menu cards (TGQ) | 6 | 3 / 3 / 0 | 24 | 21 | — |
| [11-telegram-search-and-new-threads.md](11-telegram-search-and-new-threads.md) | Telegram: 🔎 Search, fleet commands, the new-thread wizard and its ➕ folders, the pick menu (TGS) | 6 | 2 / 1 / 1 (+2 NOT BUILT) | 30 | 43 | — |
| [12-telegram-file-links.md](12-telegram-file-links.md) | Telegram: file links and the file server (TGF) | 4 | 0 / 3 / 1 | 7 | 6 | — |
| [13-ai-search.md](13-ai-search.md) | The Sessions page's AI search (AIS) | 5 | 2 / 3 / 0 | 20 | 10 | — |
| [14-presets.md](14-presets.md) | Presets: other models and providers (PRE) | 5 | 3 / 2 / 0 | 15 | 11 | — |
| [15-handover-family.md](15-handover-family.md) | /handover, /handover-here, /handover-standby (HND) | 8 | 1 / 6 / 1 | 29 | 28 | — |
| [16-transcripts-and-summaries.md](16-transcripts-and-summaries.md) | Show Transcript, Copy ▸ Transcript, the summary, code highlighting (TRN) | 8 | 4 / 3 / 0 (+1 NOT BUILT) | 29 | 24 | 2 |
| [17-sessions-browser.md](17-sessions-browser.md) | The Sessions browser (SES) | 6 | 3 / 3 / 0 | 31 | 20 | — |
| [18-notifications-taskbar-display.md](18-notifications-taskbar-display.md) | Rings, the taskbar count and frame, toasts, rendering, tab size (DSP) | 5 | 1 / 3 / 1 | 23 | 21 | 1 |
| [19-install-update-profiles.md](19-install-update-profiles.md) | Install, update, uninstall, profiles (INS); the catalog of every install scenario (IS-01–IS-107), run by the install lane | 10 | 4 / 5 / 1 | 38 | 20 | — |
| [20-robustness.md](20-robustness.md) | Freezes, crashes, leaks, hostile environments (ROB) | 11 | 3 / 3 / 5 | 28 | 8 | 1 |
| [21-small-features.md](21-small-features.md) | Tag chips, the Tags panel, sorts, Specify a model, the launch bar, trust (MSC) | 9 | 2 / 4 / 3 | 35 | 10 | — |
| [22-cli-and-session-database.md](22-cli-and-session-database.md) | The `agentmaster` CLI and the session database (CLI, SDB) | 6 | 0 / 1 / 5 | 18 | 7 | 2 (1 fixed in code) |
| [23-tab-context-menu.md](23-tab-context-menu.md) | The tab's context menu: what it shows where, and what each item does (TCM) | 9 | 5 / 4 / 0 | 36 | 27 | 2 (1 fixed in code) |
| [24-claude-lifecycle.md](24-claude-lifecycle.md) | Claude Code's life cycle in a tab: launch, `/exit`, a kill, Close and Resume here, a claude typed by hand, a restart, `/clear` (LIF) | 7 | 4 / 3 / 0 | 22 | 2 | — (its two are filed in 03 and 05: PQR-K8, fixed in code, and STA-K1) |
| **Total** | | **203** | **82 / 80 / 26** (+16 NOT BUILT) | **≈ 760** | **≈ 629** | **31** (9 fixed in code) |

---

## How a flow reads

```text
### PQR-01 · One queued prompt is delivered into an idle session        ← the id (area code + number) and its promise in a phrase

> **Since** 0.7.7 / 0.7.9 · **P0** · **Needs** mock · **Spec** DELIVERY.md §3 …   ← first release · priority · fixtures and infrastructure · the spec

**Promise.**        what the user can rely on, in one or two sentences — the thing a failing test means is broken
**Preconditions.**  the fixtures and settings the flow starts from
**Phases**          the lifecycle, in order; each phase:
  1. **Name.**  *Do:* what the test (the user) does · *Expect:* what must be true afterwards · *Check:* where to read it
**Edge cases**      E1, E2 … a variation and its expected outcome (each becomes its own test or a parameter)
```

- **Lifecycle model.** Each file opens with the area's lifecycle as a diagram: the states a thing goes through and
  the events that move it. A flow's phases walk a path through it; the edge cases cover the transitions the main path
  does not.
- **Known defects** close a file: behaviors that are wrong today, found by reading or seen live, each with a repro and
  the expected behavior. They become tests marked `known_defect` (E2E_TESTING.md §8.1): green while the defect exists,
  red when it is fixed, so the marker is removed with the fix.
- **NOT BUILT** flows describe features committed after 0.8.0 that no install holds yet; their tests are written with
  the feature's build.
- **Since** names the first release that shipped the behavior. `≤ 0.7.7` means older than this catalog's range: a
  regression surface that the recent releases changed around (the Sessions browser, the /handover family, trust).

## Oracles — where a check reads

A check names its oracle. The rule of E2E_TESTING.md §1: wherever possible the evidence comes from something the
app does not control (the mock, the transcript, the operating system), so the app never grades itself.

| Tag | Reads | How |
|---|---|---|
| **[UI]** | what the user sees | UI Automation names, ids and `ItemStatus` (E2E_TESTING.md §6.3), screenshots and pixel crops (the flash ring, the badge disc, the preview frame) |
| **[ENG]** | the engine's own record | the read-only test bridge (§6.2: `census`, `sessions`, `session <id>`, `ui`), else `sessions.json` (≤ ~1 s behind) and `windows/<id>.json` |
| **[LOG]** | the app's logs | `<profile>\hooks.log` (`[nav]` and the mechanism tags), `autorunner.log`, `scanner.log`, `sessiondb\sessiondb.log`, `forwarder-errors.log` |
| **[TR]** | Claude Code's transcript | `<CLAUDE_CONFIG_DIR>\projects\<encoded cwd>\<session id>.jsonl` (and its `subagents\`) |
| **[MOCK]** | what reached the model | the mock's classified request log: each request's messages, model, effort, thinking, tools, tool results; `expect` steps |
| **[OS]** | the machine | processes (tree, command line, environment, owner, elevation), files and their times, the registry, Credential Manager, the clipboard, window state, DWM / taskbar state |
| **[TG]** | what the bot did in Telegram | the fake Bot API's record of every call (sendMessage, edits, reactions, topics, pins, photos), in order |

## Fixtures

Named starting points the flows reuse. Work folders: `w1` = `C:\e2e\w\t1`, `w2` = `C:\e2e\w\t2`, `w3` = `C:\e2e\w\t3`.
Every test gets a fresh profile (`AGENTMASTER_PROFILE=C:\e2e\p\<test>`) and a fresh Claude config
(`CLAUDE_CONFIG_DIR`), seeded as E2E_TESTING.md Appendix A says.

| Fixture | What it is |
|---|---|
| **F-S** | One managed Claude session in `w1`, launched through the Agent Manager's launch bar (the real path), its first prompt `[[mock reply "ready"]]` completed: Waiting for you, the runner in Auto (the cog default), one Typed row in its queue's history. Titled by its folder unless a flow renames it. |
| **F-S2** | F-S plus a second session B in `w2`, both in one window, both Waiting for you. |
| **F-W2** | Two windows: window 1 holds A (`w1`) and B (`w2`), window 2 holds C (`w3`). |
| **F-RS** | A restart: quit Agentmaster (the window's ✕ with "close all", or the app's quit) and start it again on the same profile; "Reopen your N previous windows?" answered Yes when it asks. A **crash** variant ends the process instead (the quit path skipped). |
| **F-TG** | The bot configured against a **fake Telegram Bot API** (below): a token, the owner's id, Threaded Mode; the fake plays the phone — the test posts the owner's messages, taps, reactions, edits, new threads and topic deletions through it, and reads [TG]. |
| **F-CORP** | A seeded corpus of transcripts under the test `CLAUDE_CONFIG_DIR\projects`: ~200–2,000 sessions over 90 days in several folders, forks, plan restarts, a Hebrew session, a 50 MB transcript, one with a single 1.2 MB line, a session that repeats a prompt's opening words 500 times, sessions whose tool calls work outside their launch folder. Built once by a generator (or sanitized real transcripts — never with secrets). |
| **F-CHAIN** | A chain: a session forked twice, a plan-mode restart, a `/clear` successor and a `/handover` successor (the last two through real commands in a setup step, since their links live in the registry, not on disk). |
| **F-PRE** | A CUSTOM provider "Mock" whose Base URL is the mock and a preset on it with model `mock-model-1` and a key `test-key` (Credential Manager), so the mock logs the URL, the `Authorization` header and the model each preset launch used. |
| **F-PKG** | The MSIX package of the build under test, signed with a throwaway certificate the guest trusts (`tools\install-qa\mkmsix.ps1`). Needed for toasts and the package paths. |
| **F-ZIP** | Portable zips of the build under test stamped at chosen versions (`tools\install-qa\amqa-guest.ps1` `New-AmQaCopy`), for install, upgrade, downgrade and update flows. |

## The mock's script, as the flows use it

A prompt carries its own answer: `[[mock <steps>]]` (E2E_TESTING.md §4.3). The flows use: `reply "<text>"`,
`say`, `think`, `tool <Name> {json}`, the shorthands `bash`, `write <path> "<text>"`, `edit`, `read`, `ask "<q>" A,B`,
`agent "<subagent prompt>"`, `delay <dur>`, `stream <n> <ms>`, `hold <gate>` (released by the test), `error <status>
<type> "<msg>" [times=N]`, `drop`, `usage …`, `title "<t>"`, `expect "<regex>"` (asserts what Claude Code sent
back for the step), `stop <reason>` (`stop refusal` sends the API's `stop_details` too) and `next` (ends a response
without a tool call: the steps after it answer the request Claude Code sends by itself — a max_tokens continuation, a
refusal's retry, a blocked Stop's continuation; STA-13, STA-14). Agentmaster's own prompts ("Continue from where you left off.", a /handover's first message) need
no script: the mock answers `OK`. A turn's final response is held ≥ 2.5 s after its first request (the 2-second floor,
§4.4) unless the flow asks for `fast`.

## Priorities and lanes

- **P0** — a broken P0 loses or corrupts the user's work, sends something the user did not mean, or blocks a core
  path (launch, resume, delivery, state, restore, install). Runs in every lane; a release gate.
- **P1** — a feature does not do what it says, or a recovery path fails. Runs in the fast lane before a release and
  nightly.
- **P2** — polish, performance at scale, rare environments, or flows that need infrastructure not built yet. Nightly or
  weekly; never a gate until its infrastructure exists.

Lanes (E2E_TESTING.md §8.4): **fast** (E2E timings: settle 2 s, spacing 1 s — proposed `AGENTMASTER_E2E_*` variables),
**realtime** (production timings, the timing-sensitive subset), **latest** (the newest Claude Code), **renderer**
(`CLAUDE_CODE_NO_FLICKER=1`, Claude's ALT-buffer renderer), **contract** (the mock + claude.exe alone). This catalog
adds two: **perf** (hundreds of tabs: MGR-06, SP-07, ROB-06, ROB-07) and **soak** (hours: ROB-08).

## Infrastructure the flows need

Beyond E2E_TESTING.md's Phases 1–3 (the mock, the desktop and runner, the test bridge, timings and AutomationIds):

| Need | For | State |
|---|---|---|
| A **fake Telegram Bot API** (getUpdates long-poll, every method the bot calls, file downloads, Bot API 10.x rich messages, flood answers with `retry_after`) and a way to point the bot at it | 08–12 (40 flows) | NOT BUILT. The host is hard-coded (`TelegramApi.cpp`: `kHost = L"api.telegram.org"`, HTTPS). Either an E2E host override (with plain HTTP to loopback) or, with no app change, the hosts file plus a certificate for `api.telegram.org` trusted in the guest. |
| A **fake GitHub releases API** (and asset downloads) | INS-06, updater edge cases | NOT BUILT. `Updater.h` `kApiHost = L"api.github.com"`; the installer's asset allowlist wants `https://github.com/<repo>/releases/download/…`, so a fake must answer both hosts (hosts file + trusted certificate). Until then: real releases with copies stamped older (PROFILES.md §2c's method). |
| The **MSIX package** build | DSP-02 (toasts), INS-08, F-PKG | `mkmsix.ps1` exists (install QA). |
| **Several accounts** and the **secure desktop** | INS-03, INS-04, INS-05, ROB-04 | `tools\install-qa` (accounts, `qm.py` for UAC through QEMU's monitor). |
| A **clean machine for every install scenario** | INS-01–INS-10 (flows/19's catalog) | BUILT 2026-10-24: the install lane ([`../E2E_TESTING.md`](../E2E_TESTING.md) §8.5, `e2e/host/install_lane.py`): a `reset_desktop` before every scenario and one after the last, `provision.ps1 -Lane Install`, the scenarios deselected on every other desktop. A QEMU snapshot is not possible on these VMs (measured: `savevm` is "blocked by non-migratable CPU device (invtsc flag)", and their UEFI variables are a writable raw drive). |
| A **clipboard** oracle | TRN-03, DRF-03, TRN-05, SES, TCM-04 | BUILT: `e2e/amdriver/win32.py` (`clipboard_text`, `set_clipboard_text`). |
| **Pixel sampling** | DSP-01 (rings, disc, frame), MGR-02 (glyph) | screenshot crops; the taskbar flyout and Alt+Tab need input that opens them. |
| **Fault injection** (a startup that blocks; a stalled UI dispatcher; the TUI's input held) | ROB-09, ROB-10, PQR-11 E3 | NOT BUILT; env-gated like the test bridge, never in a normal run. |
| **Read-only probes** of a live process | DSP-04, ROB-07 | `tools\threadcensus.cs`, `tools\renderwait.cs`, `tools\cpuhunt`, `tools\leakhunt\xamltree.py` (all exist; never `livesample.exe` on a run under test — it suspends threads). |
| A **seeded corpus** generator | F-CORP, F-CHAIN | NOT BUILT. |
| A guest account with a **Hebrew name** | ROB-04 | a provisioning step. |
| An **RDP** client against the guest | ROB-06 E1 | optional. |

## What each release brought, and the flows that cover it

Every item of the release notes' "New" and "Fixes" sections, by release. A flow id in *italics* covers the item in
part.

**0.8.0** — New: the fleet in Telegram (TGT-01–TGT-09, TGT-11) · the conversation readable on a phone (TGT-04, TGT-07)
· driving a session from its topic (TGC-01–TGC-06) · answering questions and `/add-dir` from Telegram (TGQ-01–TGQ-06) ·
Search, new threads, the directory, the start note, the secretary (TGS-01–TGS-04, TGT-10, TGT-08) · file links
(TGF-01–TGF-04) · the AI search reads, explains, reopens (AIS-01, AIS-03) · the thinking level (AIS-02) · an API-errored
turn continues (INT-01–INT-03) · busy tabs wake after a restart (INT-04) · the session database (SDB-01–SDB-04) · install
just for you / all users / the signed-in user (INS-01–INS-04, INS-07) · a user's own install wins (INS-05) · the + card's
folder list ready (SP-05).
Fixes: the October 14 freeze (STA-08, *ROB-06*) · the leak in every terminal (ROB-08) · a killed fullscreen claude
(STA-11) · updates and uninstalls that could lose things (INS-06, INS-07) · the side panel at hundreds of tabs (SP-07,
ROB-07) · AI search answers that missed (AIS-04) · a queued `/add-dir` or `/model x` (PQR-12) · hidden content matches
(SES-03) · Launch needing a double-click (MSC-08, SP-05) · the Settings card (MSC-06).

**0.7.10** — New: Home is also the way back (MGR-02) · the folder filter (SES-04) · a fork's separator says `fork`
(TRN-04). Fixes: the + launcher covering its box (SP-05) · the AI search's hidden process tightened (AIS-05).

**0.7.9** — New: the Agent Manager as a page (MGR-01, MGR-03, MGR-05) · Alt+Left / Ctrl+Home back to Windows Terminal
(MGR-04) · the side panel (SP-01–SP-06) · the Prompt Queue Runner in every build (PQR-01–PQR-16) · presets (PRE-01–PRE-05)
· the AI search (AIS-01) · Show Transcript (TRN-01, TRN-02) · Copy ▸ Transcript at five levels (TRN-03) · the whole
conversation in the summary (TRN-04) · unread work on the taskbar (DSP-01) · rendering settings (DSP-03, DSP-04) · tab
size (DSP-05) · Deactivate's scopes (TAB-02) · unsent prompts travel (DRF-07, DRF-03) · sorting and cards (MSC-03,
MSC-04) · "Specify a model…" remembers (MSC-05). Fixes: the hung launch (ROB-09) · the crash on a mouse move (ROB-05) ·
the 8-hour freeze (*ROB-06*) · a slow UI on large fleets (ROB-07, SP-07, MSC-02) · wrong states (STA-02, STA-06, STA-07,
STA-09) · hooks timing out (ROB-03) · Ctrl+G and PATH (ROB-02) · refused and garbled prompts (DRF-08, ROB-04) · Deactivate
and Restart unbinding tabs (TAB-01) · the tab strip (TAB-06, TAB-07, TAB-08) · closing a tab starting another claude
(TAB-04) · `/compact`, `/clear` and resume (STA-06, STA-10, TRN-07) · summaries (TRN-05, TRN-06) · drafts under the
fullscreen renderer (*DRF-01*, renderer lane) and Send now on a dormant tab (PQR-10).

**0.7.7** — New: Deactivate (TAB-01) · a portable copy installs like an app (INS-02) · `Agentmaster.exe` and the
forwarder (INS-09) · cross-window docking (TAB-05) · batch-closing a folder (TAB-03) · Transcript Followup (superseded:
no menu offers it since 0.7.9; TRN-03) · the unsent-draft pipeline (DRF-04, DRF-05, DRF-06, PQR-13) · the interrupt hold
(PQR-07) · the board's tag chips (MSC-01) · the toast's third line (DSP-02) · Skills Loaded and Copy Prompt (TRN-05) · the
"unavailable" cursor (DRF-02) · the color picker (TAB-09) · the updater's choices (INS-06) · the `EDITOR` default (MSC-07).
Fixes: three UI-freeze classes (*ROB-06*, ROB-10, MGR-06) · the tab-drag crash class (TAB-05 E1) · orphaned consoles
(ROB-01) · atomic, verified delivery (PQR-01, PQR-02, PQR-11, DRF-02) · stuck states (STA-04, STA-09) · draft clearing
(DRF-05) · a two-file `/handover` and the delete-after disarm (HND-02, HND-06).

**After 0.8.0 (NOT BUILT into a release)** — interrupted turns: Restart's question, the fork question and its stop
watch, their Telegram versions (INT-05–INT-07; 5bc91d3de) · a Restart in the middle of a turn asks "Restart interrupted /
uninterrupted", on the PC and in Telegram, and the AI search's fork tool asks through the model (INT-08, INT-06 E2,
INT-07 phase 4; 2026-11-06) · a turn that died on an API error is part of the same Restart / Fork choice, "uninterrupted"
taking the error back and "interrupted" taking it back too, then one Esc, so a regular interrupt replaces it (INT-09;
2026-11-06) · every restart and fork question reads "interrupted / uninterrupted", a fork of a turn the user interrupted
asks too (INT-10), and a fresh profile ships `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` (INT-11; 2026-11-06) · a turn that
dies on "Connection lost mid-response" is restarted by its window as "Restart uninterrupted", no question, no tab switch
(INT-12; 2026-11-08), and so is every other cut-off response — "The response stopped arriving", "Server error mid-response",
the "… Try again." ones (INT-12 phase 6, E3; 2026-11-10) — and every temporary API failure that outlived Claude Code's own
retries ("500 Internal server error", "Repeated 529 Overloaded errors", "Connection error.", …) after a back-off of 1, 5 and 15
minutes (INT-12 phase 7, E4; 2026-11-10), one series of 30 s … 10 min for 6 hours since 2026-11-25 (INT-12 phases 3, 4, 8) ·
a failed sign-in ("Not logged in · Please run /login" and its family) is restarted once the shared Claude login changes —
the login file's time, never its contents — at 30 s … 30 min, waiting for a sign-in while it has not (INT-12 phase 9;
2026-11-26) · a session whose last turn waited on background work a restart stopped ("Background shell command didn't finish
before the previous session ended") is sent "Resume" by its window through the agentmaster-link mod, what stopped handed to
the model as a system-reminder (INT-13; 2026-12-04) · a turn cut off again before its continuation wrote a reply, or with a
command typed over it, goes on after a restart like any cut-off turn (INT-15; 2026-12-24) · a Search
pick's menu by the session's state: Activate,
Wake, Go to topic (TGS-05; 380e86d64) · `agentmaster <verb>` answered by an unpackaged install's own exe, and the
release CLI on the right profile (CLI-02 phase 3, CLI-K2; 4950ece21) · the installer's edge cases (INS-01 E3–E6;
0139d2eb8 — the script on the branch; the app's embedded copy not built) · a side-panel card's dot is the tab strip's
status icon: the draft's three dots, the red unread ring, the cache-warm spark crown (SP-08; SIDE_PANEL.md §2g) · a
launch made on the Agent Manager page stays on the page and selects the new session there, and a launch from a tab is
selected on the page too (MGR-07; MGR-K1) · ONE click on the + card's Launch while its presets menu is open (SP-05
phase 5; SP-K1) · a Shift+Click on a tab starts its session in place and keeps the selection (TAB-01 phase 4; TAB-K4)
· a side-panel card menu's action (Move to Idle/Done, Esc, Show Transcript …) keeps that card selected and the list
where it was (SP-02 phase 8; SP-K3) · a reopened window's sessions and a Resume here keep their own Prompt Queue Runner
mode, an interrupt hold included (PQR-15 phase 2, PQR-07 E9, LIF-04 E1; PQR-K8) · the side panel's header is + · Sum · ⋯,
mirrored with the dock (⋯ · Sum · + docked left, ⋯ always at the window's edge), the ⋯ menu hanging from ⋯'s outer edge
and holding ⌖, the card scope, the card order, then the dock and the collapse (SP-10; SIDE_PANEL.md §2i) · the ⋯ menu's
last item, Settings, opens the Agent Manager's settings card over the tab on screen — the tab stays, the keyboard goes into
the card and back to the terminal, a tab switch leaves the card open on the Agent Manager page (SP-19; production 0.8.0.18
never opened it, the 2026-11-26 fix is not built) · the tab row ▾ menu's and the launcher footer's "Agentmaster settings"
open that same card in place, never the Agent Manager page, and close a Sessions browser in the way (SP-19 E7–E9) · Telegram's
`/enter` presses ONE Enter on the prompt waiting in the box, never into a menu, a dialog or an empty box (TGC-07;
MESSAGING.md §21.47) · a new thread's ➕ message adds more folders to the session, each sent as `/add-dir` with its answer
chosen before the session starts, and before its first prompt (TGS-06; MESSAGING.md §21.25.9) · a side-panel card's menu
pins it to the top of the list, right under Jump to Tab, with a pushpin on its band; a pin again brings it back to the top
(SP-11; SIDE_PANEL.md §2j) · a side-panel card's Open New Session Here and Fork session open the new tab right after the
card's tab, in the window that hosts it (SP-12; SIDE_PANEL.md §2k) · the side panel's funnel filters the cards — By Folder
through the `+` card's folder picker, By State, By Tag, Active within, four flags — from a panel that stays open while you
pick, with a chips row under the filter box only while a filter is on (SP-13; SIDE_PANEL.md §2l; no test written yet) · By
Folder… keeps its click and opens a submenu on hover: Pick…, then the folders picked before (the last on top, one list for
every window), each line turning its folder on or off for that window (SP-14; SIDE_PANEL.md §2l; no test written yet) · a
filter can be switched off without being dropped: a click on a chip pauses that one filter, Pause filter / Resume filter
before Clear pauses the whole row (the typed text too) and brings back what applied, dimmed chips stay in the row, and a
pick or typing resumes (SP-15; SIDE_PANEL.md §2l; no test written yet) · a collapsed side panel takes no column: its way
back — a 12 × 40 DIP leather card 80 DIPs down, the whole card the button (the strip until 2026-11-19) — floats over the
terminal's edge and hides itself, showing while the pointer is within 25 DIPs of it (only within 15 DIPs of the card
itself once the window's panel went unopened for more than 5 days of use), and a press near the edge that is
not on the card goes to the terminal (SP-16; SIDE_PANEL.md §2m, §2q, §2t) · a side-panel card's right-click menu has Filter › under
Tags — the card's folder and the folders above it, its state, its tags, its branch and its fork family (two new kinds of
filter), plus Pause filter / Resume filter and Clear — and a pick ADDS to the filter (since 2026-11-28; it started the
filter over with that one thing before), a checked line taking its pick out (SP-17; SIDE_PANEL.md §2l *A pick adds to
the filter*; no test written yet) · a click on that menu's Folder line itself picks the session's whole working
folder with its subfolders, and a tab's right-click menu has the same Filter › under its Tags, whose picks also bring the
side panel's cards on screen (SP-17 phases 10–11, TCM-10; SIDE_PANEL.md §2l; no test written yet) · the session menu
(a side panel card, a board card, a tree row) reads in the tab menu's order and gains Mark Unread, Open In Explorer and
Favorite, and a click on Deactivate itself — there and in the tab menu — parks that one tab (SP-02 phases 9–10, TCM-11;
AGENT_MANAGER.md *The session menu*, *Deactivating sessions*) · a click on Close itself, in the same menus, closes that
one tab with Close tab's own question first (SP-02 phase 11, TCM-13; AGENT_MANAGER.md *Closing sessions*) · a side-panel card's Rename opens a
floating rename card under the card — Enter renames, Esc cancels, a click outside renames — whose rename reaches the tab,
every window and the Telegram topic; it did nothing visible before (SP-18, SP-K4; SIDE_PANEL.md §2o; no test written yet) ·
**Rename Automatically** stands right below every menu's Rename (a tab, a side-panel card, a board card, a tree row, a Sessions
row): the AI writes the title from the conversation, and the title pulses on the tab and the cards until it is in (TCM-12;
AI_TITLES.md §13; no test written yet) · the side panel's header is a line of pictures: a magnifier hides the filter box, the
counts and the chips, so only the cards remain, while what they filter keeps filtering (SP-23); Closed steps on from open sessions
to open and closed, then to only closed ones (SP-24); a strip in the ⋯ menu shows or hides each button in every window, and ‹ ›
stand by the terminal, going to the tab you were at or, by a setting they share with the tab row's pair, to the tab on the left or
right (SP-25; SIDE_PANEL.md §2w, TAB_TRAIL.md *What a click on ‹ › does*) · a side-panel card says how many prompts wait in its
session's queue and whether they go by themselves or stand still, and that the last one failed; the funnel's By Queue section, a ⏳
circle on the counts line and the right-click menus filter by it (SP-26; SIDE_PANEL.md §2l *By Queue*; no test written yet) ·
every New Session Here… and Fork session… opens a dialog, with no submenu of models: the title — the user's own, or one of
three the AI suggests, ⟳ for new ones —, an optional first message that the session starts with, the model and the preset; the
fork dialog also holds the question about an unfinished turn (TCM-14, INT-06 phase 5; AI_TITLES.md §14) · the side panel always
shows the card of the tab on screen: a tab change glides the list to it and lights it up, it sticks to the edge it leaves by, and
it stands on top of the list while the typed text or a filter hides it (SP-03; SIDE_PANEL.md §2x).

**The regression base** — older behaviors the recent releases build on, covered because every new feature leans on
them: the /handover family (HND-01, HND-03, HND-04, HND-05, HND-07, HND-08), the Sessions browser (SES-01, SES-02,
SES-05, SES-06), Needs approval and long quiet work (STA-03, STA-05), drafts remembered (DRF-09), profiles (INS-10), the
workspace trust seed (MSC-09), the CLI (CLI-01, CLI-02), and claude's own life cycle in a tab — a launch, `/exit`, a
kill, Close and Resume here, a claude typed into a shell tab, a never-prompted session's restart, `/clear` — with the
runner around each edge (LIF-01–LIF-07, added 2026-10-24).

**Not covered here** (older than the range and unchanged by it): Codex's managed lifecycle, the per-tab badge's basics,
the Explorer tree, templates. They belong to the suite's later breadth (E2E_TESTING.md §11).

## Known defects the suite should show on its first day

| Id | What | Source |
|---|---|---|
| PQR-K1 | Send now re-sends a selected history row | read, 2026-10-21 (memory `prompt-queue-runner-study-2026-10-21`); a known-defect test since 2026-10-24 (`e2e/suites/test_prompt_queue_runner.py`) |
| PQR-K2 | Move up / down swap by raw queue index (history rows included) | read; a known-defect test since 2026-10-24 |
| PQR-K3 | The board's ⚙ sent/total counts history | read; a known-defect test since 2026-10-24 |
| PQR-K4 | Templates copy history and reach archived sessions | read; the history half a known-defect test since 2026-10-26 |
| PQR-K5 | Records the registry mints get only the cog's mode | read; a known-defect test since 2026-10-26 (an adopted session's send budget) |
| PQR-K8 | A reopened or resumed session loses its own runner mode: a window reopen, Resume here and a restore-fresh re-stamp the cog's default (a queue left Paused comes back Auto and goes by itself), and an interrupt hold is not saved at all — **fixed in code 2026-10-26** (NOT BUILT: the mode and its hold are kept per session; three `needs_fix` tests, not yet run on a build) | e2e suite, 2026-10-24 (probe `pqprobe1`; filed as a defect by the owner's rule of 2026-10-26: "we need the mode per session persisted") |
| PQR-K9 | A queued prompt holding right-to-left text (Hebrew) is never delivered: Claude Code draws such a line in visual order, the verified delivery's read-back of the box does not read like the prompt, and the delivery refuses it twice and marks it Failed (the reversed read-back also becomes the session's remembered draft) | e2e suite, 2026-10-26 (run `pqr5`; `e2e/suites/test_prompt_queue_runner.py`) |
| PQR-K10 | Up in the Prompt Queue's compose box recalls only the newest sent prompt: a second Up recalls it again (the recall's own text write likely resets the history walk: TextChanged is asynchronous) | e2e suite, 2026-10-26 (run `pqr5`; `e2e/suites/test_prompt_queue_runner.py`) |
| PQR-K11 | A queued prompt of ONE long line (2,000 characters) is never delivered: Claude Code collapses its paste to a bare `[Pasted text #1]`, which the delivery's paste-marker parser does not know (it wants `+M lines`), so the fill reads foreign and the prompt fails — **fixed in code 2026-11-02** (NOT BUILT into an install: DELIVERY.md §19, the send cycle around it §20; the old known-defect test failed on the build server's `b20261103-1` because the prompt was delivered; now a `needs_fix` test) | e2e suite, 2026-10-26 (run `pqr6`; `e2e/suites/test_prompt_queue_runner.py`); on the release it failed every long Telegram message and voice note on one line (2026-11-02/03) |
| PQR-K12 | A queued `/add-dir` for a folder outside the session's folder is given up before its dialog shows: the delivery's CR and the Enter-retry watchdog's three presses leave the command in Claude Code's box, the watchdog marks it Failed and pauses the runner, and the echo of the command that then runs is never matched | e2e suite, 2026-10-26 (runs `pqr6`, `pqr7`; intermittent: run `pqr8` delivered it, so no test yet) |
| PQR-K13 | An error pauses the runner for good: a failed turn, or a turn an app restart cut off, leaves the session's runner Paused after the session works again, and its queue stands still — **fixed in code 2026-12-25** (NOT BUILT: DELIVERY.md §22; four `needs_fix` tests, not yet run on a build) | the owner, 2026-12-25 ("autorunner sometimes just goes to paused") |
| PQR-K14 | A draft queued from a tab keeps only the label of its long paste (`[Pasted text #4 +8 lines]`): the text is lost, or the message arrives with other words than were sent and is judged lost, which pauses the runner — **fixed in code 2026-12-25** (NOT BUILT: PENDING_INPUT.md §8f, DELIVERY.md §22; unit tests only) | the owner, 2026-12-25 ("i lost a message"); read before, PENDING_INPUT.md §8e |
| TGT-K1 | A session's topic the user deleted is never made again | MESSAGING.md §21.21 |
| TGT-K2 | A send that gets no answer is lost | MESSAGING.md §21.21 |
| TGC-K1 | `/newsession` / `/forksession` take any text as the model | MESSAGING.md §21.21; memory `telegram-remote-launch-bugs` |
| TGC-K2 | A new thread's held messages replay as topic commands (0.8.0: to verify) | MESSAGING.md §21.21 |
| TRN-K1 | A board / tree sort click reverts the summary panel's dragged size | read, 2026-10-05; still in the code |
| TRN-K2 | A ▸ jump in the side panel's peek mode scrolls a hidden tab | read, 2026-10-05 |
| DSP-K1 | A portable / per-user install shows no session toast; its clicks would do nothing | probe, 2026-09-27 |
| CLI-K1 | The dev alias's CLI crashes on every real verb (Debug build, Control Flow Guard) | measured, CLI.md §11 |
| CLI-K2 | An unpackaged release CLI reads the DEV profile — **fixed in code** by 4950ece21, verified on the test build 0.8.1.1 (run `fixall-0811`; not in a release) | measured, CLI.md §11 |
| CLI-K3 | A CLI request whose verb is in quotes, in capitals, after `--profile` or mistyped opens a window with a tab that tries to run it; the caller reads nothing, exit code 0 — **fixed in code 2026-12-25** (CLI.md §2d; a `needs_fix` test, not yet run on a build) | the owner, 2026-12-25 (54 windows in six days from one plugin), then a QA of `x20261225-2` |
| CLI-K4 | The CLI's state is not the app's: Waiting for you, an API error and background work read Idle, `show --wait` answers 0 for a failed turn — **fixed in code 2026-12-25** (CLI.md §6; two `needs_fix` tests, not yet run) | CLI.md §11 since 2026-09-29; the same QA |
| CLI-K5 | Wrong flag values are read as "no filter" with exit code 0, `--profile <typo>` creates the folder — **fixed in code 2026-12-25** (CLI.md §5; a `needs_fix` test, not yet run) | measured 2026-10-09, CLI.md §11; the same QA |
| CLI-K6 | In an unpackaged install PowerShell captures nothing from `agentmaster <verb>` — **fixed in code 2026-12-25** (the zips ship `agentmaster.com`, CLI.md §2a; a `needs_fix` test, not yet run) | measured 2026-10-23; the same QA |
| MGR-K1 | A session launched from the Agent Manager page is not selected on the page (Home offers no way back) until a tab switch — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (run `fixall-0811`; MGR-07; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_manager_page.py`) |
| SP-K1 | The + card's Launch needs a second click while its presets menu is open (the page's own Launch takes one) — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (run `fixall-0811`; SP-05 phase 5; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_side_panel.py`) |
| SP-K4 | A side panel card's Rename does nothing visible: it opens the Explorer tree's editor on the hidden Agent Manager page — **fixed in code 2026-11-18** (NOT BUILT: a floating rename card under the card, SIDE_PANEL.md §2o; SP-18; no test written yet) | the user's report, 2026-11-18 |
| TCM-K1 | A blank tab rename leaves the tab showing Claude Code's own terminal title (the session keeps its title) | e2e suite, 2026-10-23 (`e2e/suites/test_tab_menu.py`) |
| TCM-K2 | Tags from the tab menu leaves the keyboard in the terminal (typed text and Esc reach claude) — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (run `fixall-0811`; TCM-05 phase 5; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_tab_menu.py`) |
| TAB-K1 | A window close can save its Claude tabs as plain shell tabs (an autosave still pending at the close fired after the teardown archive) — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (run `fixall-0811`: 9 of 9; TAB-10 E2, E3; not in a release) | e2e suite, 2026-10-23 (seen once, then reproduced on 0.8.0: 3 of 9 closes in the first sweep, 6 of 9 in run `nf-080`; `e2e/suites/test_workspace.py`) |
| TAB-K3 | The quit confirmation ("Do you want to close all windows?") is invisible to UI Automation — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (runs `fixall-0811`, `fixall-0811b`; every page dialog is built in code: a declared one was shown nested in the page, not as a window-level popup, so the driver — and a screen reader looking for the window's dialog — did not find it; TAB-10 phase 3; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_accessibility.py`) |
| A11Y-K1 | Agentmaster's own surfaces say little to UI Automation: the cog, the compose icons, ⋯ and every board card and tree row have no name, nothing has a stable id, and a card's selection, a tab's selection pill, an unread ring or an unsent draft are pixels only (a screen reader cannot tell them; the suite read them from side effects) — **fixed in code 2026-10-23** (AgentAutomation.h: names, `am.*` AutomationIds, item status — [`../E2E_TESTING.md`](../E2E_TESTING.md) §6.3 "As built"; verified on the test build 0.8.1.1, run `fixall-0811`; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_accessibility.py`) |
| A11Y-K2 | UI Automation's hit test (ElementFromPoint — a screen reader's mouse and touch exploration) passes through every ContentDialog to the terminal behind it, a dialog built in code included; the tree walk and the keyboard reach the dialog | e2e suite, 2026-10-23 (`e2e/suites/test_accessibility.py`, `probe_dialogs.py`) |
| TAB-K4 | Shift+Click on a parked tab switches to it instead of starting it in place (its menu item names the gesture) — **fixed in code 2026-10-23**, verified on the test build 0.8.1.1 (run `fixall-0811`; TAB-01 phase 4; not in a release) | e2e suite, 2026-10-23 (`e2e/suites/test_tab_lifecycle.py`) |
| TAB-K5 | A reopen with a shell tab in the window starts the last Claude tab even when another Claude tab was focused (TAB-K2's mechanism; with a SHELL focused it is a feature) | e2e suite, 2026-10-23 (`e2e/suites/test_tab_menu.py`) |
| ROB-K1 | A reader holding `sessions.json` makes the save fail, with or without delete sharing (measured 2026-10-23: the app's replace fails while any handle is open), and nothing re-saves until the next change. **Fixed by the fleet store (SESSIONS_STORE.md, 2026-11-20; not in a release yet):** the sessions are committed to `sessions.db`'s WAL, which no reader blocks | e2e suite, 2026-10-23 (`e2e/suites/test_robustness.py`) |
| STA-K1 | A claude that ends without its SessionEnd never reads Done; killed mid-turn, or within ~2 s after a turn, it reads **Running** for good (its last `busy` heartbeat outlives the process and the scanner's "work outlived the turn" rule trusts it); `/exit` on a busy PC whose SessionEnd hook is cancelled stays Waiting | e2e suite, 2026-10-23 (`e2e/suites/test_session_state.py`) |
| STA-K5 | Esc before any output takes no interrupt hold (Claude Code writes no interrupt marker for it): once the status has settled, the runner sends the next queued prompt around the user's prompt, which Claude Code put back in the box; every other Esc parks the runner until the user's next message | e2e suite, 2026-10-24 (probe `stprobe5`; `e2e/suites/test_session_state.py`) |

**Checked both ways (2026-10-23).** Every defect fixed in code (MGR-K1, SP-K1, TCM-K2, TAB-K1, TAB-K3, A11Y-K1,
TAB-K4, CLI-K2) has a `needs_fix` test that asserts the CORRECT behavior, and each was run on both builds. On 0.8.0
every one fails on its defect (runs `nf-080`, `nf-080b`; TAB-K1's sweep on 6 of its 9 moments — the defect is a race,
which is why it is a sweep). On the test build 0.8.1.1 — a purged Release build whose `src/` equals HEAD a65c6ac9a,
zipped and run only in a claude-fleet desktop, never installed on this PC — every one passes (runs `fixall-0811`,
`fixall-0811b`). The open defects the suite found (TCM-K1, ROB-K1, TAB-K5, A11Y-K2) keep a known-defect test that
asserts TODAY's wrong behavior; each passes on both builds, so none of the fixes touched them. The defects found by
reading or measuring (TGT-K1–K2, TGC-K1–K2, TRN-K1–K2, DSP-K1, CLI-K1) have no test yet; PQR-K1–K3 got
known-defect tests on 2026-10-24, PQR-K4 (its history half) and PQR-K5 on 2026-10-26, beside PQR-K9–K12,
which the runner's edge cases found. PQR-K8 (fixed in code 2026-10-26) has three `needs_fix` tests, which wait for a
build: on 0.8.0 they should fail on the defect.

**Reclassified.** TAB-K2 — a reopen whose focused tab was a shell starts a Claude tab: the LAST restored one ("the
first" as filed, measured with one Claude tab) — is a FEATURE, not a defect (the user's decision of 2026-10-23, the
day the suite filed it): TAB-10 E1 expects it, and
`e2e/suites/test_tab_menu.py::test_a_shell_focused_reopen_starts_the_last_claude_tab` proves it
([07-tabs-park-close-dock.md](07-tabs-park-close-dock.md) *Reclassified: not defects*). SP-K2 — with Sum off, a
side-panel card's hover opens no rich card (the tab's hover does) — is a FEATURE too (the user's ruling of
2026-10-24): SP-04 phase 2 expects it, and `e2e/suites/test_side_panel.py::test_sum_off_card_hover_opens_no_rich_card`
proves it ([02-side-panel.md](02-side-panel.md) *Reclassified: not defects*; on the user's own PC the card does open,
and its wheel works on the card itself since 2026-11-19 — SP-K2's note there). STA-K2, STA-K3 and STA-K4 — a
status that lags ~20–30 s behind a change Claude Code made without telling (Esc before any output, the end of a
manual `/compact`, a blocking Stop hook's continuation) — are ACCEPTED DELAYS (the user's ruling of 2026-10-24:
"no reason to worry for 30s-ish status update delay. We sometimes use that delay for safety of pilot autorunner to
not spam a mistake sent during status change"): bounded tests replace their known-defect tests, and the runner's
side is measured ([05-session-state.md](05-session-state.md) *Reclassified: accepted delays*). PQR-K6 and PQR-K7,
which the runner's suite filed on 2026-10-24, are the owner's accepted behavior (the ruling of 2026-10-26):
Restart session starting no settle window — the prompt held while claude was gone goes once the restarted claude's
box is back — is ACCEPTED ("what we have now is okay"), and `/clear` leaving the tab's queue with the old,
archived conversation is a FEATURE ("no don't follow tab across /clear"); their known-defect tests became
feature tests (`e2e/suites/test_prompt_queue_runner.py::test_restart_session_sends_a_held_prompt_once_its_box_is_back`,
`…::test_clear_leaves_the_tabs_queue_with_the_old_conversation`; [03-prompt-queue-runner.md](03-prompt-queue-runner.md)
*Reclassified: accepted behavior*).

## Where the documents disagree with the code (found while writing)

- **The Waiting-for-you timeout's default** is **4320 minutes (3 days)** in `SessionModels.h`
  (`waitingForYouTimeoutMinutes{ 4320 }`), and the cog's slider runs to 7 days; CLAUDE.md said "a 1m–3d slider … default
  60 = 1h" (corrected in 8072d5188). The flows use the code's default (STA-01).
- **The queue history's origin pill** reads **`auto`** (blue) for a prompt the runner sent, not `flight`
  (`AgentManagerContent.AutoTesting.cpp`); CLAUDE.md said "flight" (corrected in 8072d5188), and a comment there still
  does.
- **MESSAGING.md §21.19, §21.20, §21.22, §21.23 and §21.25, and SESSIONS.md §9.15** still carry "NOT BUILT yet" in their
  headings although 0.8.0 shipped them (the status note at the top of MESSAGING.md says to read such markers as older
  than the builds; §21.19 / §21.20 / §9.15 were found by the 2026-10-23 Search study in the project catalog).
- **MESSAGING.md §21.20 says the shared session index is read when the bot starts;** the code reads it at the first
  Search request of a run (the bridge is made lazily) — production's first request of 2026-10-23 waited 31 s (TGS-01 E4).
- **NOTIFICATIONS.md §9.7** still says the preview frame is "NOT BUILT; never run against a real Agentmaster window";
  it shipped in 0.7.9 (production 0.6.8.19).
- **SESSIONS.md §1**'s toolbar line names an "Archived" button that FAVORITES.md removed.

## The suite that runs these flows

The executable suite is [`e2e/`](../../../e2e/README.md) (the scripted model, the driver and its page objects, the
fixtures, the guest runner, the host orchestrator). Each test is marked with its flow (`@pytest.mark.flow("…")`).
Status on 2026-10-23 against the published 0.8.0 portable build and Claude Code 2.1.291 in a claude-fleet Windows 11
desktop: **49 of 49 tests pass in 37 min** (the suite of e80dfb1e5); a known-defect test passes while its defect
exists. A `needs_fix` test proves a fix that no release holds yet, so it fails on 0.8.0 by design (deselect those
tests there with `-m "not needs_fix"`). A TEST build of 4a889f147 with MGR-K1's and SP-K1's fixes passed all 41
tests of the suites of 7af52f8ed, its three new `needs_fix` tests included, and all 28 tests of the tab life cycle,
robustness and tab menu suites of e80dfb1e5 (the Deactivate scopes test on a rerun, once its own shell count stopped
counting a hook forwarder; [`../E2E_TESTING.md`](../E2E_TESTING.md) status).

**Later the same day the suite had 67 tests**, and all 67 pass on the test build 0.8.1.1 — a purged Release build
whose `src/` equals HEAD a65c6ac9a, so it holds every fix of 2026-10-23 (MGR-K1, SP-K1, TCM-K2, TAB-K1, TAB-K3,
A11Y-K1, TAB-K4, CLI-K2) — in a claude-fleet desktop: run `fixall-0811` (65 tests in 63 min: 63 passed; the two
failures were test versions since corrected — the quit test's hit-test check, now A11Y-K2's own test, and a TAB-K2
test that expected the FIRST Claude tab to start) and run `fixall-0811b` (the corrected two, A11Y-K2's and TAB-K5's
new known-defect tests and the dialog probe: 5 of 5). On 0.8.0 every `needs_fix` test fails on its defect (runs
`nf-080`, `nf-080b`) and the new tests pass (`nf-080b`, `nf-080c`): the defects table above, *Checked both ways*.

**The session-state suite** (2026-10-23, `test_session_state.py`, 29 tests written from three probe rounds of
Claude Code 2.1.291's own events — [05-session-state.md](05-session-state.md) "Claude Code's events, measured"): with
the smoke test, 30 of 30 pass on the published 0.8.0 in 20.5 min (run `sta-final2`); its four known-defect tests
(STA-K1–K4) assert today's wrong behavior and fail once each is fixed. On 2026-10-24 STA-K2–K4 became accepted delays
(bounded tests, `ACCEPTED_LAG_S`) and the suite grew by 19 tests (22 cases; INT-01 in `test_interrupted_work.py`)
from two more probe rounds (`stprobe4`, `stprobe5`): with the smoke test, 49 of 52 passed in 61.8 min (run `stcov1`),
and the three that failed on timing they had not allowed for passed once fixed (run `stcov2`); its known-defect
tests are now STA-K1 and STA-K5.

**The Prompt Queue Runner and Claude's life cycle** (2026-10-24, `test_prompt_queue_runner.py`, 26 tests, and
`test_claude_lifecycle.py`, 7 tests — [03-prompt-queue-runner.md](03-prompt-queue-runner.md) "Measured",
[24-claude-lifecycle.md](24-claude-lifecycle.md)), written from a probe round (`pqprobe1`) at the production timings:
on the published 0.8.0, 25 passed in the full run (`pqr1`: with the smoke test 26 of 34 in 68.7 min), and the 8 that
failed — five waited for runner reasons that are never written (nothing asks the runner while a session runs, needs
approval, reads Error or Done, or is Paused), two marked the log too late or read a record the restore drops, one
lost its fixture's Launch click — passed once corrected (run `pqr2`: 9 of 9 with the smoke test in 19.1 min). Its five
known-defect tests reproduce on 0.8.0: PQR-K1–K3 (read in the code on 2026-10-21) and PQR-K6, PQR-K7 (found by the
probe). On 2026-10-26 the owner ruled on the probe's findings: PQR-K6 is accepted and PQR-K7 a feature (their tests
became feature tests), and the runner's mode is per session and persisted — PQR-K8, fixed in code, NOT BUILT. The
suites are now 27 and 8 tests; three of them are `needs_fix` tests for PQR-K8 that no build has run yet (on 0.8.0
they should fail on the defect).

**The Prompt Queue Runner's edge cases** (2026-10-26, `test_prompt_queue_runner.py`, 49 more tests: 76 in all) cover
the PQR flows' remaining phases and edge cases that a mock and the driver can reach (the coverage rows below; what is
left is listed under them). On the published 0.8.0 the first run (`pqr5`) passed 38 of 46 in 84.2 min; the eight
that failed were two defects (PQR-K9, PQR-K10), two more found once their tests were corrected (PQR-K11, PQR-K12),
a one-off UI Automation timeout, and tests whose assumptions the runs corrected (Claude Code asks "Switch model?" only
for a conversation's first switch; `/add-dir` asks only for a folder outside the workspace; a quit that cuts a turn
makes Claude Code continue it on resume; a driver wait read a dying window as open; a 200 ms terminal-text poll
stalled the app's UI thread) — reruns `pqr6`–`pqr8`.

| Flow | Automated | Tests (`e2e/suites/`) |
|---|---|---|
| F-S | the fixture on every surface | `test_smoke.py` |
| MGR-01 | phases 1–3, E1 | `test_manager_page.py::test_open_the_page_and_leave_it` |
| MGR-02 | phases 1–4, E1 | `…::test_home_turns_into_the_way_back`, `…::test_double_click_home_opens_the_page_and_stays` |
| MGR-03 | phases 1–4 (phase 2's restart too) | `…::test_closing_the_last_tab_keeps_the_window_on_its_page`, `…::test_a_page_only_last_window_is_not_reopened`, `…::test_deactivating_the_focused_tab_shows_the_page_first`, `test_tab_lifecycle.py::test_a_second_window_left_without_a_tab_closes_itself`, `…::test_closing_the_focused_tab_never_starts_a_dormant_one` |
| MGR-04 | phases 1–2 | `…::test_alt_left_and_ctrl_home_are_windows_terminals` |
| MGR-05 | phases 1, 3, 4; the board follows the state | `…::test_linked_lenses`, `…::test_board_follows_the_session_state` |
| MGR-07 | phases 1–6 (`needs_fix`: a build with MGR-K1's fix) | `…::test_a_launch_from_the_page_stays_on_the_page`, `…::test_a_plus_card_launch_follows_where_the_user_looks` |
| SP-01 | phases 1, 3, 4 | `test_side_panel.py::test_panel_lists_this_windows_sessions` |
| SP-02 | phases 1–5 | `…::test_follow_peek_and_jump`, `…::test_card_context_menu` |
| SP-03 | phases 1–6 (`needs_fix`: a build with the card of the tab on screen always in view — SP-F9; written 2026-12-26, never run; the light is pixels only; phase 5 types a text and picks no filter) | `…::test_the_tabs_card_stays_in_view` |
| SP-04 | phases 1–2 (phase 2: no rich card on a card's hover — SP-K2, a feature since 2026-10-24) | `…::test_sum_off_lets_the_cards_fill_the_panel`, `…::test_sum_off_card_hover_opens_no_rich_card` |
| SP-05 | phases 1, 3, 4, 5, E3 (phase 5: `needs_fix`, a build with the launcher panel — TAB-12; its SP-K1 test of the card's old hover menu was replaced 2026-11-14) | `…::test_plus_launcher_card`, `…::test_plus_card_launch_has_no_hover_menu_and_takes_one_click` |
| TAB-12 | phases 1–6 (`needs_fix`: a build with the launcher, 2026-11-14; written then, never run) | `test_launcher.py::test_strip_plus_opens_the_launcher_on_the_focused_tab`, `…::test_ctrl_shift_t_opens_the_launcher`, `…::test_kind_chip_opens_a_shell_and_is_remembered` |
| SP-06 | phases 3–5 (through the ⋯ menu on a build that has it, the 0.8.x buttons otherwise) | `…::test_collapse_and_dock`, `…::test_panel_state_survives_a_restart` |
| SP-10 | phases 1–7, E4 (`needs_fix`: a build with the ⋯ menu's 2026-11-04 shape — the mirrored line, the menu on ⋯'s outer edge, the dock below the separator — SP-F1; a 2026-11-03 build fails phases 1, 2 and 6; since 2026-11-20 phase 2's list ends with Settings, SP-F5, so a build before that fails phase 2; since 2026-11-24 Sessions… stands right above Settings, SP-F7, so a build before that fails phase 2 too; since 2026-12-25 the line has eight buttons and the menu the strip, ‹ › go to and the Keep awake row, SP-F8, so a build before that fails phases 1 and 2; since 2026-12-26 phase 5 reads ⌖ by its new key, SP-F9, so a build before that fails it) | `…::test_more_menu_holds_the_header_controls` |
| SP-19 | phases 1–5 (`needs_fix`: a build with ⋯ ▸ Settings over the tab — SP-F5; written 2026-11-20, never run; phase 3's Tab cycling and phase 5's kept field edit are not automated) | `…::test_more_menu_settings_opens_over_the_tab` |
| SP-20 | phases 1–3 (`needs_fix`: a build with ⋯ ▸ Sessions…, the tab row ▾ menu's item copied right above Settings — SP-F7; written 2026-11-24, never run; phase 1's 3 s tip and the hooks.log lines are not checked) | `…::test_more_menu_sessions_opens_the_browser` |
| SP-23 | phases 1–5 (`needs_fix`: a build with the header in pictures — SP-F8; written 2026-12-25, never run; the window's own record in phase 3 is not read) | `…::test_search_button_hides_the_box_and_keeps_filtering` |
| SP-24 | phases 1–4 (`needs_fix` SP-F8; written 2026-12-25, never run; the ✕'s colors are pixels only: the item status is read) | `…::test_closed_button_steps_through_three_views` |
| SP-25 | phases 1–5 (`needs_fix` SP-F8; written 2026-12-25, never run; phase 1's tips are not checked) | `…::test_header_buttons_can_be_hidden_and_the_arrows_step` |
| SP-11 | phases 1–5 (`needs_fix`: a build with Pin to Top — SP-F2; written 2026-11-06, never run) | `…::test_pin_to_top` |
| SP-12 | phases 1–2 (`needs_fix`: a build where a card's Open New Session Here / Fork session open next to its tab — SP-F3; written 2026-11-07, never run) | `…::test_card_menu_opens_next_to_its_tab` |
| SP-16 | phases 1–6 (`needs_fix`: a build with the collapsed LEATHER CARD — SP-F6, 2026-11-20; it replaced the self-hiding strip's SP-F4 test of 2026-11-12; never run; phase 5 only when the window leaves room at its left) | `…::test_collapsed_strip_hides_itself` |
| TCM-01 | phases 1–3, E1 | `test_tab_menu.py::test_menu_fits_the_tab`, `…::test_triage_item_follows_the_state` |
| TCM-02 | phases 1–3 | `…::test_position_decides_what_is_enabled` |
| TCM-03 | phases 1–2, E2, E3; TCM-K1 | `…::test_rename_renames_the_session_everywhere`, `…::test_restart_restores_the_renamed_tab_dormant`, `…::test_known_defect_blank_rename_shows_claudes_own_title` |
| TCM-04 | phases 1–7 | `…::test_copy_puts_the_sessions_facts_on_the_clipboard` |
| TCM-05 | phases 1–5 (phase 5: `needs_fix`, a build with TCM-K2's fix) | `…::test_show_transcript_mark_unread_favorite`, `…::test_open_in_explorer_opens_the_folder`, `…::test_tags_from_the_tab_menu_take_the_keyboard` |
| TCM-06 | phases 1–3 | `…::test_move_tab_reorders_the_strip`, `…::test_move_tab_to_new_window` |
| TCM-07 | phases 1–4, E1 | `…::test_fork_session_branches_the_conversation`, `…::test_new_session_here_starts_a_fresh_session`, `…::test_fork_on_a_model_and_on_a_specified_model` |
| TCM-08 | phases 1–2 | `…::test_restart_session_resumes_the_same_conversation` |
| TCM-09 | phases 1–5 | `…::test_close_tab_asks_and_keeps_the_session`, `…::test_close_other_tabs_asks_once`, `…::test_triage_item_follows_the_state` |
| TCM-11 | phases 1, 2, 4 (`needs_fix` TCM-F1: a build since 2026-11-14; written 2026-12-24, never run) | `…::test_click_on_deactivate_parks_this_tab` |
| TCM-12 | phases 2 and 5 (`needs_fix` TCM-F4: a build that asks for several titles at once; written 2026-12-25, never run) | `…::test_rename_automatically_again_takes_the_next_title` |
| TCM-13 | phases 1–3, E1; SP-02 phase 11 (`needs_fix` TCM-F2: a build with Close's own click; written 2026-12-24, never run) | `…::test_click_on_close_closes_this_tab`, `test_side_panel.py::test_card_menu_close_line_closes_the_cards_tab` |
| TCM-14 | phases 1–7 (`needs_fix` TCM-F3: a build with the launch dialogs; written 2026-12-25, never run; phase 5's second ⟳: TCM-F4; phase 7 is INT-06's phase 5 with "Fork uninterrupted") | `test_launch_dialogs.py::test_fork_dialog_of_a_session_at_rest`, `…::test_fork_with_a_title_and_a_first_message`, `…::test_new_session_card_from_a_menu`, `…::test_a_message_the_command_line_cannot_carry`, `…::test_refresh_brings_three_titles`, `…::test_refresh_goes_on_in_the_same_conversation`, `…::test_typed_text_survives_a_click_outside`, `…::test_a_forks_message_waits_for_the_turn` |
| TAB-01 | phases 1–4, E4, E7, E8 (E8 in the scopes test; phase 4's Shift+Click on the tab: `needs_fix`, a build with TAB-K4's fix) | `test_tab_lifecycle.py::test_deactivate_parks_the_session_and_a_click_wakes_it`, `…::test_a_parked_tab_starts_in_place_and_survives_a_restart`, `…::test_shift_click_on_a_parked_tab_starts_it_in_place` |
| TAB-02 | phases 1–6, E1, E3; phases 7–8 and E1's idle gate (`needs_fix` TAB-F1: 0.8.1 holds it); phases 9–10 and E1's Waiting-for-you gate (`needs_fix` TAB-F2, NOT BUILT: no build has run them) | `test_tab_lifecycle.py::test_deactivate_scopes`, `…::test_deactivate_all_idle_tabs`, `…::test_deactivate_idle_tabs_asks_which_windows`, `…::test_deactivate_all_waiting_tabs`, `…::test_deactivate_waiting_tabs_asks_which_windows` |
| TAB-03 | phases 3–5, E1, E5 (phases 1–2: TCM-09's tests) | `test_tab_lifecycle.py::test_unfavorite_and_close`, `…::test_close_of_same_folder_across_windows` |
| TAB-04 | phase 2 (both branches) | `test_tab_lifecycle.py::test_closing_the_focused_tab_never_starts_a_dormant_one` |
| TAB-10 | phases 1–3, E1 (TAB-K2, a feature since 2026-10-23), E4 (TAB-K5; TAB-K1 is named by the restart test's record check); phase 3's quit confirmation read by UI Automation (`needs_fix`, a build with TAB-K3's fix) | `test_workspace.py::test_close_all_windows_keeps_the_claude_tab`, `test_tab_menu.py::test_restart_restores_the_renamed_tab_dormant`, `…::test_a_shell_focused_reopen_starts_the_last_claude_tab`, `…::test_known_defect_a_claude_focused_reopen_also_starts_the_last_claude_tab` (E4, TAB-K5), `test_accessibility.py::test_the_quit_confirmation_is_readable` |
| TAB-10 E2, E3 / TAB-K1 | the fix's own checks (`needs_fix`): Close Window right after a tab switch, swept over 5 moments, and on one of two windows over 4 | `test_workspace.py::test_a_close_right_after_a_tab_switch_keeps_the_claude_tabs`, `…::test_closing_one_of_two_windows_keeps_its_claude_tab` |
| A11Y-K1 / TAB-K3 | the fixes' own checks (`needs_fix`), MGR-05 phase 2 among them (the selection on every surface and the tab's pill, read from item status) | `test_accessibility.py::test_the_selection_is_readable_on_every_surface`, `…::test_the_large_paste_warning_is_readable`, `…::test_the_page_names_its_glyph_buttons_and_cards`, `…::test_the_tab_says_its_session_state`, `…::test_known_defect_a_hit_test_passes_through_a_dialog` (A11Y-K2) |
| STA-01 | phases 1–3, 5, E1 (the Waiting-for-you timeout: a read session decays to idle, an unread one waits until it is read), E2, E3 (phase 4, the unread ring: DSP) | `test_session_state.py::test_turn_reads_running_then_waiting_with_no_blip`, `…::test_turn_under_two_seconds_settles_to_waiting`, `…::test_type_ahead_is_absorbed_into_the_running_turn`, `…::test_exit_reads_done`, `…::test_a_read_session_decays_to_idle_after_the_waiting_timeout`, `…::test_an_unread_session_keeps_waiting_past_the_timeout_until_read` |
| STA-02 | no blip while a turn is held 10 s (not the 20-prompt sample) | `…::test_turn_reads_running_then_waiting_with_no_blip` |
| STA-03 | phases 1–2, E3 | `…::test_question_reads_needs_approval_until_answered`, `…::test_permission_prompt_reads_needs_approval` |
| STA-04 | phases 1–2, E1 (a `retry-after` waited out too), E2 (a cut, a server error mid-stream), E4, E6, E8 (429 and 500 that Claude Code will not retry), E9 (a stream gone silent) | `…::test_final_api_error_reads_error_with_its_message_and_recovers`, `…::test_retried_overload_never_reads_error`, `…::test_stream_cut_mid_response_reads_error`, `…::test_server_error_mid_stream_reads_error`, `…::test_model_not_found_reads_error`, `…::test_repeated_overload_reads_error`, `…::test_a_retrying_request_reads_running_until_esc`, `…::test_an_api_error_claude_code_will_not_retry_reads_error_at_once`, `…::test_a_rate_limit_retry_after_is_waited_out_running`, `…::test_a_stream_that_goes_silent_reads_running_then_error` |
| STA-05 | phases 1, 3, E1 (a background shell) | `…::test_a_long_tool_call_stays_running`, `…::test_background_agent_that_keeps_working_relights_running`, `…::test_a_background_shell_that_outlives_its_turn_relights_running` |
| STA-06 | phase 1 (STA-K3, an accepted delay: bounded), phase 2 | `…::test_compact_settles_waiting_within_the_accepted_lag`, `…::test_auto_compaction_mid_turn_keeps_running` |
| STA-07 | phases 1–4 (killed and quit), E1, E4 (a question open at the crash), E5 (Deactivate; Restart reads running throughout) | `…::test_a_turn_cut_off_by_the_app_ending_reads_error_then_the_restore_wake_continues_it`, `…::test_a_question_open_at_a_crash_reads_error_then_is_asked_again`, `…::test_deactivate_mid_turn_reads_error_and_activate_continues_the_turn`, `…::test_restart_session_mid_turn_continues_the_turn_running` |
| STA-08 | phases 1–2 (a `claude --resume` typed into a shell tab: one host, one card; a turn in either tab moves the state) | `…::test_one_conversation_in_two_tabs_keeps_one_host` |
| STA-09 | phases 2–3 (a 3.2 MB transcript of its own, one line over 1 MiB, read after a restart) | `…::test_a_multi_megabyte_transcript_reads_right_after_a_restart` |
| STA-10 | phase 1 | `…::test_clear_keeps_the_tab_managed_on_the_new_conversation` |
| STA-11 | E3 (STA-K1) | `…::test_known_defect_a_killed_claude_keeps_reading_running` |
| STA-12 | phases 1–2, E1 (STA-K2, an accepted delay: bounded; the runner's side: STA-K5), E3 | `…::test_esc_mid_stream_reads_waiting_and_holds_the_runner`, `…::test_esc_during_a_tool_reads_waiting`, `…::test_esc_before_any_output_settles_waiting_within_the_accepted_lag`, `…::test_known_defect_esc_before_any_output_takes_no_interrupt_hold`, `…::test_esc_on_a_question_reads_waiting_and_holds_the_runner`, `…::test_esc_on_a_permission_prompt_reads_waiting_and_writes_nothing` |
| STA-13 | phases 1–2 (phase 2: STA-K4, an accepted delay: bounded; the runner sends nothing into the continuation) | `…::test_background_bash_completion_starts_a_turn_nobody_typed`, `…::test_a_blocking_stop_hooks_continuation_reads_running_within_the_accepted_lag`, `…::test_the_runner_sends_nothing_into_a_blocked_stops_continuation` |
| STA-14 | phases 1–4, E2 | `…::test_max_tokens_continuation_stays_running`, `…::test_refusal_retried_once_then_answered_never_reads_error`, `…::test_refusal_twice_reads_error`, `…::test_prompt_too_long_compacts_and_continues`, `…::test_prompt_too_long_that_compaction_cannot_fix_reads_error` |
| STA-15 | phase 1 | `…::test_model_switch_dialog_changes_no_state` |
| STA-16 | phase 1 | `…::test_state_follows_with_every_hook_disabled` |
| INT-01 | phases 1–3 (a connection lost after a tool result; Restart session rewinds, and the turn goes on) | `test_interrupted_work.py::test_restart_session_continues_a_turn_that_died_on_an_api_error` |
| INT-04 | phases 1, 3, 4 in one window (a cut-off turn woken after a kill or a quit) | `test_session_state.py::test_a_turn_cut_off_by_the_app_ending_reads_error_then_the_restore_wake_continues_it` |
| PQR-01 | phases 1–5 (the settle from the queue time, the badge's `⏳1` and `settling`, one verified delivery, the `auto` row), E1 (an invisible character cleaned, the send not cancelled), E2 (an emoji intact; Hebrew: PQR-K9), E3 (line breaks kept in one message, recorded once), E4 (2,000 characters whole, on 40 lines and, since PQR-K11's fix, on one line), E5 (an empty box queues nothing), E6 (queued while a turn runs: its end, then the settle) | `test_prompt_queue_runner.py::test_a_queued_prompt_waits_out_the_settle_window_and_is_delivered_once`, `…::test_an_invisible_character_is_cleaned_and_the_prompt_still_goes_once`, `…::test_an_emoji_prompt_arrives_intact_and_is_recorded_once`, `…::test_a_multi_line_prompt_goes_as_one_message_and_is_recorded_once`, `…::test_a_long_multi_line_prompt_goes_whole_as_one_message`, `…::test_add_to_queue_with_an_empty_box_queues_nothing`, `…::test_a_prompt_queued_while_a_turn_runs_waits_for_its_end_then_the_settle`, `…::test_known_defect_a_queued_prompt_with_hebrew_is_never_delivered` (PQR-K9), `…::test_a_long_single_line_prompt_goes_whole_as_one_message` (PQR-K11's fix, `needs_fix`) |
| PQR-02 | phases 1–3, E1 (a tool turn is one turn), E2 (a background agent's work), E3 (the send budget; and PQR-04 E3: a re-arm resets it), E4 (moved up mid-drain), E5 (deleted mid-drain) | `…::test_the_queue_drains_one_prompt_per_turn_never_into_a_running_turn`, `…::test_a_background_agents_work_holds_the_queue_until_it_is_done`, `…::test_the_next_prompt_waits_for_the_whole_tool_turn`, `…::test_the_send_budget_holds_the_queue_and_a_re_arm_resets_it`, `…::test_a_prompt_moved_up_while_a_turn_runs_goes_next`, `…::test_a_prompt_deleted_while_a_turn_runs_is_never_sent` |
| PQR-03 | phase 2 (phase 1 and phase 3's cue: PQR-01's test; E1: PQR-05's; E2: PQR-06's), E4 (decided 40 s after the queue time, the production value), E5 (Restart session after claude ended: the held prompt goes once the box is back — accepted) | `…::test_a_status_change_restarts_the_settle_window`, `…::test_a_prompt_queued_at_rest_is_decided_forty_seconds_after_its_queue_time`, `…::test_restart_session_sends_a_held_prompt_once_its_box_is_back` |
| PQR-04 | phases 1–4, E1, E2 (a stored SemiAuto default loads as Paused), E3 (the budget: PQR-02 E3's test; the question latch: PQR-08 phase 3's), E4 (switched from another window) | `…::test_paused_holds_the_queue_and_the_badges_auto_releases_it`, `…::test_the_cogs_default_mode_paused_starts_new_sessions_paused`, `…::test_a_stored_semiauto_default_mode_loads_as_paused`, `…::test_a_mode_switched_from_another_window_shows_on_the_hosting_windows_badge` |
| PQR-05 | phases 1–5 (two windows: both buttons, both badges `Auto (Off globally)`; phase 4: Send now during the pause), E1 (a window opened during the pause), E2 (a restart lifts it: PQR-10 E1's test), E3 (a mode chosen during the pause is kept), E4 (an interrupt hold's badge), E5 (a question hold's cue) | `…::test_the_global_pause_holds_every_window_and_resume_releases_them`, `…::test_send_now_still_works_during_the_global_pause`, `…::test_a_window_opened_during_the_global_pause_shows_it_at_once`, `…::test_a_mode_chosen_during_the_global_pause_is_kept_after_the_resume`, `…::test_an_interrupt_hold_during_the_global_pause_shows_on_the_badge`, `…::test_a_question_hold_stays_visible_through_the_global_pause` |
| PQR-06 | phases 1–5 (phase 4: a selected queued row; phase 5: nothing to send), E1 (a parked tab: nothing typed, back to Pending), E3 (during the global pause: PQR-05 phase 4's test), E4; PQR-K1 | `…::test_send_now_asks_first_then_types_at_once_into_a_paused_session`, `…::test_send_now_into_a_running_turn_runs_as_the_next_turn`, `…::test_send_now_sends_the_selected_queued_row_at_once`, `…::test_send_now_with_nothing_to_send_asks_nothing`, `…::test_send_now_into_a_parked_tab_types_nothing_and_the_prompt_goes_once_it_is_woken`, `…::test_known_defect_send_now_sends_a_selected_history_row_again` |
| PQR-07 | phases 1–4, E1 (already Paused: no hold), E2 (a second Esc changes nothing), E3, E4 (Send now resumes), E5 (protocol noise does not), E7 (an error after the resume: PQR-K13's fix, `needs_fix`), E9 (the hold survives a restart: PQR-K8's fix, `needs_fix`) | `…::test_esc_parks_the_runner_until_the_users_next_message`, `…::test_a_mode_chosen_during_the_interrupt_hold_cancels_its_resume`, `…::test_esc_on_a_paused_session_takes_no_interrupt_hold`, `…::test_a_second_esc_during_the_interrupt_hold_changes_nothing`, `…::test_send_now_during_the_interrupt_hold_resumes_the_runner`, `…::test_a_teammate_message_does_not_resume_the_interrupt_hold`, `…::test_an_api_error_after_the_resume_holds_the_runner_until_the_session_works_again`, `…::test_an_interrupt_hold_survives_a_restart` |
| PQR-08 | phases 1–3, E1 (trailing whitespace), E2 and E4 (only the answer's last sentence counts), E5 (a new question re-latches) | `…::test_a_question_holds_the_queue_until_the_user_answers`, `…::test_re_arming_the_runner_releases_a_question_hold`, `…::test_a_question_with_trailing_whitespace_still_holds_the_queue`, `…::test_a_question_mark_that_does_not_end_the_answer_holds_nothing`, `…::test_a_new_question_after_a_release_holds_the_queue_again` |
| PQR-09 | phases 2, 3, E2 (phase 1: PQR-02's test; phase 5: PQR-11 phase 3's; phase 6: LIF-02's) | `…::test_an_open_question_dialog_holds_the_queue_until_it_is_answered`, `…::test_a_menu_on_screen_holds_the_queue_until_it_closes`, `…::test_a_compaction_holds_the_queue_until_the_status_settles` |
| PQR-10 | phases 1–2 (phase 3: LIF-04's test), E1 (a window-restored background tab), E2 (a hold scheduled before the park: phase 1's test), E3 (an adopted session: LIF-05's test) | `…::test_a_parked_tab_never_gets_a_queued_prompt_until_it_is_woken`, `…::test_a_restart_lifts_the_global_pause_and_a_background_tab_gets_its_queue_only_once_entered` |
| PQR-11 | phases 1–3 (phases 1–2: PQR-K13's fix, `needs_fix`), E1 (an error Claude Code retries away), E2 (a stream cut mid-response) | `…::test_an_api_error_pauses_the_runner_until_the_session_works_again`, `…::test_with_stop_on_error_off_the_queue_waits_out_the_error`, `…::test_an_api_error_claude_code_retries_away_never_pauses_the_runner`, `…::test_a_stream_cut_mid_response_pauses_the_runner` |
| PQR-12 | phase 1, E1 (two queued `/model`s: the first asks "Switch model?" — no lost-send verdict while it is open — each delivery its own echo, the prompt after them on the last model) | `…::test_queued_model_commands_count_as_delivered_by_their_echo` |
| PQR-13 | phases 1–4 (history: the first Up and E3 — a second Up is PQR-K10; the pop; the row menu; templates), E1, E3, E5 (the queue stays with the old conversation across `/clear`: a feature); PQR-K2, PQR-K4 (the history half), PQR-K10 | `…::test_up_in_the_compose_box_recalls_the_newest_sent_prompt`, `…::test_known_defect_a_second_up_does_not_walk_back_to_older_prompts`, `…::test_ctrl_shift_up_pops_the_last_queued_prompt_back_into_an_empty_box`, `…::test_a_rows_menu_offers_copy_everywhere_and_the_queue_ops_on_queued_rows`, `…::test_a_queue_saved_as_a_template_is_appended_to_another_sessions_queue`, `…::test_clear_leaves_the_tabs_queue_with_the_old_conversation`, `…::test_known_defect_move_up_swaps_a_queued_row_with_a_history_row`, `…::test_known_defect_a_template_saves_the_sessions_history_too` |
| PQR-14 | phases 1–3 (phase 2: PQR-01 E3's test), E2 (and PQR-07 E5's test); PQR-K3 | `…::test_typed_prompts_are_recorded_once_and_protocol_noise_not_at_all`, `…::test_known_defect_the_boards_send_count_counts_typed_history` |
| PQR-15 | phases 1–3 (phases 1–2 with the session's own Paused mode: PQR-K8's fix; phase 3 and E1: PQR-K13's; `needs_fix`), E1 (a crash mid-turn), E2 (a prompt sent just before a quit) | `…::test_a_paused_queue_stays_paused_across_a_restart_and_nothing_sent_is_sent_again`, `…::test_a_turn_cut_off_by_a_quit_holds_the_queue_until_it_went_on`, `…::test_a_turn_cut_off_by_a_crash_holds_the_queue_until_it_went_on`, `…::test_a_prompt_sent_just_before_a_quit_is_never_sent_again` |
| PQR-16 | phases 1–3, E1; PQR-K5 | `…::test_two_sessions_keep_their_own_runner_modes`, `…::test_a_prompt_queued_from_another_window_is_delivered_by_the_hosting_window`, `…::test_closing_a_window_keeps_its_sessions_queue_for_a_resume`, `…::test_known_defect_an_adopted_session_ignores_the_cogs_send_budget` |
| LIF-01 | phases 1–3, E1 | `test_claude_lifecycle.py::test_a_launch_starts_a_fresh_claude_and_the_first_prompt_makes_its_transcript`, `…::test_a_prompt_queued_into_a_fresh_session_is_its_first_message` |
| LIF-02 | phases 1–4 (and PQR-09 phase 6) | `…::test_exit_ends_claude_and_restart_session_resumes_the_conversation_and_its_queue` |
| LIF-03 | phases 1–3 | `…::test_a_killed_claudes_shell_never_gets_the_queue_and_restart_session_recovers` |
| LIF-04 | phases 1–4 (and PQR-10 phase 3), E1 (a session closed Paused comes back Paused: PQR-K8's fix, `needs_fix`) | `…::test_close_keeps_the_session_and_resume_here_brings_it_back_with_its_queue`, `…::test_resume_here_keeps_the_sessions_paused_mode` |
| LIF-05 | phases 1–4 | `…::test_a_claude_typed_into_a_shell_tab_is_adopted_and_driven` |
| LIF-06 | phases 1–2 | `…::test_a_never_prompted_session_comes_back_fresh_after_a_restart` |
| LIF-07 | phases 1–2 (phase 2: a feature) | `test_prompt_queue_runner.py::test_clear_leaves_the_tabs_queue_with_the_old_conversation` |
| ROB-11 | phases 1–2 (ROB-K1 fixed by the fleet store) | `test_robustness.py::test_a_reader_holding_the_fleet_store_never_loses_a_save` |
| CLI-01 | phase 1, E3, E5 (CLI-K4), E6 (CLI-K3), phase 4 (CLI-K5) — all `needs_fix`, written 2026-12-25, never run | `test_cli.py::test_a_session_reads_in_the_cli_as_on_its_card`, `…::test_a_failed_turn_reads_error_and_ends_a_wait_with_its_own_code`, `…::test_no_way_of_typing_a_request_opens_a_window`, `…::test_what_is_wrong_is_refused_and_nothing_is_created` |
| CLI-02 | CLI-K2's fix (`needs_fix`): the release CLI beside an unpackaged install, from a plain shell, reads the install's own profile | `test_cli.py::test_a_plain_shell_reads_the_installs_own_profile` |
| CLI-02 | phase 4 (CLI-K6; `needs_fix`, written 2026-12-25, never run; needs a zip that ships `agentmaster.com`) | `…::test_powershell_captures_an_unpackaged_installs_answer` |
| INS-01 | the installer script: IS-17 (a zip for another processor refused), IS-01–IS-04 (just for you: install, up to date, upgrade over a user's file, uninstall), IS-05–IS-09 (typed: Enter at the question in a window, an upgrade from a separate window, the step typed into a tab of the copy it changes going on in a new window), IS-13 (a Ctrl+C half way through an upgrade's copy: the previous version back), IS-10 (the caller's PowerShell keeps nothing, 5.1 and 7), IS-14–IS-16 (`-InstallDir`), IS-26–IS-27 (a standard account at the keyboard), IS-11–IS-12 (the release lookup against the `net` machine's fake GitHub: a refused token dropped, `irm … \| iex` already up to date) — the install lane | `install/test_install_script.py::test_just_for_you_life_cycle`, `…::test_the_callers_powershell_keeps_nothing`, `…::test_install_dir_rules`, `install/test_install_accounts.py::test_another_account_runs_the_installer`, `install/test_install_typed.py::test_the_installer_answered_in_console_windows`, `…::test_the_installer_typed_into_a_tab_of_the_copy_it_changes`, `…::test_ctrl_c_half_way_through_an_upgrade`, `install/test_install_update.py::test_a_refused_token_is_dropped`, `…::test_irm_iex_with_a_current_install` |
| INS-02 | the first launch's question: IS-40–IS-46 (the options, just for you, later, keep portable + the profile picker, a newer copy updates, an older one hands over), IS-49 (both installs current: the user's own recommended), IS-50 (*Install to a folder you pick…*), IS-51 (*Install here*), IS-53 (another account's question), IS-57 (the old install script's copy updated), IS-54 (SYSTEM in session 0: no question, nothing persisted), IS-88 (offline: the startup update check fails quietly) — the install lane | `install/test_install_first_launch.py::test_install_just_for_you`, `…::test_ask_me_later_then_keep_it_portable`, `…::test_a_newer_copy_updates_and_an_older_one_hands_over`, `…::test_both_installs_current`, `…::test_install_to_a_folder_you_pick`, `…::test_install_here`, `…::test_the_old_scripts_copy_is_updated`, `install/test_install_accounts.py::test_another_account_sees_the_question`, `install/test_install_system.py::test_a_copy_started_in_session_0` |
| INS-03 | for all users with UAC off: IS-18–IS-20 (the script), IS-47 (the question), IS-63–IS-65 (a standard user and the shared copy), IS-21–IS-23 (an older release without `--register-user`), IS-25 (its upgrade typed into a tab of the all-users copy) — the install lane | `install/test_install_script.py::test_for_all_users_life_cycle`, `install/test_install_first_launch.py::test_install_for_all_users`, `install/test_install_accounts.py::test_a_standard_user_and_the_shared_copy`, `install/test_install_old_releases.py::test_an_older_release_for_all_users`, `install/test_install_typed.py::test_the_all_users_upgrade_typed_into_a_tab` |
| INS-04 | IS-29, IS-52 (another administrator: the installer and the question set Agentmaster up for the signed-in user), IS-28 (the installer run as SYSTEM installs for the signed-in user) — the install lane | `install/test_install_accounts.py::test_another_administrator_runs_the_installer`, `…::test_another_administrator_sets_it_up_for_the_signed_in_user`, `install/test_install_system.py::test_system_installs_for_the_signed_in_user` |
| INS-05 | IS-71–IS-75 (the shared copy hands off, one instance, the opt-out, its CLI hands off, the icons handed back), IS-62 + IS-76 (the shared copy's upkeep: a deleted icon stays deleted, a user's copy deleted by hand leaves nothing broken) — the install lane | `install/test_install_coexistence.py::test_a_users_own_copy_takes_over`, `…::test_the_shared_copys_upkeep` |
| INS-06 | the in-app update against the `net` machine's fake GitHub (a release newer than the build under test): IS-81 + IS-82 (the startup prompt before any window, its six choices and what each writes), IS-89 (a restart within 20 minutes of the last run asks nothing), IS-80 (⚙ → Check for updates, pre-releases on → Update now: swapped in, re-stamped, relaunched), IS-87 (a swap that fails half way: the old version back and started again, no re-offer) — the install lane | `install/test_install_update.py::test_the_startup_prompt_and_its_choices`, `…::test_update_now_from_the_cog`, `…::test_a_failed_update_starts_the_old_version_again` |
| INS-07 | IS-91–IS-93 (Apps & Features' `--uninstall-portable`: Cancel, Uninstall, a copy that is no install), IS-90 (⚙ → About → *Uninstall Agentmaster…*), IS-24 + IS-95 (a release without a manifest: refused for all users; its per-user uninstall by the legacy list) — the install lane | `install/test_install_coexistence.py::test_uninstall_from_apps_and_features`, `…::test_uninstall_from_the_cog`, `install/test_install_old_releases.py::test_a_release_without_a_manifest` |
| INS-09 | IS-97, IS-98 (`WindowsTerminal.exe` with and without a running app) — the install lane | `install/test_install_coexistence.py::test_the_old_name_forwards` |

Not automated yet in these areas: MGR-05 phase 5
(folder scope; phase 2 waits for a build with A11Y-K1's fix — 0.8.0 shows the tab's selection pill to no reader), MGR-06, SP-03 phases 7–8 and its edge cases, SP-07 (hundreds of sessions), SP-04
phase 3–4, SP-05 E1, E4–E8, SP-06 phases 1–2 (splitter drags), TCM-01 phase 4 (an adopted shell claude),
TAB-01 E1–E3, E5, E6 (the focused tab — MGR-03 phase 3 —,
a turn cut off, an adopted session, a delivery in flight, the strip's place), TAB-02 E2, TAB-03 E2–E4 and E6, TAB-04
phase 3 (MRU mode), TAB-05–TAB-09, STA-02's 20-prompt sample, STA-03 E1, E2, E4, STA-04 E3, E5, STA-05 phase 2
(2.1.291 runs every Agent call in the background), E2 (the flash ring), STA-06 E1–E3, STA-07 E2, E3, E6, STA-08 phase 3
(the host tab closed), E1–E3, STA-09 phase 1 (F-CORP), STA-10 phase 2 (the summary's link), STA-11 phases 1–3,
STA-12 phase 3, E2, STA-13 E2–E4 (scheduled tasks and teammates are not mocked yet), STA-14 E1, E4, STA-15 E1–E2, STA-16 E1–E2, INT-01 E1–E9,
INT-02, INT-03, INT-04 phases 2–3 (two windows, several busy tabs), E1–E8, INT-05–INT-07 and INT-15 (NOT BUILT), PQR-03 E3 and
PQR-05 E6 (a Telegram prompt: the fake Telegram is not built), PQR-06 E2 (a delivery in flight: no way to time it
yet), PQR-07 E6, E8, PQR-08 phase 4 (the badge's mail button has no name on 0.8.0), PQR-09 phase 4 (Ctrl+G's
editor), E1, PQR-11 E3–E5 (they need fault injection), PQR-12 phase 2 (PQR-K12 is intermittent), E2, E3,
PQR-13 E2, PQR-14 E1, PQR-15 E3, PQR-K4's Apply-to-dir half, the edge cases not listed above.

## Adding a flow

1. Find the area's file (or start a new `NN-<area>.md` with its code, a header block and a lifecycle model).
2. Give the flow the next number, a promise a user would recognize, the release that shipped it, a priority, its needs
   and its spec.
3. Write phases a person could follow at the keyboard, each with what to expect and where to check it; prefer an
   oracle the app does not control.
4. List the edge cases: the other paths through the lifecycle, the boundaries, the failures, a restart, a second
   window, Hebrew, a huge input.
5. Add it to the table above and to the release's line under "What each release brought".
