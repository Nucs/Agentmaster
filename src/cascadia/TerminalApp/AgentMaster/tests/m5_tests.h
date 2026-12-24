// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster M5 engine test harness (7 partial files)
// Standalone engine test harness (NOT in the msbuild) -- run-m5-tests.bat compiles every TU
// unity-style without the WinRT PCH and links the engine .cpp. The tests + benches were
// split out of the former 6006-line m5_tests.cpp into themed TUs that share m5_tests.h.
//
// Partial files in this group (★ marks THIS file):
//   m5_tests.cpp              - the RUNNER: wmain (calls every entry point, in order) + the g_checks/g_failures defs
// ★ m5_tests.h                - shared header: the CHECK macro, the extern counters, the fixtures (MakeSession/Msg/UPS/NowMsTest), and all test entry-point declarations
//   tests_state.cpp           - state machine / ordered-state / wire / registry / fanout / fork-echo / typed-capture / ObserveClaude / supersede
//   tests_spawn_sched.cpp     - spawn builders / profile bootstrap / bridge round-trip / scheduler / enter-retry / build-prompt / scheduler integration / updater version+prefs
//   tests_persistence.cpp     - persistence / manager layout / window record / app settings / tab naming + color / engine window lifecycle
//   tests_transcript.cpp      - transcript scan + reconcilers / ProcessInspect tree+parse / transcript resolve / Codex / store / lineage / search / live / bring-to-front
//   tests_summary_anchor.cpp  - summary table-trim + user-msg noise / PromptAnchor (+ edge/corpus/benches) / pending-input
//   tests_commands.cpp        - COMMANDS.md: slash-command bindings (ParseCommandEcho / CommandWatch / DeriveSuffixedTitle / initial-prompt arg / handover command file)
//   tests_invisible.cpp       - DELIVERY.md §15: claude's invisible-character rule mirrored (the generated wZe oracle table, the paste sanitize, the prompt compare key, Hebrew, echo/pull-echo/dedupe, the draft guard, the forwarder's UTF-8 + BOM)
//   tests_taskbar.cpp         - NOTIFICATIONS.md sections 8 + 9: the taskbar unread badge (TaskbarBadge.h's label / size / disc + digit composition / GDI icon, drawn like the shell draws it) + the engine's process-wide unread census + the unread frame on a window's taskbar preview (TaskbarThumbnail.h)
//   tests_turns.cpp           - the Copy > Transcript levels: TranscriptTurns (the C++ port of the am-agentmaster-cli skill's transcript_turns.py v11) vs the reference's own goldens in turns\expected, byte for byte; + the summary's whole-conversation chain (CollectConversationUpstream / BuildSummaryConversation); + the transcript overlay's box tabs (TranscriptViews.h) and one-sided renders, against the same goldens; + its Diff tab (TranscriptDiff.h, RenderTranscriptDiff)
//   tests_markdown.cpp        - the transcript overlay's Markdown flattener (MarkdownBlocks — cmark -> flat render blocks); compiled only when the vcpkg cmark of a full build is present (AM_HAVE_CMARK), else it reports a skip
//   tests_sidepanel.cpp       - SIDE_PANEL.md §2c: the side panel's in-place card list — the order planner (KeyedListDiff.h): reaches the target, indexes in range, minimal; + the cards' and rows' timing line (SessionTimingText.h); + §2j the cards' Pin to Top (SidePanelPins.h); + §2o the rename card's commit rule (SessionTitleEdit.h)
//   tests_tabrow.cpp          - TAB_STRIP.md "Auto-hiding the tab row": WHEN the auto-hiding title bar row shows (TabRowAutoHide.h) — the screen bands, the top edge's no-reveal ends (never from above the open side panel), the rest at the top edge, the hide delay, drags, the hold, peeks, the keyboard, popups, a finger, an exhaustive sweep against a second statement of the rule
//   tests_tabtrail.cpp        - TAB_TRAIL.md: THE TAB TRAIL (TabTrail.h) — Back / Forward's history across windows: visits (the browser's rule, the pass-through rule, the cap), a close's successor, the step targets, re-keys, removal, restored shells, the lists, the relative time, tab-trail.json
//   tests_harness.cpp         - SDK_HARNESS.md + SESSIONS.md section 9: the agent harness's model-free half (AgentHarnessCore — the record, the digest, the --settings text, the child's environment, the readers of Claude Code's lines) and the Sessions page's AI search tools (SessionSearchTools — arguments, one search, the result text, the two tool handlers, the stepwise catalog gather)
//   tests_presets.cpp         - HARNESSES.md: PRESETS (LaunchPresets.h, pure) — the empty initial list + "Add presets…", the one-click template adds, the 0.6.8.18 cleanup, launch-presets.json, the value tiers, the session snapshot (launchArgs), every OpenRouter template's compile vs its launcher profile (MiMo, Kimi, Qwen, GLM), effort, top_k / require_parameters, refusals, the menus, the /handover hint's preset rule
//   tests_tabtools.cpp        - SESSIONS.md 9.14: the AI search's window and tab tools (the window choice, list / resume / fork / deactivate on fake windows, the per-request caps, the engine's answered fan-out) and the system prompts' structure
//   tests_rewind.cpp          - HOOKS.md "API-error turns": the API-ERROR REWIND (ApiErrorRewind.{h,cpp}) — the planner on Claude Code 2.1.291's transcript shapes (the 2026-10-17 mid-response drop, errors before output, a resume that died again, refusals, every refusal-to-act), the marker line, and the file-level append on temp files
//   tests_bundled_mods.cpp    - BUNDLED_MODS.md: the Claude Code mods Agentmaster ships (BundledMods.{h,cpp}) — the embedded catalog against its own bytes, the version gate, the user's-own-copy rule over Claude Code's settings scopes and CLAUDE_CODE_PLUGIN_DIRS, the --plugin-dir arguments' place on the command line, the folders written / checked / repaired in a scratch profile, and the spawn builders through the provider seam
//   tests_restorewake.cpp     - PERSISTENCE.md §14: the RESTORE WAKE (RestoreWake.h) — which restored tabs start by themselves after a restart (state AT the restart: anything but Idle / Waiting-for-you / Done, end to end through the restore seams + the registry), the per-window "its focused tab finished launching" gate, the idle-UI wake decision, the cross-window barrier, and the process-wide pacer
//   tests_reopen.cpp          - PERSISTENCE.md §18: SEVERAL WINDOWS AT START — the reopen question's "Remember my choice" and the Behavior setting (ReopenWindowsAtStart.h: the words, the rule; ReopenWindowsPrompt.h: the question's words, the exe's settings.json read and write, the start's decision without a dialog)
//   tests_voice.cpp           - MESSAGING.md §21.43 / VOICE.md §5.5: VOICE NOTES — the session vocabulary (VoiceVocabulary.h) vs the POC's goldens in voice\ (rules, context terms, prompt, hotwords, the dictionary pass) and the voice worker protocol (VoiceProtocol.h)
//   tests_background.cpp      - OBSERVER.md §21: Claude Code BACKGROUND SESSIONS — the pure rules (BackgroundSessions.h), the presence rows' background fields, `claude attach` + the spawn builders' lookup, and the registry's rules (detached jobs, the kept tab title, spares, the end of a tab-less record, /branch)
//   tests_teams.cpp           - TEAMS_CHANNEL.md: the bot-less Teams connector's pure core (TeamsModels.h) — text helpers, emoji and actions, the legend and the card, post JSON, the HTML adapter and split, the poll's pace, reactions, tokens and the router, inbound messages, the state's document; the card's rules (the facts hash, which difference is worth an edit, when a session is closed) and a post found after its answer was lost; the row store's rows, a closed session's 30 days, a thread's own posts, the card's footer and a lost store's threads found again; Claude's questions answered from Teams (the question reply and its legend, the answers step, picks and typed replies, the decision line, the mirror's held question, where an answer was given), the approval notice with the screen, the raw Enter's words
//   tests_teams_service.cpp   - TEAMS_CHANNEL.md §15 (v2): the REAL TeamsService against a stand-in for its channel (teams_test_peer.h) — the sign rule, the paged thread read and its memory, the age rule by Graph's clock, the emoji rule, a new post handled once; one install per channel (several services on one stand-in), the channel's kind, teamsInbound, a lost reader told in the channel; the poll's budget and order; the card's rules, the status emoji, a closed session's thread and the start-up hold, the read before a retry; the state store in a scratch folder, a thread's own posts in its row, a closed session's row leaving, a lost store's threads taken back; Claude's questions on a real ask registry (a tap, typed words, the answers step, two connectors, the transcript's question and its result), the approval notice with the screen, the card's raw Enter
// ======================================================================================
//
// Agentmaster - M5 standalone test harness: SHARED declarations.
//
// The harness is split across themed TUs (tests_state.cpp, tests_spawn_sched.cpp,
// tests_persistence.cpp, tests_transcript.cpp, tests_summary_anchor.cpp) that each include
// this header for the CHECK macro, the shared check counters, the small fixture helpers, and
// the test entry-point declarations the runner (m5_tests.cpp) calls. Not part of the msbuild;
// run-m5-tests.bat compiles every TU unity-style (no PCH/WinRT) and links them. Splitting the
// formerly-6000-line m5_tests.cpp keeps each themed TU navigable + independently editable.

#pragma once

#ifndef AGENTMASTER_STANDALONE_TEST
#define AGENTMASTER_STANDALONE_TEST
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>

// Headers only; the engine .cpp TUs are compiled separately and linked (see
// run-m5-tests.bat) so each keeps its own anonymous-namespace helpers.
#include "../Activity.h"
#include "../ClaudeSpawn.h"
#include "../ConversationHosts.h" // one host tab per conversation that runs in two or more tabs (OBSERVER.md §20) - pure, header-only
#include "../DraftCarry.h" // the fork carry + paste journal core (PENDING_INPUT.md §11 / §2c) - pure, header-only
#include "../HookWire.h"
#include "../HooksBridge.h"
#include "../Json.h"
#include "../ModelCatalog.h" // the published model-list parsers behind "Specify a model..." - pure, header-only
#include "../Persistence.h"
#include "../PendingInput.h" // the unsent-draft detector (PENDING_INPUT.md) - pure, header-only
#include "../PendingPaste.h" // the paste-cache marker resolver (PENDING_INPUT.md §2b) - pure, header-only
#include "../ProcessInspect.h" // SnapshotProcesses / ReadClaudeFacts / ResolveSessionId (Observer O1)
#include "../PromptAnchor.h" // the summary-panel JUMP resolver (SUMMARY_JUMP.md) - pure, benchmarked here
#include "../ProfileBootstrap.h" // the per-install state PROFILE (choice file / resolution / migrate)
#include "../RefreshPacing.h" // the Agent Manager page's registry-driven rebuild gap (UI_THREAD.md §12) - pure, header-only
#include "../RegexUtil.h" // the ONE guarded regex component (COMMANDS.md §6b) - pure, header-only
#include "../Scheduler.h" // DecideAdvance (pure)
#include "../SessionRegistry.h"
#include "../SessionScanner.h" // ParseTranscriptDelta (pure)
#include "../SessionSearch.h" // the Sessions page's two-phase search (SESSIONS.md §6)
#include "../SessionStore.h" // the generalized DURABLE per-session key/value store (titles, ...)
#include "../Sha256.h" // SHA-256 (the shipped command definitions' version identity) - pure, header-only
#include "../TranscriptStore.h" // the on-disk Claude-session store API (SESSIONS.md §6)
#include "../TranscriptWatcher.h" // the scanner's ReadDirectoryChangesW change feed (HOOKS.md "Transcript watcher")

using namespace Agentmaster;

// Shared check counters - DEFINED in m5_tests.cpp (the runner TU), referenced by CHECK
// from every themed test TU.
extern int g_failures;
extern int g_checks;

#define CHECK(cond, msg)                                                      \
    do                                                                        \
    {                                                                         \
        ++g_checks;                                                           \
        if (!(cond))                                                          \
        {                                                                     \
            ++g_failures;                                                     \
            std::wprintf(L"  [FAIL] %S\n", msg);                              \
        }                                                                     \
    } while (0)

// ---- shared fixtures (used across multiple themed test TUs) ----
inline SessionInfo MakeSession(const std::wstring& id, SessionState st = SessionState::Idle)
{
    SessionInfo s;
    s.id = id;
    s.title = L"t";
    s.workingDir = L"K:/x";
    s.state = st;
    return s;
}

inline HookMessage Msg(const std::wstring& id, HookEvent ev)
{
    HookMessage m;
    m.sessionId = id;
    m.event = ev;
    return m;
}

inline HookMessage UPS(const std::wstring& id, const std::wstring& prompt)
{
    HookMessage m;
    m.sessionId = id;
    m.event = HookEvent::UserPromptSubmit;
    m.promptText = prompt;
    return m;
}

inline int64_t NowMsTest()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

