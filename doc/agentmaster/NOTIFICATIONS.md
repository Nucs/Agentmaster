# System notifications — Windows toasts when a session leaves Running

> **Also here: the taskbar unread count (§8)** — a red number on Agentmaster's taskbar button counting the
> unread sessions across every window (an `ITaskbarList3` overlay icon). In release 0.6.8.13 since 2026-09-27.
>
> **And the CARD NOTIFICATION (§11, 2026-11-27, NOT BUILT)** — the notification is the session's side panel card: Agentmaster's
> own window on the main screen with the live animated status icon, an AI summary of the turn, the prompt, the reply, the queue;
> a right click opens the tab's menu; the Windows notification goes silently into the notification center. The other style puts
> the card's animated icon beside the title of Windows' own notification. §11.1 records what Windows' notification can and cannot
> do, measured on Windows 11 25H2.
>
> **And the unread FRAME on a window's taskbar preview (§9)** — when you hover Agentmaster's taskbar button, each
> window that holds an unread tab shows its preview inside a frame in the flash-ring color (red by default); the
> frame goes away when every tab of that window is read. Also in Alt+Tab. Written 2026-10-06, NOT BUILT yet.

> Status: **complete — the Settings cog "Notifications" tab + the Running → X toast pipe + click-to-surface
> (bring the hosting window to the FRONT and jump to the session's tab), via a per-identity TOAST COM
> ACTIVATOR (§4a) that also kills the shell's stray-window fallback.** Settings round-trip + the toast HOLD
> gates are unit-tested (engine harness green); the full chain lib-compiles green (TerminalAppLib +
> WindowEmperor). Runtime verification (a live toast + the `[notify]` trace + a click that opens NO stray
> window) pends a deploy — gated on the user's build/deploy permission, and the manifest change means this
> deploy needs a **re-register** of the loose layout.

## 1. What this is & why

Agentmaster's whole point is running **N sessions while you look at one of them**. The Triage Board, the
tab status dot, and the flash ring all signal "a session needs you" — but only **inside** the app. When
the app is minimized, behind your editor, or on another monitor's stack, a finished agent is invisible
until you happen to switch back.

The notification system closes that gap with a **Windows toast** whenever a managed session's status
changes **from Running to anything else** (the default rule — configurable per target state):

```
<session title>
Has completed after 2h30m and is waiting for you
“rebase onto agentmaster and fix the three conflicts in TabHeaderControl...”
```

- **Line 1** — the session's title (the ONE title value, Rule #11: Explorer name == tab title ==
  persisted `SessionInfo.title`).
- **Line 2** — `Has completed after <duration> and is <status>`: the **duration** is the session's
  observed **Running span** (how long the turn worked, compact `2h30m` / `5m12s` form — the tab tooltip's
  `TtSpan`), and the **status** is the state it landed on (`waiting for you` / `needs approval` / `idle` /
  `done` / `error` — the tooltip's `TtStateLabel` vocabulary). When the Running **entry** edge was never
  observed (a session adopted or moved into the window mid-turn), the `after <duration>` clause is
  **omitted** — an honest "no duration" over an under-reported one.
- **Line 3 — WHICH request just came back**: a quoted, one-line truncation of the prompt whose turn just
  finished. Lines 1+2 say *which session* and *what outcome*, but never what it was **doing** — and a
  title names a folder, not a task, which is the missing half when three sessions finish while you are
  elsewhere. Sourced from the registry queue's **newest `Sent` entry**
  (`LastDeliveredPrompt`, SessionModels.h) — the same record the Prompt Queue's SENT summary renders, so
  it covers a prompt **typed straight into the ConPTY** as well as one the autorunner injected. **Both
  origins count**: an `Autorun` prompt is no less the user's message than a `Typed` one (they queued
  it), and filtering by origin would blank the line for exactly the autorunner-driven sessions whose
  completions you are least likely to be watching. Shortened by `PromptPreviewLine` — **first line only**,
  ≤ `kNotifyPromptPreviewChars` (**120**) chars, `...` whenever there is more than what's shown. The
  line is **omitted entirely** when there is no delivered prompt (a never-prompted launch, a managed
  **Codex** — which records no prompts — or a session adopted after its last turn); the toast then reads
  exactly as it did before, two lines. Safe even for a **held** toast fired seconds later: a new prompt
  would have put the session back in Running, which `DecideHeldToast` **drops** on.
- **Clicking the toast surfaces the session**: the hosting window is brought to the **front**
  (restore-if-minimized + foreground) and the session's **tab is selected** — see §4.
- Both managed agents ride it: **Claude** (all six states) and **Codex** at its 3-state floor
  (Running / Waiting / Idle — OBSERVER.md §11f).

This is a **UI-layer consumer of the existing state engine** — no new state source, no engine changes:
the toast fires off the same registry-observer push that recolors the tab status dot, so whatever the
push/pull machinery decided (hooks, transcript-tail reconcile, recon-error, presence-idle release, …)
is exactly what notifies.

## 2. The settings (the cog's "Notifications" tab)

A new top tab in the Settings cog (between **Behavior** and **Tabs & Overlay**; the card widened
560 → 660 so seven tab buttons fit one row). All keys live in `AppSettings` (`settings.json`) and are
read **at fire time** from the page's `_appSettings` — which the cog Save + the cross-window settings
broadcast already keep current — so a change applies **live**, no restart, in every window.

| key | control | default | meaning |
|---|---|---|---|
| `notificationsEnabled` | "Show Windows notifications" toggle | **ON** | the master switch; while OFF the dependents grey out (but keep their stored values) |
| `notifyOnWaiting` | "Waiting for you" checkbox | **ON** | notify on Running → WaitingForInput |
| `notifyOnNeedsApproval` | "Needs approval" checkbox | **ON** | notify on Running → NeedsApproval |
| `notifyOnIdle` | "Idle" checkbox | **ON** | notify on Running → Idle |
| `notifyOnDone` | "Done" checkbox | **ON** | notify on Running → Done (claude exited cleanly) |
| `notifyOnError` | "Error" checkbox | **ON** | notify on Running → Error (the recon-error API-failure capture) |
| `notifySuppressFocused` | "Skip when the tab is focused" toggle | **ON** | skip the toast when the session's tab is the FOCUSED tab of the ACTIVE window (you watched it finish); a focused tab in a **background** window still notifies |
| `notifySound` | "Play the notification sound" toggle | **ON** | OFF emits `<audio silent="true"/>` — a visual-only toast |
| `taskbarUnreadBadge` | TASKBAR ▸ "Show the unread count on the taskbar icon" toggle | **ON** | the red unread-session count on Agentmaster's taskbar button (§8). **Not** greyed by the master: the count and the toasts are separate cues |

- **The transition is always FROM Running** — the five checkboxes pick the *target* states. All checked
  == the requested default rule, "Running to anything else"; unchecking one mutes just that transition.
  An at-rest → at-rest move (e.g. the Waiting → Idle decay, or a manual triage move) never notifies.
- **Missing-key ⇒ ON** (`Persistence.cpp` — every switch defaults true), so a pre-feature
  `settings.json` gets the default rule with zero migration.
- The checkboxes are **read back even while disabled** (master OFF) — like `_setInferGitRoot`, they
  still hold the user's stored preference, and dropping them on Save would silently reset a mute.
- The suppress-focused rule is the flash ring's *"the current tab is always considered visited"*
  applied to toasts (`_activated && tab == _GetFocusedTab()`).

## 3. Architecture (the firing pipe)

```
SessionRegistry::_notify (any session change; bridge/scanner/UI thread)
  └─ per-window dot observer (TerminalPage.AgentEngine.cpp) → dispatcher hop →
     TerminalPage::_UpdateTabAgentDot(id, state, live, dormant)          (UI thread)
       ├─ !live → erase the toast track  ◄── BEFORE the host gate (§5 — the archive seams
       │                                      drop _claudeTabs before this queued hop lands)
       ├─ host gate: _claudeTabs.find(id) — only the ONE hosting window proceeds
       ├─ _SetTabAgentDot / _EvaluateAgentFlash            (the dot + flash ring, unchanged)
       ├─ _EvaluateAgentNotification(id, tab, state, live) ◄── the toast edge tracker
       │    ├─ enter Running on a SEEN edge → stamp _agentNotifyRunningSinceMs[id] = now
       │    ├─ leave Running → consume the stamp (the duration), then the gates:
       │    │     master → per-target-state switch → suppress-focused
       │    ├─ title: registry (Rule #11) → tab text → "Agent session"
       │    └─ _ShowAgentSessionToast(id, title, body, silent)   + "[notify] …" in hooks.log
       └─ _UpdateTabAgentToolTip
```

