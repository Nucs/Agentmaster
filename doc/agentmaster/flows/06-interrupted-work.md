# 06 · Interrupted work goes on (INT)

> Conventions and fixtures: [README.md](README.md). Spec: HOOKS.md *API-error turns*, *Interrupted turns*,
> *Cut-off turns*; PERSISTENCE.md §14; MESSAGING.md §21.37. Probe kits: `tools/interrupt-probe/`,
> `tools/e2e-spike/`.

**What shipped.** 0.8.0: a turn that died on an API error continues when its session is resumed (Restart,
Deactivate → wake, a window restore, Sessions "Resume here") — one rewind line appended after the old
claude exits; after a restart the restored tabs that were busy start by themselves (the restore wake).
**After 0.8.0 (NOT BUILT, commit 5bc91d3de):** Restart asks whether to continue a turn the USER
interrupted; a fork of a session in the middle of a turn asks "Fork interrupted / uninterrupted", and a
stop watch Esc's the fork's continued turn when asked to. **2026-11-06 (NOT BUILT):** a Restart of a
session in the middle of a turn the restarted claude would continue by itself asks "Restart interrupted /
uninterrupted" (the same stop watch), in the topic from Telegram too; the AI search's fork tool (the
Telegram Search topic's assistant) refuses such a fork until the user answered. A turn that died on an API error
is part of the same choice for Restart and Fork: "uninterrupted" takes the error back and the new Claude
continues by itself; "interrupted" takes it back too and stops the continuation with one Esc, so a regular
interrupt replaces the error (INT-09). The same day: every question reads "interrupted / uninterrupted" (the
first restart question was "Continue the turn / Keep it interrupted"), a fork of a turn the user interrupted asks
too (INT-10), and Agentmaster ships `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` as a Global env default (INT-11).
**2026-11-08 (in production 0.8.0.12):** a turn that dies on "API Error: Connection lost mid-response" is restarted by the
window that hosts its tab as "Restart uninterrupted" — no question, no tab switch — and goes on by itself (INT-12).
**2026-11-10 (NOT BUILT):** so does every other response Claude Code cut off — "The response stopped arriving", "Server error
mid-response", the "… before a response was produced. Try again." ones (INT-12 phase 6, E3) — and, after a back-off of 1, 5
and 15 minutes, every temporary API failure that outlived Claude Code's own retries: "500 Internal server error … a
server-side issue, usually temporary", "Repeated 529 Overloaded errors", "Connection error.", "Request timed out", … (INT-12
phase 7, E3, E11).
**2026-11-25 (NOT BUILT):** the automatic restart keeps healing until it works (the user's report of session `bd8f5806`, "API
Error: Overloaded … did not self recover"): one series of restarts per stretch of trouble — 30 s, 1, 2, 4, 8, then every 10
minutes, each up to 10 % shorter — for 6 hours, then ONE give-up toast (throttled: one per error type per 5 minutes, app-wide);
the first session the API answers again wakes every other waiting one, 10 s apart; an unsent draft is carried across the restart
instead of holding it; the tab badge counts down to the next try with ⟳ Restart now / ✕ Stop, and the Telegram card shows the
plan with 🔁 Restart now / ✋ Stop (INT-12 phases 3, 4, 7, 8, E12).
**2026-11-26 (NOT BUILT):** a FAILED SIGN-IN restarts too (the user's report of session `a2dad9de`, "Not logged in · Please run
/login"): "Not logged in", "Please run /login · API Error: 401 / 403 …", "Login expired", "OAuth token revoked" and the rest of
the /login family, once the Claude login every claude.exe shares changed — the write time of `.credentials.json`, watched like
Claude Code watches it, never its contents — waiting for a sign-in (no restarts) while it has not; a sign-in after the error
wakes it within seconds; its tries are paced 30 s, 1, 2, 4, 8, 16, then 30 minutes (INT-12 phase 9, E15).
**2026-12-04 (NOT BUILT):** a turn that ENDED waiting on background work it started (a `run_in_background` shell, a Monitor
watch, a background agent) goes on after a restart stopped that work: Claude Code's own "Background shell command didn't finish
before the previous session ended" wakes nothing, so the window that started the claude again sends it "Resume" through the
agentmaster-link mod, with what stopped as a system-reminder (INT-13).
**2026-12-21 (NOT BUILT):** a turn that DIES on an API error while background work it started still runs reads Error at once
(it read Running over the dead turn), and is never interrupted: a Sonnet 5.5 judge decides whether the work can just be
restarted (a dev server — then the restart of INT-12) or not (a build, a test run, an agent — then "Continue" goes to the SAME
claude through the session link, the work left running) (INT-14).
**2026-12-24 (NOT BUILT):** a turn that is cut off AGAIN before its continuation wrote a reply (the user's report of session
`6c43a7ab`: "The resume here via restart session did not work"), or one with a command typed over it, goes on like any other
cut-off turn: Restart and Fork ask about it, a reopened window's tab continues it by itself (INT-15).

**Test environment rule.** These flows need `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` in the test machine's
Claude settings (Appendix A of E2E_TESTING.md) unless a flow says otherwise: without it Claude Code only
PREPARES a continuation and waits. A build after 2026-11-06 (NOT BUILT) seeds it into a fresh profile's Global
env by itself (INT-11), so the settings line is then needed only by a flow that deletes that default.

## Lifecycle model

```text
 a turn ends abnormally                         what the next start of that conversation does
 ─────────────────────────────────────────────  ──────────────────────────────────────────────────────────
 API error after output ("Connection lost")     Claude Code alone: sits at the error
                                                + rewind line (Agentmaster, after the old claude exits): continues
                                                → Restart / Fork ask interrupted / uninterrupted (NOT BUILT, INT-09)
                                                → a cut-off response ("Connection lost", "stopped arriving",
                                                  …): restarted by itself, uninterrupted, no question (INT-12)
 API error before any output                    Claude Code alone: continues on a resume (nothing to take back)
                                                → a stream cut ("… Try again."): restarted by itself (NOT BUILT, INT-12)
 API error after Claude Code's own retries      Claude Code alone: sits at the error (it retried minutes first)
 (a 5xx, "Overloaded", "Connection error.")     → restarted by itself after 30 s, 1, 2, 4, 8, then every 10 min, for up to
                                                  6 hours, then one toast (NOT BUILT, INT-12)
 a failed sign-in ("Not logged in · Please      Claude Code alone: sits at the error
 run /login", a 401 "Please run /login")        → restarted by itself once the shared Claude login changes (its file's time),
                                                  paced 30 s … 30 min; waits for a sign-in while it has not (NOT BUILT, INT-12)
 API error that needs the user (a limit,        sits at the error; never restarted by Agentmaster
 an API key, /model, a prompt too long)
 cut off by a shutdown / crash                  Claude Code alone: continues (interruptedByShutdown)
                                                → a Restart of it asks interrupted / uninterrupted (NOT BUILT)
 a Restart of a RUNNING turn                    its own shutdown cuts the turn; the new claude continues it
                                                → Restart asks interrupted / uninterrupted (NOT BUILT)
 cut off again before the continuation          Claude Code alone: waits at its own "Continue from where you left off."
 wrote a reply; or a command typed over it      → what hides the turn is taken back; then as a cut-off turn (NOT BUILT, INT-15)
 the user pressed Esc during a reply            Claude Code alone: sits at the Esc   → Restart asks; a Fork asks (NOT BUILT, INT-10)
 the user pressed Esc during a tool call        Claude Code alone: sits at the Esc   → Restart asks; a Fork asks (NOT BUILT, INT-10)
 the user pressed Esc before any output         Claude Code alone: resends the prompt (Agentmaster cannot tell)
 a fork taken while the source runs             the fork continues the turn by itself → Fork asks (NOT BUILT)
 a turn that ENDED waiting on background work   Claude Code alone: notes "… didn't finish before the previous session ended"
 (a shell, a Monitor, an agent) a restart       and waits for the user (shouldQuery false) → the window sends "Resume" with
 stopped                                          what stopped as a system-reminder (NOT BUILT, INT-13); never for a fork
 an API error the restart heals while a         Claude Code alone: reads Running to Agentmaster until the work ends
 background shell or agent still runs           → Error at once; a judge: restartable work restarted (INT-12), any other
                                                  CONTINUED IN PLACE ("Continue" via the session link) (NOT BUILT, INT-14)

 the line: {"type":"last-prompt","lastPrompt":…,"leafUuid":<user row below the failed reply>,"explicit":true,"sessionId":…}
           appended ONLY while no claude runs the conversation (a live claude re-stamps its own leaf at exit)
```

---

### INT-01 · Restart session continues a turn that died on an API error

> **Since** 0.8.0 · **P0** · **Needs** mock (`say` + `drop`) · **Spec** HOOKS.md *API-error turns*

**Promise.** After "Connection lost mid-response", **Restart session** brings back a claude that continues
the turn by itself — nothing is deleted from the transcript.

**Phases**
1. **The failure.** *Do:* F-S; `fix it [[mock bash "echo step1"; say "I will now"; drop]]`. *Expect:* Claude
   retries 3×, then the session reads Error with "API Error: Connection lost mid-response…". *Check:* [TR]
   a partial assistant row + a synthetic `isApiErrorMessage` / `server_error` row; [UI] crimson dot.
2. **Restart.** *Do:* tab menu → Restart session (since 2026-11-06, NOT BUILT: it first asks **Restart a session whose
   turn stopped on an API error?** — answer **Restart uninterrupted** for this flow; INT-09 covers both answers). *Expect:*
   the old claude closes; only then is the line
   appended (one line at the file's end); the new claude starts and sends a continuation. *Check:* [LOG]
   `[api-error-rewind] <sid8> restart: rewound past "API Error: Connection lost mid-response…" (server_error,
   …) — 1 half-response row(s) … to <target8> (tool result); … waited N ms for 1 claude process(es)`; [TR] the
   marker line (`explicit:true`, no `rewound`), then `Continue from where you left off.`; [MOCK] a `main`
   request whose newest user message is that meta text.
3. **The turn goes on.** *Expect:* Error → Waiting (the leaf moved) → Running (the continuation) → Waiting.
   Provide the continuation's answer: the mock's default reply (`OK`) or a `[[mock …]]` scenario keyed on the
   continuation (§4.3 `use @continue-ok`).

**Measured (2026-10-24, 0.8.0 + 2.1.291, probe q13; `e2e/suites/test_interrupted_work.py`):** a connection lost after
"I will now" is NOT retried (Claude Code keeps the partial text and writes "API Error: Connection lost mid-response. The
response above may be incomplete.") — error, the runner paused. Restart session logged `[api-error-rewind] <sid8>
restart: rewound past "API Error: Connection lost mid-response. …" (server_error, …)`, appended ONE `last-prompt` line
with `explicit: true` (the old claude's own exit re-stamp came before it), and the scanner released the error
(`[recon-error-release] … (rewound past error -> Waiting)`); the new claude sent "Continue from where you left off."
carrying the tool result, so the mock served the scripted turn's SECOND response again. The continuation needs no
dedicated scenario: the turn's own next response answers it — and the test holds it at a second gate (`hold g; hold g2`:
the first attempt is cut at `g`, then `g` is released) to see it running. A continuation that is answered at once
leaves no running state behind: the turn is over before a scan sees it (probe q13: error → waiting-for-you).

**Edge cases**
- **E1 Setting off** (cog → Sessions → "Continue a turn that ended in an API error when its session is
  resumed") → no line; the restarted claude sits at the error.
- **E2 Error before any output** (`error 500 api_error "x"` with retries exhausted) → `NOT rewound —
  NotApplicable`; Claude Code continues it alone.
- **E3 A refusal / safety block** (`error 400 invalid_request_error` shaped as a refusal) → never retried
  (`RefusalError`).
- **E4 An error that will repeat** (`prompt is too long`) → rewound, the resume fails again (as a manual
  retry would) — Error again, no loop.
- **E5 The same conversation running in another tab** (STA-08) → the append refuses (a live holder),
  logged; no line.
- **E6 The old claude does not exit within the wait** → the new claude still starts, no line, logged.
- **E7 A torn transcript tail** (no final newline) → `TornTail`, nothing appended.
- **E8 Idempotence** → a second Restart appends nothing more.
- **E9 Interrupted-turn question** (INT-05, NOT BUILT) → an API-error tail is not an Esc: no dialog.

---

### INT-02 · Deactivate, then wake, continues an API-errored turn

> **Since** 0.8.0 · **P1** · **Needs** mock · **Spec** HOOKS.md *API-error turns* (seams table)

**Phases**
1. **Failure** as INT-01 phase 1.
2. **Park.** *Do:* Deactivate ▸ Deactivate Tab. *Expect:* after the parked claude exits, the line is
   appended. *Check:* [LOG] `[api-error-rewind] <sid8> deactivate: …`.
3. **Wake.** *Do:* click the tab. *Expect:* the resumed claude continues the turn.

**Edge cases**
- **E1 Woken before the old claude exited** → the append refuses (a live claude); the turn sits at the
  error; a later Restart rewinds it.

---

### INT-03 · A restored resume continues an API-errored or cut-off turn

> **Since** 0.8.0 · **P1** · **Needs** mock, F-RS, Sessions page · **Spec** HOOKS.md *API-error turns*

**Phases**
1. **Window restore.** *Do:* failure as INT-01, quit, reopen, enter the tab. *Expect:* the line was appended
   synchronously before the connection was built (the record is Error); the resumed claude continues.
2. **Sessions → Resume here.** *Do:* close the tab instead (Close), Sessions page → the row → Resume here.
   *Expect:* the same continuation.

**Edge cases**
- **E1 A record not in Error and without `midTurnAtRestore`** → no rewind attempted.
- **E2 A fork of an errored session** → the source's tail is not rewound (restart the source instead).

---

### INT-04 · After a restart the busy tabs wake by themselves (the restore wake)

> **Since** 0.8.0 · **P0** · **Needs** mock, F-W2, F-RS · **Spec** PERSISTENCE.md §14

**Promise.** Every restored tab whose session was in the middle of something at the restart (Running, Needs
approval, Error) starts by itself — after every window's focused tab has launched, paced across windows —
while idle tabs stay dormant.

**Preconditions.** Window 1: A (Running, `hold g1`), B (Needs approval, `ask …`), C (Waiting), D (Idle,
focused). Window 2: E (Error, a final API error), F (Waiting, focused).

**Phases**
1. **Quit and reopen.** *Do:* quit; relaunch; Yes to reopen. *Expect:* every tab re-homed dormant; D and F
   (the focused ones) launch first.
2. **The barrier.** *Expect:* no busy tab starts before BOTH windows' focused tabs launched (their
   SessionStart arrived after the restore, or 15 s / 90 s caps). *Check:* [LOG] `[restore-wake]` barrier
   lines.
3. **The wake.** *Expect:* A, B and E start in place (no tab switch), one per ≥ 500 ms slot, at most 4 per
   10 s across both windows; C stays dormant. *Check:* [ENG] `started` flips; [LOG] one wake line each.
4. **What they do.** *Expect:* A (cut-off) continues its turn; E continues if the rewind applies (INT-03);
   B's conversation comes back up (what Claude Code does with the dead question is its own).

**Measured in one window (2026-10-24, probes q07 / q08; `test_session_state.py::
test_a_turn_cut_off_by_the_app_ending_reads_error_then_the_restore_wake_continues_it`):** t1 mid-turn, t2 focused; after
a kill or a quit the reopened window logged `[restore-wake] … restored; 1 busy tab(s) to wake once the tab every reopened
window opens to has launched: <t1>(Error)`, then — t2's claude up (`… its focused tab finished launching …`, 10.8 s; or
"its claude started but sent no hook in time", 16.4 s) — `[nav] activate-dormant <t1>` and `… done - woke 1 busy
tab(s)`; t1 continued its cut-off turn. With no busy tab the window leaves the barrier at once (`left the wake barrier -
no busy tab to wake here`). B (a question at the restart): the continued turn asks the question again (STA-07 E4).

**Edge cases**
- **E1 A pinned session** (Telegram `/pin`, Waiting by the pin hold) that was Running → woken.
- **E2 A session Running in ANOTHER tab's claude** (a duplicate) → not woken (no second writer).
- **E3 The user opens a busy tab first** → skipped (already started), no slot spent.
- **E4 "Activate All Tabs" during the wake** → both drips cooperate; nothing starts twice.
- **E5 A window with no busy tab** → still joins the barrier, then leaves.
- **E6 A focused tab that never starts** → the 90 s cap releases its window.
- **E7 "No" to the reopen prompt** → the one default window joins at the end of its own restore.
- **E8 A record that was Idle / Waiting / Done at the restart** → never woken, even if the scanner later
  reads Error.

---

### INT-05 · Restart asks whether to continue a turn the user interrupted

> **NOT BUILT** (5bc91d3de, after 0.8.0) · **P0 when built** · **Needs** mock (`hold`, tools), Esc · **Spec** HOOKS.md *Interrupted turns*

**Promise.** Restarting a session the user stopped with Esc asks whether to continue the turn; the default
keeps it stopped.

**Phases**
1. **Interrupt during a reply.** *Do:* `do x [[mock stream 5 50ms; say "a long answer …"; hold g1; reply "end"]]`,
   press Esc while text streams. *Expect:* `[Request interrupted by user]`; Waiting.
2. **Restart.** *Do:* tab menu → Restart session. *Expect:* a dialog **Restart a session you interrupted?** quoting
   the prompt that would be resent, buttons **Restart interrupted** (default, Enter) / **Restart uninterrupted**
   / **Cancel** (since 2026-11-06, NOT BUILT; before: **Continue the interrupted turn?** — **Continue the turn** /
   **Keep it interrupted**).
3. **Restart interrupted** (Enter). *Expect:* restart without a line; the new claude sits at the Esc; nothing sent.
4. **Repeat, Restart uninterrupted.** *Expect:* the plan is recomputed; the old claude exits; the line is
   appended; the new claude starts with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` in its environment and
   resends the prompt (`interrupted_prompt`). *Check:* [TR] the line; [MOCK] the prompt arrives again.
5. **Cancel.** *Expect:* no restart at all.

**Edge cases**
- **E1 Esc during the FIRST tool call** → Restart uninterrupted reruns the whole turn (3 requests in the probe).
- **E2 Esc during the SECOND tool call** → `Continue from where you left off.` from the first call's result.
- **E3 Esc before any output** → no dialog (Claude Code resends the prompt by itself; known gap).
- **E4 Restart from the Manager for a session another window hosts** → the dialog appears in the
  Manager's window; the hosting window restarts with that answer and never asks again.
- **E5 The switch OFF in a settings file** (project `settings.local.json` sets it 0) → the dialog says so;
  Restart uninterrupted still takes the interrupt back; the user's next message continues the turn.
- **E6 WouldNotContinue targets** (a denied tool result, a slash command's meta text, a compaction
  summary) → no dialog.
- **E7 The same conversation in another tab** → no line (that tab's claude would re-stamp it).
- **E8 The dead pane's Enter and the `restartConnection` action** → the same dialog.

---

### INT-06 · Forking a session in the middle of a turn asks how

> **NOT BUILT** (5bc91d3de) · **P0 when built** · **Needs** mock (`hold`, `bash "sleep 40"`) · **Spec** HOOKS.md *Interrupted turns* (fork question, stop watch)

**Promise.** Forking a running session asks whether the fork should also run the turn; the default stops
the fork's copy of the turn by itself, without the user racing to press Esc.

**Phases**
1. **Source running.** *Do:* `long [[mock bash "echo 1"; hold g1; reply "done"]]` (Running).
2. **Fork.** *Do:* tab menu → Fork session…. *Expect:* the question **Fork a session in the middle of a turn?** —
   **Fork interrupted** (default) / **Fork uninterrupted** / **Cancel**; the text names a tool call the
   fork would run again when there is one. (Since 2026-12-25 it stands in the fork dialog, right above its
   explanation and the buttons, under the title and message rows: flows/23 TCM-14; a dialog of its own before.)
3. **Fork interrupted.** *Expect:* the fork's tab opens locked read-only (keyboard blocked); when its claude
   continues the turn (heartbeat `busy`) one Esc is written; if still running 1.5 s later, another (≤ 3).
   Then the lock is released. *Check:* [ENG] `stopForkedTurn` persisted; [MOCK] the fork's continuation
   request starts and is aborted; [TR] the fork's interrupt row.
4. **Fork uninterrupted** (repeat). *Expect:* the fork runs the turn alongside the source.
5. **With a first message** (2026-12-25, NOT BUILT; repeat phase 2 with a message typed in the dialog). *Expect:* the
   explanation says when it goes; after **Fork interrupted** the stop watch's Esc comes first, then the message; after **Fork
   uninterrupted** the turn ends first. The message is a prompt of its own, never sent into the turn, and the watch's Esc never
   lands on it. A turn that ends in a question leaves it in the Prompt Queue. *Check:* [LOG] `[first-message] <fork8> queued …
   after the turn it goes on with`, then `… handed to its input box (N characters, after the turn …)`.

**Edge cases**
- **E1 Every fork entry point asks:** tab menu Fork, Ctrl+Shift+D, board / tree /
  side-panel card menus, Sessions row menu / detail pane / Resume-Fork dialog, the launch bar's and the "+"
  card's Fork.
- **E2 The AI search's fork tool** → no dialog: since 2026-11-06 (NOT BUILT) the tool REFUSES while the fork
  would continue the source's turn and the model must ask the user; its `turn` argument (`interrupted` /
  `uninterrupted`) carries the answer to the window (`interrupted` arms this same stop watch).
- **E3 A fork inside `sleep 40`** → the fork re-runs the call (Claude Code drops a call with no result); the
  Esc stops a long call within ~100 ms of `busy`.
- **E4 Nothing to stop** → idle with the box on screen for 6 s, or 45 s with no turn → the watch ends.
- **E5 A dormant fork** (background) → the watch waits (1 s timer) until it starts.
- **E6 Restart / restore / Deactivate of a "Fork interrupted" fork** → the watch re-arms while the next start
  would still continue a turn; a "Restart uninterrupted" answer (either restart question) clears the intent.
- **E7 A fork-carry draft** (DRF-07) → held during the watch, then filled. With a first message nothing is carried.
- **E8 The tab torn out to another window** → the watch ends; the intent stays for the next start.
- **E9 The switch off where the fork runs** → no dialog (a fork only prepares the continuation).

---

### INT-07 · The same questions asked from Telegram

> **NOT BUILT** (MESSAGING.md §21.37) · **P1 when built** · **Needs** F-TG

**Phases**
1. `/restartsession` at rest on an interrupted session, or the card's 🔄 Restart → the topic asks ⏸ Restart
   interrupted / ▶ Restart uninterrupted / Cancel (tokens `restart-keep` / `restart-uninterrupt`; the words since
   2026-11-06, NOT BUILT — Continue the turn / Keep it interrupted before); never a dialog on the PC.
2. ▶ Reactivate, and the confirmed restart of a RUNNING turn → keep it interrupted (no question). Since
   2026-11-06 (NOT BUILT) the confirm of a RUNNING turn appears only with the switch off; with it on,
   `/restartsession` and the card's 🔄 Restart ask the third question instead (INT-08 phase 6).
3. `/forksession`, the card's ⑂ Fork, the Search topic's ⑂ → "Fork interrupted / uninterrupted" in the topic
   when the fork would continue a turn.
4. (2026-11-06, NOT BUILT) In the 🔎 Search topic, type "fork the <title> session" while that session runs.
   *Expect:* the assistant does not fork at once: it asks interrupted or uninterrupted (its `fork` tool refused
   with that question); answer "interrupted" → the fork opens and its stop watch stops its continued turn
   (`[fork-stop] <fork8> armed (fork)` … `stopped`). *Check:* [LOG] `[ai-search] tool fork <sid8>: the fork
   would continue a turn (running) - the user's answer is needed`, then the open with the answer.

---

### INT-08 · Restarting a session in the middle of a turn asks how

> **NOT BUILT** (2026-11-06) · **P0 when built** · **Needs** mock (`hold`, `bash "sleep 40"`), F-TG for phase 6 · **Spec** HOOKS.md *Interrupted turns* (the third question)

**Promise.** Restarting a session whose turn the restarted Claude would continue by itself asks whether that
turn may go on; the default stops it without the user racing to press Esc, and nothing is asked when no turn
would go on.

**Phases**
1. **Running.** *Do:* `long [[mock bash "echo 1"; hold g1; reply "done"]]` (Running).
2. **Restart.** *Do:* tab menu → Restart session. *Expect:* a dialog **Restart a session in the middle of a
   turn?** — **Restart interrupted** (default, Enter) / **Restart uninterrupted** / **Cancel**; the text names
   a tool call that would run again when there is one. *Check:* [LOG] `[nav] restart-question <sid8> (the turn
   runs…)`.
3. **Restart interrupted** (Enter). *Expect:* the tab restarts, locked read-only; when the new claude
   continues the turn (heartbeat `busy`) ONE Esc is written; the lock is released. *Check:* [ENG]
   `stopForkedTurn` true until the watch ends, then false; [LOG] `[fork-stop] <sid8> restart: the user chose
   "Restart interrupted"`, `… armed (restart interrupted)`, `… stopped`; [MOCK] the continuation request
   starts and is aborted; [TR] the interrupt row under the continuation.
4. **Restart uninterrupted** (repeat with a running turn). *Expect:* the restarted claude carries on with the
   turn; no lock, no Esc. *Check:* [LOG] `restart-answer <sid8> -> let-turn-continue`.
5. **Cancel.** *Expect:* no restart at all; the turn keeps running in the old claude.
6. **From Telegram.** *Do:* `/restartsession` in the running session's topic (or the card's 🔄 Restart).
   *Expect:* no dialog on the PC; the topic asks ⏸ Restart interrupted / ▶ Restart uninterrupted / Cancel;
   a tap restarts with that answer (phase 3 or 4's outcome). *Check:* [LOG] `remote telegram restart <sid8> ->
   asked: the turn would go on (running…)`, `/restartsession <sid8> -> restart interrupted`.

**Edge cases**
- **E1 A turn the USER interrupted** (Esc) → INT-05's question, never this one.
- **E2 A finished turn at rest** → no dialog (`[restart-question] <sid8> not asked: the turn is finished`).
- **E3 Needs approval / a call in flight / a turn a crash cut off, at rest** → the dialog ("stopped in the
  middle of a turn").
- **E4 The switch off** (a project `settings.local.json` sets it 0) → no dialog; from Telegram, a running turn
  gets the old "the turn is cut off" confirm.
- **E5 Restart from the Manager for a session another window hosts** → the dialog in the Manager's window; the
  hosting window restarts with the answer.
- **E6 A never-messaged fork** (no transcript of its own) → the restart re-forks it; the source's tail and
  state decide (`re-forks its source` in the log).
- **E7 A fork carrying a "Fork interrupted" intent** → Restart uninterrupted clears it; Restart interrupted
  keeps watching.
- **E8 The pane hosts another session by the answer** (an in-session `/resume`) → restarted without it.
- **E9 A Codex session, a parked tab** → no dialog.

---

### INT-09 · Restart and fork offer to take back an API error

> **NOT BUILT** (2026-11-06) · **P0 when built** · **Needs** mock (`say` + `drop`: a server error after output began), F-TG for phase 5 · **Spec** HOOKS.md *Interrupted turns* (situation B), *API-error turns*

**Promise.** A turn that died on an API error after output began ("API Error: Server error mid-response") can be continued
from a Restart or a Fork by answering "uninterrupted": the error is taken back and the new Claude carries on by itself. An
"interrupted" answer takes the error back too and stops the continuation with one Esc, so the new Claude waits with a regular
`[Request interrupted by user]` in place of the error (the user's rule of 2026-11-06: "interrupted keeps but replaces error
with regular interrupt").

**Phases**
1. **The error.** *Do:* `x [[mock think "…"; drop server_error]]` (thinking, then the stream cut). *Expect:* the tab shows
   `API Error: Server error mid-response…`; state Error. *Check:* [TR] the error row (`truncatedAfterOutput`).
2. **Restart.** *Do:* tab menu → Restart session. *Expect:* **Restart a session whose turn stopped on an API error?** quoting
   the error — **Restart interrupted** (default) / **Restart uninterrupted** / **Cancel**.
3. **Restart uninterrupted.** *Expect:* the old claude exits, ONE `last-prompt` line is appended (aimed at the tool result /
   prompt below the half-response), the new claude starts with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` and continues the turn
   by itself (`Continue from where you left off.`). *Check:* [LOG] `[api-error-rewind] <sid8> restart: rewound past …`; [MOCK]
   the continuation request.
4. **Fork uninterrupted** (repeat phase 1, then tab menu → Fork session). *Expect:* **Fork a session whose turn stopped on an
   API error?**; "Fork uninterrupted" → the line lands in the SOURCE's transcript while the source's claude still runs, the
   fork opens and starts at once and carries on with the turn; the source still shows the error and waits. *Check:* [LOG]
   `[api-error-rewind] <src8> fork: rewound past … (claude pid N still runs the source …)`, `[nav] fork-start <fork8> started
   in place`; [MOCK] the fork's continuation request; the source's tab unchanged.
5. **From Telegram.** `/restartsession` and `/forksession` in that session's topic → the same questions with the error
   quoted; the fork's buttons are `fork-take-back-and-interrupt` / `fork-take-back-and-continue`. No dialog on the PC.
6. **Restart interrupted** (repeat phase 1, then Restart → **Restart interrupted**, Enter). *Expect:* the line is appended as
   in phase 3 and the new claude starts the continuation, locked read-only; ONE Esc stops it; the lock is released; the tab
   waits. *Check:* [LOG] `[api-error-rewind] <sid8> restart: rewound past …`, `[fork-stop] <sid8> restart: the user chose
   "Restart interrupted"`, `… armed (restart interrupted)`, `… Esc pressed (1/3)`, `… stopped`; [TR] the active branch ends in
   `[Request interrupted by user]`, the error on the dead branch; a second Restart then asks INT-05's question.
7. **Fork interrupted** (repeat phase 1, then Fork → **Fork interrupted**). *Expect:* phase 4's take-back and in-place start,
   plus the stop watch on the fork: ONE Esc stops its continuation; the fork waits with a regular interrupt. *Check:* [ENG]
   the fork's `stopForkedTurn`; [LOG] `fork-answer <src8> -> fork interrupted (take-back-and-interrupt)`, `[fork-stop] <fork8>
   armed (fork)` … `stopped`.

**Edge cases**
- **E1 Restart interrupted with a skipped take-back** (another tab's claude runs the conversation) → the error stays,
  nothing runs, the watch ends at its idle settle (`nothing to stop`).
- **E2 Fork interrupted with the switch off in a settings file** → the take-back happens, nothing starts to stop, the fork
  waits; the dialog said so (no Esc promised).
- **E3 `resumeApiErrorTurns` off** → no question; the restart keeps the error, as every restart does then.
- **E4 The switch off in a settings file** → asked; the text says the next message continues it; the line is still appended.
- **E5 A second fork after a take-back** → situation A (Claude Code continues by itself): the stop watch answers "interrupted".
- **E6 A dormant fork that starts after the source's claude exited** → it reads the source's re-stamp and waits at the error
  (the in-place start keeps that window ~1 s).
- **E7 A never-messaged fork restarted** → the re-fork takes its SOURCE's error back (`restart re-fork of <sid8>`).
- **E8 The AI search's fork** (the Telegram Search topic) → refused until `turn`; `uninterrupted` → the take-back,
  `interrupted` → the take-back and the stop watch.
- **E9 A refusal-class error** (a refusal, a DLP denial) or a target Claude Code would not continue (a meta row, a compaction
  summary) → no question.

---

### INT-10 · Forking a session the user interrupted asks how

> **NOT BUILT** (2026-11-06) · **P1 when built** · **Needs** mock (`hold`), Esc, F-TG for phase 5 · **Spec** HOOKS.md *Interrupted turns* (situation C)

**Promise.** Forking a session whose last turn the user stopped with Esc asks whether the fork carries on with that turn:
"uninterrupted" takes the interrupt back for the fork (the source stays interrupted), "interrupted" forks it as it is.

**Phases**
1. **Interrupt.** *Do:* `do x [[mock stream 5 50ms; say "a long answer …"; hold g1; reply "end"]]`, press Esc while text
   streams. *Expect:* `[Request interrupted by user]`; Waiting.
2. **Fork.** *Do:* tab menu → Fork session. *Expect:* a dialog **Fork a session you interrupted?** quoting the prompt that
   would be sent again — **Fork interrupted** (default, Enter) / **Fork uninterrupted** / **Cancel**. *Check:* [LOG] `[nav]
   fork-question <src8> (<origin>; the user's interrupt)`.
3. **Fork uninterrupted.** *Expect:* ONE line in the SOURCE's transcript (aimed at the prompt) while its claude still runs;
   the fork opens, starts at once with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` and sends the prompt again; the source's tab
   still shows the interrupt and waits. *Check:* [LOG] `[interrupt-rewind] <src8> fork: took back … (claude pid N still runs
   the source …)`, `fork-answer <src8> -> fork uninterrupted (take-back-and-continue)`, `[nav] fork-start <fork8> started in
   place`; [MOCK] the fork's request.
4. **Fork interrupted** (repeat phases 1–2). *Expect:* a plain fork: no line, no lock; it waits at the interrupt like its
   source. *Check:* [LOG] `fork-answer <src8> -> fork interrupted (uninterrupted)`.
5. **From Telegram.** `/forksession` in the source's topic → the same question (⏸ Fork interrupted `fork-keep-interrupt` /
   ▶ Fork uninterrupted `fork-take-back-and-continue` / Cancel); the 🔎 Search topic's assistant refuses its fork until the
   user answered. No dialog on the PC.

**Edge cases**
- **E1 Esc during a tool call** → the take-back lands on the last finished tool result; the fork carries on from it.
- **E2 The switch off in a settings file** → asked; the text says the next message in the fork continues it; the line is
  still appended.
- **E3 A target Claude Code would not continue** (a denied tool result, a slash command's meta text, a compaction summary)
  → no question; a plain fork.
- **E4 A second fork after a take-back** → situation A (Claude Code sends the prompt again by itself): the stop watch answers
  "interrupted".
- **E5 Esc before any output** → no interrupt row: situation A (the prompt is resent by itself).

---

### INT-11 · A fresh profile ships the auto-continue switch

> **NOT BUILT** (2026-11-06) · **P1 when built** · **Needs** a fresh profile · **Spec** ENV_VARS.md §8 (v3), HOOKS.md *Interrupted turns*

**Promise.** Agentmaster sets `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` for its sessions by itself, so a cut-off turn goes on
after a restart without the user's own Claude Code settings; a user who removes it keeps it removed.

**Phases**
1. **Fresh profile.** *Do:* start Agentmaster on an empty profile, with no `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` in any Claude
   Code settings file. *Expect:* ⚙ → Environment variables ▸ Global lists `CLAUDE_CODE_MAX_RETRIES=50000`,
   `CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1` and `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1`. *Check:* [FILE] the profile's
   `settings.json` has `envDefaultsVersion` 3.
2. **An updated profile.** *Do:* a profile at `envDefaultsVersion` 2. *Expect:* the v3 line alone is added, on its own line.
3. **A cut-off turn goes on.** *Do:* `long [[mock bash "echo 1"; hold g1; reply "done"]]`, quit while it runs, reopen.
   *Expect:* the restore wake starts the tab and the turn continues by itself (INT-04). *Check:* [MOCK] the continuation.
4. **Removed stays removed.** *Do:* delete the line in the cog, Save, restart. *Expect:* it does not come back; a Restart of a
   turn that would go on no longer asks (nothing continues by itself), and an "uninterrupted" answer to INT-05 / INT-09 still
   sets the switch for that one start.

**Edge cases**
- **E1 A settings file sets it off** (`settings.local.json` → `0`) → the file wins; the questions say so.
- **E2 A user's own value** (`claude_code_resume_interrupted_turn=0` in the Global env before the seed) → kept, never
  duplicated.
- **E3 A folder's env sets it 0** → that folder's sessions do not continue by themselves.

---

### INT-12 · A cut-off response, a temporary API failure or a failed sign-in restarts the session by itself

> **Since** production 0.8.0.12 / v0.8.2-prerelease for "Connection lost mid-response"; **NOT BUILT** (2026-11-10) for the rest of the cut-off family (phase 6, E3) and the temporary API failures (phase 7, E3, E11); **NOT BUILT** (2026-11-25) for the series that keeps healing, the carried draft, the badge's countdown and buttons, the Telegram card's buttons, the wake and the give-up toast (phases 3, 4, 7, 8, E12); **NOT BUILT** (2026-11-26) for a failed sign-in (phase 9, E15) · **P0** · **Needs** mock (`say` + `drop`; `hold` for phase 6; a 5xx `error` past Claude Code's retries for phases 7 and 8; a 401 `error` for phase 9), a second tab; Telegram for phase 8's card; for phase 9 a test machine whose Claude login can be changed (a copy of `.credentials.json` restored over it, or a /login) · **Spec** HOOKS.md *Connection lost mid-response — the automatic restart*, its *Keep healing until it works* and *A failed sign-in*

**Promise.** A turn that dies on a response Claude Code cut off — "API Error: Connection lost mid-response. The response above
may be incomplete.", "The response stopped arriving", every other "… The response above may be incomplete." and the "… before a
response was produced. Try again." ones — goes on by itself: the window that hosts the tab restarts the session as "Restart
uninterrupted" — no question, no tab switch — and the restarted Claude continues the turn. A turn that dies on a TEMPORARY API
failure after Claude Code's own retries ("… This is a server-side issue, usually temporary …", "Repeated 529 Overloaded errors",
"Connection error.", "Request timed out", …) goes on the same way after a wait. Either kind keeps being restarted while the API
keeps failing — one series per stretch of trouble: 30 s, 1, 2, 4, 8, then every 10 minutes (each wait up to 10 % shorter per
session and step), for 6 hours after the series' first error (a cut-off response's first restart runs at once) — and the first
session the API answers again wakes every other waiting one, 10 s apart. A turn that dies on a FAILED SIGN-IN ("Not logged in ·
Please run /login", "Please run /login · API Error: 401 …", "Login expired", "OAuth token revoked") goes on once the Claude login
every claude.exe shares changes — a /login in any tab, another Claude Code refreshing it — and waits for a sign-in, restarting
nothing, while it has not. An error that needs the user (a limit, credits, an API key, any other sign-in or credentials text,
/model, a refusal, a prompt too long) is never restarted. An unsent draft in the input box is carried across the restart and
typed back into the new box, and nothing running in the background is lost to it. The tab badge counts down to the next try
(⟳ Restart now, ✕ Stop), the Telegram card shows the plan (🔁 Restart now, ✋ Stop), and the Error toast shows only when the
series gives up — once per error type per 5 minutes across the app.

**Phases**
1. **The failure in a background tab.** *Do:* F-S in tab A; `fix it [[mock bash "echo step1"; say "I will now"; drop]]`;
   select tab B at once. *Expect:* tab A reads Error for a moment, then restarts in place — Idle → (Error) → Waiting → Running
   → Waiting; tab B stays selected; no dialog; no Error toast. *Check:* [LOG] `[auto-restart] <sid8> a cut-off response: … —
   reading its transcript to restart it uninterrupted (try 1 of its series)`, `[notify-hold] <sid8> running -> error (an API
   error …)`, `[nav] auto-restart-begin <sid8> (a cut-off response: error row <uuid8>, taken back to the … <uuid8>; automatic
   restart 1 of its series)`, `[api-error-rewind] <sid8> restart: rewound past "API Error: Connection lost mid-response…"`,
   `[nav] auto-restart-done <sid8> (restarted in place, uninterrupted …)`, `[auto-restart] <sid8> healed: the API answered the
   continuation (…) N s after the automatic restart; its held Error toast is dropped (held N s)`; [TR] ONE `last-prompt` line
   (`explicit:true`), then `Continue from where you left off.`; [MOCK] the continuation request. A continuation the mock answers
   at once reads `healed: the continued turn already ended` when no scan saw it run (INT-01's measurement), or `healed: the API
   answered the continuation` when the scanner saw its reply line first.
2. **The queue goes on.** *Do:* queue two prompts in tab A with its runner on Auto, then phase 1's failure. *Expect:*
   stop-on-error pauses the runner at the error, the heal gives Auto back, and the next prompt is sent after the healed turn
   (and the 40 s settle). *Check:* autorunner.log `[stop-on-error] paused <sid>`, then `[stop-on-error] resumed <sid>` as soon as
   the restarted turn runs (DELIVERY.md §22; on a build before 2026-12-25 `[auto-restart] <sid> runner back to Full` at the heal).
3. **A draft is carried** (2026-11-25, NOT BUILT; until then a draft HELD the restart, with no end — session `3c9c2455`).
   *Do:* type an unsent message into tab A's box while its turn runs (`fix it [[mock bash "echo step1"; say "I will now";
   drop]]`, the continuation answered with a few seconds of `think` before its reply), then let it fail; stop typing. *Expect:*
   the restart of phase 1 at once, the box empty while the continuation runs (the tab's 3 dots stay), then, once the continued
   turn rests, the draft typed back into the new box — not sent; no toast. *Check:* [LOG] `[nav] auto-restart-begin <sid8> (…;
   carrying an unsent draft of N chars)`, `[auto-restart] <sid8> carries the unsent draft across the restart (read from the live
   box, chars=N, journal=0 paste(s))`, `[draft-restore] <sid8> armed: the unsent draft the automatic restart carried will be
   typed back once the continued turn comes to rest`, then — after the healed line — `remembered draft typed back into the input
   box (…) - NOT submitted, verifying` and `draft RESTORED + VERIFIED in the input box (…)`; [SCR] the box holds the draft after
   the reply. *Then:* repeat with a pasted multi-line block in the draft (Ctrl+V of 20 lines). *Expect:* the block comes back
   (claude's own `[Pasted text #N +20 lines]` in the new box; Copy Current Prompt gives the 20 lines). *Then:* repeat, typing
   without pause through the failure. *Expect:* `waiting before the restart: you are typing in its input box`, the restart once
   the box stops changing (at most 30 s), the draft — with what was typed — carried.
4. **The series** (2026-11-25, NOT BUILT; the 3-in-30-minutes budget is gone). *Do:* fail the same session again after each
   restart (a new error row each time, each continuation dying within a minute). *Expect:* restart 1 at once (a cut-off
   response), then restart 2 after ~1 minute, 3 after ~2, 4 after ~4, 5 after ~8, and every later one after ~10 minutes, each
   wait counted from its error and up to 10 % shorter (a temporary failure's series starts with ~30 s instead of at once:
   phase 7); no toast at any of them. *Check:* [LOG] `waiting 5N s before the restart: the wait before the next automatic restart
   (the API failed again just now) — automatic restart 2 of its series (it keeps trying for 6 h after the series' first error, at
   most 10 min apart)` (the seconds vary with the session's share), `NOT healed: the continued turn ended in Error again … — the
   series' next try follows`; [UI] the badge counts down each wait (phase 8). *Then:* let it heal, wait 11 minutes, fail it again.
   *Expect:* a NEW series (`try 1 of its series`, at once).
5. **Off.** *Do:* cog → Sessions → "Restart a session by itself after a cut-off response, a temporary API failure or a failed
   sign-in" off, Save; fail. *Expect:* `not restarted: the automatic restart is off (Settings > Sessions)`, Error as before,
   the toast at once.
6. **The response stopped arriving** (the 2026-11-10 report, session `0c947da9`). *Do:* `fix it [[mock bash "echo step1"; think
   "…"; hold g]]` and leave the gate shut past Claude Code's stream watchdog (5.5 minutes of silence in the report). *Expect:*
   the tab shows "API Error: The response stopped arriving. The response above may be incomplete." for a moment, then phase 1's
   restart and continuation. *Check:* [TR] the error row's `streamCutCause:"watchdog"`; [LOG] phase 1's lines, the
   `[api-error-rewind]` line naming the stopped-arriving error.
7. **A temporary API failure** (the user's "Search claude code for other variants of errors we should recover from",
   2026-11-10). *Do:* in tab A, a turn whose request the mock fails with a 5xx (`error 529 overloaded_error`, or `error 500`)
   on every attempt until Claude Code's own retries give up (minutes: up to 15 attempts), then answers normally; select tab B.
   *Expect:* tab A shows "API Error: 529 Overloaded. This is a server-side issue, usually temporary …" (or "Repeated 529
   Overloaded errors …", or "API Error: Overloaded") and stays in Error ~30 s (27–30 s: its own share; 2026-11-25 — it was
   ~1 minute); no toast; then phase 1's restart, onto the prompt (nothing was produced), and the turn goes on. *Check:* [LOG]
   `[auto-restart] <sid8> waiting 2N s before the restart: the wait before the next automatic restart (the API failed again just
   now) — automatic restart 1 of its series (…)`, `[notify-hold] <sid8> running -> error (an API error …)`, then `no longer
   waiting (…)`, `[auto-restart] <sid8> a temporary API failure: … reading its transcript to restart it uninterrupted (try 1 of its
   series)`, `[nav] auto-restart-begin <sid8> (a temporary API failure: error row <uuid8>, taken back to the prompt <uuid8>;
   automatic restart 1 of its series)`, `healed …`. *Then:* fail it again and again (the mock failing past the retries each time).
   *Expect:* phase 4's steps — 1, 2, 4, 8, then every 10 minutes — no over-budget, no toast; the 2026-11-25 shape of session
   `bd8f5806` (Overloaded on the first restart's continuation 36 s later, healed on the second) heals on restart 2 with no toast
   at all.
8. **The plan on screen, its buttons, the wake and the give-up** (2026-11-25, NOT BUILT). *Do:* phase 7's failure in tab A,
   tab A selected. *Expect:* the badge shows a rose row under its second line, at rest too: `⟳ restarts by itself in 0:2N · try 1
   · Overloaded (529)` counting down each second, then `⟳ restarting now · try 1`, gone after the restart; its tooltip names the
   series. *Check:* [UIA] `am.badge.<key8>.restartnow`, `am.badge.<key8>.restartstop`. *Then:* a second failure; press ⟳ Restart
   now during its wait. *Expect:* the restart at once; [LOG] `Restart now: the user skips the rest of the wait`, `no longer
   waiting (…) — you pressed Restart now`, `[nav] auto-restart-now (tab badge) <sid8> -> restarting`. *Then:* a third failure;
   press ✕ Stop. *Expect:* the row goes away, the session waits at the error, NO toast; [LOG] `Stop: the user takes this error
   over — no automatic restart, no toast`, `not restarted: you stopped the automatic restart of this error`, `[notify-drop] …`.
   *Then:* type a prompt (the episode ends), fail it again. *Expect:* a new series (`try 1 of its series`).
   - **Held:** during a wait, type into tab A's box without pause. *Expect:* `⏸ restart waits: you are typing in its input box
     · try N · Overloaded (529)`, no countdown; the restart within 30 s even while typing goes on (phase 3).
   - **Telegram** (messaging on, tab A's topic): *Expect:* the card's `⚠` line, then `🔁 Restarts by itself at HH:MM · try N ·
     until HH:MM` (or `⏸ The automatic restart waits: you are typing in its input box · try N`), no "🔄 Restart Session restarts
     it" line, and on Main the row [🔁 Restart now] [✋ Stop] in place of 🔄 Restart Session. *Do:* tap 🔁 Restart now. *Expect:*
     the toast "🔁 Restarting it now, uninterrupted - the card shows how it goes.", the restart, the card back to its working
     form; [LOG] `[auto-restart] <sid8> Telegram's Restart now -> restarting`. *Do:* on the next failure tap ✋ Stop. *Expect:*
     "✋ Stopped: the automatic restart leaves this error to you.", the plan line and the buttons gone, 🔄 Restart Session back.
     A tap while something holds the restart answers "⏸ Not yet: something at the PC holds the restart (the card says what).
     It runs once that passes."
   - **The wake:** *Do:* fail tabs A, B and C on the same outage (the mock failing everything), let each reach a wait of 4
     minutes or more (its 4th try), then let the mock answer again. *Expect:* the first session whose restart is answered heals
     (`healed: the API answered the continuation … every other session waiting on an API error restarts now, 10 s apart`); the
     other two restart within ~10 s and ~20 s of that heal instead of at their own steps; [LOG] their `waiting …` lines are
     followed by `no longer waiting` well before their step would end.
   - **The give-up:** *Do:* keep the mock failing past 6 hours of one series (or run a build whose `kAutoRestartSeriesMs` is
     cut to minutes). *Expect:* `gives up: the automatic restarts have gone on for 6 hours and the API still fails — after N
     automatic restart(s) the session waits at the error for you`, ONE toast "Stopped restarting by itself after N tries:
     Overloaded (529). It waits for you." (none while tab A is the focused tab of the active window, as every completion toast);
     a second session giving up within 5 minutes on the same error type shows NO toast: `[notify-throttle] <sid8> give-up toast
     not shown: a toast of the same error type (http 529) showed within the last 5 min`. The classic Error toast follows the same
     throttle (`[notify-throttle] <sid8> running -> error not shown: a toast of the same error type (…) showed within the last 5
     min`).
9. **A failed sign-in** (the user's report of 2026-11-26, session `a2dad9de` "Not logged in · Please run /login", NOT BUILT).
   *Do:* tab A signed in with /login (the mock reached through `ANTHROPIC_BASE_URL`); a turn whose next request the mock answers
   `401 {"type":"error","error":{"type":"authentication_error","message":"Invalid authentication credentials"}}`, so Claude Code
   writes "Please run /login · API Error: 401 Invalid authentication credentials"; leave `<claude config>\.credentials.json`
   alone. *Expect:* Error, and the badge `⏸ restart waits: for a sign-in — run /login in any tab (the Claude login has not
   changed since it failed) · try 1 · Please run /login (401)` with no countdown — no restart and no toast for as long as the
   login file is not written; the badge's tooltip names the login watch and the pace (30 s, 1, 2, 4, 8, 16, then 30 minutes).
   *Check:* [LOG] `[auto-restart] <sid8> waiting before the restart: for a sign-in — run /login in any tab …`; no `[nav]
   auto-restart-begin`; the login file's bytes unchanged and never opened by Agentmaster (Process Monitor: attribute reads
   only). *Then:* write the login file (copy it over itself, or /login in tab B), the mock answering again. *Expect:* tab A
   restarts within ~10 s; [LOG] `waiting N s before the restart: its turn after a sign-in (the Claude login changed: the
   waiting sessions restart one by one, 10 s apart)`, `a failed sign-in: … reading its transcript to restart it uninterrupted
   (try 1 of its series)`, `[api-error-rewind] … rewound past "Please run /login …"`, `healed …`. *Then:* tabs A, B and C held
   the same way; one write of the login file. *Expect:* they restart one by one, ~10 s apart. *Then:* a2dad9de's race — write
   the login file within a minute BEFORE the 401 lands (or right after it). *Expect:* no hold: `waiting 2N s before the
   restart: the wait before the next automatic restart (the Claude login changed around the error)`, the restart after its
   ~30 s step. *Then:* a held tab, ⟳ Restart now. *Expect:* the restart at once (Restart now skips the wait for a sign-in).
   *Then:* a restart whose continuation fails again on an unchanged login. *Expect:* the hold again, not the next step (no
   restart loop).

**Edge cases**
- **E1 A split tab** (tab A split, a shell in the focused pane) → only Claude's pane (its `WT_SESSION`) is restarted; the
  shell keeps running.
- **E2 Background work** (a `run_in_background` shell still running) → `waiting before the restart: claude still runs
  background work …`; the restart comes when the job ends.
- **E3 A server error mid-response** (`drop server_error`: "Server error mid-response") → restarted like phase 1 (the whole
  cut-off family; INT-09's question stays for a manual Restart). An HTTP error that outlived Claude Code's own retries (`error
  529 overloaded_error` with retries exhausted) is a TEMPORARY failure since 2026-11-10 → restarted after its back-off (phase
  7), not at once.
- **E4 The take-back skipped** (the same conversation runs in a second tab, OBSERVER.md §20) → one restart; the error stays;
  `NOT healed: still Error 120 s after the automatic restart — the series' next try follows`; the re-asserted Error waits its
  step, then `gives up: not restarted (already-restarted): … — after 1 automatic restart(s) the session waits at the error for
  you` and the give-up toast ("Stopped restarting by itself after 1 try: …").
- **E5 A preset session whose key is gone** → no "This preset can't start" dialog; `gives up: not restarted: the restart was
  refused: …`; the give-up toast shows.
- **E6 An adopted session** (`claude` typed into a `+` tab) → `not restarted: an adopted session …`.
- **E7 "Fork interrupted" / "Restart interrupted" recorded on the session** → `not restarted: the user chose to keep this
  session's turn stopped …`.
- **E8 `resumeApiErrorTurns` off** → `not restarted: "Continue a turn that ended in an API error" is off …`.
- **E9 A Deactivated (dormant) tab in Error** → no automatic restart; entering the tab resumes it and the Deactivate seam's
  take-back continues the turn (INT-02).
- **E10 The user types a prompt into the errored session before the restart** → the episode ends (`let go: the Error
  episode ended …`); the user's turn runs; nothing is restarted. The same during a temporary failure's back-off (phase 7):
  the held toast is dropped with the track.
- **E11 An error that needs the user** (the mock's `error 429` shaped as a usage limit — "You've hit your session limit ·
  resets …" —, "Prompt is too long", "Opus is experiencing high load, please use /model to switch to Sonnet", a 401 to a
  session signed in with an API key — "Invalid API key · Fix external API key") → no `[auto-restart]` line at all (the gate
  ignores it), Error and the toast at once, as before the feature. (A 401 "Please run /login" of a /login session is a failed
  sign-in since 2026-11-26: phase 9.)
- **E12 A draft typed during a wait** (2026-11-25, NOT BUILT; before, an unsent draft held the restart and showed the toast)
  → the restart comes at its step once the typing has stopped (at most 30 s of `you are typing in its input box` while it goes
  on); the draft is carried and typed back once the continued turn rests (phase 3); no toast.
- **E13 A carried draft the user replaces** (2026-11-25, NOT BUILT): type into the box while the continuation runs →
  `[draft-restore] <sid8> box already holds text - the live draft wins, re-fill dropped`; the user's text stays, the carried
  draft is not typed over it. Send a message during the continuation, then let it rest → the carried draft is still typed back
  into the empty box (it was never sent).
- **E14 A continuation that dies again before the type-back** → the next restart waits `a delivery, a draft fill or the fork
  stop watch owns the input box` for a few seconds while the draft is typed into the box at the error, then captures it there
  (`read from the live box`).
- **E15 A failed sign-in with no login file to watch** (2026-11-26, NOT BUILT: `.credentials.json` renamed away, a signed-out
  machine) → no hold: the sign-in pace alone — `waiting 2N s before the restart: the wait before the next automatic restart
  (the Claude login file cannot be watched: the sign-in pace alone)`, then 1, 2, 4, 8, 16 and every 30 minutes, for 6 hours;
  the file coming back (a /login) wakes it within ~10 s like phase 9.

### INT-13 · A session whose background work a restart stopped is woken with "Resume"

> **NOT BUILT** (2026-12-04) · **P1** · **Needs** mock (`bash` with `run_in_background`, `say`), Claude Code 2.1.322+ with the
> bundled mods on (agentmaster-link 0.2.0), a second tab for phase 4 · **Spec** HOOKS.md *Background work a restart stopped —
> the wake*

**Promise.** A turn that ENDED while background work it started still ran — a `run_in_background` shell, a Monitor watch, a
background agent — goes on after a restart stopped that work: Agentmaster's own restart (a swap, an update, a crash), Restart
session answered "uninterrupted" or not asked, a deactivated tab entered again, a resume. The window that started the claude
again reads Claude Code's own verdict ("Background shell command didn't finish before the previous session ended") and, once the
session rests, sends it "Resume" through the agentmaster-link mod — shown in the tab as a prompt from the plugin, never as the
user's — with what stopped (each task's description, id and output file) handed to the model as a system-reminder the user
never sees. Never for a fork (its source still runs the work), work older than the last turn, a turn the user stopped with Esc,
a restart answered "Restart interrupted", or with the cog's switch off.

**Phases**
1. **A restart of the tab.** *Do:* F-S in tab A; `wait for it [[mock bash {"command":"sleep 600","description":"Wait for the
   build","run_in_background":true}; say "The build runs; its notice will bring me back."]]`; wait until the reply; Restart
   session (answer "Restart uninterrupted" if asked). *Expect:* within ~10 s of the restart the tab shows "Prompt from the
   agentmaster-link plugin: Resume" and the mock gets a request; the box keeps whatever the user had typed. *Check:* [LOG]
   `[bg-wake] <sid8> the restart stopped background work its last turn waited on (Bash "Wait for the build" (<task>)) [restart]:
   "Resume" goes once the session rests`, then `[bg-wake] <sid8> woke it: "Resume" sent through its session link with what
   stopped as a system-reminder (…; N ms) [restart]`; [MOCK] the request's last user message holds `<system-reminder>
   UserPromptSubmit hook additional context: Agentmaster restarted this session's Claude Code (its tab was restarted) while
   background work that your last turn started was still running …` and "The agentmaster-link plugin sent a message:" with
   "Resume" on the next line; [TR] the `queue-operation` enqueue of the notice, its transcript-only line, then the plugin prompt.
2. **Agentmaster's own restart.** *Do:* phase 1's turn, then close every window (or swap the build) and start again; enter tab
   A if it did not start by itself (the restore wake starts it when it read Running). *Expect:* the same wake, `[resume]`.
3. **"Restart interrupted" keeps it stopped.** *Do:* phase 1's turn, Restart session, answer "Restart interrupted". *Expect:*
   no wake; the session waits with Claude Code's notice. *Check:* [LOG] no `[bg-wake]` line for the session (the watch was never
   armed).
4. **A fork is never woken.** *Do:* phase 1's turn, then Fork session (tab B). *Expect:* tab B shows Claude Code's notice and
   waits; no `[bg-wake]` line for tab B's session; tab A's shell still runs.
5. **Older work.** *Do:* phase 1's turn, then a second prompt in tab A (`hi [[mock say "Hello."]]`), then Restart session.
   *Expect:* no wake. *Check:* [LOG] `[bg-wake] <sid8> not woken (older work): the stopped work was started before the last turn
   (its notice is left for your next message) (stopped: <task>) [restart]`.
6. **The user's Esc.** *Do:* a turn that launches the background shell, then Esc before its reply ends; Restart session.
   *Expect:* no wake; [LOG] `not woken (interrupted): you interrupted the last turn (Esc): what it started stays stopped`.
7. **The switch.** *Do:* turn the cog's SESSIONS switch "Wake a session whose background work a restart stopped" off, then
   phase 1. *Expect:* no wake, no `[bg-wake]` line.

**Edge cases**
- **E1 A restart that stopped nothing** (no background work ran) → no `[bg-wake]` line at all (the watch ends silently after 3
  minutes).
- **E2 The user types right after the restart** (before the session rested) → `not woken (a prompt came): a prompt came after
  the notice (it carries the notice to the model)`; the user's prompt carries Claude Code's notice.
- **E3 A claude without the agentmaster-link mod** (bundled mods off in the cog's Claude tab) → `not woken: the session link
  no-link (its claude runs without the agentmaster-link mod: bundled mods off, or Claude Code older than 2.1.322)`.
- **E4 A Monitor watch and two shells** → one wake naming all three, in launch order.
- **E5 A deactivated tab** (Deactivate while the shell runs, enter the tab later) → the wake on entering it, `[deactivate]`.
- **E6 A reopened window's dormant tab entered much later** (phase 2 with tab A left unvisited for an hour, other tabs entered
  meanwhile) → the wake when tab A is entered, `[resume]`; until then its watch is dormant and costs the liveness tick nothing
  (no `[bg-wake]` line for it, none for the tabs whose resume stopped nothing).

### INT-14 · A turn that dies on an API error while background work runs is continued in place, never interrupted

> **NOT BUILT** (2026-12-21) · **P0** · **Needs** mock (`bash` with `run_in_background`, `say`, `drop`; the background-work
> judge's own hidden call answered by the mock with its JSON, e.g. `{"shells":[{"id":"<task>","verdict":"ends-soon","why":"a test
> run"}]}`), Claude Code 2.1.322+ with the bundled mods on (agentmaster-link 0.2.0) · **Spec** HOOKS.md *Connection lost
> mid-response — the automatic restart* → *Background work at the error — continue in place*

**Promise.** A turn that dies on an API error the automatic restart heals while a shell it started in the background (or a
background agent) still runs reads **Error** at once — never Running over a dead turn — and is never interrupted: a Sonnet 5.5
judge reads the conversation and each shell's full command; work that can just be restarted (a dev server, a watcher) is
restarted like any session, anything else is CONTINUED IN PLACE — "Continue" goes to the same claude through the session link
on the series' schedule, and the work keeps running. Without a session link the session waits for the work to end.

**Phases**
1. **Finite work is continued in place.** *Do:* F-S in tab A; `test it [[mock bash {"command":"dotnet test","description":"Run
   the tests","run_in_background":true}; say "The tests run"; drop]]` (the judge answered `ends-soon`). *Expect:* tab A reads
   Error within ~3 s (not Running); the badge's row reads `⏸ restart waits: judging its background work (would a restart interrupt
   it?)`, then `⟳ continuing now · try 1`; the tab shows "Prompt from the agentmaster-link plugin: Continue"; the background
   shell's process is still alive; no restart (the tab's connection is the same). *Check:* [LOG] `[auto-restart] <sid8> judging
   its background work before anything goes (claude's heartbeat: shell)…`, `[auto-restart-judge] <sid8> must not be interrupted:
   Bash "Run the tests" (<task>): ends-soon — … (claude-sonnet-5-5, N ms)`, `[nav] auto-continue-begin <sid8> (a cut-off response:
   error row <uuid8>; continued in place, nothing restarted …)`, `[nav] auto-continue-done <sid8> ("Continue" sent through its
   session link in N ms …)`, `healed: … after the continuation in place`; [MOCK] the request's last user message holds the
   system-reminder "Your previous turn stopped on an API error …" naming the task; [TR] no `last-prompt` take-back line.
2. **Restartable work is restarted.** *Do:* phase 1 with `npm run dev` / "Run the dev server" (the judge answered `restartable`).
   *Expect:* INT-12 phase 1's restart (`[nav] auto-restart-begin`), Claude Code's "… didn't finish before the previous session
   ended" absorbed by the continued turn.
3. **No session link.** *Do:* bundled mods off (the cog's Claude tab), then phase 1. *Expect:* the row reads `⏸ restart waits:
   for its background work to end …`; nothing restarts; when the shell ends, Claude Code's completion notice starts a turn of its
   own (a fresh request) and the episode is let go.
4. **A background agent.** *Do:* phase 1 with a background `Agent` call instead of the shell. *Expect:* `[auto-restart-judge] …
   must not be interrupted: claude reports a background agent … (no call)` and the continuation in place.
5. **Telegram.** *Expect:* the card's `🔁 Continues by itself at …` while it waits for its step, `[🔁 Continue now] [✋ Stop]`;
   a tap answers "🔁 Continuing it now, in place - its background work keeps running.".

**Edge cases**
- **E1 The judge never answers** (the mock holds its call) → after 150 s `the background-work judge did not answer … nothing is
  interrupted`, and the continuation in place.
- **E2 The continuation fails again** (the mock drops it too) → a new Error episode, the series' next step (30 s), the judge's
  verdict from its cache (`[no call]`).
- **E3 A FINISHED turn with a shell running** (no API error) → stays Running (the work goes on); no `[auto-restart]` line.

### INT-15 · A turn that was cut off twice still goes on

> **NOT BUILT** (2026-12-24) · **P0** · **Needs** mock (`bash`, `say`, `delay`), Claude Code 2.1.322+, a kill of the app
> mid-turn · **Spec** HOOKS.md *Interrupted turns* → situation D

**Promise.** A turn that was cut off, went on after the next start, and was cut off again before Claude had answered goes on
once more: after a restart of Agentmaster by itself, after Restart session with the usual question. So does a cut-off turn with
a local command (`/model`, `/reload-plugins`) typed over it. A turn the user stopped with Esc never does.

**Phases**
1. **Cut twice.** *Do:* `go [[mock bash {"command":"echo one","description":"first"}; delay 60000; say "second"]]` in tab A; when
   the shell call is done, kill Agentmaster (its claudes end with it); start it again and wait until tab A works again; kill it
   again within the minute. *Check:* [TR] the last row of tab A's transcript is Claude Code's meta row `Continue from where you
   left off.`; an app without the fix leaves tab A waiting from here on.
2. **A reopened window's tab goes on.** *Do:* start Agentmaster. *Expect:* tab A wakes and works by itself; its last messages
   show no second "Continue …" line and no line of Agentmaster's. *Check:* [LOG] `[buried-turn] <sid8> restore: the cut-off turn is
   reachable again — past 1 "Continue from where you left off." row(s) that never got a reply …`; [TR] three appended lines (two
   `system` / `informational` rows under the lost row, then a `last-prompt` line with `"explicit":true`); [MOCK] a request that holds
   neither note.
3. **Restart session asks and goes on.** *Do:* phase 1, but start the app with the restore wake held off (another window's tab
   in front), then Restart session on tab A. *Expect:* "Restart a session in the middle of a turn?"; "Restart uninterrupted" →
   tab A works by itself; "Restart interrupted" → it starts and one Esc stops it. *Check:* [LOG] `[nav] restart-question <sid8>
   (stopped mid-turn: tool result, hidden)`, `[buried-turn] <sid8> restart: …`.
4. **A command on top.** *Do:* a turn cut off once, the switch `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` off for that start, `/model`
   typed and left with Esc, the switch on again, Restart session. *Expect:* the question names it: "What you ran after it
   stopped (/model) goes out of the conversation either way". Uninterrupted → the turn goes on, and `/model` is gone from the view.
5. **A fork.** *Do:* phase 1's session, Fork session → "Fork uninterrupted". *Expect:* the fork goes on; the source stays where it
   was.

**Edge cases**
- **E1 The user's Esc** under a command or Claude Code's filler reply → nothing is taken back: `no cut-off turn is hidden …`.
- **E2 Three times in a row** (phase 1 with a third kill) → goes on again; each lost row is closed once.
- **E3 The switch off** (a settings file sets it to 0) → no question, no lines: nothing would go on either way.
- **E4 A fork while the source works on its continuation** → `NOT taken back — claude pid N (busy) works on the source right now`;
  the fork waits.
- **E5 An API error or an Esc right after a skill's text or a picture Claude read** → Restart offers "uninterrupted", and the
  turn goes on (until 2026-12-24 it was taken for a turn that cannot).