// ---- test entry points (each DEFINED in its themed TU; called by wmain in m5_tests.cpp) ----
// tests_state.cpp
void TestStateMachine();
void TestRestoredSessionState();
void TestCloseAnswersWaiting(); // AGENT_MANAGER.md "Closing sessions" (DemoteWaitingOnClose): a user's Close lands a Waiting-for-you session in Idle and clears a Mark Unread; every other state kept; what a reopen makes of it; through the registry as the close seams call it (one notify, already closed and Idle); the dying claude's later SessionEnd; a pinned session
void TestOrderedStateMachine();
void TestWire();
void TestRegistry();
void TestNeedsApprovalEdge(); // MOST RECENT sort (SessionInfo::needsApprovalEdgeUnixMs, 2026-11-21): entering and leaving NeedsApproval refresh the key — the pure rule (IsNeedsApprovalEdge: crossings, exclusions, its dormant rule = ScanSessionIsDormant's for all 8 flag combinations), the registry's stamp through OnHookEvent (ask, duplicate ask, answer, late hook, the turn ending on the dialog, a ts-less line, an adopted session), what never stamps (restore Upsert, a dormant release, a triage Update, SessionEnd, a cut-off verdict, an archived record), the key's order, the JSON
void TestRegistryFanout();
void TestRegistrySnapshotLive();
// tests_keepawake.cpp
void TestKeepAwake(); // AGENT_MANAGER.md "Keep Awake" (the user's request of 2026-12-04: the tristate in the side panel's ⋯ menu and the tab row's ▾ menu, ONE app-wide mode, Off at every start) — KeepAwake.h's pure rule (what each mode holds, the button's cycle, the row's clamped arrow steps, the tones, words, tokens, icons — never U+EC46 for Always — the power reason, the open-and-Running fleet question) and the hub with a FAKE power backend over a real registry (picks + change gate, While running following the fleet through the coalescing timer, a closed session never holding, a change of words with no release between, a refused hold shown not held and not re-asked, no backend, a pick before Attach, Attach once, listeners, the end's release)
// tests_messaging_statedb.cpp
void TestTabLanes(); // UI_THREAD.md §20e (item 2: the tab lanes on a worker) — TabLanes.h: the liveness rule (the session's own pane alive / Closed / Failed / Closing / gone, a live sibling split no longer protecting it, the no-token fallback, the fully dormant tab never dead, a connection-less control reading Closed, no terminal), the started reconcile, the first terminal pane (pending scan) and the first CONNECTED pane (roster), LowerAscii
void TestBoardVirtualList(); // UI_THREAD.md §20j item 4 (the Agent Manager page virtualized and edited in place) — BoardVirtualList.h: the card key (FNV-1a 64, framed fields), the default strides
// tests_log_appender.cpp
void TestLogAppender(); // UI_THREAD.md §20j item 5 (the logs keep their files open) — LogAppender.h on real files: the stamps (AtLineStart, Always, UTF-8), the held handle and its readers (one that shares writing reads while it is held; one that refuses is refused until the idle close), the idle close, a rename and a delete noticed while lines keep coming, two appenders' atomic appends from two threads, no folder / a missing folder / an idle time of zero, a destroyed appender's close, AppendStateLog through the shared appender
// tests_window_normal_rect.cpp
void TestWindowNormalRect(); // PERSISTENCE.md §21 (the owner's pick "Save the window's normal rect") — WindowNormalRect.h: which rectangle is the normal one, workspace -> screen (bottom / top / left taskbars, a monitor left of the primary), the DPI scaling of the size, the 400 x 300 DIP floor (production's 10-px record), the reachable title bar's probe point, moving onto a work area and centering, and the old recipe's drift reproduced against the normal rectangle's exact round trip
// tests_summary_pacing.cpp
void TestSummaryPacing(); // UI_THREAD.md §20j item 6 (the summary panel's pacing and sleep) — SummaryPacing.h: the gap after an analysis (the views' floors, 4x the last analysis, saturation), the next analysis's tick, the UI thread's step for a request (Unseen sleeps over everything, a load in flight takes it, only a growth already seen waits, a catch-up never), the worker's step after its stat (a forced render always analyzes, growth inside the gap defers), and a simulated panel over a fake clock (the 5-s cadence, the ~20 % busy bound for a slow analysis, 30 s in the background, nothing while Unseen, the unpaced catch-up and its inheritance)
// tests_incremental_summary.cpp
void TestIncrementalSummaryAnalysis(); // UI_THREAD.md §20j item 6 (the incremental summary analysis) — IncrementalTranscriptAnalysis on real files: every Update equals AnalyzeSessionTranscriptClassic over what it consumed (or the whole file after a tail fallback) — growth line by line (Read / Write answered later / Edit / TodoWrite / a compaction / a mid-turn message / a recap), a rewind's start-over, the hold-back at a marker written before its message, the unterminated last line, a replaced / shrunk / rewritten file, a changed question-tool list, the cache path, and a few of this machine's transcripts
void TestMessagingStateDb(); // MESSAGING.md §21.64 — the Telegram bot's state store (state.db): the pure cut / join / write plan; the store (empty read, first write, nothing changed, one topic, new + removed, reopen, the lock, the format guard, the quick check); LoadMessagingStateStoreIn end to end (first start, the migration of state.json with a newer build's members as the residue, a plain start, the import of a state.json another build wrote, a damaged store set aside and made again, a torn state.json left in JSON mode)
void TestRegistrySharedLive(); // PRESSURE_POINTS.md §6 — SharedLiveForScan / SharedLiveForCards: the copying reads' set, order and shape; the same record while nothing was written; a new copy after every kind of write (that record only); handed-out copies immutable; the lean reads and Get no writes; both shapes dropped by one write; archive, revive, remove
void TestRegistryLeanReads(); // UI_THREAD.md §10a #4 — the lean registry reads: GetWithoutQueue (no queue, everything else), GetTabToken, LiveTabBindings (the SnapshotLive set + order, three fields), ManagedCodexTabTokens (live + ours + tokened Codex only), SnapshotLiveForScan (open prompts only, the four display texts empty, the scanner predicates unchanged), SnapshotLiveForCards (SIDE_PANEL.md §2c: no queue, lastAssistantText / recap / pendingPasteRefs empty, pendingInput KEPT), SnapshotArchivedForCards (SIDE_PANEL.md §2r: the archived records alone, the same card copy); every read leaves the stored record byte-for-byte intact
void TestForkSourceIdEcho();
void TestSummaryChainLinks(); // the summary's conversation chain: a /clear's SessionStart(source "clear") paired with the conversation whose SessionEnd(clear) arrived on its ConPTY (beats a fresher child record), the ConPTY fallback (live before archived), other sources / no candidate / no token => no link, per-ConPTY + consumed entries, an unknown ended id, first writer wins
void TestRetiredHostToken(); // RETIRED HOSTS (SessionRegistry::RetireHostToken — the 2026-08-26 deactivate unbind + the restart archives): an observation / any hook from a replaced connection changes NOTHING on the record (token, pid, heartbeat, state, provenance); case-insensitive; per session; the new host still heard; Remove forgets; the per-session bound
void TestConversationHosts(); // DUPLICATE CONVERSATIONS (OBSERVER.md §20, ConversationHosts.h — the 2026-10-11..14 re-bind loop): PickConversationHost's rules (bound > recorded host > earliest known start > lowest WT_SESSION) and their stability under any claim order; FindDuplicateConversations' grouping (one tab = no entry, a tab listed twice = one tab, empty ids / tokens ignored, the recorded-host lookup asked once per duplicated conversation only, case-insensitive matches, sorted output); the incident's three-tab shape
void TestDuplicateConversationHosts(); // DUPLICATE CONVERSATIONS (SessionRegistry::SetDuplicateConversationHosts): a duplicate tab's hooks (SessionStart / UserPromptSubmit / Stop / Notification / SessionEnd) and observations change NOTHING on the record; the host is heard; another session's hook from the same tab is applied; case-insensitive; a host listed as its own duplicate and an empty id are ignored; the set is REPLACED, so a resolved duplicate is heard again
void TestRefreshPacing(); // UI_THREAD.md §12 (RefreshPacing.h): the Agent Manager page's registry-driven rebuild gap — 2× the last rebuild's cost, clamped to [250 ms, 5 s], saturating; the slow-rebuild log once a minute from 1 s
void TestTypedCapture();
void TestQueueHistoryTrim(); // bounded queue history: TrimQueueHistory (pure) + the registry append-seam cap
void TestTakeLastPendingPrompt(); // queue pop (Ctrl+Shift+Up on the empty compose box): TakeLastPendingPrompt (pure) — last-in-queue-order Pending/legacy-Held pops whole, completed history never, LIFO drain
void TestObserveClaude();
void TestSupersedeStaleTabSiblings();
// tests_spawn_sched.cpp
void TestSpawnBuilders();
void TestProfileBootstrap();
void TestConversationHold(); // OBSERVER.md §22 + MESSAGING.md §21.60 (never a second claude on one conversation): the id form, the HELD / GO files and the HELD parser, the presence row rule, a REAL live holder from a scratch presence folder (this test's own process; a reused pid and a background row refused), the holder's words, which specs resume (fork / attach / fresh never), the gate script (placeholders, quoting, ASCII, the rule, the grace, the GO match), the hosted line (gate first, before a preset's key; byte-identical without one; the worst case under 32,767), and Telegram's notice and toasts
void TestInstanceGuard(); // PROFILES.md §2e (one live instance per profile, machine-wide; InstanceGuard.h): the other-elevation class name (toggled only at the branding's end, unchanged on a bad measure), BringProfileHolderForward's "nothing found" answers, the exiting launch's hooks.log line for every kind of launch and holder outcome, the interactive box's text and the elevated start's [startup] line
void TestTranscriptLookupLongPath(); // PERSISTENCE.md §16 (the 2026-10-28 audit): ResolveClaudeTranscriptPathIn finds a transcript whose path passes MAX_PATH (a deep working folder's project name), returning the plain form; short paths, missing ids, empty inputs and a missing projects folder as before
void TestWorkspaceTrust(); // workspace-trust seed: ClaudeWorkspaceTrustKey normalization + the SURGICAL SpliceWorkspaceTrust (already-trusted no-op, flip-in-place, insert-member, insert-projects, byte-preservation, no-clobber refusals)
void TestBridgeRoundTrip();
void TestNestedClaudes(); // HOOKS.md "Nested claudes": an agent's `claude -p` never takes the tab from the session that runs it (tests_nested_claude.cpp)
void TestScheduler();
void TestEnterRetry();
void TestDeliveryGate(); // DELIVERY.md: the per-session delivery gate — open/decline/owner-close/reclaim, the close-notify wake-up, DecideAdvance's hold, DecideEnterRetry's gate+dormant refusals, SubmitPrompt's lifecycles, the RC6 newline-folded echo consume
void TestLostSendReconciler(); // DELIVERY_PLAN.md R1 + DELIVERY.md §12: the PULL echo-consume (NoteExternalPrompt marks a fold-matched transcript line as `echoed` evidence, line-ts replay-guarded) + the pure DecideLostSend verdict matrix (injection-evidence-gated, settle from max(sentAt, injectedAt)) + DecideUndeliveredReclaim (never-injected + lapsed gate -> Pending retry) + MarkPromptInjected / RevalidateDeliveryGate / the per-attempt submitNonce gate tags + the `#6` shape end-to-end (Failed + autorunner paused, never resent)
void TestVerifiedPlacement(); // DELIVERY_PLAN.md Part 2 (R4-R8): the tri-state box verdict (InputBoxState), VerifyFillAgainstPrompt (exact / wrap-tolerant / collapse-aware / Partial / Foreign incl. the Incident-3 placeholder hazard), DecideSendUndo, the R7 merge classifier (push + pull; Failed + autorunner paused), the DecideAdvance/DecideEnterRetry box-state holds, ShouldWarnOnBoxNotVisible (the defanged R5 escalation - DELIVERY.md §12 warn-not-pause + the re-arm re-stamp window), SetPendingBoxState notify semantics, the verifySendBeforeSubmit round-trip
void TestBuildPromptSubmission();
void TestSchedulerIntegration();
void TestStateSettle(); // DELIVERY.md §16: the STATE SETTLE hold — StateSettleRemainingMs (both anchors, disabled, fail-open), DecideAdvance's placement/reasons/timed re-check (the gates that answer first - the dormant-tab gate included - and the send-spacing hand-off), the registry stamping at every seam (creation, keep on no-op, live/started flips, real vs stale Stop, ObserveClaude, queue insert, rollback keep), and the real scheduler end to end (hold, mid-window postpone, timed self-release, the queue anchor)
void TestInterruptHold(); // DELIVERY.md §14: the INTERRUPT HOLD — Esc parks an Auto (Full) autorunner (NoteInterrupt: fresh-marker belt, idempotent, live-only, notifies), the interrupt's synthesized Stop advances into "autorunner off (interrupt hold)", the user's next message resumes the held mode (push UPS — typed or a Send-now echo; never noise / empty / a UPS stamped before the marker; the pull twin NoteExternalPrompt by line stamp, deduped lines included), a user-set mode cancels the resume, and every pause backstop (stop-on-error / merge verdict) clears the hold
void TestUpdaterVersionLogic(); // Updater.h: ParseVersion/CompareVersion (4th part = build metadata, ignored) + unpackaged facts + the settings.json skip/postpone RMW (preserve-other-keys, replace-not-append)
void TestUpdateReleaseNotes(); // UPDATER.md "The prompt window": the prompt window's release notes (list, timeline, Install cut, cmark HTML, model, page, plain text) + its layout + ShowCustomDialog (tests_update_notes.cpp)
void TestCmdPathLimit(); // CmdPathLimit.h (doc/agentmaster/CMD_PATH_LIMIT.md — the Ctrl+G fix): the PATH-length guard's pure rule (untouched at/under the trigger, dedupe first, missing-dir pass only when needed, verbatim order, quote-aware split, the key, the tail sample, never a live drop), the Win32 probe's safety edges, the process-env apply, and the incident end to end through a real cmd.exe
void TestHookInvocation(); // HOOKS.md "Hook invocation": the exec-form version gate (>= 2.1.139), the claude.exe PE version read, the exec host pick, BOTH hooks-settings shapes (exec: command+args, no shell string; shell: the classic string) with the per-event timeouts (SessionEnd 5 s, the rest 10 s), the forwarder's last_assistant_message Stop fast path ordered BEFORE the transcript tail read, and the materializer staying shell-form for an unreadable launcher
void TestStartupGuard(); // StartupGuard.h (doc/agentmaster/STARTUP_GUARD.md - the 2026-09-30 startup deadlock): the local FOLDERID constants resolve to the folders they claim, the known-folder pre-warm's counting + first-failure report, the kill policy (never a debuggee, never twice in a row), the marker round-trip, the log texts, and the watchdog's one-shot Armed -> Disarmed | Fired state machine incl. the deadline/disarm race
void TestPortableInstall(); // PortableInstall.h: the portable first-launch INSTALL question — the install.path decision file (encode/decode/round-trip, `machine` included), DecideStartup (the prelude's plan matrix, machine copies included), the account plan + the prompt default + the uninstall target (pure matrices), the manifest (safe names, parsing, the upgrade's shipped-only removal on a scratch tree), the PATH-list edits, the copy/preserve leaf rules, the right-click command, the dest guards, the version/package-name parsers, the live identity, GatherStartupFacts on a scratch dir, and a REAL unwritable folder (a deny ACL) read as a machine copy with home-map routing
void TestInstallKeepsPackageDataAndMap(); // PROFILES.md 2d (the 2026-10-26 install audit): the home map fails closed (ParseChoiceBytes with a BOM, ReadChoiceFileChecked missing vs unreadable vs a ridden-out lock, SaveChoiceIn refusing an unreadable map, PackageProfileDirFor / TryUserInstallProfileDir never guessing) + a package removal keeps the package's own files (PackageFamilyFromFullName, PackageDataFolderLeaf, KeepPackageDataIn: empty storage, nested files, terminal seeding, a failed copy)
void TestDialogEcho(); // CallerSink.h + DialogEcho.h (CLI.md §2b — every dialog we open is written to the caller's console): AGENTMASTER_CALLER_SINK's two forms (a console as a list of up to 8 pids) and every refusal, the launcher's console candidates (its parent first, itself / 0 / a repeat skipped, eight at most) round-tripping through the variable, the inherited-handle check, the sink's real UTF-8 write through a pipe with a Hold deferring the startup's release and a broken pipe dropping it, the launcher hand-over leaving nothing behind, the hand-off reply (encode / decode, the cut, a wrong magic, lying lengths, a foreign name refused, a real named section end to end), and what a message box / task dialog / command link / progress dialog prints and answers
void TestReopenWindowsAtStart(); // PERSISTENCE.md §18 (ReopenWindowsAtStart.h + ReopenWindowsPrompt.h): the three choices' settings.json words both ways (anything else reads Ask); the startup rule (none -> the single default window, a lone window always back, several -> the remembered choice or the question); the exe's format guard == the engine's settings version; the question's words through DialogEcho's description (title, instruction with the count, Yes default / No, the unticked Remember my choice box, no Cancel, the callback); the exe's read (nested key only, unknown words, unreadable reported); the exe's write (a missing file becomes the envelope, the stamp kept first, other and newer members kept, the key replaced in place, every refusal byte for byte: newer format, not an object, unreadable data); the start's decision for none / one / a remembered Yes / No and its [reopen] lines in hooks.log (never the asking path: it is modal)
void TestDialogEchoCoverage(); // CLI.md §2b's "make sure": the comment-and-literal stripper (line / block comments, strings, char literals, digit separators, raw strings), the direct-call finder with a negative control, and a scan of src\cascadia (from the exe's repository) that fails on any MessageBox / TaskDialog / IFileDialog::Show call outside DialogEcho.h and the one allowlisted upstream picker, and on a call of any other Win32 dialog family (common file / folder / color / font / print dialogs, shell message boxes, resource dialogs, credential prompts), which needs a wrapper first
void TestCliDispatch(); // CliDispatch.h (CLI.md §2a — the 2026-10-23 "profile in use" dialogs): the CLI-call rule shared by the launcher shim and the app exe (every verb and CLI-only flag routes, --archived included, exact matches only; help and the version — --help -h -? /? --version -v first — are the CLI's for a caller that reads text and the app's box otherwise, IsCliCallFor, 2026-10-31; the app's command lines — bare, the reopen, -Embedding, the toast click, --register-user, --uninstall-portable, nt — stay the app's), CommandlineTail = the C runtime's lpCmdLine (quoted / bare / tab / glued quotes / quoting kept), the CLI's path and command line, the GUI exe's launch plan (caller handles / caller console / own console + creation flags), and TryRunCliCall answering nothing for a non-CLI command line
// tests_persistence.cpp
void TestPersistence();
void TestManagerLayout();
void TestWindowRecord();
void TestAppSettings();
void TestSummaryHistoryPersistence(); // the summary's conversation chain: continuedFromId/continuedVia round-trip (omitted when empty) + summaryPanelShowHistory (default ON, explicit OFF kept, the replaced summaryPanelShowPrevious neither read nor written)
void TestTabNamingAndColor();
void TestTabColorModes(); // tab color modes: enum/JSON round-trips + ChooseSessionAutoColor + SessionColorKeyDir/ResolveSessionColorHex
void TestEngineWindowLifecycle(); // Engine window lifecycle (local-Engine `...In` seams — NEVER SharedEngine() in tests): claim-by-id vs front-pop + the open-at-exit manifest's skip-empty rule + the reclaimable pool + Manager-only record deletion + ReserveManagerOnlyClose (PERSISTENCE.md 13.5 / Rule #16)
void TestUiLatencyTally(); // the latency monitor's pure tally (UiLatency.h, UI_THREAD.md §19): what reaches hooks.log as [ui-latency] — silence for a quiet minute, one summary per minute with stalls, a line per wait of 1 s or more (capped), "<timeout>+", "+N more", a clock that goes back
void TestUiStallEscalation(); // the ui-stall rescue/restart ladder's pure decision (Engine.h escalation block — the 2026-08-22 CoreMessaging dispatch wedge): declare/rescue/retry/restart gates + the never-fire belts (wake-from-sleep, pump-dead, half-alive, settings veto, once-latch)
void TestStateFileOverrides(); // PERSISTENCE.md §16 (the 2026-10-28 audit): a read that found a file unreadable marks it, so the save after the lock ended keeps a copy (once); tags.json / tag-colors.json refuse a read-modify-write over a file they cannot read and keep every tag and color - and a lock that ENDS during an add or a pick (the real race: a 150 ms release thread) keeps every tag and color; the session store keeps a record holding a member it cannot carry before a write or the emptied record's delete, and never deletes a record it cannot read
void TestFleetDbRows(); // SESSIONS_STORE.md: the fleet store's database against real SQLite files in scratch folders — the row round trip (texts with NULs and lone surrogates, a 1.5-million-character prompt, duplicate and empty prompt ids), the diff (exactly the changed rows: a status = 1 row, a trimmed oldest prompt = 2 deletes, a capped queue's send = 4 rows), the prompts' order numbers (pure, fuzzed), removals, the residue per row, the writer lock, the format guard, unreadable and orphan rows kept aside, a reader beside and after the writer
void TestFleetStoreStartup(); // SESSIONS_STORE.md §4.8-4.9: OpenFleetForStartupIn — a fresh profile, the one-time migration (the verified backup, the record, sessions.json removed last, the pruner never removing the backup), a planted mismatch that must stop it (negative control), an interrupted last step, a sessions.json written after the move, an unusable store (never written over: the run saves sessions.json beside it, the next start imports it), an unusable sessions.json, the format guard
void TestFleetWriter(); // SESSIONS_STORE.md §4.3-4.4: the writer over a test registry — every mutator marks its record (the quiet setters included), the commits, the bulk scope, the UI and worker critical commits and their answers, the app's close
void TestFleetKills(); // SESSIONS_STORE.md §5: REAL kills of child processes (this exe, --fleet-child) — mid-commit (every acknowledged commit survives, each whole) and mid-migration (at each step boundary and at random moments: sessions.json goes only once the store holds the fleet, and the next start always ends with the whole fleet)
/// <summary>The kill tests' child side: "--fleet-child commit &lt;db&gt;" or "--fleet-child migrate &lt;profile&gt; &lt;step&gt;".</summary>
/// <param name="argc">wmain's argc.</param>
/// <param name="argv">wmain's argv.</param>
/// <returns>The child's exit code (it is usually killed first).</returns>
int RunFleetTestChild(int argc, wchar_t** argv);
void TestStateCompat(); // PERSISTENCE.md §17 (the 2026-10-28 task: every migration keeps the files and their data): the residue (a newer build's members, values and records kept; this build's changes win and a spent entry never acts again), lookups (a consumed migration key is not kept), the writer stamp (first member), the older-writer repair (columns, the template, volatile members, a restored backup left alone), the format guard, the shadows and their flush, the snapshots + pruning + the version-change check, the tag files and the session store keeping what they cannot read
void TestUnreadableStateFiles(); // PERSISTENCE.md "Unreadable state files" (2026-10-26): the JSON reader (BOM, NUL / garbage roots, non-finite tokens), ReadStateFileUtf8 (missing vs unreadable, retries, quiet window), the replace guard (refuse / keep a copy / keep-before-replace), LoadSessionsForStartup + PreserveWorkspaceForRecovery, the session store's read-modify-write (over 1 MiB, torn, locked)
// tests_transcript.cpp
void TestTranscriptScan();
void TestCurrentModel(); // current-model adornment: ShortModelName / SessionDisplayModel (pure) + the delta's assistant message.model capture + TailFactsFromTranscriptChunk (recap+model, one pass)
void TestBlockedAndInterruptedStates();
void TestProcessInspectTree();
void TestProcessInspectParse();
void TestTranscriptResolve();
void TestCodexObserve();
void TestTranscriptStore();
void TestSessionTags(); // bookmark tags: normalize/fold/encode/decode + the store CRUD + the tag-colors store (tag-colors.json) + the known-tag registry (tags.json — a tag survives 0 carriers) + CollectGlobalTags (incl. the registry overload) + the maxTags clamp/round-trip
void TestSessionNotes(); // SESSION_NOTES.md §2: NormalizeSessionNote (line breaks, control characters, trimmed ends, the cap that never splits a surrogate pair) + the note store round trip, its removal, the notes epoch (moves on a change of the text or its stamp, never on a no-op or another key), LoadAllSessionNotesIn, and the tolerant reads
void TestSessionStoreScanCache(); // tags perf (2026-10-10) — the session store's SCAN CACHE, proven by counting file opens (SessionStoreRecordFileReads): the first whole-directory read opens each record once, a repeated one opens none, one changed record costs one open; an external change / add / delete is seen; a write of this process is written through; a read-modify-write (record, tag-colors.json, tags.json) reads the FILE, never a stale cached copy; the warm flag; whole-directory readers on four threads beside a writer
void TestExtractPathsFromText(); // tab color modes: absolute-path mining from shell command strings (quoted free-form; unquoted 1-space-in-folder-names) + the ClassifyTranscriptLine command wiring
void TestInferWorkingDirectory(); // tab color modes: the pure inferred-workdir picker (majority-deepest over tool-touched paths)
void TestSessionFolderFilter(); // SESSIONS.md section 10 - the Sessions page's folder filter (SessionFolderFilter.h): the folder universe (launch + inferred, once per session), RECENT / MOST USED orders, the find box, typed paths, the OR predicate (exact / subfolders at a segment boundary), GitRootMemo vs a counting probe and vs the real FindGitRootForDir
void TestConversationLineage();
void TestScannerCatchUp(); // the 2026-09-25 stuck-Running stall (session d1f3f198) END TO END — a REAL SessionScanner thread over staged transcripts: (a) a restored >1 MiB no-output turn + heartbeat idle -> released via the first-sight tail seek, (b) a >1 MiB append burst then quiet -> the backlog keeps reading on an unchanged size until end_turn, (c) a transcript ending in one >1 MiB line -> the alignment fallback replays from 0 without looping
void TestTurnStartRaceGuard(); // the 2026-10-01 TURN-START RACE (HOOKS.md "State machine"): NewerPromptNotYetInTranscript's truth table (hold / landed / equal / hookless / unknown tail / the grace edge / the legacy no-clock call) and its wiring into recon-stop, recon-stop-idle and recon-error; then END TO END on a REAL scanner thread woken on every notify like Engine.cpp: (a) the race holds Running, before and after the prompt line lands; (b) a genuine missed Stop still releases; (c) a prompt that never lands releases after the grace; (d) the race after a no-op turn (recon-stop-idle) holds
void TestQuestionTools(); // QUESTION TOOLS (HOOKS.md "Question tools", QuestionTools.h): the anchored case-sensitive glob, the cog box's lexer verdicts (notes, repeats, AskUserQuestion built in, refused characters, all-*, too long, the cap, a pattern that also matches Bash), the process-wide list and its never-installed default, the parser keeping every tool name; then END TO END on a REAL scanner with a "busy" heartbeat: (a) a listed MCP question -> NeedsApproval, (b) a pending Bash stays Running, (c) a list change reaches an open call with no new line, (d) the answer -> Running, (e) an Esc -> WaitingForInput with no false Running, (f) a call a dead claude left is not blocked by a resumed claude's busy, (g) AskUserQuestion keeps the classic clock
void TestScannerDormantHold(); // DEACTIVATE == the window-restored state (ScanSessionIsDormant): the predicate's truth table + END TO END on a REAL scanner — a parked (started=false) session's residue (a fresh mid-turn line on a primed cursor + a fresh subagent file) never promotes it to Running; the same activity once started does
void TestCutOffTurn(); // CUT-OFF TURNS (HOOKS.md "Cut-off turns" — the 2026-10-09 incident, session c47e90a2): the turnCutOff synth through the state machine (Error from every state, no turn-complete, no API-turn evidence), SessionStart(resume) keeping Error, RestoredMidTurnFlag, the parser's resume placeholder + interruptedByShutdown flag, ClassifyCutOffTurn's truth table (dormant / placeholder / seen-dormant / restore hint; the bare-prompt ambiguity; a fork's copied tail), the synth gate (never from Running; the turn-start guard), the stale-Error release, the heartbeat promotion's cut-off arm, the registry (message, no cache stamp, the hint spent by Running only), and END TO END on a REAL scanner over thirteen staged sessions: the incident reads Error and never ready, the autorunner does not send, and the three ways back to Running (the user's message, claude's heartbeat, fresh transcript lines); a live turn, a bare prompt, a fork, a user interrupt and a dismissed card are NOT cut off
void TestTranscriptIndexAudit(); // PRESSURE_POINTS.md §6 — the transcript index answers for the process: the audit's pure diff and the index's listing; a live watcher whose folders change during short-interval audits corrects nothing and agrees with the disk; the published process index (Found / Absent / Unknown, folder spellings, the stamp, first-publisher-wins, withdraw); ClaudeSpawn's seam (Resolve confirms an Absent with the walk, Lookup trusts it, no lookup walks)
void TestTranscriptWatcher(); // HOOKS.md "Transcript watcher": ClassifyProjectsRelativePath, the TranscriptIndex bookkeeping (add / modify / unknown-modify / side files / duplicate ids across folders / remove fallback / renames / folder add-remove-rename, case-insensitive; ClearPaths keeps sequences monotonic), the scanner's stat/side refresh gates + the hot predicate, and a LIVE ReadDirectoryChangesW watcher over a scratch projects tree (initial index, callback, new folder + transcript, append, subagent side file, delete, folder rename, stop) + a missing root that stays unhealthy and stops promptly
void TestCompactionLifecycle(); // HOOKS.md "Compaction": CompactionInFlight (the silent-window hold), the registry's PreCompact/PostCompact/SessionStart(compact) window, the delta's compact_boundary postTokens, ActiveBranchUuids crossing every compaction shape (logicalParentUuid, rewind exclusion, stale marker, two compactions, no-logical-parent boundary, cycle guard, the preserved tail written after the summary, a "summarize from here" partial compaction, a never-written logical parent, sidechain skip, a legacy re-append), the display readers over a compacted plan-restart child (parent link, duration, files, current-segment Messages, head read, Transcript/Followup, title) and over a re-appended history (each message once), and the presence procStart identity (decode + PresenceRowMatchesProcess + the raw read)
void TestConversationFollowup(); // the "Transcript Followup" copy (ReadConversationFollowupText): legend + per-turn folding (last assistant text wins), indents, batch glue, Codex, revert-aware lockstep, degenerate inputs, + a guarded live pin on the c0724e15 reference session
void TestAnalyzeFootprint(); // analyze footprint: ScrubLargeBase64Payloads (pure) + the AnalyzeSessionTranscript (size,mtime) cache hit/invalidation/copy semantics
void TestSessionSearch();
void TestProcessInspectLive();
void TestTeammateLiveCorpus(); // teammates/background work: the outlived-turn promotion + hold, the cache-hint split, and the wrapper noise gate replayed against REAL ~/.claude sessions (guarded, [info]-skips)
void TestBringToFrontHeuristics();
// tests_summary_anchor.cpp
void TestSummaryTableTrim();
void TestPromptAnchor();
void TestPromptAnchorEdgeCases();
void TestPromptAnchorCollisions();
void TestPromptAnchorFloorIndex();
void TestPromptAnchorRealCorpus();
void TestSummaryUserMsgNoise();
void TestPendingInput();
// tests_tabdrag.cpp — TabDragMath.h: the pure brain of the pointer-owned tab reorder/tear-out
// gesture (the native-MUX-drag replacement — CLAUDE.md "MUX TabView drag-start null-deref"
// gotcha): arming threshold, midpoint insertion-slot rule over realized bands, caret boundary,
// slot->_TryMoveTab target conversion (manager floor), release classification (reorder vs
// tear-out slack), and edge auto-scroll steps
void TestTabDragMath();
// TabDragMath.h DecideTabStripRevealOffset: the strip REVEAL decision behind every tab selection —
// a fully visible tab never moves under the funnel's leave-in-place rule, a clipped / far-off one is
// brought in with the pad, the card-click reveal always lands inside the pads, clamping to
// [0, ScrollableWidth], the even pad split on a narrow strip, wider-than-viewport headers, and
// degenerate / non-finite inputs that must never reach ChangeView
void TestTabStripReveal();
// tests_sidepanel.cpp — SIDE_PANEL.md §2c: the card list's ORDER planner (KeyedListDiff.h) — every planned
// Remove / Insert / Move applied in order reaches the target exactly, each index in range when it runs (the XAML
// panel's own preconditions), and the plan is MINIMAL (one remove per vanished card, one insert per new card,
// |survivors| - LIS moves against an independent O(n^2) LIS) — the named shapes (first build, emptying, a card to
// the top / bottom, a swap, a reversal, launch / close / filter), all 120 permutations of 5, a seeded random sweep
// with removals and insertions, and the release's 466-card list
void TestKeyedListDiff();
// SessionTimingText.h (SIDE_PANEL.md §2): the timing line of the side-panel cards, the Triage Board's cards and the
// Explorer tree's rows — "created 4d1h, active 2m4s ago": the user's examples, "created now" (< 5 min) / "created
// recently" (< 1 h), y / d / h for created, + m / s for active (seconds only under an hour, no month unit), the active
// part left out when it is 0, the unknown / clock-skew edges, and a 3-year sweep of the units (tests_sidepanel.cpp)
void TestSessionTimingText();
// PointerCardPlacement.h (SIDE_PANEL.md §2e): where the side panel's "+" launcher card opens — its corner at the click,
// extending toward the window's center (each axis by the click's half; the exact middle counts as left / top), clamped
// 8 DIP inside the window, a card larger than the window pinned to the near margin, an unmeasured window never
// clamped, NaN / infinite / negative inputs neutralized, and a seeded 20000-case sweep of the invariants
// (tests_sidepanel.cpp)
void TestPointerCardPlacement();
// PointerCardPlacement.h PlaceSubmenuCard (SIDE_PANEL.md §2l "The By Folder submenu"): where the funnel panel's "By Folder…"
// row opens its hover submenu — beside the panel's right edge when the whole card fits there, else its left edge, else
// the roomier side clamped into the window; its top level with the row, clamped; an unmeasured window never clamped;
// NaN / negative / reversed inputs neutralized; and a seeded 20000-case sweep of the invariants (tests_sidepanel.cpp)
void TestSubmenuCardPlacement();
// VirtualListWindow.h (SIDE_PANEL.md §2f): which rows of the VIRTUALIZED side-panel card list get cards — the row
// arithmetic at exact boundaries and outside the content, the viewport clamp of a list that shrank, the NEAR / FAR
// hysteresis (kept while NEAR is covered, FAR otherwise, trimmed past twice FAR), the reveal range (it holds the row,
// and the plan after either minimum scroll keeps it), the spacer heights, the median stride, and seeded sweeps:
// every visible row has its card, every plan is a fixed point, a one-row-per-step scroll re-plans at most every 4
// rows (tests_sidepanel.cpp)
void TestVirtualListWindow();
// StatusIconMotion.h (SIDE_PANEL.md §2g): when the status icon's motions may run — the tab header's rule, shared with the
// side panel's card icon: nothing moves out of the live tree or in a hidden host (a collapsed panel); the 3 dots pulse only
// on a STARTED tab and the spark crown only with Windows' animation effects on (each still SHOWS standing still); the flash
// ring blinks whenever shown — an alert that ignores the animation switch and dormancy; plus the exhaustive 128-case
// sweep against an independent statement of each rule (tests_sidepanel.cpp)
void TestStatusIconMotion();
// SidePanelAiList.h (SIDE_PANEL.md §2h): when the side panel's AI view changes its list — the user's "only at the end when
// the result is final" (2026-11-05): a running request's candidates and shows leave it alone, its end (Answer / Failed)
// takes the conversation's list when it differs (the flag, the ids, their order, a why), a reset clears it at once; plus
// whole requests replayed through a model of the view: one change per request, at its end, to the last show
// (tests_sidepanel.cpp)
void TestSidePanelAiList();
// SidePanelAiCopy.h (SIDE_PANEL.md §2h "⊘ and the copy button"): the user's two requests of 2026-11-10 — ⊘ and the copy button
// put the newest request back into an EMPTY request box (on one line; a box with words keeps them), and the copy button copies
// the whole conversation and the listed sessions as Markdown: the record's fold (the plan left out, the text after the last
// call as the reply, failures, stopped and running requests, the cap), the whole text byte for byte, its edges, the code
// spans and the local time stamp (tests_sidepanel.cpp)
void TestSidePanelAiCopy();
// AiToggleSignal.h (SIDE_PANEL.md §2h "The AI toggle's signals", SESSIONS.md §9.1): the user's request of 2026-11-19 — with its
// AI view off, a toggle signals the shared conversation (an orbit while a request runs, the outline blinking with the unread
// rings while an answer waits): what a request's end leaves waiting (a view showing it, a stop: nothing; else answered or
// failed), every input combination of one toggle's signal against an independent statement, the user's scenes, and the
// ItemStatus words (tests_sidepanel.cpp)
void TestAiToggleSignal();
// SidePanelPins.h (SIDE_PANEL.md §2j): the cards' PIN TO TOP — the user's "pinning puts on top and repinning will bring a tab
// to the top again" (2026-11-06): pinned cards first, the newest pin on top, the board's order for the rest; a pin again
// brings a card back to the top whatever the clock says; the comparator is a strict weak ordering (seeded sweep); the
// stamp's edges (never below 1, no overflow); the pin a tab keeps when it switches conversation; the sessions.json key,
// apart from Telegram's never-idle "pinned"; the registry's lean copies carry it and it holds no state (tests_sidepanel.cpp)
void TestSidePanelPins();
// SidePanelFilters.h (SIDE_PANEL.md §2l): the funnel's FILTERS — the user's request of 2026-11-08 (By Folder through the "+"
// picker, By State, By Tag, the four flags, Active within; a row of chips only while a filter is on): the facet bits and the
// panel counts' "every facet but one"; the states' bits; the "active within" boundary; the edits (a folder trimmed, deduped by
// key, re-choosing its subfolders; a state; a tag in any case; a window); the matcher (no filter lists all; a folder with or
// without its subfolders at a segment boundary and through the inferred folder; OR inside a facet, AND across; the flags;
// Untagged); the chips and their x; the record's JSON (round trip, tolerance) and its window-record key; and By Folder's PICK
// HISTORY behind its hover submenu (2026-11-10): repick to the top, the seeding of missing folders, the cap, the JSON, the
// filter-folders.json file through the `...In` seams on a scratch profile, the submenu's lines and their toggle, and a
// line's coverage equal to the matcher's verdict (tests_sidepanel.cpp)
void TestSidePanelFilters();
// SidePanelHistory.h (SIDE_PANEL.md §2r): the header's "Sess" toggle — the user's request of 2026-11-23 (the closed sessions
// below the open cards, every filter applied to them, loaded in ranges as the list scrolls) and their picks (closed only,
// names/folders/branches/ids by default with the hover panel's scopes, grows as you scroll, dimmed): the scope bits and
// their stored tokens (every mask round-trips; case, separators, unknown tokens); the text rule over a closed row's names
// (AND across fields, a whole GUID as identity, Fuzzy, a quoted phrase exact) and its touched paths; the facts a closed row
// gives the funnel's matcher (a By State pick, Unread and Pinned hide it; its star, draft, tags, activity, folders and branch
// are judged; an open card's verdict unchanged); the order per card order behind the tiers, a strict weak ordering over a
// seeded mix; the ranges' rule; the divider band's geometry (uniform offsets, spacers, an extent that never moves); the
// words (tests_sidepanel.cpp)
void TestSidePanelHistory();
// SidePanelStats.h (SIDE_PANEL.md §2s): the side panel's STATS ROW under the filter box — the user's request of 2026-11-26 ("a
// whole row dedicated to stats … each o is a circle colored like in the card's status, colored by the status and numbered how
// many") and their picks (always in card mode; a click toggles the state filter; a gray half-filled closed circle; only states
// with sessions): the places in the board's order, the faceted counts replayed on the matcher (adding up to the list, an
// unpicked circle counting what a click adds), which circles show and their rings and dimming (applied, paused, chip off),
// the closed circle, the count's words and tooltip, and every circle's tooltip, name and status (tests_sidepanel.cpp)
void TestSidePanelStats();
// SidePanelStripReveal.h (SIDE_PANEL.md §2m, §2q): the collapsed card's AUTO-HIDE — the user's "The strip should autohide. If
// mouse comes close by 40pixels the strips appears" (2026-11-12), kept for the 12 x 40 DIP leather card of 2026-11-20 with
// their reach of 25 DIPs: the geometry (25 DIPs from the card = 37 from the docked edge, inclusive, any height, both docks,
// never outside the content area, NaN / negative / unmeasured inputs) and the rule (the approach, staying, leaving; a drag
// passing by and a press beside the card keep it away until the pointer has left; a press on the card; a finger's taps; the
// watch that only hides; the after-collapse linger), all 288 input combinations against a second statement of it
// (tests_sidepanel.cpp)
void TestSidePanelStripReveal();
// SidePanelLeatherCard.h (SIDE_PANEL.md §2q): the collapsed card's LOOK and PLACE — the user's "a card you can click … a
// leather tailored with stitches card … 12x40 … from 80px top of the terminal" (2026-11-20) and their two picks, Cognac & Cream
// and Charcoal & Silver, "Switchable in settings": the size and place, the settings word, each leather's numbers, the hover /
// pressed tones, the thread's path, and the grain — its hash, noise and bitmap pinned to values computed from the mocks'
// JavaScript (tests_sidepanel.cpp)
void TestSidePanelLeatherCard();
// SidePanelCardReach.h (SIDE_PANEL.md §2t): the collapsed card's REACH — the user's "if user did not open it for more than 5 days
// (each distinct day used is) then stop using the vertical bar and only with proximity to the card" (2026-11-27), each window
// its own count, 15 DIPs around the card: the local day numbers and the record's "yyyy-mm-dd" text (a 1970-2100 sweep, every
// malformed text refused), the stored count's bounds, a day of use counted once, the clock going back, an open starting over,
// 2000 seeded histories against a count from scratch, the 5-day line, the mock's three windows day by day, and the rounded zone
// around the card in both docks, inside the whole-edge band (tests_sidepanel.cpp)
void TestSidePanelCardReach();
// SessionTitleEdit.h (SIDE_PANEL.md §2o): what the side panel's floating RENAME CARD writes — the user's "refactor the sidemenu's
// rename to be at the card and update all" (2026-11-18): the trim every rename path applies (inner line breaks kept), the box's
// copy of a title (CR LF and LF as the TextBox's lone CR), the line-break-blind comparison, the commit's verdict (blank or
// untouched writes nothing, an edit — a case change too — writes the trimmed text) and the header's first line (tests_sidepanel.cpp)
void TestSessionTitleEdit();
// TabRowAutoHide.h (TAB_STRIP.md "Auto-hiding the tab row"; the user's request of 2026-11-15 and their picks: the Windows
// taskbar's behavior with no line left behind, a 1.5 s peek on a keyboard tab switch, the row out on the Agent Manager page):
// the screen bands (the top edge band, a finger's band, the stay band; DIPs to pixels at every scale and for broken inputs),
// the top edge's no-reveal ends (the user's request of 2026-11-28: never from above the open side panel — TabRowRevealSpan
// in pixels, TabRowInNoRevealEnd in DIPs, and a sweep proving the move filter's slack never skips a look that would reveal),
// the rule's named cases (a rest, a crossing, a drag from the terminal and from elsewhere, a tab drag, the hold, the peeks,
// the keyboard, the popups, a window that cannot show the row, a finger's taps, clocks in the future), every input
// combination over the reachable states against a second statement of the rule plus its invariants, and two users' visits
// event by event, the second beside an open side panel (tests_tabrow.cpp)
void TestTabRowAutoHide();
// TabTrail.h (TAB_TRAIL.md; the user's request of 2026-11-25, Back / Forward through the tabs visited, like a browser, and their
// picks: one trail across every window, a tab passed through in under a second is no stop, a closed session stays listed, the
// trail survives a restart): which stops are the same, an ordinary visit (the browser's rule, the pass-through rule and its
// memory, the cap), a close's successor, where Back / Forward go (the tab on screen, the Agent Manager page, closed and gone
// stops), a session's new id and an adopted shell, removal and merged neighbors, a restored window's pending shells, the
// lists' rows, the relative time, and tab-trail.json (the document, damaged entries, the cap, the round trip, the file in a
// scratch profile) (tests_tabtrail.cpp)
void TestTabTrail();
// LauncherRules.h (TAB_STRIP.md "The + button: the launcher", SIDE_PANEL.md §2e, AGENT_MANAGER.md "The launch row"): the
// launcher's persisted kind token both ways (damaged / future values read Claude), the GUID compare, the new-tab menu
// lookups (a folder searched, the default first), a remembered pick checked against what the host offers now, which card
// rows show, the folder a + opens on (the focused tab's) and the Launch button's words per kind (tests_sidepanel.cpp)
void TestLauncherRules();
// tests_presets.cpp — HARNESSES.md, PRESETS (LaunchPresets.h, the pure core): the list starts EMPTY (no template is added
// by itself) and an empty list offers "Add presets…" with help text naming the way to the Presets tab (a list of hidden
// presets does not); one click adds a template as a linked, visible "p-" preset and "Add all tested" adds the five tested
// ones in order; a 0.6.8.18 file loses exactly the untouched presets that build added by itself; launch-presets.json
// round-trips and a malformed file reads as an empty config; the value tiers (box > Agentmaster env > Windows env > template / provider default) for a placeholder
// AND a snapshot; the snapshot freezes tiers 1-2, records only the NAME of a Windows variable, never stores a key, and
// round-trips as JSON; the MiMo Pro template compiles to the reference launcher's env block, and every OpenRouter
// template (MiMo Pro / Flash, Kimi K3, Qwen3.8, GLM-5.3) to its launcher profile's request body, limits and tested
// effort; effort as CLAUDE_CODE_EFFORT_LEVEL + --effort ("none" = neither); top_k / require_parameters validation +
// scope; the refusals (no key / no Base URL / a removed custom provider); reserved env names, forbidden claude flags,
// the key mask; the menu entries, the /handover hint spec, and the hint's bracketed-name-prefix rule for presets
void TestLaunchPresets();
// AgentHarnessCore.{h,cpp} (SDK_HARNESS.md), the model-free half of the agent harness: the conversation record (item
// caps, JSON round trip, a corrupt file = no conversation, atomic save / load / delete), the cold-start digest (which
// turns and lines, no tool results, the size bound), the --settings text (auto-compaction ON beside its window, the
// retry bound, the effort), the child's environment (the AM_HARNESS mark + the removals), the readers of Claude Code's
// lines over shapes captured from 2.1.291 (init, the three compaction lines, result with is_error), and the Fleet
// Observer's read of the harness mark (ParseClaudeFacts)
void TestAgentHarnessCore();
// SessionSearchTools.{h,cpp} (SESSIONS.md section 9), the Sessions page's AI search tools: the search arguments
// (defaults, clamps, errors written for the model), one search over a hand-built catalog with an injected content
// search (scope, the four match tiers, sorts, limit, deep only on request, a cancelled search), the result text
// (row fields, the "indexing" note of a partial catalog), the two tool handlers (short ids + collisions, show by
// ids / top / nothing, unknown ids, a cancelled request leaving no trace, no index at all), and GatherSessionCatalog
// on scratch folders (a gather that stops early says how far it got; steps always move forward; a refresh reads
// only what changed)
void TestSessionSearchTools();
// SessionSearchLog.{h,cpp} (SESSIONS.md section 9.17), the AI search's conversation log (debug mode only): one request
// written down whole (ask, narration, call, WHOLE result, show, end with the request's own usage share), a call paired with
// its result by seq (two calls of one tool answered in order), a line that holds a line break staying ONE line, the
// superseded request's end, a reset ending the open request, the file per local day, and the prune (only this
// conversation's dated files older than the kept days)
void TestSessionSearchLog();
// tests_sessiondb.cpp
void TestSessionDb(); // SESSIONS_DB.md — the session database's shared parts: protocol names + framing, the tool definitions, the settings clamps, the watcher's change set (D16), the facts epoch, the AI search's database mode
void TestMessagingStateFileLoad(); // PERSISTENCE.md §16 (the 2026-10-28 audit): LoadMessagingStateFile - a missing state.json is a first start; a good one loads with its bytes; a torn one, JSON that is not a state object, and a LOCKED one fall back to state.json.prev (or an empty map, said so) and are kept aside before the first save; no save while the lock lasts
void TestMessaging(); // MESSAGING.md — the fleet in Telegram, the pure core (tests_messaging.cpp): Telegram HTML escaping / Markdown conversion / chunking, the transcript-line classifier, the topics = tabs sync decider with the idle grace, the /command router with the refusal tables, the state file, the card, the remote prompt's runner bypass (D30) and the pin hold (§5.3)
void TestMessagingCloseAnswersWaiting(); // MESSAGING.md §21.45 (tests_messaging.cpp): a tab closed while Waiting for you, through the bot's own path on a real registry — one notify already closed and Idle, the tick's facts without it, its topic deleted at once as "closed" (no Idle card, no idle notice), the directory counts, a later resume Idle with no topic while it rests, and the control without the demotion
void TestMessagingSearch(); // MESSAGING.md §5.4 / §21.7 — the 🔎 Search topic's pure rules (tests_messaging_search.cpp): /clear and /reset clear the search conversation, a session's command is refused there (it is not a session), the pick buttons' stateless callback data, the pick keyboard, where a picked session stands
void TestMessagingNewThread(); // MESSAGING.md §21.17 (tests_messaging_newthread.cpp): every title links to its topic (the token's THREAD part, TgTopicUrl, the linked classic render, the URL chip; the card, the change line and the Search cards name their thread; the hashed render unchanged), the "You" lines' title row (UserLineTitleRow, the three builders, RenderHistory / PlanHistoryPosts), the topic record's cardLinked + historyPromptMessageId, and the new-thread picker (the two lists from the registry's facts with the scratch roots and gone folders left out, pages, the buttons' data, labels, the text, the keyboard, a typed folder, a topic name without its decoration) + SessionRegistry::PlaceSamples
void TestMessagingTitleRows(); // MESSAGING.md §21.54 (tests_messaging_titlerows.cpp): every message in a session's topic names its session — the token's ⤴ lift (the upper-case form letter, its parse, the classic render unchanged by it, the rich chip + lift with the directory dot's data, the inline row for Markdown, the row marker dropped by every renderer), the row and its place (TopicTitleRow / UserLineTitleRow, TextNamesTopic, WithTopicTitleRow's line 1 / marker / nothing, WithTopicTitleRowAfterHeader's line 2, the Markdown pair through the real TgPrepareRichMarkdown, a caption's row and its cut), and the builders (the card's lift in its rich form only with the hashed render unchanged; RenderHistory's day line and conversation-only plan / interrupt / API error with the row on line 2, nothing else changed, and no row asked = byte for byte as before)
void TestConversationHoldTelegram(); // MESSAGING.md §21.60 (tests_messaging_card.cpp): the conversation hold's notice (the header line, the title row marker on line 2, the holder escaped, what is unknown left out), the ▶ Start anyway button's card data (within 64 bytes) and label, and its three toasts (each within a toast's length)
void TestAutoRestartTelegram(); // MESSAGING.md §21.62 (tests_messaging_card.cpp): the automatic restart's plan on the card - its line under the error (a clock time, the try, the series' end; a hold says why, escaped), 🔁 Restart now and ✋ Stop in place of 🔄 Restart Session, the verbs' data within 64 bytes, the window actions' words, the answers and their toasts
void TestMessagingCard(); // MESSAGING.md §21.24 (tests_messaging_card.cpp): the sticky card's two pages of buttons (BuildCardButtonRows / CardButtonFactsFor: Main and Session, the state's own action first — 🔧 Resume Session in Error, ▶ Reactivate when parked or exited —, every callback within Telegram's 64 bytes), §21.41's ⎋ Esc and 🌙 Deactivate (MessagingSessionControl.h: who gets which button, the hosting window's two decisions, the answers' words and texts, the Esc gap), §21.61's ⏎ Enter, the raw key beside ⎋ Esc (where it is, its words, Esc's decision pinned on every kind of session, what the key met, the reply's format, the quote, every toast, the card awaited, the gap), the card's Error line, the styled screen snapshot (ScreenSnapshot.h: round trips with wide, surrogate and combining cells, trailing blanks, every malformed form refused) and the Screen Image renderer (ScreenImage.h: the grid arithmetic, the stretched box glyphs, a real PNG drawn with Direct2D and decoded again with WIC — its size, the screen's background, a colored cell, the padding)
void TestMessagingCardEdits(); // MESSAGING.md §21.67 (tests_messaging_cardedits.cpp): an edit must be worth its call — what a restart loses is what the card showed, the context size's steps, the draft, all 512 verdicts, the last gate; the card's facts (every fact moves them, a new day and the global pause do not); the record's new keys; and the REAL MessagingService without threads or a network: a start that edits nothing, a change taken back, a queued edit brought up to date in its place, a tapped button's priority, a ring first behind its own topic's posts, the re-post instead of the edit, refused / lost / unanswered edits, a conversation switch with an edit on the wire
void TestConversationImage(); // MESSAGING.md §21.39 (tests_conversation_image.cpp): 📜 All Screen, the whole conversation as tall pictures — the part planner (PlanTallImageParts), the tall renderer (REAL PNGs in parts: sizes, rows per part, no seam between strips, onPart, ASCII runs == the screen renderer's cells), the Claude Code-like layout on the turns goldens (BuildConversationSheet; cmark only), a ```diff block as "File diffs" draws it (numbers from the hunk headers, the green / red bands, the ellipsis between hunks, a git header vs a lone "--- " removed line, notes, wrapping) and RenderConversationImages end to end (File diffs = two more rows on the fixture; Last Turn = its newest turn alone, still numbered as in the whole)
void TestMessagingDirectory(); // MESSAGING.md §21.16 — the pinned directory (tests_messaging_directory.cpp): the topic links, the two stats rows, the tags x open tabs join, the rich and classic renders, the content hash, the post / edit decision, the state fields, the census kind, and the tag palette shared with the app (Rule #17)
void TestAskQuestion(); // MESSAGING.md §21.30 / INTERACTIVE_TOOLS.md §6 (tests_ask.cpp): Claude Code's AskUserQuestion answered from Telegram (AskQuestion.h, HooksBridge.h's ask pipe) — the answers composed as the PC composes them (the probe's goldens D / E / G, a plain pick, Tct's multi-select quoting, an own answer, the note's JS trim, the remote bounds), the allow / deny lines (ASCII, the input kept, answers + annotations replaced once), the 2.1.291 preview rules (None / Full / Withheld, the echo's TABs, controls, bidi, VS16, invisibles, the cell widths), the request line and its signature == the mirror's question item, the answer item WITH its notes, the card's callback data, text routing, steps, texts and buttons in every phase and within the budget, the user's words WHOLE (§21.30 "Your words in full": TelegramFormat.h's TgSplitWords — balanced pages, word-boundary cuts, no torn line or surrogate pair, nothing lost; the finished card with a 648-character spoken answer, the questions shortened first, continuation messages past the budget whose split never moves; the review and a tab's own answer whole whenever they fit, said when not), the previews' sheet drawn into a real PNG, Chat about this, the hooks settings' PermissionRequest entry (exec form only) and the hook script, and the ask pipe end to end (refused, answered, released, a helper that leaves, Stop); and (M13 of the Teams design, TEAMS_CHANNEL.md section 15.12) SEVERAL CONNECTORS on one registry: who takes a request at the door (an acceptor that throws refuses for its connector only), the first decision wins and the request names its connector (AskAnsweredWhere), Withdraw (this connector lets go: released only when nobody else holds it) against Release (a fact for every holder), Forget, and an entry nobody holds dropped by the worker's own note
void TestMessagingFiles(); // MESSAGING.md §21.32.4 (tests_messaging_files.cpp): the Telegram FILE LINKS — the session key (the custom SHA-256 against an independent implementation's answers, the secret's hex), the file URL forms and every refusal (a climb, an escaped separator, a stream, a share, broken UTF-8, a device name, a trailing dot or space), the request target, the Markdown rewrite (code skipped), the files never linked and the excluded folders, the settings' readers, the HTTP pieces, the linked set (dedupe, prune, JSON), the LAN choices and the peer filter, /download's argument, the server END TO END on loopback (whole, HEAD, a range, every refusal, a "secret" final path, the totals, a stop and a restart, a port in use) and the secret in Credential Manager (a scratch target)
void TestMessagingOutbox(); // MESSAGING.md §21.50 (tests_messaging_outbox.cpp): the DURABLE OUTBOX (MessagingOutbox.h, MessagingOutboxJournal.{h,cpp}, doc/agentmaster/MESSAGING_OUTBOX.md) — the journal's UTF-8 both ways and its CRC-32, a sealed line (the checksum's place, a flipped byte, a cut line, CRLF, a zero-filled block), every record built and opened, the lines of a journal and its torn tail, the fold (put / try / retry / ok / drop, an unknown op, an id never put, a repeated put, redirect chains and loops, the newest flood hold, the header, damaged lines, ids and seqs), the answer table, the durable class and the retry policy, the posts, the back-off and its jitter, the circuit breaker, the per-thread lanes, the topic probe's state machine (two not-founds = gone, no-verdict waits, the release cap and its memory), the plain-text fallback, the thread member changed in place, and the files on a scratch folder (the one-writer lock, rewrite + appends read back, a torn tail, dead.jsonl, the lock gone after Close, 4 threads appending at once)
void TestMessagingEnter(); // MESSAGING.md §21.47 (tests_messaging_enter.cpp): /enter, ONE Enter pressed on the prompt in the session's box (MessagingEnter.h) — the command's reading (any case, a @bot suffix, words kept for the usage line, /cc forcing it through, a longer word not taken, refused in the Search topic), the action word and the gate's reserved tag, the answer's words and the reply's wire format (every result round-trips, a multi-line detail survives, anything unknown reads as failed), the record's checks and the window's decision on every box read (only a prompt is pressed on; a held box, a menu, an empty box, no box), the option a menu highlights (the dialog's focus, not a sent prompt's echo; a preview layout; CRLF; a long label), the read-back (submitted after two gone reads in a row, a repaint frame, kept for the same or a changed prompt, the deadline, an unreadable screen), and the texts (escaped and cut quotes, the running-turn wording, no press claimed by a refusal, the backlog, usage, closed and unanswered lines)
void TestMessagingSteer(); // MESSAGING.md §21.33 (tests_messaging_steer.cpp): /steer, the words sent NOW (MessagingSteer.h) — the command's reading (any case, a @bot suffix, every line, /cc forcing it through, a longer word not taken, refused in the Search topic), the decision on every fact and state and the order of the facts, the texts (the queued cases, the usage line, the declined notice by its reason, the reactions), the prompt sent and queued and its place in the queue, and the watch's verdict on every status
void TestTuiMenus(); // MESSAGING.md §21.34 (tests_tuimenus.cpp): /add-dir's dialog answered from Telegram (TuiMenus.h) and the delivery fixes beside it (Scheduler.h) — the queued text read as the command, the screen parser against the probe's own captures (the dialog, the bare path input, the screen after an answer) and a terminal's other shapes (wrapped path and note, a cut label, another focus, a frame left behind, another menu, two dialogs, CRLF), the input box's detector reading the dialog as a menu, the paths, the window's press (argument, reply words, DecideMenuAnswer), terminal controls stripped, the echo and result lines, every /add-dir message classified, the card's data, text in every phase and buttons, the command echo matched to a delivered prompt, and the lost-send verdict held while a menu is open
void TestMessagingTaps(); // MESSAGING.md §21.28 (tests_messaging_taps.cpp): a tapped button's answer HELD while its work runs (MessagingTaps.h) — the toast's cut (never inside a surrogate pair), the answer's text (the handler's toast, the still-working note at the hold's limit), the log label, one tap's deadline and single answer, the holds (the sink told once, at the LAST hold, never through a sink that is gone), the scopes (nesting, a tap counted once, per thread, no new hold for an answered tap), and the whole path as the service runs it (a handler, two items, a callback's fallback, a replaced edit)
void TestClaudeStatus(); // MESSAGING.md §21.40 (tests_claude_status.cpp): /status shows what Claude Code's own /status shows — the headless /usage version gate, `claude auth status --text`'s lines, the `-p /usage` JSON answer (the result, a verbose array, an error, a MODEL turn that latches), the /usage limit lines and the contributions heading, the token and count wording, the MCP tool names, the transcript fold on 2.1.310's real line shapes (tokens once per response, the MCP fold reset at a compact boundary, the instruction files' full list and updates, the newest model / effort / mode / titles), the raw-byte filter, the report's sections and fallbacks and its split under Telegram's limit, the transcript FILE read (chunks, CRLF, a BOM, a torn last line), and the hidden child runner (cmd.exe: its output, exit code, timeout, environment)
// TabCloseSuccessor.h (FAVORITES.md §4a): the tab focused after the FOCUSED tab closes — upstream's pick
// kept when it starts nothing; a DORMANT successor replaced by the nearest (in-order) / most recently
// used (MRU) tab that starts nothing; right-first ties, the Manager fallback, hostile/empty inputs
void TestTabCloseSuccessor();
void TestOrphanConsoleReaper(); // OBSERVER.md §13a: the dead-console reap decision + group walk (tests_transcript.cpp)
void TestPendingPaste();
// tests_summary_anchor.cpp — PENDING_INPUT.md §11 (the FORK CARRY) + §2c (the PASTE JOURNAL): DraftCarry.h's claude-mirrored
// paste normalization / newline count / collapse threshold, the wrap-tolerant placeholder scan (bare "[Pasted text #N]"
// included), the journal-first resolver (chronological same-M assignment, whole-line cache tier, live-vs-strict unresolved
// policy, image + duplicate-id refusals, the truncated middle), the piecewise fill plan, the fill verifier, the registry
// journal (normalize / collapse-only / de-dupe / per-session cap / move / clear / remove) and the ResolvePendingDraftCarryIn adapter
void TestDraftCarry();