- **Its own edge tracker.** `_agentNotifyLastState` + `_agentNotifyRunningSinceMs` are DELIBERATELY
  separate from the flash ring's `_agentFlashLastState`, even though both watch the same push: the flash
  holds/erases its map on its own rules (visited-clears, manual Mark Unread, target-state semantics),
  and coupling the two would let a change in either feature silently break the other's edge detection.
  Two small per-window maps are the cheap price of independence.
- **Exactly one toast per transition, N windows notwithstanding.** Every window's observer sees every
  fleet event, but `_UpdateTabAgentDot` proceeds only for a session in **this** window's `_claudeTabs` —
  and a live tab is hosted by exactly one window.
- **Duration = the observed Running span.** The stamp is written only on a **SEEN** entry edge
  (`prev != Running → Running` with a tracked prev). A session first observed **already Running** —
  adopted mid-turn, or its tab moved into this window mid-turn — gets **no stamp**, so its completion
  toast reads `Has completed and is <status>` instead of reporting a span measured from first sight.
  Leaving Running consumes the stamp whether or not a toast is ultimately shown (the span belonged to
  the turn that just ended; a re-entry restamps).
- **Fires for every state producer.** Real hooks (`Stop`, `Notification`), the scanner's synthesized
  reconciles (`recon-stop`, `recon-block`, `recon-error`, presence-idle release, …), and the managed-
  Codex rollout-tail reconcile all mutate the registry through the same notify — the toast keys on the
  resulting *state edge*, not on who produced it.

## 4. The toast itself (`_ShowAgentSessionToast`)

- **ToastGeneric** XML with two or three `<text>` lines; every line goes in as a **DOM text node**
  (`XmlDocument::CreateTextNode`), so XML-special characters (`&`, `<`, quotes …) are escaped by the
  DOM — never hand-built markup. That matters most for **line 3**, which is arbitrary user prompt text
  and by far the likeliest source of them.
- **The template is composed, not picked from literals.** Two independent options — the silent audio
  element and whether line 3 exists at all — would otherwise need four hand-maintained strings. An
  empty `detail` emits only two `<text>` elements, so a session with no delivered prompt produces
  byte-for-byte the toast it always did. (ToastGeneric caps at 4 text elements, and a **banner**
  renders the title + ~2 body lines, so three is the most that shows without expanding it.)
- **Tag + Group replacement.** `Tag = ShortId(sessionId)` (first 8 chars — fits the legacy 16-char Tag
  cap) + `Group = "agentmaster"`: a session's **newer** toast REPLACES its older one in the Action
  Center instead of piling up. Distinct sessions keep distinct toasts.
- **Sound** — the default system notification sound; `notifySound` OFF swaps the template for one with
  `<audio silent="true"/>`.
- **On-screen time — `duration="long"` (~25 s)**, not the default `short` (~5–7 s, set by the user's
  "Show notifications for" ease-of-access setting). The toast schema exposes **only these two values** —
  there is no arbitrary duration — so this is the single lever for "keep it up longer", and long is the
  right end of it: a completion toast exists to be caught while you are looking at *another* window, and
  the short default routinely expires before you glance over. It governs the **banner** only; the toast
  lands in the Action Center either way (where Tag + Group still de-dupes it).
- **`launch` = the session id.** Set as a DOM attribute on `<toast>` (same escaping rationale as the
  text nodes). It is the activation payload — the shell hands it back verbatim as the activator's
  `invokedArgs`, so a click knows exactly which session to surface.