// tests_commands.cpp — COMMANDS.md: slash-command bindings (ParseCommandEcho + the parser's
// Command/fileWritePaths events + the CommandWatch state machine incl. MULTI-FILE collect +
// seal-at-turn-end + settle fallback + the SAME-FAMILY SUPERSEDE race guard [no family command
// ever races another's files] + the durable per-session progress [fired
// watermark / armed-marker revival / encode-decode] + DeriveSuffixedTitle + the initial-prompt
// commandline arg + EnsureHandoverCommandFileIn + the safeguard belts: sane-path gate incl. '|',
// Join/SplitWatchPaths, throwing-handler/probe containment; plus the /handover-here twin units —
// hyphenated echo, name-exact binding isolation, EnsureHandoverHereCommandFileIn's own file —
// and the /handover-standby §5b units: EnsureHandoverStandbyCommandFileIn's own file + digest
// gate + fill-not-send sentinels, THREE-way binding isolation + the supersede pivot onto the
// standby path, and BuildPromptFill [no trailing CR ever; submit == fill + "\r"])
void TestCommandWatch();
// tests_powershell.cpp — the PowerShell a session runs in: which characters it reads as quotes, and a whole launch line run in
// real PowerShell, whose stand-in claude is this exe.
void TestPowerShellQuotes();
/// <summary>The stand-in claude of the shell tests: adds the arguments it was started with to the file AM_M5_ECHO_ARGS names, as
/// one record (StandInClaudeRuns reads them back). A variable of the claude shim's own that reached it counts as an extra argument
/// "LEAK:&lt;name&gt;", so a leak fails the comparison by itself. Called first thing in wmain.</summary>
/// <param name="argc">wmain's count.</param>
/// <param name="argv">wmain's arguments.</param>
/// <returns>-1 when the variable is not set (an ordinary run); else the exit code: 7 when the last argument is --exit-7, else 0,
/// or 1 when the file could not be written.</returns>
int RunEchoArgsChild(int argc, wchar_t** argv);
/// <summary>Runs a program hidden (a shell, with a line that starts the stand-in claude) and returns what every stand-in it
/// started was given.</summary>
/// <param name="exe">The program's full path.</param>
/// <param name="args">Its arguments, quoted for a command line.</param>
/// <param name="workDir">Its working folder ("" = this process's).</param>
/// <param name="exitCode">When given, receives the program's exit code (0xFFFFFFFF when it did not start or ran past a minute).</param>
/// <returns>One entry per stand-in, in the order they ran; empty when none did.</returns>
std::vector<std::vector<std::wstring>> StandInClaudeRuns(const std::wstring& exe, const std::wstring& args, const std::wstring& workDir = {}, uint32_t* exitCode = nullptr);
/// <summary>Windows PowerShell 5.1's path: part of every Windows 10 and 11.</summary>
/// <returns>The path, or "" when it is not there.</returns>
std::wstring WindowsPowerShellPath();
/// <summary>The arguments that run a script in a PowerShell the way a tab does (-EncodedCommand).</summary>
/// <param name="script">The script; its output is written as UTF-8.</param>
/// <returns>The arguments, for either PowerShell.</returns>
std::wstring PowerShellScriptArgs(const std::wstring& script);
// tests_claude_shim.cpp — HOOKS.md "The claude shim": the generated claude.cmd and POSIX claude, run in the real cmd, both
// PowerShells and Git Bash with awkward prompts and folders; the permission switch; and that no shim is taken for a real claude.
void TestClaudeShim();
// tests_powershell7.cpp — POWERSHELL7.md: the search for PowerShell 7 on scratch folders, and its install as a state machine whose
// outside world is replaced (nothing is downloaded, elevated or installed); the signature check on real files of this PC.
void TestPowerShell7();
// tests_commands.cpp — the FABRICATED /handover session: the design's expected transcript shape
// (echo -> Write -> tool_result -> end_turn, real ISO timestamps) driven end-to-end through the
// REAL parser + the _readDelta feed mapping + the DEFAULT disk probe; scenarios: happy path,
// clarification round, no-md expiry, two handovers in one conversation, stale restart replay,
// chunked scanner-style parse equivalence
void TestCommandHandoverE2E();
// tests_commands.cpp — REAL-corpus replay (guarded, [info]-skips without a corpus): every command
// echo in the newest ~120 on-disk transcripts parses to a Command event, leaks ZERO turn events
// (the /model false-Running invariant corpus-wide), carries timestamps; real Write tool_use lines
// yield their file_path in fileWritePaths
void TestCommandEchoRealCorpus();
// tests_invisible.cpp — DELIVERY.md §15: Claude Code 2.1.277+ CANCELS an Enter whose text holds an
// "invisible" character (the review prompt), which stranded every pasted delivery that carried one;
// ClaudeInvisibleChars mirrors claude's own rule so the paste is pre-cleaned, and folds the same
// characters (+ NFC) out of both sides of every prompt compare. Hebrew is covered throughout: the RLM/LRM
// keep rules, NFC-reordered niqqud, and the forwarder's UTF-8 decoding of a Hebrew hook payload.
void TestClaudeInvisibleOracle(); // the mirror vs Claude 2.1.280's OWN outputs (a generated table, field for field) + idempotence + the delivery invariant (a sanitized paste never trips the review cancel)
void TestClaudeInputSanitize(); // the pure tables, SanitizeForClaudeInput (VS16/RLM kept, ZWSP/ESC/tags gone, NFC niqqud), PromptFillBody/BuildPromptFill, NormalizePromptTextForCompare, the compares (draft guard / merge / verify / undo) and CountGraphemeClusters (the undo budget)
void TestInvisibleEchoAndDedupe(); // the registry half: push echo + NFC echo + pull-echo consume a sanitized delivery, the pull twin dedupes a Hebrew push row, the merge classifier sees through invisibles, and DecideEnterRetry presses for claude's cleaned box
void TestForwarderEncoding(); // HOOKS.md "Encoding": the forwarder decodes stdin as UTF-8 (never the console code page), reads bridge.json + the transcript tail as UTF-8, stays pure ASCII, and is written with a UTF-8 BOM
// tests_taskbar.cpp — NOTIFICATIONS.md section 8, the TASKBAR UNREAD BADGE: the overlay renderer and the count behind it.
void TestTaskbarBadge(); // TaskbarBadge.h: Label (99+ cap) / Description (exact count) / IconSizeForDpi (SM_CXSMICON scaling, clamps), the disc coverage (centered, full-bleed, symmetric), ComposePixels (straight-alpha BGRA, white under ink, ink outside the disc dropped), FindInk, the real GDI glyph pass (inked, optically centered, never clipped by the disc) and CreateBadgeIcon drawn with DrawIconEx over a green canvas (transparent corners, opaque disc, white digits)
void TestUnreadCensus(); // Engine.h's process-wide unread census on a LOCAL Engine: the distinct-session union, fan-out to EVERY sink (the source included), silence on an unchanged count, empty-publish withdrawal, unregister, and a throwing sink contained without starving the rest; plus the union as a sorted id list (UnreadSessionUnion / CurrentUnreadSessionIdsIn — the side panel cards' flash-ring set, SIDE_PANEL.md §2g), including a same-count change no sink hears
void TestTaskbarThumbnail(); // TaskbarThumbnail.h, NOTIFICATIONS.md section 9 (the unread FRAME on a window's taskbar / Alt+Tab preview): FitInside never exceeds DWM's box (the probe's 704x381 -> 199x108, a seeded fuzz), EstimatedBox per DPI, FrameThickness / FrameColor (alpha floor), ForceOpaque, the box-filter DownscaleBgra (rounding, identity, growing, exact tiling), DrawFrame (band, alpha blend, clamp, no-ops), LooksBlank, SolidCard, the JobBook worker coalescer, and the GDI half on real DCs (DrawIconCentered, the top-down CreateTopDownDib, CaptureClient's refusals)
// tests_tabtools.cpp — SESSIONS.md 9.14: the AI search's window and tab tools, and its system prompts' structure.
void TestTabTools(); // WindowHandleOf / DescribeWindowsForModel / ResolveWindowArgument (one window = no choice; several + none named = refused with "ask the user" and every window described); the tabs server on fake windows: list (short ids, flags, the window / dir / title filters, the limit), resume (never twice, the window refusal, after by pos and id, validated), fork (the refusal names the source, the default placement, model), the caps (5 opens, 1 deactivate, per request), an unanswered vs a refused open, deactivate (one id, no tab, adopted, dormant, a turn in flight w/o + with cut_off_turn); the engine's answered fan-out on a LOCAL Engine (order, the sink's id, last-active, a silent window, a throwing sink, a double reply, one window, the host); both prompts' headings, plan rule, counts, tool names, no deep, ASCII
// tests_rewind.cpp — HOOKS.md "API-error turns": a session whose turn died on an API error resumes INTO that turn.
void TestApiErrorRewind(); // ApiErrorRewind.{h,cpp}: PlanApiErrorRewind on the incident's shape (half-streamed thinking + text above the synthetic isApiErrorMessage row, its turn_duration, cost-state and last-prompt lines) -> rewind to the tool result; an error before any output; a prompt's first response; a resume that died again (Claude Code's "Continue from where you left off." row stepped over); hook attachments after the error; a meta (skill) target; refusal / DLP / safety blocks, a conversation that went on, a user rewind, an already rewound file, a cleared conversation, a torn line, two responses above the error, a short window (NeedMoreHistory) vs the whole file (UnknownShape) — all left alone; the marker (valid JSON, Claude Code's key order, explicit, no "rewound", the newest lastPrompt incl. Hebrew + emoji, the session id); RewindApiErrorTail on temp files (one line appended at the old end, a second run writes nothing, torn / healthy / refusal files untouched, the 256 KiB -> 16 MiB widening, a missing file), the session-id front doors, and ProcessExitWait for an id nobody runs
// tests_rewind.cpp (second half) — HOOKS.md "Interrupted turns": the restart and fork questions of 2026-10-22.
void TestInterruptedTurns(); // ApiErrorRewind.{h,cpp} + InterruptedTurns.h: PlanInterruptRewind on the live probes' shapes (an Esc during a reply -> the prompt; during the second tool call -> the first call's result; during the first -> the prompt; a stopped fork past its own continuation row; a transient API error stepped over) and every refusal (a shutdown interrupt, a conversation that went on, an older interrupt, idempotent after the line, torn, two replies, a refused response, an earlier interrupt, short window vs whole file, meta / local-command / denied / toolDenialEndsTurn targets = WouldNotContinue); ClassifyResumeContinuation (tool-result tail, a call in flight dropped + named, its orphan thinking, a reply's text above it, finished replies, user vs shutdown interrupts, meta tails vs under an attachment, compaction, rejected results, local commands, a resent prompt, transient vs refused errors, Claude Code's own rewind, a partial last line); IsClaudeEnvTruthy + ResolveClaudeAutoContinue's precedence on scratch settings files (managed > local > project > user > spawn env > process env, a BOM, a JSON boolean) + the session front doors (AssessForkContinuation, the plan + one appended line + idempotence through the session id); DecideForkTurnStop's whole table; the dialogs' words
void TestConnectionLostRestart(); // ConnectionLostRestart.h (HOOKS.md "Connection lost mid-response — the automatic restart"): the cut-off response family (every stream-cut text Claude Code 2.1.310 writes, mid-response and before any output, an older wording, case, a non-ASCII prefix, "mid-response" without the sentence; HTTP errors, usage limits, refusals and unrelated "may be incomplete" messages not matched); the registry gate's every Ignore / Decline / Hold / Go case and their order; the transcript gate on the 2.1.310 shape of session d42f0aea (restart, already restarted, the budget, a take-back already written, another error, a refusal, a torn line, an unknown shape, a meta target, a healthy file, the log words), on session 0c947da9's watchdog shape (a thinking-only half-response) and on a cut before any output; the outcome after a restart (healed on Running / NeedsApproval or a turn ended since the restart out of Error, an Error during the held start still waiting, a turn ended in Error not healed at once, the confirm window); the runner give-back rule and ClearInterruptHold forgetting it; the ledger (per session, the 30-minute window to the millisecond, pruning, a clock that went back, one shared instance)
// tests_restorewake.cpp — PERSISTENCE.md §14: after a restart, the restored tabs that were busy wake by themselves.
void TestHeldTabRefs(); // PERSISTENCE.md §16 (the 2026-10-28 audit): HeldTabRefs.h - ShouldHoldRestoreRef's table (a refused launch and an unreadable shell are held; an unknown session only after a failed fleet load; restored / duplicate / live elsewhere / empty never), MergeHeldTabRefs (old index clamped, the focused shell's index follows, every save, a resolved ref leaves, an all-held window saves every ref), HeldSessionIds
void TestEngineHeldSessions(); // PERSISTENCE.md §16 (the 2026-10-28 audit): the engine's held-session set on a LOCAL engine (tests_persistence.cpp) - NoteWindowHeldSessionsIn replaces a window's list, an empty list clears it, empty ids and an empty window id are ignored, IsSessionHeldByAWindowIn answers across windows, and a closed window's set goes with it (UnregisterLiveWindowIn)
void TestMessagingQueue(); // MESSAGING.md §21.57 (tests_messaging_queue.cpp): queue management from a topic — MessagingQueueTickets.h (the keycaps past ten, the button data under 64 bytes and back, a prompt's messages and parts, the merged text on a NEW line, the waiting place and the prompt above, every reason a message waits in its order, the ticket's text and buttons for every phase, the hash, the X / plus replies, a bot line's words, an edit's reading and its refusals, the /queue list, the tickets' state-file round trip), the left-over rule in the scheduler (D30's pass gone: Paused holds it, the full settle, no question pass, a fresh message overtakes it), MarkRemotePromptsLeftOver, and the new prompt fields' round trip in sessions.json
void TestMessagingNote(); // MESSAGING.md §21.59 (tests_messaging_note.cpp): the session's note in Telegram — MessagingNote.h (the note prompt's window: a reply to the prompt, the next message, a command, a queue gesture, a message sent outside the window, a lone ❌; the expiry and its wait for a voice note sent in time; /note's reading; the composed note; the PC-change verdict; the texts' escaping and title-row marker), MessagingModels.h (the card's note block under the title and its cap, the Session page's 🗒️ Note ▸ beside 📜 All Screen ▸, the Note page and its confirmation, every button's data within 64 bytes), SessionStore's cut report
void TestSideQuestion(); // MESSAGING.md §21.56 (tests_side_question.cpp): /btw, the side question — SideQuestion.h (the thread's cap and file round trip, Claude Code's verbatim note, the in-session fork's one prompt with the earlier exchanges and Claude Code's stand-ins, the headless way's initialize + side_question lines and the reader of its answer / error / progress lines, its --settings value that turns hooks off and never lets the fork continue a turn, the cache-warmth guard, the mod's fork result and when the headless way is tried), SessionLink.h (the UTF-8 codec, the request reader's heads / bodies / queries / tokens / pipelining / refusals, the response writer, LinkHub's tokens, hello, polls, queues, liveness, the conversation it follows, two links on one conversation, forgetting), MessagingBtw.h (every form of /btw and its words, the clear forms, "/clear btw", a held message, the header, the footer, the usage, the clear and cold-cache texts), the link server over real loopback with a scripted mod (404, 409, a hello, NoLink, a command delivered to a HELD poll and its result back to Run), and RunClaudeStreamJson with cmd.exe standing in (lines until done, the child ending by itself, a timeout, a missing executable)
void TestBundledMods(); // BundledMods.{h,cpp} (BUNDLED_MODS.md): the embedded catalog against its own bytes (plugin.json name + version, hooks.json's modules embedded, no CR / test file, the recorded hash == the files' hash, the <version>-<hash8> leaf); the version text reader + comparison; enabledPlugins per scope and merged (higher scope wins per key, names without case, the LAST '@'); CLAUDE_CODE_PLUGIN_DIRS split + from a settings env block; the --plugin-dir arguments' spelling and place (after the base form, before --model / the preset's args / the positional prompt, inside cmd /c, byte-identical when empty); the folders on disk (written whole, an intact folder not rewritten, Claude Code's types left alone, a changed + a deleted file put back, no .tmp- left, a blocked mods folder -> ""); every launch decision on a scratch CLAUDE_CONFIG_DIR / ProgramFiles / CLAUDE_CODE_PLUGIN_DIRS (user, project, local, env-block and cog-env copies stand ours aside; the cog's off list; an unknown / missing / versionless claude); the spawn builders through the provider seam (none -> no flag; an unreadable claude version -> none; the app's provider -> both folders + a [mods] log line)
void TestRestoreWake(); // RestoreWake.h: RestoreWakeWantsSession's truth table (Idle / NeedsApproval / Error with the restart's mid-turn flag wake; an unpinned Waiting, Done and Running never; a pinned Waiting does — the pin hold's normalized Idle; started / closed / external / unflagged never) and END TO END through the restore seams + the registry (persisted Running / NeedsApproval / Error wake, Idle / Waiting / Done do not, the cut-off synth keeps the want, a started tab or a real turn ends it); the foreground gate (no terminal at once, a started non-Claude terminal, a Claude terminal only by a hook newer than the restore or the 15 s hookless settle, the 90 s cap, the once-only latch); the punctuality streak + the wake decision (never before the own foreground or the release; idle UI, else the 30 s cap); the barrier (announced windows hold the rest, all released at once, Leave unblocks, the 5-minute cap releases stragglers too, rounds, unknown keys never wait, idempotent Announce, Join without Announce, counts, the release reason); the pacer (500 ms spacing, 4 per 10 s, the drip's timeline on 250 ms ticks, four windows sharing one pace)
void TestBackgroundWorkJudge(); // BackgroundWorkJudge.h + ConnectionLostRestart.h's 2026-12-21 additions (HOOKS.md "Background work at the error — continue in place"): the live background work read from a transcript (a background Bash call, a Monitor watch, a background agent; ended by a final notice, by Claude Code's resume-time notice, by TaskStop / KillShell; an earlier claude's launch skipped; the full command kept, a cut one marked); the pre-judgment (busy, an agent, an unnamed shell, nothing left); the answer's reading and the verdict over the shells; the prompts' contents and their defused tags; the output tail's cleaning (escapes, carriage-return rewrites, a cut first line); the continuation's context; the cache; the registry gate's method (judging hold, a restart for restartable work, a continuation in place with a live link, a hold without one, the method on every Wait and Go, Restart now, the other holds first); DecideContinueInPlaceFromPlan; the badge, tip and toast words; the scanner's API-error settle under "shell" and "busy" heartbeats on a REAL scanner thread
void TestBackgroundWorkWake(); // BackgroundWorkWake.h (HOOKS.md "Background work a restart stopped — the wake"): Claude Code's resume-time "stopped" notices (one shell, the aggregate and its scan marker, an agent; a kill at exit, a completion, an agent restarted are not), the reading that decides the wake (the user's 12-04 case wakes; no notice yet, an earlier start's notice, a turn after the notice in four shapes, a prompt, the user's Esc, a cut turn, an API error, an unanswered prompt and older work keep it asleep; task-notification wakes, meta continuations and the compact summary start no turn, a previous wake does), the kinds (Monitor, two shells in launch order, an agent, the stopped claude's own output file), the windows and the file reads, the context, the link command and the mod's answers
void TestLowRamPark(); // LowRamPark.h (AGENT_MANAGER.md "The low-RAM park"): the verdict for one tab (a parkable tab; Codex, archived, dormant, adopted, not at rest, pinned, a non-idle heartbeat, a delivery, a queued prompt, on screen each keep it; the quiet time judged last), the quiet time (the latest of idle / visit / prompt; >= the hours; a future stamp; 0 hours = 1; no stamps), the RAM line, the clamps, the queue rule, the facts of a record, the order between two tabs, the settings round trip
void TestVoiceVocabulary(); // VoiceVocabulary.h vs tools\voice-poc\vocab.py's goldens (tests\voice\): per-term squash / case split / aliases / distinctive / hard; the hard words mined from a sample CLAUDE.md (every filter); six vocabularies' terms, weights, sources and respell flags (the glossary, a session's with and without the owner's dictionary, a spoken SEARCH's fleet vocabulary at the default caps / with the dictionary / capped hard), Whisper's prompt at two budgets, the hotwords at two limits, the dictionary pass over 20 transcripts (text + respellings, idempotent); the search's default caps vs the reference's; the owner's dictionary text; properties (an everyday sentence untouched, punctuation kept, the owner's trigger, blanks, a drive root, a search's slot rules and cap); and no word asked the reference never asked
void TestVoiceEchoPages(); // MessagingVoice.h BuildVoiceEchoPages (MESSAGING.md §21.43 / §21.30 "Your words in full"): the 🎤 echo is never cut — a usual note is the one echo it always was (escaped, its line breaks kept, a failed correction under it), a long one goes on over several messages, each within kVoiceEchoPageMaxChars, headed "continued · k of n" and pointing on, the words put together being the transcript
void TestVoiceTextTopic(); // MessagingVoiceText.h (MESSAGING.md §21.66, tests_voice_text.cpp): the 🎤 voice2text topic — its name exactly "voice2text", its 🎤 icon id and color, a merge callback data no other family's prefix takes; JoinVoiceText's ONE new line (no empty line, no glued row, the seam's white space dropped, inner breaks kept); PlanVoiceTextMerge (into the record right above, the first has nothing above, busy / unposted / multi-page / too long refuse, a chain grows one message, a deleted target goes one up); the records' JSON (unposted never written, busy never saved, the newest kept), the live cap (busy kept), the lookups; the look (a transcript's message is its words and nothing else, never cut, up to Telegram's whole 4,096; which transcript of an earlier build is cleaned next; no text of the bot there carries the 🎤), the toasts, the gone refusals; the topic's voice route (TranscribeForText, before the orphan mark, never a new thread) and the main view's answer; the state round trip
void TestVoiceTextService(); // The REAL MessagingService (messaging_test_peer.h: no thread, no network), MESSAGING.md §21.66: a voice note's words are the whole message Telegram gets (silent, quoting the note, ⬆️ Merge from the second on), a merge's edit too; a failed correction's reason, "no words" and a failure are messages of their own; the refusals and the failure without the 🎤 there and with it in a session's topic; an earlier build's transcripts edited to their words alone — once, one at a time, behind every post, never beside a merge — and every answer Telegram may give to that edit
void TestVoiceNoteRoute(); // MessagingVoice.h: a voice note goes where a typed message of its thread goes (a new thread's wizard holds it, a binding topic's bind holds it, the Search topic transcribes it as a search, the main view / an orphan refuse), the refusal texts, why a note cannot be read (in order), which messages are notes, the titles a Search note's vocabulary reads (OrderVoiceSearchTitles)
// tests_background.cpp — OBSERVER.md §21: Claude Code BACKGROUND SESSIONS (a `/fork` or `/bg` moves a tab's conversation into Claude Code's daemon; `claude attach` shows one)
void TestBackgroundSessionRules(); // BackgroundSessions.h: the command-line split, the verbs that run no conversation, which job a tab shows (a park; an attach by job id / session id / unique prefix / name; ambiguity opens nothing), a job's parent from its launch (CLAUDE_CODE_RESUME_SOURCE_ALIVE, a --fork-session resume of a transcript or an id; never itself), the title that follows Claude Code's name until somebody renames it, and the sticky card order (children right below their parent, chains, loops broken, every answer a permutation)
void TestBackgroundPresenceFacts(); // the presence row's kind / jobId / parkedJobId / name / spare from files shaped like the 2026-11-18 incident (an older row reads ordinary), ParseClaudeFacts' CLAUDE_CODE_RESUME_SOURCE_ALIVE + --fork-session (never after `--`, never inside a prompt), and FindLiveBackgroundJobId's "no job" answer
void TestBackgroundAttachSpawn(); // BuildClaudeAttachCommandline (native / batch / bare launcher, a hostile job id reduced to one argument) and the SetBackgroundJobLookup seam: only a RESUME of a conversation a live job holds attaches (a fork, a fresh launch, a restart that is no resume, a cleared lookup never do)
void TestBackgroundRegistry(); // the registry: a detached job's record (Claude Code's name, followed until renamed; a stale token cleared; no adoption fan-out; a tab's later observation ends the mark, keeps the parent), a tab's continuation keeps the tab's title, a spare's placeholder record forgotten and nothing else, the end of a tab-less record (grace; removed without a transcript, archived with one; a token or an injector protects), a token-less SessionStart that fans out to no window, `/branch`'s fork title in either arrival order (never over a chosen title, never for /clear or a daemon job)
void TestNotifyCard(); // NOTIFICATIONS.md §11 (tests_notify_card.cpp): the card notifications' engine half - the style word, the Do-not-disturb / full-screen route, the click payload, the card stack's layout and hover-paused clock, the card's words, the AI summary's model / cut / prompt / cleaning, the status icon picture's timeline, and real GIFs drawn and decoded back (frames, delays, loop, colors) with the folder cache and its prune
void TestAiSessionTitle(); // AI_TITLES.md (tests_ai_title.cpp): AI session titles - who gets a title at its launch, what a prompt does to the mark (wait, renamed, name), the example titles (open tabs first, closed ones up to ten, the folder by launch or inferred folder, the automatic name and duplicates left out, one line each), the prompts, the command line, the answer read and cleaned and kept apart from open tabs, the model default, SessionRegistry::TitleSamples, the mark and the settings round trips, and the titler hook tap on a real registry (no model call)
void TestVoiceCorrection(); // VoiceCorrect.h vs llm_fix.py's goldens: the system prompt verbatim, the glossary line, the user prompt with and without other engines' hearings, the plausibility guard, every quoted argument read back by CommandLineToArgvW (the whole correction command line too), and the output reader (an object, a verbose array, an error result, not JSON)
void TestVoiceProtocol(); // VoiceProtocol.h: the hello / transcribe / quit lines (one line each, escaped paths and prompts), the answer reader (ok, failures with and without a reason, the hello's facts, a non-protocol line skipped, an answer without an id), and the transcript's prompt text (white space folded)
void TestTeams(); // TEAMS_CHANNEL.md (TeamsModels.h, tests_teams.cpp): UTF-8 both ways, Base64url, Graph's ISO times (Python-computed values), a Teams body's plain text; the emoji forms Graph accepts and the keycaps; every legend emoji on every kind of message and the confirm rule; the legend post, the card's subject / body / legend line / hash; silent and alerting post JSON (the owner's @mention, high importance); Telegram HTML -> Teams HTML and the split; the poll's pace (5 / 20 / 60 s after the last trigger), its order of reads and the second read's rule; reactions read, compared and filtered by the journal; a JWT's claims (a Python-built token) and the token router; inbound parsing and the new-post rule; the state file's round trip, refusal and pruning; (M11, part 2) the card's facts hash, the place facts a restart loses, which difference of a card is worth an edit, the slow lane, when a thread's session is closed, a closed card's date, the status emoji's first-5-seconds rule, and FindSentPost (a post whose send got no answer, found on a page of the channel); (M11, part 3) MirrorReadCanBeSkipped (when the live mirror leaves a transcript alone); (M12) the row store - the document cut into a row per thread and a head, which rows a change writes, the list's older name, a closed session's 30 days, a thread's own posts and the reader's fourth test, the card's footer and its reader, whose card a root is, the candidates and when a card becomes a thread, the adopted row and its card's step, where a mirror takes a transcript up at its end; (M13) Claude's questions answered from Teams - which dialog ends with the answers step, the legend line above each question, a question as a reply (its options numbered, a preview as a block), the step, a typed reply read ("2: words", "1,3", a time that is no question's number) and applied, a pick applied (one pick answers, several toggle in tick order), the decision line, the watches' payload and a dialog's key, where an answer was given; the live mirror's held question (taken by a dialog, posted when its time is up or when its answer follows, an old line that waits for nothing) and the answer's note; the approval notice with the screen and a picture post that alerts; the raw Enter's words; and when the question hook is wanted (ClaudeSpawn.h QuestionHookWanted); a new session's three steps and their defaults (section 15.12): the periods, a step's default (set, cut, stopped, pruned, its JSON), a step's data in its watch (every member, the form before the steps), the model and the window steps' choices and texts, a typed model, preset and window name, what a default does for a post, the opening reply, the legend's commands and their answers, a search answer's watch; a reply that waits in the queue (section 15.9): Graph's edit mark, what a look at the waiting reply changes, the queue's three changes, /queue's list, the new emoji and their actions; the conversation hold, the automatic restart, the note and three commands (section 15.12): the hold's notice and which notices are due (one per waiting gate), the start's answers, the restart plan's line, key and legend emoji on the card, the note on the card (its cut, its place in the facts, a first prompt still found under it), and the texts of /note, /retitle and /btw with a side question's confirm payload; the cog's channel list (section 15.4: the two requests, their readers, the list's order, a channel's line, the line under the list), when Take over is offered (section 15.3), and the PC's notification of a lost reader (section 15.10: its title and text, and the state's mark that it was shown)
void TestTeamsService(); // TEAMS_CHANNEL.md section 15 (tests_teams_service.cpp, teams_test_peer.h): the real TeamsService against a stand-in for its channel - the owner's reply queued once (also after a restart), Claude's own reply never a prompt with nothing remembered (the sign rule), a reply's age by Graph's clock with the PC's clock 3 hours off both ways, a thread read by pages (a reply under 70 newer ones, an up-to-date thread in one request, a failed page takes nothing), a reply listed late, only the legend's emoji taken from a card, a new post handled once by its age, a split reply signed on every part; and (M10) one install per channel with two services on one stand-in (the legend and the lease, a silent second install, Take over, a deleted lease, two legends at one moment, a restart and a lost state, a legend that is gone), the channel's kind (refused, allowed, unknown, a call with no answer), a mirror with no lease, teamsInbound actions and none, a lost reader and a lost editor told once; and (M11) the poll: eight thread reads a poll with the others kept for the next, a watched and an alerted thread read first, a thread's second read (and when none is planned), a failed read made again, a watched reply's emoji from the thread's page, the pace's triggers; and (M11, part 2) the status emoji (three calls for a prompt that goes at once, the eyes only after 5 s of waiting), the card's rules (a fact edited once per 10 s, a start that edits no card, a ticking context size, drawing-only edits one card at a time, the state line told once with no editor), a closed session's thread (the start-up hold, one edit, finished and not visited again, opened again, the windows' two holds), and the read before a retry (a reply and a root found after a lost answer, a post that is not there sent again, equal words never mixed up, a failed look, an edit simply sent again, no reader); and (M11, part 3) the tick: a settled card rests while its inputs are the same, a write that changes nothing on it costs no call, an editor that comes is noticed, a queued edit whose card is no longer wanted is taken back; and (M12) the state store on a scratch folder (made, saved as rows, held by another writer, a newer build's members kept, another channel's state and a file that is no store set aside, a newer format left alone), a thread's own posts in its row, a closed session's row leaving after 30 days, a lost store whose threads and Search thread are taken back with no second post and no edit at once, and an adopted thread's mirror starting at the transcript's end; and (M13) Claude's questions answered from Teams, the test playing the ask worker on a real AskRegistry: one question answered by a tap, by typed words and by a typed number, a command that stays a command, a stop that lets go; two questions with the answers step (one alert, three picks of one poll in ONE edit, "2: words", the check mark and the cross, a check mark with nothing answered, no editor, teamsInbound actions and none); two connectors on one registry (who was first is told on both sides, a stop that leaves a shared question open, a silent install, a session with no thread); the transcript's question line and its result against the dialog (nothing posted twice, "answered from Teams", an answer at the PC that releases the waiting hook, a question whose request never comes); the approval notice (with the picture, alone after its wait, dropped, replaced by a dialog, followed by one without a second alert) and the card's raw Enter (the window's own word, what the key met, a second press within 3 s, a press given back, a parked tab); a new session in three steps against a stand-in for the PC's windows (the folder typed, the model and the window by their numbers, the launch request, the post as the session's thread), the periods and the defaults (a period and its emoji read by one poll, the next post asked nothing), the defaults that end and the PC's refusals, a typed model and preset, a window's name, a restart in the middle, one window and none, the legend's commands (an old one not run, each answered once, words switched off), and the Search picks by emoji (an open session, a closed one resumed, a newer answer, /clear, a restart); a reply that waits in the queue (an edit taken once, an edit into a command refused, the double arrow, a deleted reply, /queue, the check before the send with one read, the bolt by /steer's path, words switched off); the conversation hold (a scratch profile: one notice per waiting gate, a stale HELD file removed, the play emoji's GO file, an old emoji, a refused notice's retry, a restart), the automatic restart's plan on the card and its two emoji (a stand-in window), /note and the note on the card (also on the tick's settled-card path), /retitle (a stand-in titler), /btw (stand-ins for the side question: asked, answered under Claude's sign, the thread, '/clear btw', the cost question and its check mark, the refusals); the cog's channel list against the stand-in (no team, two teams in the list's order, a refused team left out, more teams than the list asks for, a refused list, a sign-in with no permission) and the PC's notification of a lost reader (after the grace, once per loss, not with the app's notifications off, also with nothing that posts)
// tests_turns.cpp — the session copy menus' Copy > Transcript > Default / Max / Full / Compact / Minimal.
void TestSummaryConversation(); // SummaryConversation.h (pure): the summary's numbered conversation list — earlier sessions first, one separator per earlier session (titleOf, else the transcript's title), each prompt once (a fork's copy under its parent, keeping its jump index), own pre-/compact parts without one, the toggle OFF = the classic list, short uuid lists, Codex rows; and the engine's box renderer given those rows (RenderSessionSummaryBox's `conversation`, the rich hover card's Messages): a session compacted since its last prompt still lists every prompt 1..N, numbers counting across sessions, one `kSummarySessionSepMark` line per earlier session in row order, the row's sessionId written verbatim, null = the classic box; and the compaction lines (2026-11-20): SummaryCompactionLabel (one label unchanged, one trigger merged as "×N", mixed triggers, no-trigger labels, the first-and-last cap past kSummaryCompactionsListed), SummaryLineIsListHeader (the list sections whose items draw one line each), compaction rows after a part's prompts and before its separator, a copied boundary left out, none with the toggle OFF, and the box's `kSummaryCompactionMark` line that takes no number
void TestSummaryMessageOrder(); // SummaryConversation.h's display order (2026-11-28, the owner's "newest first, keep each number, everywhere"): kSummaryListOrder pinned to NewestFirst, SummaryDisplayIndex's identity / mirror, SummaryMessageNumbering (1,+1 / N,-1), SummaryConversationPromptCount, the side words (earlier below / later above), and the engine's renderers in both orders — a whole conversation with its separator and compaction lines mirrored between the same prompts, the matcher's SummaryDisplayIndex walk meeting every drawn line's own row, the classic userMsgs list (the Sessions page) with only the Messages moving (the Recap above, the Files below), a Codex rollout's prompts, and the default argument keeping the time order (the Agent Manager's Summary tab)
void TestConversationUpstream(); // TranscriptTurns.h section 8 end to end on synthetic transcripts: a fork family three deep, a plan restart, recorded /clear + cross-folder /handover links (self / gone / throwing lookups), never downstream, the analyzer's uuid lockstep, G's whole numbered list (P's /compact one row though G holds a copy), the compaction lines end to end (two compactions in a row before a fork = one "×2" row and line; compactions after the last prompt carried onto its part), and the cache keeping only FINAL answers (no first prompt yet / young head / settled)
void TestTranscriptTurns(); // TranscriptTurns.{h,cpp}: the level ladder (TurnsOptionsForLevel == the reference's LEVELS; no level turns on Agentmaster's editDiffs or lastTurnOnly), the timestamp + JSONL readers, a missing transcript -> nullopt, and all 11 skill fixtures x 5 levels rendered byte-identical to turns\expected (written by the reference script, turns\make_goldens.py) — chains + agents through RenderTranscriptTurnsFile with births.json's pinned creation times
// LoadTranscriptForRender + RenderTranscriptTurnsLoaded / RenderTranscriptDiffLoaded (TRANSCRIPT_PERF.md P5, the transcript overlay's
// one parse per open; not part of the port): ONE load per fixture renders byte for byte what the file renders, for all 11 skill
// fixtures at the five levels, each box tab with no / every / every other box, and the Diff tab; 8 threads rendering one load at
// once reproduce the texts made alone; a missing transcript loads as null; the chain off = the head alone, as the file render
void TestTranscriptTurnsLoaded();
void TestTranscriptTurnsEditDiffs(); // TurnsOptions::editDiffs (MESSAGING.md §21.39, All Screen's "File diffs"; not part of the port): off = every level's own text; on = each file change that went through as a ```diff block under its call (Claude Code's structuredPatch hunks; a created file as added lines from 1; old_string / new_string without hunks, a MultiEdit's edits in order; a NotebookEdit's new source; none for a refused or unanswered call), only ADDED lines below Max, Minimal / Compact listing just those calls (never an empty timeline), Max's Write content block replaced by its diff, and the reference's session fixture = its Default golden + one diff
void TestTranscriptTurnsSelection(); // TurnsSelection + TurnsRenderFacts (CLI.md §5, `agentmaster show --last [N] / --turn K`; not part of the port), pinned by cutting the goldens: all 11 skill fixtures x 5 levels — no selection = the golden byte for byte with every turn counted; --last 1 = lastTurnOnly's text; --last N for every N up to past the whole conversation = the golden's last N entries (their "_Before this turn" notes in, session headings and the chain block out, the first-turn notes only with the first entry); --turn K for every K = that entry alone, K past the end = no turn and the full count; an explicit selection wins over lastTurnOnly; a three-session chain's --last 2 = Turns 4-5; the after-last-turn notes follow the last turn (a synthetic /cost); a missing transcript and an empty one leave the facts zeroed
// TurnsSelection::currentSessionOnly + TurnsRenderFacts::chainSessions / chained (TRANSCRIPT_OVERLAY.md §3p, the transcript overlay's
// chain button unchecked; not part of the port), pinned by cutting the goldens: all 11 skill fixtures x 5 levels - a chained golden
// alone = its text from its LAST session heading on (the heading kept, the numbers kept), a lone session whose plan parent is gone =
// its golden without the chain block, any other = the golden itself; the loaded render equals the file render, facts included; the
// default selection through the new parameters is the golden with the chain in its facts; the Diff document alone = its unselected
// render from the last heading on, from a load and from its file; with a count / a turn number the two pick together and the heading
// goes; a synthetic fork made MID-TURN keeps the parent's turn it went on with (Turn 2 under the fork's heading, Turn 1 out), in the
// turns view and the Diff document; a transcript that continues nothing alone = its whole render (one link, no chain)
void TestTranscriptTurnsCurrentSession();
void TestCliShowTurns(); // CliShowTurns.h (CLI.md §5): ParsePositiveCount / ParseWaitSeconds (all-digit tokens only, so `--last kvnode` keeps the ref; the limits), DecideWait for every state with and without --turn (NeedsApproval -> needs-you, Archived -> no-claude unless the turn is still missing, Running only when a later turn exists, an unknown state never ends a wait), ExitCodeFor 0/3/4/5 (an unknown outcome is never 0), OutcomeName, SectionTitle
void TestTranscriptTurnsLastTurn(); // TurnsOptions::lastTurnOnly (MESSAGING.md §21.39, All Screen's "Last Turn"; not part of the port): all 11 skill fixtures x 5 levels against their golden's TAIL from the last turn on (its "_Before this turn" note in, its session heading out), byte for byte, after the head paragraphs it keeps (the path legend; the notes before the first turn of a one-turn conversation), each also in the golden; a three-session chain's newest turn = Turn 5 with no session heading or chain block; the synthetic two-turn transcript = turn 2 alone, File Diffs adding none of turn 1's diffs; no turn -> no turn
// TurnsOptions::userInputs / peerInputs / finalReplies (TRANSCRIPT_OVERLAY.md §3j, the overlay's User Only and Assistant Only; not part
// of the port): no level or preset switches a side off; all 11 skill fixtures x 5 levels in both one-sided renders = the golden's lines
// in order with some left out (User Only: every "❯ User" kept, no "✉" sender, no "● Claude" at Minimal; Assistant Only: no message,
// no mid-turn note, every heading and "● Claude" kept); a team lead's teammate-started turns skipped with their numbers kept; a box from
// the other side (answers, call reasons) under a reply-less "● Claude"; a chain's session headings kept (tests_turns.cpp)
void TestTranscriptTurnsSides();
// TranscriptViews.h (TRANSCRIPT_OVERLAY.md §3j, the overlay's box tabs Custom / User Only / Assistant Only): the views' settings names
// and labels (round trip, case, unknown -> -1, a level keeps its own), one box per ladder feature named after it in the group of the
// level that first shows it, the gates (call details need "ops", reasons give way to it), the options (Custom none = Minimal, every
// box = Max, a level's boxes = that level; the sides; a level ignores ticks; unknown names tick nothing), the ticks a click leaves, the
// tips (no em dash), and end to end Custom with each level's boxes rendering exactly that level's golden for all 55 (tests_turns.cpp)
void TestTranscriptViews();
// TranscriptDiff.h + RenderTranscriptDiff (TRANSCRIPT_OVERLAY.md §3l, the overlay's Diff tab; not part of the port): unified diff text
// read and written (paths, numbers, an omitted count, CRLF, the unnumbered form, look-alike headers), each hunk row's numbers, the NET
// change of a turn's edits to one file (one edit, two apart, an edit of an added line, added-then-removed = none, a created file, a
// misfit voids, no numbers voids, a known original's full context, an edit's later hunk, both empty-old-side numberings), the Bash
// reasons once each with their count, where a hunk sits in the file now, the cards' expand arithmetic and labels, a line's numbers cell, a drawn line, the
// fence info, a row's count, the five squares, an outline title; the document of a synthetic session (rows, a net diff, a new file, a
// file changed back, misfit edits one by one, a tilde fence, the headings' counts) and of the editDiffs one (tests_turns.cpp)
void TestTranscriptDiff();
// CodeHighlight.h + CodeHighlightThemes.h + CodeHighlightBundle.h (TRANSCRIPT_OVERLAY.md §3o, the overlay's code highlighting; the
// pure half - the QuickJS-ng thread is not linked here): the scopes and their bases, a span's class -> its scope (compounds, a
// meta's keyword / string, transparent wrappers), highlight.js's HTML -> text + runs (nesting, merging, escapes, UTF-8 to UTF-16,
// every malformed input refused), runs cut per line, a Diff hunk's sides, the language for a file and for a fence, the guess
// bounds, a style's CSS-like resolution, the generated themes (8, Rider Dark first and the default, opaque, core scopes colored)
// and the generated script's size and SHA-256 (tests_code_highlight.cpp)
void TestCodeHighlight();
// SessionFolderMove.{h,cpp} (FOLDER_GATE.md, THE MISSING-FOLDER GATE's engine half): Claude Code 2.1.322's project folder name
// (its own vectors: dashes per UTF-16 unit, the 200-unit cut and its base-36 hash), the working-folder probe (present, missing,
// a file, empty), the nearest existing folder, the folder comparison and re-rooting, the memory folder's key, the streaming
// SHA-256's standard vector, the plan and its refusals, the move byte for byte with its backup and README, and a failure
// injected at every step before the point of no return rolled back to exactly the files there were (tests_folder_move.cpp)
void TestSessionFolderMove();
void TestTranscriptLevelGuide(); // TranscriptLevelGuide.h (the transcript overlay's (i) panel and each level tab's cheat-sheet tooltip): every row's option is on in TurnsOptionsForLevel from exactly its first level up; rows ordered least detailed first; each of the 11 ladder features has a row; each level adds a row; no em dash in any text; the tips' shape (key, "Everything in X, plus:" / "Shows:", "Leaves out:" with "(from <level>)", Max leaves nothing out), every row placed once per tip, an out-of-range level reads as Default
// TranscriptVirtualList.h (TRANSCRIPT_PERF.md "The design of the picks", P1: the transcript overlay's VIRTUALIZED views): item
// heights in a Fenwick tree (offsets both ways, a zero-height hidden item stepped over, an estimate never over a measurement
// unless forced) against naive sums over seeded lists; the span, the clamp; every plan of equal-height items equal to the
// side panel's PlanRealizedRows; uneven items (a tall card); jumps, spacers, the anchor shift (a sweep keeps the anchor in
// place exactly); growth one item at a time, nearest the viewport first, ending at the plan; the estimates (tests_turns.cpp)
void TestTranscriptVirtualList();
// tests_markdown.cpp — the transcript overlay ("Show Transcript") renders a level's Markdown through MarkdownBlocks.
void TestMarkdownBlocks(); // MarkdownBlocks.{h,cpp} (cmark): block kinds + order, the container chain + ids (one quote's paragraphs share it, two quotes don't, a list inside a quote nests outermost-first), list markers (first block only, numbers kept, one marker width per list), MdGapAbove (heading / label / tight / loose / code), MdIsLabelParagraph (incl. the folded Full/Max stats line), raw HTML kept as text, soft breaks kept as line breaks, images never fetched, the block / character caps, a real transcript_turns golden end to end, and the overlay's TOOL AREAS (MdFindToolAreas: which lists are areas — only a top-level list right under a bold "●" speaker header — their item counts, the "(no tool calls)" empty area, MdToolAreaFoldable, the MdToolAreaSummary text) over an inline fixture and five goldens, and the SESSION CHAIN LINKS (MdFindSessionChain: the list under the bold "Session chain" intro + each session's first top-level "Session N of M" heading; MdFindSessionRefs: the "session N" mentions — not inside a word / a code span / a quoted title, 1..4096; the overlay's rule: link only where the session has a heading) over an inline fixture, the edge cases and four chain goldens, and the GFM PIPE TABLES (MdParseOptions::tables: off = a paragraph; on = a Table block with its alignments and inline-parsed cells, a quoted table, an escaped pipe inside a code span, padded / cut rows, the lines above the header, a list item's table, the not-tables, the cap, the user's own comparison table), and a fence's info after its first word (infoRest: the Diff tab's file and what the block is, a tilde fence's backtick). A skip (not a failure) when the build has no vcpkg cmark
// TranscriptItems.h (TRANSCRIPT_PERF.md "The design of the picks", P1, milestone 2: the transcript overlay's ITEMS - what a
// virtualized view builds and releases): the model held item by item (kind, block, speaker bar, fold, first-in-fold, turn,
// session, chain row, gap, indent, shape) to a restatement of the old sequential build's walk over an inline fixture, a Diff
// tab fixture and all 55 turns goldens; the folds' ranges and the turn / session / card lookups; the shared block helpers
// (label glyph, turn number, Bash row, card block, heading size, marker width); the estimates (a code block exactly, a
// paragraph by width and wrap, a heading by level, a card open and closed). A skip without the vcpkg cmark (tests_markdown.cpp)
void TestTranscriptItems();
void BenchPromptAnchor();
void BenchPromptAnchorRealSession();