- **Best-effort by design.** `ToastNotificationManager::CreateToastNotifier()` (no-arg — the packaged
  app's AUMID) **throws on a build with no package identity** (unpackaged test hosts), and `Show` can
  fail when notifications are disabled system-wide. Both are swallowed; the FIRST failure logs
  `[notify] toast failed …` (`_agentToastFailLogged` — once is signal, per-fire is noise).

## 4a. Click → surface the session (and why it needed a COM activator)

**The bug this section exists for:** the first cut had no `ToastActivatorCLSID`, so the shell fell back
to a plain **AUMID activation** of the package. For a `FullTrustApplication` that means *launching
the GUI exe with no arguments* — which hits the single-instance handoff, and the running
Emperor obligingly opens **a brand-new window with a default tab**. So a click produced BOTH the
in-process jump *and* a stray window ("opens both the desired tab but also a new window with new tab").
There is no way to tell that launch apart from a user typing `agentmasterdev`: the activation reason
simply isn't carried on the commandline, which is precisely the gap the CLSID fills.

**The fix — `AgentToastActivator.h` (header-only; the `PromptAnchor.h` idiom, included by exactly one
TU so it needs no `.vcxproj` entry).** Both manifests declare a **per-identity** ToastActivatorCLSID,
and the running instance registers a class object for it at engine init. The shell then
**CoCreateInstances that CLSID instead of activating the AUMID**; COM's SCM finds the already-registered
class object and calls `INotificationActivationCallback::Activate` **in the running process** — so **no
second process is ever launched and the stray window cannot exist by construction** (not "is suppressed
after the fact" — the launch never happens).

| | |
|---|---|
| **Manifest** | `<desktop:Extension Category="windows.toastNotificationActivation">` + a `<com:Class>` under a `<com:ExeServer Executable="Agentmaster.exe" Arguments="-ToastActivated">`. **A manifest change ⇒ the loose layout must be re-registered** (`Add-AppxPackage -Register … -ForceUpdateFromAnyVersion`). |
| **CLSIDs** | **Per identity** — release `{7608CBBC-…}`, dev `{6CB0FAE1-…}` — because a CLSID is machine-global COM state and the two installs live side by side (sharing one would let whichever registered last steal the other's clicks). Picked at runtime by `Profiles::IsDevPackage()`. Deliberately **not** more of the shared-CLSID debt PROFILES.md §5 tracks for the defterm/shellext GUIDs. Keep the header constants and the manifests in lockstep — a mismatch silently reverts to the stray-window fallback. |
| **Where it lives** | `TerminalApp.dll`, registered once (`std::once_flag`) from `_InitAgentmasterEngine`. Not `Engine.cpp` (plain C++/no-WinRT by contract) and not the EXE (which deliberately doesn't link the engine — only its header-only bits — while the jump routes through the engine's fan-out). |
| **The jump** | `Activate()` runs on an RPC/COM thread, so it hands off to `ActivateSessionInOtherWindows(id, /*source*/ L"")` — an **empty** source window id, so no window is excluded: we're not "a window asking the others", we're the shell asking the fleet. Whichever window hosts the tab selects it and foregrounds itself via `_FocusClaudeSessionTab(id, /*bringWindowToFront*/ true)` = **restore-if-minimized + `SetForegroundWindow` + the `SwitchToThisWindow` fallback** (the shell may deny a foreground hand-off; the fallback does the Alt+Tab-style switch). A session whose tab closed since the toast was shown simply finds no host — nothing happens, still no stray window. |
| **Logged** | `[nav] notify-click <id8> (toast -> foreground window + jump to tab)` at the callback (so the trail records the click even when no window hosts the session), plus `[notify] toast activator registered …` once at startup. |

Selecting the tab rides the normal tab-switch funnel, so the flash ring / unread mark / Manager lens
selection all clear and sync exactly as if the user had clicked the tab.

**The two click paths are mutually exclusive** (`ToastActivator::IsRegistered()`): with the activator
live, the toast wires **no** in-process handler — both firing would double-jump (harmless, but two
`[nav]` lines). When the activator did **not** register — unpackaged, or **a package registered before
the manifests carried the CLSID (i.e. not re-registered since this change)** — the toast keeps its
legacy in-process `ToastNotification.Activated` handler, so the jump still works exactly as it did,
stray window and all. **A stale registration is never a regression, just un-fixed.**

**Cold start** (no instance running): the SCM launches the ExeServer —
`Agentmaster.exe -ToastActivated -Embedding` (our `Arguments` + the `-Embedding` COM appends).
Neither token is a WT commandline, and the `-Embedding` (defterm) branch would leave the click with no
window at all, so `WindowEmperor::HandleCommandlineArgs` **strips the pair and continues as a plain
no-arg launch**: the workspace restores exactly as from the Start menu (a fresh window IS the right
answer when nothing was open), and the activation still pending in the SCM completes into the class
object the engine registers at init — jumping to the clicked session on top of the restored workspace,
if it beats the SCM's activation timeout. Either way the user gets their app back.

**An instance running WITH ADMINISTRATOR RIGHTS** (2026-11-23, PROFILES.md §2e). The shell clicks a toast with normal
rights, and COM never hands a normal client's activation to a class object an elevated process registered (the instance
had logged `[notify] toast activator registered`; the clicks still started new processes). So every click "cold-starts" a
normal-rights `Agentmaster.exe -ToastActivated -Embedding` beside the running instance. Before 2026-11-23 that copy became a
second instance on the same profile: it reopened every window and woke a second claude on the running conversations, twice
on that day. Now it meets the profile's machine-wide guard and exits, raising the elevated instance's topmost window
(`InstanceGuard.h`) and writing an `[instance] this launch exits: … a notification click …` line into hooks.log. The jump
to the clicked session comes from the elevated instance itself: it wires the legacy in-process `Activated` handler as
well, whenever it runs elevated (`_ShowAgentSessionToast`). Live check owed after a build: that the platform raises
`Activated` in an elevated process, and that the jump lands.

## 5. Stale-track hardening (where the cleanup runs, and why)

The toast tracker must **forget** a session when it closes, or a state recorded in a previous life
leaks: close a session while **Running**, later **resume** it, and its first live update (Idle — the
`RestoredSessionState` normalization) would read as a Running → Idle edge and phantom-fire a
"completed" toast.

The subtlety is **event ordering**: the archive seams write `live=false` to the registry and then erase
`_claudeTabs` **synchronously on the UI thread**, while the observer's reaction is a **queued**
dispatcher hop — so by the time the hop lands, the host-gated path already misses. Three cleanups make
the track leak-proof:

1. **`_UpdateTabAgentDot`, TOP, before the host gate** — every `live=false` update erases the track,
   host or not (covers tab close / batch close / liveness sweep / tab-swap re-home / teardown).
2. **`_EvaluateAgentNotification`'s own `!live` branch** — the belt-and-braces mirror of
   `_EvaluateAgentFlash`'s rule (idempotent with 1).
3. **The two move-out seams** (`TerminalPage.AgentSessions.cpp`) — a tab dragged to ANOTHER window
   keeps `live=true` (no `live=false` event fires), so the seams that drop the per-window binding also
   drop the track; the destination window re-tracks from first sight (and, mid-turn, deliberately
   without a duration stamp — §3).

## 6. Known behaviors & limitations (v1)

- **The teammate/background-work flap is ABSORBED by a signal-gated HOLD (was: toasts twice).** A lead
  session with a live shell / background agent / teammate ends its turn with a real `Stop` (→ Waiting)
  and is re-promoted to Running by the outlived-turn `recon-subagent` — for a shell-only session up to
  ~20–24 s later (the promotion's presence arm needs the transcript quiet past
  `kScanExternalWorkGraceMs`; proven live on `513d1366`: "waiting for you" toasted at the Stop edge,
  then presence=shell re-lit Running 20 s later). A shown toast can't be recalled, so the edge now
  **HOLDS** a Running → **Idle/Waiting** toast while the session's external-work signal is live
  (`PresenceIsWorking` on the registry's heartbeat copy, or side files fresh within
  `kScanSubagentFreshMs` — the same two raw inputs the promotion reads, evaluated on demand by
  `AgentExternalWorkSignal`): the liveness tick sweeps the hold (`_SweepAgentPendingToasts` → the pure
  `DecideHeldToast`, SessionScanner.h) — **dropped** when the session re-lights Running
  (`[notify-hold]` → `[notify-drop]`, no pop; the push edge's Running re-entry is the primary drop,
  the sweep the belt), **fired with the CURRENT state** when the signal clears (a real completion's
  post-Stop `busy` linger costs ~one 2.5 s sweep tick of toast latency), a hard needs-you state lands
  mid-hold, or the `kNotifyExternalHoldCapMs` (30 s) backstop elapses — the cog switches +
  focused-skip re-apply at fire time (a tab visited during the hold suppresses). **NeedsApproval /
  Error / Done never hold** — external work can't answer a question, undo a failure, or revive an
  exited claude. A **per-session double-toast guard** (`kNotifyDuplicateToastMs`, 20 s;
  `[notify-dedupe]`) additionally caps a W→R→W flap at one SHOWN toast per window, immediate and
  deferred paths alike. The flash ring still fires on the transient edge (deliberate — it self-clears
  on the re-promotion; a toast doesn't).
- **An API error the app restarts by itself waits for the outcome (2026-11-08, in production 0.8.0.12; every cut-off
  response and every temporary API failure 2026-11-10, NOT BUILT).** The one Error that does hold: a Running → Error toast
  whose session the hosting window is restarting automatically ("API Error: Connection lost mid-response", "The response
  stopped arriving", …, and the temporary failures — "500 Internal server error", "Repeated 529 Overloaded errors",
  "Connection error.", … — during their back-off of 1, 5 or 15 minutes too; HOOKS.md *Connection lost mid-response — the
  automatic restart*). `_EvaluateAgentNotification` hands it to the restart's track (`_HoldToastForConnectionLostRestart`, a
  track Judging or Waiting; `[notify-hold] … an API error that this window restarts by itself`) instead of firing it; it is
  **dropped** when the restart heals the session (the turn runs again, `[auto-restart] … healed … its held Error toast is
  dropped`) and **shown with the session's state at that moment** through `_FireAgentCompletionToast` — the cog switches,
  focused-skip and duplicate guard apply — when the restart is declined, held (after its transcript read, or while a
  back-off runs), refused, or does not heal within 2 minutes (`[notify-release] <sid8> the held running -> error toast is
  shown as <state> after N s: <why>`). A session the restart holds from the start (an unsent draft, a delivery, background
  work) toasts at once, as before.
- **Click after the app exits = a normal start, then a best-effort jump.** The manifests' ExeServer
  brings Agentmaster back (workspace restore and all) and the SCM's pending activation jumps to the
  session once the engine registers the class object — *if* it beats the SCM's activation timeout on a
  slow restore. It is not a guaranteed deep-link; the user always at least gets their app back. (§4a.)
- **A manifest change ⇒ re-register.** The activator only takes effect once the package is registered
  with the CLSID-carrying manifest. Until then `ToastActivator::IsRegistered()` is false, the toast
  falls back to its in-process click handler, and the stray-window behavior persists — un-fixed, but
  never worse (§4a).
- **Suppress-focused is (active window && focused tab).** A focused tab in a background window still
  notifies — deliberate: you are not looking at it.
- **Uniform wording.** `Has completed … and is error` reads slightly off for Error — the template is
  kept uniform by design (the requested shape); the state label carries the meaning.
- **Not dev-gated.** Notifications are a user feature — release installs get the tab and the toasts.
  (This note set them apart from the Prompt Queue Runner, which was dev-or-debug only until
  2026-10-09 and is in every build since.)

## 7. Verification

- ✅ **Settings round-trip** (engine harness `tests_persistence.cpp`): all 8 switches stored OFF
  round-trip; the empty/garbage defaults block asserts all 8 default **ON** (the "Running to anything
  else" rule). Harness green (1787 checks, 0 failures).
- ✅ **Toast HOLD gates** (engine harness `tests_transcript.cpp`, beside the outlive checks):
  `ShouldHoldCompletionToast` / `DecideHeldToast` / `ShouldSuppressDuplicateToast` matrices (15
  checks — hold only Idle/Waiting; Drop on re-lit Running / archived; Fire on signal-clear / hard
  needs-you / cap; the 20 s dedupe boundary) + the compile-time cap-vs-promotion-latency
  `static_assert`. Harness green (1907 checks, 0 failures).
- ✅ **Full chain compiles**: TerminalAppLib (the cog tab + the edge tracker + the toast + the
  activator) builds green; `WindowEmperor.cpp` (the `-ToastActivated` cold start) ClCompiles green.
- ✅ **Manifests**: both well-formed; each identity's ToastActivatorCLSID round-trips to its own
  `<com:Class>` and matches the `AgentToastActivator.h` constant (release `{7608CBBC-…}` / dev
  `{6CB0FAE1-…}`).
- ⏳ **Runtime** (pends a deploy — build/deploy permission; the manifest change needs a **re-register**,
  §4a): start a turn, switch to another tab/app → on turn-complete a toast shows the title +
  `Has completed after <span> and is waiting for you`, and `[notify] <id8> running -> waiting for you
  (after <span>)` lands in hooks.log; the cog's checkboxes mute per state; the master OFF silences
  everything; `notifySound` OFF shows a silent toast; a second completion replaces the first in Action
  Center; the banner stays up the **long** ~25 s rather than the short default; **line 3** quotes the
  truncated prompt that just finished (and a never-prompted / Codex session shows a two-line toast
  instead, not an empty quote). **Click path (the fix):** startup logs `[notify] toast activator registered …`, and clicking a
  toast restores/foregrounds the hosting window + selects the tab (+ `[nav] notify-click …`) **with NO
  stray window** — the regression this section exists for. **Hold path:** a completion that leaves a
  background shell/agent running logs `[notify-hold]` → `[notify-drop]` with NO pop (the session
  re-lights Running ~20 s later — the 513d1366 repro); when the background work finally quiets, the true
  settle fires ONE toast (`[notify] … (held Ns)` when it rode a hold); a W→R→W flap inside 20 s logs
  `[notify-dedupe]` for the second entry.
- ✅ **Taskbar unread count (§8) — in release 0.6.8.13 since 2026-09-27.** Engine-harness suites
  `TestTaskbarBadge` (the renderer, incl. the real GDI glyph pass and the icon drawn with `DrawIconEx` over a
  green canvas) + `TestUnreadCensus` (the census on a local `Engine`), plus the `taskbarUnreadBadge` settings
  round-trip. `TestTaskbarBadge` keeps 3 known failures that are test bugs, not renderer bugs (pixel samples
  and a centroid tolerance). Runtime checklist, per §8.6.
- ⏳ **Taskbar preview frame (§9) — written 2026-10-06, NOT BUILT.** `TestTaskbarThumbnail` (106 checks) passes;
  every changed C++ file passes a syntax-only compile with the last build's own flags, except the three projected
  `TerminalApp` members that only a real build generates (§9.7). Runtime checklist, per §9.7.

## 8. The taskbar unread count (the number on the taskbar button)

A toast is gone after ~25 s and the tab rings are only visible inside the app. The **taskbar count** is the
at-a-glance cue that survives both: a red disc with a white number on Agentmaster's taskbar button — the number
of **unread sessions across every window**. Each newly unread session adds one; each one you look at takes one
away.

### 8.1 What counts

Exactly the tabs whose status dot carries the **flash ring** (CLAUDE.md *The tab strip state dot*), so the number
and the rings on screen can never disagree:

- a session that left **Running** for Idle / Waiting-for-you / Needs-approval while you were not looking at its
  tab — the automatic ring, with its existing edge rules (`→ Done` / `→ Error` never ring, so they never count;
  the post-answer blip floor applies);
- a session you **Mark Unread**-ed (sticky until you visit its tab).

A session counts **once**, however many of its turns finished since you last looked. The number drops when the
ring stops: you switch to the tab (a click, Ctrl+Tab, a toast click, a board Activate, …), the session goes back to
Running, you Move it to Idle/Done, or its tab closes — and, new with this feature, when you **switch back to the
window** it finished in (§8.2).

### 8.2 The one semantic change: "looking at it" now needs the window to be ACTIVE

Before, the **selected** tab of any window counted as visited, active window or not. So a turn that finished in
the tab you had left on screen while you worked in another app never rang and never counted — the one completion
a taskbar number exists for. The ring now uses the rule the toasts already used (`_activated && tab ==
_GetFocusedTab()`, the "Skip when the tab is focused" gate, and upstream WT's own desktop-notification test):

- the selected tab of a **background** window rings (and counts) when it finishes;
- **activating the window** clears it — `TerminalPage::WindowActivated` → `_OnAgentWindowActivated`, which stamps
  the session read and stops its automatic flash. A manual Mark Unread is left alone (it stays sticky until a tab
  visit);
- the Waiting-for-you "read" stamp follows the same rule: `_EvaluateAgentFlash` used to stamp a background
  window's selected tab read on every update, so its card could time-decay to Idle without you ever seeing it;
  now it is stamped when you come back to the window.

### 8.3 Why an overlay icon, not a badge notification

Windows has two ways to put a number on a taskbar button:

| | Badge notification (`BadgeUpdateManager`, `<badge value="3"/>`) | Overlay icon (`ITaskbarList3::SetOverlayIcon`) |
|---|---|---|
| who draws the number | the shell | the app (a 16 px icon at 96 DPI) |
| package identity | **required** — `CreateBadgeUpdaterForApplication()` throws `0x80070490` unpackaged, i.e. every **portable** install | not needed |
| after the app exits | **stays** on a pinned icon (a stale number) | disappears with the window |
| XAML-hosted desktop windows | open bug: the badge shows only once the window closes (WindowsAppSDK #3928) | works |
| used by | UWP / Store apps | Discord, Slack, classic Teams |

Both obey Windows' **Settings ▸ Personalization ▸ Taskbar ▸ Taskbar behaviors ▸ "Show badges on taskbar apps"**,
and neither draws in small-taskbar-buttons mode. Windows Terminal already holds an `ITaskbarList3` per window for
its progress indicator (`IslandWindow::_taskbar`), so the overlay rides existing plumbing.

**The overlay is per GROUP, not per window.** Every Agentmaster window shares one AUMID, so the taskbar combines
them into one button, and `SetOverlayIcon`'s contract is "the last overlay received is the overlay shown" (a NULL
restores an earlier still-active one). A per-window count would show whichever window spoke last. So the count is
**process-wide** and every window paints the **same** number on its own button — right when combined, merely
repeated when the user un-combines taskbar buttons.

### 8.4 The pipeline

```
per window (TerminalPage, UI thread): _flashingSessions ∪ _manualUnreadSessions
  └─ _PublishAgentUnreadSessions — after every change of either set, + the 600 ms flash tick's prune
       │  (sorted, deduped, compared with the last published set: an unchanged set costs one small sort)
       └─ Engine::PublishWindowUnreadSessions — the census: windowId → set; count = |union|
            ├─ "[unread] N -> M (window <id8>)" in hooks.log — only when the COUNT changes
            └─ EVERY window's sink (the source included) → dispatcher hop → _ApplyTaskbarUnreadCount
                 │  (re-reads CurrentUnreadCount — hops landing out of order can't regress it —
                 │   gates by AppSettings::taskbarUnreadBadge, raises only on a change)
                 └─ TaskbarUnreadCountChanged → TerminalWindow (forward) → AppHost::_TaskbarUnreadCountChanged
                      └─ IslandWindow::SetTaskbarBadge(count)  (remembered)
                           └─ TaskbarBadge::CreateBadgeIcon → SetOverlayIcon(hwnd, icon, "3 unread Agentmaster sessions")
```

- **Re-applied** on `TaskbarButtonCreated` — the first show (before it the button doesn't exist) and every
  explorer.exe restart (which forgets all overlays) — with `ChangeWindowMessageFilterEx` so an **elevated** window
  still receives it; **re-rendered** on `WM_DPICHANGED` at the new small-icon size.
- **A closing window withdraws its set** in `~TerminalPage` (its sink unregistered first, so the fan-out never
  reaches the dying page): its archive notifications may never reach the page's flash bookkeeping. A tab closed or
  dragged to another window leaves through the flash tick's prune (≤ 600 ms).
- **The census never throws** (`noexcept`, callable from a destructor on a pool thread), invokes the sinks outside
  its lock, and contains each sink separately (a dying window's dispatcher can't keep the others stale).
- **Rendering** (`AgentMaster/TaskbarBadge.h`, header-only, pure Win32 — the EXE and the harness both include it):
  a full-bleed Fluent-red (`#D13438`) disc with white Segoe UI Bold digits — `1`…`99`, then `99+` (the shell's own
  cap); glyphs drawn bilevel at 4× and box-filtered down (smooth at every size, independent of GDI's anti-aliasing
  decisions), fitted in up to four passes so they never touch the disc edge, and optically centered on their INK
  (digits have no descenders — a cell-centered "3" sits low). Straight-alpha 32-bpp DIB + `BITMAPV5HEADER`
  alpha mask → `CreateIconIndirect`. The accessibility text carries the **exact** count ("150 unread Agentmaster
  sessions").

### 8.5 Setting + logs

- `taskbarUnreadBadge` — Notifications tab ▸ TASKBAR ▸ "Show the unread count on the taskbar icon", default ON, a
  missing key ⇒ ON. Applied live: the cog Save repaints this window, the settings broadcast every other one.
- `[unread] N -> M (window <id8>)` — the census, once per count change (hooks.log).
- `[taskbar-badge] overlay for count N failed (0x…)` — from the EXE (`Startup::Note`), once per distinct failure
  after the button exists (a Group-Policy-disabled overlay would otherwise log at every change);
  `[taskbar-badge] rendering the overlay threw (0x…)` for a contained exception.

### 8.6 Limits + verification

- Un-combined taskbar buttons each show the same global count (by design, §8.3).
- Unread state is per run: the rings and Mark Unread are transient, so a restart starts at 0.
- A tab dragged to another window loses its unread mark (the ring's existing behavior).
- Only sessions whose tab is open somewhere count; a managed Codex tab rings at its 3-state floor, so it counts too.
- **A button showing ONLY the red disc** (no Agentmaster icon under it) is not an overlay bug. The app icon itself is
  missing: the registered layout has no `Images\` folder, so Windows has no file to serve for the manifest's logos.
  The overlay is then the only thing left to draw. Production ran that way from hot-deploy slot B until 2026-10-02,
  because `CascadiaPackage.wapproj`'s image copy ignored the slot redirect; it now copies into `$(TargetDir)`, and the
  swap script refuses a layout without its icons (the `build-install` skill §4a).
- Runtime checklist (pends a build/deploy — permission-gated): with a session running in a background tab, switch
  tabs → on turn-complete the button shows **1** and hooks.log has `[unread] 0 -> 1`; a second one → **2**;
  visiting one → **1**; leave a running session on screen, switch to another app, let it finish → the count rises,
  and clicking back into the window clears it; Mark Unread adds one; the cog switch OFF clears the button in every
  window; restarting explorer.exe brings the badge back; a 125%/150% DPI monitor shows crisp digits.

## 9. The unread frame on a window's taskbar preview

The count (§8) says HOW MANY sessions are unread. It cannot say WHERE: every Agentmaster window shares one taskbar
button. Hovering that button opens the flyout with one preview per window, and Alt+Tab shows the same previews. A
window that holds an unread tab now shows its preview inside a **frame** in the flash-ring color (red by default).
The frame goes away when every tab of that window is read. The request (2026-10-06): "can the window that produced
the notification be circled in red when I hover on the windows on the Windows taskbar … When we no longer have
notifications on that window, clear the red (all tabs are read)."

### 9.1 What frames a window

- **The window's OWN unread set** — the same set the count sums (§8.1): the tabs whose status dot carries the flash
  ring, plus Mark Unread. Non-empty = framed; empty = unframed. So the frame, the rings and the count never disagree.
- **Per window**, unlike the count: the frame marks which preview to look at.
- **It clears** by every path that clears the rings: visiting each unread tab, **activating the window** (it clears its
  focused tab's automatic flash, §8.2), the session going back to Running, Move to Idle/Done, the tab closing or
  leaving the window.
- **Color:** `AppSettings::flashRingColor` (the user's "unread" color, default 80% red `#CCFF0000`), with its alpha
  raised to at least 50% (`TaskbarThumbnail::FrameColor`): a near-transparent pick must not make the frame vanish
  while the feature still captures. The switch (§9.6) is the way to turn it off.

### 9.2 Why an "iconic" thumbnail (the only per-window mark)

Windows draws each preview itself, as a live copy of the window, and has no API to tint or outline one window's
preview. Measured on a disposable Windows 11 25H2 (26200) desktop with the probe `tools/taskbar-thumbnail-probe`:

| Cue | Marks ONE window's preview? |
|---|---|
| `FlashWindowEx` | no — it flashes the combined taskbar button |
| `ITaskbarList3` progress state (red / error) | no — the combined button |
| `SetOverlayIcon` | no — per group (§8.3) |
| An emoji in the window title / a different `WM_SETICON` | only the caption above the preview; no frame, and it changes the title everywhere |
| Thumbnail toolbar buttons | shown below every window's preview alike |
| **DWM iconic bitmap** (`DWMWA_FORCE_ICONIC_REPRESENTATION` + `DWMWA_HAS_ICONIC_BITMAP`) | **yes** — DWM shows OUR bitmap instead of the live preview, in the flyout AND in Alt+Tab |

So a framed window hands DWM a capture of itself with the frame painted on it (`DwmSetIconicThumbnail`), and the
full-size hover "peek" a capture without the frame (`DwmSetIconicLivePreviewBitmap`). Clearing the two attributes
gives the live preview back at once.

### 9.3 The pipeline

```
TerminalPage (UI thread): _PublishAgentUnreadSessions — after every change of THIS window's unread set
  └─ _ApplyTaskbarUnreadFrame: (switch on && set non-empty) ? FrameColor(flashRingColor) : 0, raised only on a change
       (also from the cog Save and the settings broadcast: the switch and the color are GLOBAL)
       └─ TaskbarUnreadFrameChanged → TerminalWindow (forward) → AppHost::_TaskbarUnreadFrameChanged
            └─ IslandWindow::SetTaskbarUnreadFrame(argb)
                 on:  both iconic attributes + a 20 s refresh timer, then a refresh
                 off: clear both attributes (DWM's live preview is back), stop the timers, drop the remembered capture
```

- **The capture runs on a thread-pool worker.** Every Agentmaster window shares ONE UI thread (UI_THREAD.md), and a
  capture of a large window takes tens of milliseconds. `PrintWindow(PW_CLIENTONLY | PW_RENDERFULLCONTENT)` makes DWM
  render the window's composition tree, XAML and swap-chain terminal text included (19–49 ms for a 1113x627 Windows
  Terminal under WARP). The worker never holds the state lock across a capture or a DWM call; the UI thread only
  takes the lock to record a request.
- **At most one worker per window** (`TaskbarThumbnail::JobBook`): requests that arrive while a pass runs (a refresh, a
  DWM request, a peek) merge into its next pass, so a burst costs one capture, never a queue of stale ones.
- **A refresh** = capture → fit into the box → box-filter downscale → paint the frame → `DwmInvalidateIconicBitmaps`
  → `DwmSetIconicThumbnail` **immediately** after (microseconds apart). The invalidation drops DWM's stale peek
  bitmap; the immediate store keeps Alt+Tab from finding the stored preview empty (§9.4).
- **Refresh triggers:** turning the frame on or a new color; the window losing activation (the moment its preview is
  most likely to be looked at next); the 20 s timer (skipped while minimized); a resize, maximize or restore and a
  DPI change (debounced 400 ms, so a drag-resize costs one capture after it settles).
- **DWM's requests:** `WM_DWMSENDICONICTHUMBNAIL` carries the largest preview it accepts (lParam: HIWORD = width,
  LOWORD = height). The window learns that box (per DPI) and answers on the worker, reusing a capture under 1.5 s
  old when it is large enough. `WM_DWMSENDICONICLIVEPREVIEWBITMAP` gets a fresh full-size capture at the client
  area's offset; a minimized window leaves it to DWM, which then draws its own generic placeholder.
- **The box, in order:** DWM's own request; the box it asked for last at this DPI; an ESTIMATE (96% of 200x120 per
  96 DPI) until DWM rejects one. With none left, a refresh only invalidates, so DWM asks at its next display.
- **The picture, in order:** a fresh capture; the remembered capture (shrunk to at most 640 px: the picture of a
  minimized window, or the fallback for a capture that came back black); a PLACEHOLDER card (#202020, the app icon
  centered, the window's restored shape) when neither exists.
- **Rendering** (`AgentMaster/TaskbarThumbnail.h`, header-only, plain Win32 — the EXE and the harness both include
  it): `FitInside` (aspect kept, rounded down: never larger than the box), `DownscaleBgra` (box filter, exact
  footprints, opaque), `FrameThickness` (about 1/24 of the shorter side: 4 px at 200x108), `DrawFrame` (the color's
  own alpha blended over the band), `LooksBlank`, `CreateTopDownDib`.

### 9.4 What was measured (the traps)

- **Alt+Tab shows the window it pre-selects BLACK** when DWM holds no stored bitmap at the moment Alt+Tab opens, and
  it never asks again for that window during that Alt+Tab. An invalidate-and-wait design showed it black every time;
  hence the immediate store after every invalidation.
- **A bitmap larger than DWM's maximum is rejected** with `E_INVALIDARG` (`0x80070057`), and DWM tells the window
  that maximum only in `WM_DWMSENDICONICTHUMBNAIL` (a 704x381 window got 200x108 at 100% scaling: width 200, height
  from the window's aspect). Hence the learned box, and the estimate kept under it until then.
- **Without `DwmInvalidateIconicBitmaps`, DWM keeps the FIRST peek bitmap forever.**
- **Without `PW_RENDERFULLCONTENT`, the capture is black.** With it, a thread-pool thread of the window's own process
  captures fine.
- **DWM asks only while something displays the preview**; an unsolicited `DwmSetIconicThumbnail` is accepted,
  replaces the request, and updates an OPEN flyout live.
- **A minimized window** keeps the last stored preview; an unanswered peek request makes DWM draw its own placeholder.
- **Rejected approaches:** a pre-rendered live-preview bitmap and `DWMWA_DISALLOW_PEEK` both made Alt+Tab items black.

### 9.5 Cost

- An unframed window: nothing (no attribute, no timer, no worker).
- A framed window: one capture per refresh, on a pool thread; about 1.6 MB for the remembered capture.
- While framed, DWM shows a SNAPSHOT up to 20 s old instead of the live picture. At about 200 px wide, terminal text
  is unreadable anyway; the hover peek is a fresh full-size capture.

### 9.6 Setting + logs

- `taskbarUnreadThumbnailFrame` — Notifications ▸ TASKBAR ▸ "Frame windows with unread tabs in their taskbar
  preview", default ON, a missing key ⇒ ON. Applied live: the cog Save re-evaluates this window, the settings
  broadcast every other one. A flash-ring color change recolors framed windows the same way.
- `[taskbar-frame]` lines in hooks.log (from the EXE, `Startup::Note`): `window 0x… framed (color …; iconic attributes
  …/…)`, `… unframed …`, `… preview box WxH at N DPI (asked by the shell)`, `… captured black …` (once per framing),
  `… has no picture yet … showing the placeholder card` (once per framing), `… preview WxH rejected (0x…)` (once per
  distinct failure), `… preview stored again after an earlier failure`, and a `… threw …` line for a contained
  exception.

### 9.7 Limits + verification

- **NOT BUILT; never run against a real Agentmaster window.** Verified so far: the probe on the VM (Windows Terminal,
  WARP); `TestTaskbarThumbnail` (106 checks: the sizes, the frame, the downscale, the blank check, the job book, and
  the GDI half on real DCs); a syntax-only compile of every changed C++ file with the last build's own flags. The three
  projected members `TerminalWindow.TaskbarUnreadFrameArgb` / `TaskbarUnreadFrameChanged` (+ its revoker) exist only
  after a build regenerates the `TerminalApp` projection, so `AppHost` was checked by review against the unread-count
  wiring it copies line for line.
- **Self-capture on a real GPU is not measured yet.** A capture that comes back black is detected and falls back (the
  remembered picture, else the placeholder card), and it is logged.
- **A race at the first frame:** between setting the attributes and the first stored bitmap (one capture, tens of
  milliseconds), an Alt+Tab opened at that instant shows the pre-selected window black.
- **A window framed while minimized**, never captured before, shows the placeholder card until it is restored.
- **Runtime checklist** (pends a build/deploy — permission-gated): let a session finish in a tab of window B while you
  work in window A → hover the taskbar button: B's preview has the frame, A's has not; hooks.log has
  `[taskbar-frame] window 0x… framed`. Alt+Tab shows the frame too. Visit B's unread tab → the frame is gone at once
  (`… unframed`). Mark Unread frames the window; minimize a framed window → its preview keeps the framed picture;
  the cog switch OFF unframes every window; a new flash-ring color recolors the frame; at 150% scaling the log shows
  a new box; no `rejected` line after the first DWM request.

## 10. The automatic restart's toast, and one Error toast per error type per 5 minutes (2026-11-25, NOT BUILT)

**Why.** On 2026-11-25 production session `bd8f5806` stopped on "API Error: Overloaded". Its automatic restart (HOOKS.md
*Connection lost mid-response — the automatic restart*) healed it on the second try, but the held Running → Error toast was
shown after the first try failed, as if the session were stuck. The user's picks: "Toast only at give-up" — "BUT only one toast
of the same error type can be created in 5m (others are no-op if was within recent 5m)".

**The give-up toast.** While a session's automatic restart may still heal it, its Running → Error toast is HELD — while the
restart waits for its step, while something holds it, while the transcript is read, and through the 2-minute watch after a
restart. A heal drops the held toast. A continuation that fails again also drops it (the series' next try follows). The ONE toast
comes when the series gives up (`_AutoRestartGiveUp`: 6 hours after the series' first error, or a restart the transcript gate or
the restart seam refused):
- line 1, the session title;
- line 2, `Stopped restarting by itself after N tries: Overloaded (529). It waits for you.`, or `Could not restart by itself:
  …` when no restart was made (`AutoRestartGiveUpToastText`).

It goes through every switch a completion toast does: the master switch, the cog's Error switch, the focused-tab skip and
the sound setting. It replaces the held toast, so there are never two. The user's own ✕ Stop (the badge) or ✋ Stop (Telegram)
shows no toast: they know. A decline (the switch off, an adopted tab, a stop intent) releases the classic held toast, as
before.

**The throttle** (`ErrorToastThrottle`, one per process: `SharedErrorToastThrottle()`; `ConnectionLostRestart.h`). At most
ONE Error toast per error TYPE per 5 minutes, across every window (`kErrorToastThrottleMs`). An outage that ends a whole
fleet's series at once toasts once, not once per session. The type is `ErrorToastTypeKey`: `http <status>` when the error has a
status, else the message's first line with its digits folded (so "retry in 12 s" and "retry in 40 s" are one type). It applies
to the give-up toast and to every completion toast that lands in Error (`_FireAgentCompletionToast`). A suppressed toast is a
no-op, logged `[notify-throttle] <sid8> give-up toast not shown: a toast of the same error type (http 529) showed within the
last 5 min` or `[notify-throttle] <sid8> running -> error not shown: …`. Toasts of other states are never throttled. Tests:
`TestErrorToastThrottle` (`tests_rewind.cpp`).

## 11. The card notification: the side panel card as the notification (2026-11-27; in production 0.8.0.19 since 2026-11-28, build x20261128-1 of d2658872f; the wider card and the right click's fix of 2026-11-28 NOT BUILT)

**The request (2026-11-27):** "Can the title in windows notifications have on their left the status indicator AS IS from the
sidemenu cards, and same coloring and effect and everything? also blinking and status below is colored like gold for
'waiting-for-you'". Then, over four rounds of design questions with real screenshots: "Lets compare and consider if we can just
make the entire card the notification (but we can configure back to the one we are using now)", "suggest features inside the
card and not outside it. it should fill window's notification", "Clicking on a notifications brings it back to the screen like
new notification. Right click should be exactly like on a tab", and "an agent like the one that does titles but for
notifications that will produce these summaries that fit nicely into a notification for fast context".

### 11.1 What Windows' notification can and cannot do (measured on a Windows 11 25H2 test desktop)

Every row was tried on a disposable Windows 11 25H2 (26200) desktop of the claude-fleet, dark mode, 100% scaling, with a
PowerShell sender (its header reads "Windows PowerShell"; Agentmaster's reads its package's DisplayName, **Agentmaster** or
**Agentmaster Dev**).

| Question | Answer |
|---|---|
| A picture left of the title | Yes: `<image placement="appLogoOverride">`, a square Windows draws at **60 px** in the banner and **48 px** in the notification center (100%); the title's capital letters sit at 11-24% of its height. |
| Does an animated GIF play there? | **Yes**: a two-color GIF and the full icon (ring, glow, sparks, draft dots) animated in the banner; the GIF written by `StatusIconPicture.cpp` itself was shown and animated too. |
| Color one word of the text | **No.** No text color exists in the toast schema. A picture of the line is the only way (tried: it works, at the bottom only). |
| Where a body picture goes | An inline picture is drawn **under every text line**, full width (332 px at 100%), scaled to fit; the "hero" picture is drawn at the **top, edge to edge**, in a fixed ~2:1 box (362 x 178) that scales and crops anything else. |
| No text at all | **No.** No text element, a blank one, only an attribution line or only an adaptive picture group: Windows writes "&lt;app&gt; / New notification" itself. An invisible character (U+200B) leaves an empty line's gap instead. |
| Remove the header row (icon, name, ··· and ✕) | **No**: "the attribution area is configured by the shell and can't be overridden" (Microsoft's toast content docs). |
| Custom right-click menu | No: Windows' own menu (turn off notifications, settings). |
| Update the picture after it pops up | No: only data-bound text and progress values update. |
| Do not disturb, readable by an app | **Yes, on Windows 11**: `ToastNotificationManager::GetDefault().NotificationMode()` read `Unrestricted` with Do not disturb off and `PriorityOnly` with it on (Windows 10: E_NOINTERFACE). `SHQueryUserNotificationState` did NOT see Do not disturb (it read "accepts" with it on); it reports full-screen apps, presentations and quiet time. |
| Automatic Do not disturb on a fresh desktop | The banners were held until the four automatic rules (duplicating the display, a game, a full-screen app, the first hour after a feature update) were unticked. |

The research (2026-11-27): no supported way exists to put an app's own UI inside a Windows notification. The pattern apps use
for "our own design, still Windows notifications" is an own pop-up window plus the Windows notification posted with
`SuppressPopup = true` (silently into the notification center): OneTaskBar does it (up to three cards, no focus taken, the
timeout paused on hover, the entry kept in history); Teams classic offered "built-in" banners or Windows ones (Microsoft later
defaulted to Windows' for Focus Assist and the notification center); Telegram Desktop draws its own and reads Focus through an
undocumented interface (`IQuietHoursSettings`, tdesktop PR 31443).

### 11.2 The user's picks

- The icon **as on the card** (not scaled up), every motion.
- The whole card **is** the notification: **Agentmaster's own card window** (the comparison against a card picture inside
  Windows' notification showed Windows' header row and a mandatory text line outside the card), with a setting back to the
  Windows style.
- On screen: the **main screen** ("like Windows, where Windows"), **up to three**, the same time on screen as Windows'.
- A click on the silent notification in the notification center **brings the card back** like a new notification.
- A right click on the card opens **exactly the tab's menu**.
- **Remove it when read**: once the session is read, its notification leaves the notification center.
- Inside the card: the title band, the animated icon and the state in its color (always), plus the prompt, Claude's reply,
  what it waits on or what failed, how long the turn ran, the folder and branch, the model and effort, the queue — and an
  **AI summary** written by **Haiku 5.5**, which the notification **waits for** (at most 20 s).
- Once it ran (2026-11-28): "I want you to add 20% width" (364 → 437 DIP) and "Add right-click exactly like rightclicking the
  tab, same menu context" (the right click had shown nothing: §11.5 *The card's right click*).
- The same day: "Can we in settings return back to the original notification using windows builtin? it should be allowed."
  Their picks: **a third style**, "Windows notification (original)" (beside the card and the Windows style with the icon,
  which stays), with the AI summary switch still applying ("write an ai summary should be true by default"), and **removed
  once read** like the others (§11.3).

### 11.3 The two styles and the route

`AppSettings::notificationStyle` (`NotificationCard.h`, pure, harness-tested):

| Style | What shows | Where the history is |
|---|---|---|
| `card` (default) | Agentmaster's card window, bottom-right of the main screen | the Windows notification, posted **silently** (`SuppressPopup`), launch `card:<id>` |
| `windows` | Windows' own notification with its banner, the animated status icon beside the title (appLogoOverride), line 3 = the summary, else the prompt | the same notification |
| `original` (2026-11-28) | Windows' own notification **as before the card**: its banner, the title, "Has completed after … and is …", line 3 = the summary while its switch is on (the user's note: on by default), else the quoted prompt; **no picture** (none is drawn: `NotificationStyleShowsPicture`) | the same notification, removed once the session is read (the user's pick) |

`DecideNotificationRoute`: both Windows styles always post Windows' own notification. The card shows only while Windows notifies freely (`NotificationMode` Unrestricted, or unreadable on
Windows 10) AND the shell accepts (no full-screen app, presentation or quiet time). Otherwise the Windows notification is posted
**with** its banner: Windows holds it, shows it to a priority app, or queues it for after the full-screen app — so a card never
breaks through Do not disturb, and Agentmaster never needs the priority list.

**The animated icon picture** (`StatusIconAnimation.h` the timeline, `StatusIconPicture.{h,cpp}` the drawing): Direct2D draws
the card icon's frames (the twin's geometry, `AgentStatusGlyph.cpp`) into WIC bitmaps, WIC's GIF encoder writes them — 168
frames of 50 ms in an 8.4 s loop that holds every motion a whole number of times (the ring's 1200 ms and the glow's 2800 ms
exactly, the sparks' 1150 ms as 1200, the dots' 1000 ms as 1050), a loop-forever extension, the background transparent and
the anti-aliased edges blended over Windows' dark banner (#1C1C1C; a GIF has one bit of transparency). The square is drawn at
60 DIP for the main screen's scale. One file per look, cached: packaged in the package's `LocalState\notify-icons`, named
`ms-appdata:///local/notify-icons/…` (Microsoft documents file:/// for unpackaged apps only), else the profile's
`notify-icons`; pictures older than a week are pruned once per process. With Windows' "Animation effects" off: one still frame.

### 11.4 The AI summary

`NotificationSummary.h` (pure) + `NotificationSummarizer.{h,cpp}`: the session's newest turn at Compact (`TranscriptTurns`,
`lastTurnOnly`: the user's message, each tool call as a line with Claude's reason, the final reply; head and tail kept within
16,000 characters) goes to a hidden `claude -p` with AI titles' clean recipe (stream-json on standard input, no tools, no MCP,
no settings sources, no session file, effort low, `AM_HARNESS=notify-summary`), system prompt
`<profile>\notify-summary\system.txt`: at most two sentences, 200 characters, what was done then what it needs now, in the
language of the user's messages, nothing invented. The answer is cleaned (`CleanNotifySummary`: labels, quotes, Markdown,
one line, ≤ 220 characters). At most three calls run at once (a fourth notification goes out without one). The notification
waits at most `kNotifySummaryWaitMs` (20 s); the call itself is ended at 18 s. Settings: `notifySummary` (on),
`notifySummaryModel` (Haiku 5.5). Codex sessions get none.

### 11.5 The card window

`AgentNotificationCards.{h,cpp}`: a top-level popup window per card (a tool window: no taskbar button, no Alt+Tab; topmost;
shown with `SWP_NOACTIVATE`, so the user's typing never moves; Windows 11 rounded corners, a dark frame, a drop shadow) hosting
a `DesktopWindowXamlSource` — a XAML island of its own on the UI thread every window shares, so the card is built from the side
panel's pieces and its `AgentStatusGlyph` animates on the same compositor. At most three windows are ever made; they are kept
hidden between cards and reused. One host per UI thread, never destroyed.

- **Content** (437 DIP wide: Windows' 364 DIP banner width + 20 %, the user's ask of 2026-11-28, `kNotificationCardWidthDip`;
  the stack keeps its right edge, so the extra width grows to the left; the side panel card's body #333333): the band (the session's color, the
  title in its ink, the note mark, up to five tag ribbons, the pushpin, ✕); the state row (the live icon at 1.25×, the state in
  its color, the codex pill, "· after 3m12s", the model · effort on the right); the folder / branch line; the AI summary;
  "YOU" the prompt; "CLAUDE" the reply, "WAITS ON" (needs approval) or "FAILED" (the error); the queue line.
- **Placement** (`LayoutNotificationCards`): right-aligned in the main screen's work area, 12 DIP in, the newest at the
  bottom, 8 DIP apart; re-placed on a DPI, display or work-area change.
- **Time** (`NotificationCardClock`): 25 s (Windows' "long", what the toast has used since §4), standing still while the
  pointer rests on the card or the tab's menu is open on it. A fourth card waits in line until one leaves; a second card of
  the same session replaces the first and becomes the newest.
- **Gestures**: a click closes the card and jumps to the tab (`_FocusClaudeSessionTab`, else the activate fan-out); ✕ closes
  the card only; a right click shows the TAB's menu on the card, as a copy (below); Alt+F4 on an activated card closes it.
- **Sound**: `PlaySoundW("Notification.Default", SND_ALIAS | SND_ASYNC | SND_NODEFAULT)` when `notifySound` (the silent post
  plays none). **Narrator**: the card raises a UIA notification with its accessible text when it appears.
- AutomationIds: `am.notify.card.<id8>`, `am.notify.close.<id8>`.

#### The card's right click: a copy of the tab's menu (2026-11-28)

**What went wrong first.** The first build gave the TAB's own `MenuFlyout` the card's `XamlRoot` and showed it on the card.
In production 0.8.0.19 every right click showed nothing: `[exc] _ShowTabMenuOnNotificationCard: swallowed
winrt::hresult_error hr=0x8000FFFF msg="Cannot change XamlRoot when it is already set"`. `tools/xaml-menu-mirror-probe`
(two hidden islands on one thread) shows why and what works:

- A flyout takes the `XamlRoot` of the element it is attached to at the moment it is attached, so a tab's menu belongs to its
  window before it ever opens, and no later root is accepted.
- An element MOVED into the card's menu fails silently: a submenu line that once opened in its window shows an empty submenu
  on the card.
- A menu item whose menu is closed still runs its own `Click` when its automation peer is invoked
  (`IInvokeProvider::Invoke`; a check-mark line's `IToggleProvider::Toggle`); a disabled one is refused
  (`UIA_E_ELEMENTNOTENABLED`).
- A fresh menu, never shown, takes the card's root and opens there with its submenus, and the tab's own menu keeps working
  in its window.

**How it works** (`_ShowTabMenuOnNotificationCard`, `AgentMenuMirror.h`):

1. The tab's own menu is made ready exactly as a right click on the tab makes it: `TerminalPage::_PrepareTabContextMenu`, the
   body of the tab menu's `Opening`, moved into a method both call (which session lines show, the labels, which lines
   end in "…" because they open a dialog, the Filter lines, the grays).
2. `AgentMirrorMenu` copies it into NEW elements, line by line: the words, icons (FontIcon / SymbolIcon / BitmapIcon, their
   own color where set), the enabled state, check marks, separators, submenus, the accelerator column (a Filter line's
   folder), the tooltips (through the islands-safe `AgentSetTip`: the copy is rebuilt at every right click), the
   AutomationIds and item status. Hidden lines are left out. The submenu lines that also act on a click on themselves
   (Deactivate ▸, the Filter menu's Folder ▸ and, since 2026-12-24, Close ▸; marked by `AgentWireSubmenuHeaderClick`)
   get the same click on the copy. The copy cannot reach the original click, so it runs the line's TWIN, the ordinary
   line that does the same (`AgentSubmenuHeaderClickTwin`): the one the wiring names, else the submenu's first visible
   line (Deactivate Tab, the whole folder). ⚠ The tab menu's Close ▸ names "Close tab", the item right below it: its
   submenu's first line is "Close tabs to the left". A twin that is gone leaves a plain submenu line, never another
   line's action; a grayed one turns the copy's click off (Deactivate Tab on a parked tab).
3. The copy gets the card's root and `ShouldConstrainToRootBounds(false)` (the menu is far taller than the card), and opens
   at the right click's point. Its clock pause and the card side stay as before (`menuOpen`).
4. A pick only RECORDS the tab line it stands for. After the copy's `Closed`, one dispatcher tick later,
   `_RunNotificationCardMenuPick` runs it as the right click on the tab would: the card closes (its Windows notification
   stays in the notification center until the session is read, as after ✕); the tab's window comes to the front (restored
   if minimized) with the tab revealed in the strip, NOT selected, since a right click on a tab never selects it. So Rename,
   Set Note, Tags and Change tab color open at the tab, and a dialog (a Restart question, a close confirm) shows in its
   window. One more tick later (Low, once the strip laid the tab out) the TAB's own line is invoked through its automation
   peer (`AgentInvokeMenuItem`): its own Click handlers do the work.
5. A card whose session has no tab in this window any more (dragged to another window, closed) shows no menu, with a
   `[nav]` line.

### 11.6 The flow (TerminalPage.AgentObserver.cpp)

```
_EvaluateAgentNotification (the Running -> X edge, unchanged gates) -> _FireAgentCompletionToast (unchanged gates, the [notify] line)
  └─ _ComposeAgentNotification: the facts under a new token in _agentNotifyPending; the summary request; the picture's look
       └─ _AwaitAgentNotificationAsync (fire_and_forget, the page held WEAKLY): the picture drawn on a pool thread while the
          summary is written; wait ≤ 20 s; back on the UI thread
            └─ _DeliverAgentNotification: still the newest, live, hosted here, not running again? -> the route:
                 card: AgentNotificationCards::Show + the sound + _ShowAgentSessionToast(silent, SuppressPopup, "card:<id>", the picture)
                 windows: _ShowAgentSessionToast(banner, the session id, the picture; line 3 = the summary, else the prompt)
```

- **Read = removed** (`_ForgetAgentNotification`): the ring stops (`_StopAgentFlash`, `_ClearSessionUnread`), the tab is
  visited (`_VisitTabClearFlash`, also for Done / Error, which never ring), or its window is activated on it
  (`_OnAgentWindowActivated`) → a waiting notification is dropped, the card closes, the entry leaves the notification center
  (`ToastNotificationManager::History().Remove(<id8>, "agentmaster")`, only for sessions in `_agentNotifyPosted`). A new
  Running edge drops a waiting one and closes the card; a closed session's goes everywhere.
- **The silent notification's click**: the COM activator parses `card:<id>` (`ParseToastLaunch`) and asks the windows
  (`RequestSessionActionInWindows(id, "notify-card")`); the hosting window shows its last card again with a fresh clock
  (`_ShowAgentNotificationCardAgain`; none kept → one built from the registry, no summary). A bare id still jumps, as every
  older notification.

**Logs** (hooks.log): `[notify]` (the decision, as before), `[notify-summary] <id8> written (…)` / `none: <why>`,
`[notify-route] <id8> card + a silent Windows notification | Windows' own notification (style …, Windows …; a summary | no
summary, the animated icon | no picture)`, `[notify-drop] <id8> …` (read, replaced or no longer due while it waited),
`[nav] notify-card click …`, `[nav] notify-click <id8> (silent notification -> the card again)`. The right click: `[nav]
notify-card menu <id8> (a copy of the tab's menu on the card, N lines)` | `…: no tab of it in this window (no menu)`, then for
a pick `…: "<line>" picked (the window to the front, the tab revealed)` and `…: "<line>" ran through the tab's own line` |
`… did not run (the line is grayed now, or could not be invoked)`.

### 11.7 Verification

- **Done:** `TestNotifyCard` (tests_notify_card.cpp, 124 checks): the style word, the route matrix, the payload, the stack, the
  clock, the card's words, the three settings, the summary's model / cut / prompt / cleaning, the picture's timeline (no seam),
  and real GIFs drawn and decoded back with WIC (168 frames, 5-hundredth delays, the loop extension, the dot's color, a
  transparent corner, the cache and its prune). The GIF `StatusIconPicture.cpp` writes was shown in a real Windows 11
  notification and animated. Every changed unit passed a syntax-only compile with the last Release build's command lines
  (`/W3 /WX`). The isolated full harness: 16,605 checks, only the 3 known TaskbarBadge failures.
- **Seen in production 0.8.0.19 (2026-11-28, hooks.log):** four cards with summaries (Haiku 5.5, written in 2.7–3.3 s, 152–218
  characters), routed `card + a silent Windows notification (style card, Windows unrestricted; a summary, the animated icon)`,
  and two card clicks that jumped to their tabs. The right click failed every time (above): fixed 2026-11-28, not built yet.
- **The right click's fix and the wider card (2026-11-28):** `tools/xaml-menu-mirror-probe` (README.md: the failure reproduced,
  the peer invocation of closed items, the copy on a second island, the tab's menu afterwards, the moved submenu's silent
  failure). `TestNotifyCard` 126 checks (the width: 437 DIP, a stack that keeps its right edge). Syntax-only compiles at the
  Release build's `/W3 /WX`: `TerminalPage.AgentObserver.cpp` (the copy's first unit; a planted error in `AgentMenuMirror.h`
  fails at its line), `AgentNotificationCards.cpp`; `TerminalPage.cpp`'s diagnostics equal HEAD's copy's (the worktree's stale
  projection), with two planted errors firing inside the moved `_PrepareTabContextMenu`; `Tab.cpp`,
  `TerminalPage.AgentSidePanel.cpp` and `AgentManagerContent.Tree.cpp` produce nothing with the new `AgentMenuHeaderClick.h`
  that HEAD's copy of it does not.
- **The original style (2026-11-28):** `TestNotifyCard` 148 checks (the word "original", near misses read the card, every
  style's word round-trips, the original always routed to Windows' own notification under every mode and shell state, no
  picture for it alone, the setting's round trip with the summary on). Syntax-only compiles at the Release `/W3 /WX`:
  `TerminalPage.AgentObserver.cpp`, `AgentManagerContent.Settings.cpp`, `AgentNotificationCards.cpp` (each names something
  only the new header has, so the new rule is what compiled).
- **Owed after a build:** the original style on screen (the cog's third choice, the banner with no picture, the summary as
  line 3 and the prompt with the summary off, the sound switch, removed once read, a click jumping to the tab); the card
  window on a real desktop (placement at the new width, the live icon, the 25 s and the hover
  pause, three at once, the line, ✕, the click); the right click's copy (every line of the tab's menu with its icons, the
  Filter submenu, New Session Here… and Fork session… opening their dialogs in the tab's window, a Deactivate ▸ click, a Close ▸ click ("Close session?" for that tab, never its left
  neighbors), a pick bringing the window forward with the tab revealed, Rename / Set
  Note / Tags opening at the tab, a Restart question in the window, the tab's own right click unchanged afterwards); the
  silent notification in the notification center and its click bringing the card back, the route under Do not disturb and a
  full-screen app, the sound, the removal on read, Narrator's announcement, the Windows style's picture through
  `ms-appdata:///local/`, a 150% main screen.

## Follow-ups (non-blocking)

- ~~Toast COM activator~~ — **shipped** (§4a): it was the fix for the stray-window-on-click bug, and it
  carries the click-after-exit deep-link as far as the SCM's activation timeout allows (§6).
- **Quiet hours / focus-assist awareness** — Windows Focus Assist already suppresses toasts
  system-wide; an in-app schedule could complement it.
- **Per-state sound or priority** — e.g. Error as a high-priority toast.
- ~~An unread-delay~~ — **shipped better** as the signal-gated HOLD (§6): only sessions whose
  external-work signal is live pay any latency; a plain completion still toasts immediately.
- **Cross-install dedupe** — a second Agentmaster install tracking the SAME session (a migrated
  profile's fleet copy) toasts independently (the 513d1366 double: prod + dev ~3 s apart). The
  in-process guards can't see it; the fix class is presence-pid host classification (the CLI's
  `agentmaster-self` / `agentmaster-other`) demoting an other-install session to observe-only.
