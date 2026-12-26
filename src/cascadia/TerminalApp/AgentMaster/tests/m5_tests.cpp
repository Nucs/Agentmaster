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
// ★ m5_tests.cpp              - the RUNNER: wmain (calls every entry point, in order) + the g_checks/g_failures defs
//   m5_tests.h                - shared header: the CHECK macro, the extern counters, the fixtures (MakeSession/Msg/UPS/NowMsTest), and all test entry-point declarations
//   tests_state.cpp           - state machine / ordered-state / wire / registry / fanout / fork-echo / typed-capture / ObserveClaude / supersede
//   tests_spawn_sched.cpp     - spawn builders / profile bootstrap / bridge round-trip / scheduler / enter-retry / build-prompt / scheduler integration / updater version+prefs
//   tests_persistence.cpp     - persistence / manager layout / window record / app settings / tab naming + color / engine window lifecycle
//   tests_transcript.cpp      - transcript scan + reconcilers / ProcessInspect tree+parse / transcript resolve / Codex / store / lineage / search / live / bring-to-front
//   tests_summary_anchor.cpp  - summary table-trim + user-msg noise / PromptAnchor (+ edge/corpus/benches) / pending-input
// ======================================================================================
//
// Agentmaster - M5 standalone test harness: the RUNNER.
//
// Not part of the msbuild. Compiles the engine TUs unity-style WITHOUT the TerminalApp
// PCH (AGENTMASTER_STANDALONE_TEST) so the pure logic + the real named-pipe transport can
// be verified from the command line (see run-m5-tests.bat). The tests themselves live in
// the themed tests_*.cpp TUs; the shared CHECK macro / counters / fixtures / entry-point
// declarations are in m5_tests.h. This file owns only the shared counters + wmain.

#include "m5_tests.h"

int g_failures = 0;
int g_checks = 0;

int wmain(int argc, wchar_t** argv)
{
    // The shell tests start this exe in claude's place, with claude's arguments: it reports them and does nothing else.
    if (const int echoed = RunEchoArgsChild(argc, argv); echoed >= 0)
    {
        return echoed;
    }

    // Agentmaster (state isolation): unless the caller already pointed AGENTMASTER_PROFILE
    // somewhere (run-m5-tests.bat exports a WIPED %TEMP% scratch profile), default to that same
    // scratch dir — BEFORE the first AgentmasterStateDir() call anywhere, since the profile
    // resolution caches process-wide. Without this a direct m5_tests.exe run would append its
    // engine traces ([fork-echo]/[send]/[recon-*]) to the LIVE release install's ~/.agentmaster
    // logs and park test window records beside real ones (a crash mid-test would then leave a
    // phantom "Reopen Windows (N)" entry in the production app).
    {
        wchar_t cur[8];
        if (::GetEnvironmentVariableW(L"AGENTMASTER_PROFILE", cur, 8) == 0)
        {
            wchar_t tmp[MAX_PATH]{};
            ::GetTempPathW(MAX_PATH, tmp);
            const std::wstring scratch = std::wstring{ tmp } + L"agentmaster-m5-tests";
            ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", scratch.c_str());
        }
    }

    // SESSIONS_STORE.md §5: the fleet store's kill tests run THIS exe as a child ("--fleet-child <mode> ..."), which a test
    // kills mid-commit or mid-migration. The child does its one job and never runs the suite. It comes AFTER the isolation
    // above: started by a test it inherits the parent's AGENTMASTER_PROFILE (its logs go where the parent's go), and started
    // by hand with none it gets the scratch profile too — never the live one, whose hooks.log its [fleet] lines would join.
    if (argc >= 2 && std::wstring_view{ argv[1] } == L"--fleet-child")
    {
        return RunFleetTestChild(argc, argv);
    }

    std::wprintf(L"=== Agentmaster engine tests ===\n");
    TestPendingInput();
    TestPendingPaste();
    TestDraftCarry(); // PENDING_INPUT.md §11 / §2c — the fork carry + paste journal
    TestQueuedDraftText(); // DELIVERY.md §22 — a draft queued with its pastes' text; the message a prompt comes back as (tests_summary_anchor.cpp)
    TestPromptAnchor();
    TestPromptAnchorEdgeCases();
    TestPromptAnchorCollisions();
    TestPromptAnchorFloorIndex();
    TestPromptAnchorRealCorpus();
    TestSummaryUserMsgNoise();
    TestSummaryTableTrim();
    TestStateMachine();
    TestRestoredSessionState();
    TestCloseAnswersWaiting(); // AGENT_MANAGER.md "Closing sessions": a user's Close lands a Waiting-for-you session in Idle (tests_state.cpp)
    TestOrderedStateMachine();
    TestWire();
    TestRegistry();
    TestNeedsApprovalEdge(); // MOST RECENT: entering / leaving NeedsApproval refreshes the key (tests_state.cpp)
    TestRegistryFanout();
    TestRegistrySnapshotLive();
    TestRegistrySharedLive(); // PRESSURE_POINTS.md §6 — the shared lean records the scanner and the Telegram tick read (tests_state.cpp)
    TestRegistryLeanReads(); // UI_THREAD.md §10a #4 — the lean registry reads (tests_state.cpp)
    TestForkSourceIdEcho();
    TestSummaryChainLinks(); // the summary's conversation chain: the /clear pairing (tests_state.cpp)
    TestRetiredHostToken(); // Deactivate/Restart: the closing claude of a replaced connection cannot re-stamp the record (tests_state.cpp)
    TestConversationHosts(); // OBSERVER.md §20: one host tab per conversation that runs in two or more tabs (tests_state.cpp)
    TestDuplicateConversationHosts(); // OBSERVER.md §20: the registry ignores a duplicate tab's hooks and observations (tests_state.cpp)
    TestRefreshPacing(); // UI_THREAD.md §12: the Agent Manager page's adaptive rebuild gap (tests_state.cpp)
    TestTypedCapture();
    TestQueueHistoryTrim();
    TestTakeLastPendingPrompt();
    TestObserveClaude();
    TestSupersedeStaleTabSiblings();
    TestSpawnBuilders();
    TestProfileBootstrap();
    TestInstanceGuard(); // PROFILES.md §2e: one live instance per profile - what a launch that lost its profile does on its way out (tests_spawn_sched.cpp)
    TestConversationHold(); // OBSERVER.md §22: never a second claude on one conversation - the gate, the presence reading, Telegram's notice (tests_spawn_sched.cpp)
    TestWorkspaceTrust();
    TestTranscriptLookupLongPath(); // PERSISTENCE.md §16: a transcript past MAX_PATH is found, so its tab resumes (tests_spawn_sched.cpp)
    TestScheduler();
    TestEnterRetry();
    TestDeliveryGate();
    TestLostSendReconciler();
    TestVerifiedPlacement();
    TestBuildPromptSubmission();
    TestClaudeInvisibleOracle(); // DELIVERY.md §15 (tests_invisible.cpp)
    TestClaudeInputSanitize();
    TestInvisibleEchoAndDedupe();
    TestForwarderEncoding();
    TestHookInvocation(); // exec-form hooks + per-event timeouts + the Stop fast path (tests_spawn_sched.cpp)
    TestSchedulerIntegration();
    TestStateSettle(); // DELIVERY.md §16 — the STATE SETTLE hold (tests_spawn_sched.cpp)
    TestInterruptHold();
    TestRunnerPauses(); // DELIVERY.md §22 — why a runner is Paused, and what ends it (tests_spawn_sched.cpp)
    TestPromptBehindMessage(); // DELIVERY.md §22 — a delivered prompt behind a rewritten or late message (tests_spawn_sched.cpp)
    TestUpdaterVersionLogic();
    TestUpdateReleaseNotes(); // UPDATER.md "The prompt window" — the update prompt's release notes and its window's layout (tests_update_notes.cpp)
    TestCmdPathLimit();
    TestStartupGuard(); // the startup-deadlock fix (StartupGuard.h, tests_spawn_sched.cpp)
    TestPortableInstall();
    TestInstallKeepsPackageDataAndMap(); // PROFILES.md 2d: package removal keeps its files; the profile map fails closed (tests_spawn_sched.cpp)
    TestCliDispatch(); // CLI.md §2a — `agentmaster <verb>` answered by the CLI whichever exe the name finds (tests_spawn_sched.cpp)
    TestCliRules(); // CLI.md §5-§7 — what its flags and references mean, which state it shows, --json in ASCII (tests_spawn_sched.cpp)
    TestDialogEcho(); // CLI.md §2b — every dialog we open is written to the caller's console (tests_spawn_sched.cpp)
    TestDialogEchoCoverage(); // CLI.md §2b — no direct dialog call left in src\cascadia (tests_spawn_sched.cpp)
    TestReopenWindowsAtStart(); // PERSISTENCE.md §18 — the reopen question's Remember my choice + the Behavior setting, without a dialog (tests_reopen.cpp)
    TestTranscriptScan();
    TestCurrentModel();
    TestBlockedAndInterruptedStates();
    TestPersistence();
    TestManagerLayout();
    TestWindowRecord();
    TestAppSettings();
    TestSummaryHistoryPersistence(); // the summary's conversation chain: the persisted link + toggle (tests_persistence.cpp)
    TestTabNamingAndColor();
    TestTabColorModes();
    TestEngineWindowLifecycle();
    TestUiStallEscalation();
    TestUiLatencyTally(); // UI_THREAD.md §19: the [ui-latency] lines of the latency monitor (tests_persistence.cpp)
    TestUnreadableStateFiles(); // PERSISTENCE.md "Unreadable state files": a state file that cannot be read is never replaced without its bytes kept (tests_persistence.cpp)
    TestStateFileOverrides(); // PERSISTENCE.md §16: a failed read marks its file; the tag files' update read; the store's guarded delete (tests_persistence.cpp)
    TestStateCompat(); // PERSISTENCE.md §17: state files across versions - nothing a newer or an older build wrote is lost (tests_persistence.cpp)
    TestFleetDbRows(); // SESSIONS_STORE.md: the fleet store's database - round trip, the diff, order numbers, residue, lock, format guard, damage (tests_fleetdb.cpp)
    TestFleetStoreStartup(); // SESSIONS_STORE.md §4.8-4.9: the startup open - fresh, the migration and its verification, interrupted steps, older builds, unusable files (tests_fleetdb.cpp)
    TestFleetWriter(); // SESSIONS_STORE.md §4.3-4.4: the writer - every mutator marks, the commits, the bulk scope, the critical commits (tests_fleetdb.cpp)
    TestFleetKills(); // SESSIONS_STORE.md §5: REAL kills of child processes mid-commit and mid-migration (tests_fleetdb.cpp)
    TestProcessInspectTree();
    TestOrphanConsoleReaper();
    TestProcessInspectParse();
    TestTranscriptResolve();
    TestCodexObserve();
    TestTranscriptStore();
    TestSessionTags();
    TestSessionNotes(); // SESSION_NOTES.md §2: the note keys, their normalizer and the notes epoch (tests_transcript.cpp)
    TestSessionStoreScanCache(); // tags perf: the session store's scan cache, by counting file opens (tests_transcript.cpp)
    TestExtractPathsFromText();
    TestInferWorkingDirectory();
    TestSessionFolderFilter(); // SESSIONS.md section 10 - the Sessions page's folder filter, pure + a scratch git tree (tests_transcript.cpp)
    TestConversationLineage();
    TestScannerCatchUp(); // the 2026-09-25 catch-up stall end to end (tests_transcript.cpp)
    TestTurnStartRaceGuard(); // the 2026-10-01 turn-start race: the prompt-supersession guard, pure + end to end (tests_transcript.cpp)
    TestQuestionTools(); // HOOKS.md "Question tools": listed tools that wait for the user read Needs approval under a busy heartbeat, pure + end to end (tests_transcript.cpp)
    TestScannerDormantHold(); // a parked/restored (dormant) session is never promoted to Running, end to end (tests_transcript.cpp)
    TestCutOffTurn(); // a turn that a shutdown cut off reads Error and comes back to Running when it resumes - the 2026-10-09 incident, pure + end to end (tests_transcript.cpp)
    TestTranscriptWatcher(); // the scanner's ReadDirectoryChangesW change feed (tests_transcript.cpp)
    TestTranscriptIndexAudit(); // PRESSURE_POINTS.md §6 — the watcher's audit, the process-wide index, ClaudeSpawn's lookup seam (tests_transcript.cpp)
    TestCompactionLifecycle();
    TestConversationFollowup();
    TestTranscriptTurns(); // the Copy > Transcript levels vs the transcript_turns.py goldens (tests_turns.cpp)
    TestTranscriptTurnsLoaded(); // TRANSCRIPT_PERF.md P5 - one load, many renders, equal to the file renders, threads included (tests_turns.cpp)
    TestTranscriptTurnsEditDiffs(); // All Screen's "File diffs": every file change as a diff, at every level (tests_turns.cpp)
    TestTranscriptTurnsLastTurn(); // All Screen's "Last Turn": the newest turn only, against every golden's tail (tests_turns.cpp)
    TestTranscriptTurnsSelection(); // `agentmaster show --last [N] / --turn K`: every golden cut to the asked turns, the turn count (tests_turns.cpp)
    TestTranscriptTurnsCurrentSession(); // the overlay's chain button unchecked: the current session alone, numbers kept, against every golden (tests_turns.cpp)
    TestCliShowTurns(); // CliShowTurns.h: show's counts, --wait's verdicts and exit codes (tests_turns.cpp)
    TestTranscriptLevelGuide(); // the overlay's (i) panel + tab cheat sheets, row by row against the level ladder (tests_turns.cpp)
    TestTranscriptTurnsSides(); // the overlay's User Only / Assistant Only: one side of each turn, against every golden (tests_turns.cpp)
    TestTranscriptViews(); // the overlay's box tabs: names, the twelve boxes, options, ticks, tips, Custom == each level's golden (tests_turns.cpp)
    TestTranscriptDiff(); // the overlay's Diff tab: unified diffs, the net change per turn, the cards' arithmetic, the document (tests_turns.cpp)
    TestCodeHighlight(); // the overlay's code highlighting, its pure half: highlight.js HTML -> runs, languages, themes, the bundle (tests_code_highlight.cpp)
    TestTranscriptVirtualList(); // TRANSCRIPT_PERF.md P1 - the overlay's virtualized views: item heights, plans, the anchor, growth nearest first (tests_turns.cpp)
    TestSummaryConversation(); // the summary's numbered conversation list, pure (tests_turns.cpp)
    TestSummaryMessageOrder(); // every summary list drawn newest first, each message keeping its number (tests_turns.cpp)
    TestConversationUpstream(); // the summary's whole conversation: the chain walk end to end (tests_turns.cpp)
    TestMarkdownBlocks(); // the transcript overlay's Markdown flattener — a skip without the vcpkg cmark (tests_markdown.cpp)
    TestTranscriptItems(); // TRANSCRIPT_PERF.md P1 - the overlay's items: the old build's walk made once, the shapes, the estimates; a skip without cmark (tests_markdown.cpp)
    TestAnalyzeFootprint();
    TestCommandWatch();
    TestCommandHandoverE2E();
    TestCommandEchoRealCorpus();
    TestSessionSearch();
    TestProcessInspectLive();
    TestTeammateLiveCorpus();
    TestBringToFrontHeuristics();
    TestBridgeRoundTrip();
    TestNestedClaudes();
    TestPowerShellQuotes();
    TestClaudeShim();
    TestPowerShell7();
    TestTabDragMath();
    TestTabStripReveal();
    TestKeyedListDiff(); // SIDE_PANEL.md §2c — the side panel card list's order planner (tests_sidepanel.cpp)
    TestSessionTimingText(); // the cards' and rows' "created 4d1h, active 2m4s ago" timing line (tests_sidepanel.cpp)
    TestPointerCardPlacement(); // SIDE_PANEL.md §2e — where the "+" launcher card opens (tests_sidepanel.cpp)
    TestSubmenuCardPlacement(); // SIDE_PANEL.md §2l — where the funnel panel's By Folder hover submenu opens (tests_sidepanel.cpp)
    TestVirtualListWindow(); // SIDE_PANEL.md §2f — which rows of the virtualized card list get cards (tests_sidepanel.cpp)
    TestStatusIconMotion(); // SIDE_PANEL.md §2g — when the status icon's 3 dots, spark crown and flash ring may MOVE (tests_sidepanel.cpp)
    TestSidePanelAiList(); // SIDE_PANEL.md §2h — the AI view's list changes only when a request ends, or at a reset (tests_sidepanel.cpp)
    TestSidePanelAiCopy(); // SIDE_PANEL.md §2h — ⊘'s refill of an empty box and the copy button's Markdown of the whole conversation (tests_sidepanel.cpp)
    TestAiToggleSignal(); // SIDE_PANEL.md §2h — the AI toggles' signals: what a request's end leaves waiting, and one toggle's signal for every input (tests_sidepanel.cpp)
    TestSidePanelPins(); // SIDE_PANEL.md §2j — Pin to Top: pinned cards first, newest on top, the stamp, the carry, sessions.json (tests_sidepanel.cpp)
    TestSidePanelFilters(); // SIDE_PANEL.md §2l — the funnel's filters: facets, matcher, edits, chips, the record's JSON, By Folder's pick history (tests_sidepanel.cpp)
    TestSidePanelHistory(); // SIDE_PANEL.md §2r — the Sess toggle's history: scopes, text rule, closed facts, order, ranges, divider geometry, words, the three views of §2w (tests_sidepanel.cpp)
    TestSidePanelStats(); // SIDE_PANEL.md §2s — the stats row: places, the faceted counts on the matcher, which circles show and how, the closed circle, the count, every circle's texts (tests_sidepanel.cpp)
    TestSidePanelQueue(); // SIDE_PANEL.md §2l "By Queue" — the funnel's queue filters: numbers, statuses, the glance and the registry's copies, on hold or on its way against DecideAdvance, the card's mark and tooltip, edits, counts, chips, record, menus (tests_sidepanel.cpp)
    TestSidePanelHeader(); // SIDE_PANEL.md §2w — the header line: the hidden buttons' words, every button's place in both docks, the narrowest width, the strip's keys, the Search button (tests_sidepanel.cpp)
    TestSidePanelTabCard(); // SIDE_PANEL.md §2x — the card of the tab on screen: when it shows whole, where a tab change takes the list, where its stand-in is, when a glide is over, random lists against the planner (tests_sidepanel.cpp)
    TestSidePanelStripReveal(); // SIDE_PANEL.md §2m, §2q — the collapsed card's auto-hide: near = 25 DIPs from the card, and the card's next state for every pointer event (tests_sidepanel.cpp)
    TestSidePanelLeatherCard(); // SIDE_PANEL.md §2q — the collapsed card's leather: the size and place, the two leathers, the tones, the thread, the grain pinned to the mocks (tests_sidepanel.cpp)
    TestSidePanelCardReach(); // SIDE_PANEL.md §2t — the collapsed card's reach: the whole edge for 5 days of use without opening, then only 15 DIPs around the card; the day count per window (tests_sidepanel.cpp)
    TestSessionTitleEdit(); // SIDE_PANEL.md §2o — the rename card's commit rule: the trim, the box's CR breaks, the line-break-blind comparison, blank / untouched writes nothing (tests_sidepanel.cpp)
    TestLauncherRules(); // TAB_STRIP.md "The + button: the launcher" + SIDE_PANEL.md §2e — the launcher's kind token, shell choices, rows, folder and labels (tests_sidepanel.cpp)
    TestTabRowAutoHide(); // TAB_STRIP.md "Auto-hiding the tab row" — when the auto-hiding title bar row shows: the bands, the no-reveal ends (never from above the open side panel), the rest, the hide delay, drags, the hold, peeks, keyboard, popups, a finger, the exhaustive sweep (tests_tabrow.cpp)
    TestTabTrail(); // TAB_TRAIL.md — Back / Forward's history across windows: visits, pass-through, close successor, step targets, the tab beside, re-keys, restored shells, lists, tab-trail.json (tests_tabtrail.cpp)
    TestAgentHarnessCore(); // SDK_HARNESS.md — the agent harness's model-free half: record, digest, settings, environment, readers (tests_harness.cpp)
    TestSessionSearchTools(); // SESSIONS.md section 9 — the AI search's tools: arguments, one search, result text, handlers, the stepwise gather (tests_harness.cpp)
    TestSessionSearchLog(); // SESSIONS.md section 9.17 — the AI search's conversation log (debug mode): lines, pairing, files, prune (tests_harness.cpp)
    TestSessionDb(); // SESSIONS_DB.md — the session database's shared parts (tests_sessiondb.cpp)
    TestMessaging(); // MESSAGING.md — the fleet in Telegram, the pure core (tests_messaging.cpp)
    TestMessagingCloseAnswersWaiting(); // MESSAGING.md §21.45: a tab closed while Waiting for you, through the bot's own path (tests_messaging.cpp)
    TestMessagingStateFileLoad(); // PERSISTENCE.md §16: state.json loaded the guarded way - never saved over with an empty topic map (tests_messaging.cpp)
    TestMessagingSearch(); // MESSAGING.md §5.4 / §21.7 — the Search topic's verbs, pick buttons and pick states (tests_messaging_search.cpp)
    TestMessagingDirectory(); // MESSAGING.md §21.16 — the pinned directory (tests_messaging_directory.cpp)
    TestMessagingNewThread(); // MESSAGING.md §21.17 — title links, the You lines' title row, the new-thread picker (tests_messaging_newthread.cpp)
    TestMessagingTitleRows(); // MESSAGING.md §21.54 — every message in a topic names its session: the row, its place, the ⤴ lift (tests_messaging_titlerows.cpp)
    TestConversationHoldTelegram(); // MESSAGING.md §21.60 — the conversation hold's notice, button and toasts (tests_messaging_card.cpp)
    TestAutoRestartTelegram(); // MESSAGING.md §21.62 — the automatic restart's plan on the card: its line, 🔁 Restart now / ✋ Stop, the words and toasts (tests_messaging_card.cpp)
    TestMessagingCard(); // MESSAGING.md §21.24 — the card's two pages of buttons, the styled screen snapshot, the Screen Image PNG (tests_messaging_card.cpp)
    TestMessagingCardEdits(); // MESSAGING.md §21.67 — which edits are worth a call: the rules, the card's facts, the real service from a change to Telegram's answer (tests_messaging_cardedits.cpp)
    TestConversationImage(); // MESSAGING.md §21.39 — All Screen: the part planner, the tall renderer, the layout, end to end (tests_conversation_image.cpp)
    TestMessagingTaps(); // MESSAGING.md §21.28 — a tapped button's answer held while its work runs: holds, scopes, the texts (tests_messaging_taps.cpp)
    TestMessagingFiles(); // MESSAGING.md §21.32.4 — the Telegram file links: the key, the paths, the rewrite, the linked set, the server end to end (tests_messaging_files.cpp)
    TestMessagingSteer(); // MESSAGING.md §21.33 — /steer, the words sent NOW: the command, the decision, the texts, the prompt, the watch (tests_messaging_steer.cpp)
    TestMessagingEnter(); // MESSAGING.md §21.47 — /enter, ONE Enter on the prompt in the box: the command, the words, the decisions, the menu's option, the read-back, the texts (tests_messaging_enter.cpp)
    TestMessagingOutbox(); // MESSAGING.md §21.50 — the durable outbox: the journal's lines and fold, the answer table, classes, back-off, breaker, lanes, probes, the files (tests_messaging_outbox.cpp)
    TestTuiMenus(); // MESSAGING.md §21.34 — /add-dir's dialog answered from Telegram: the screen, the press, the result, the card, the delivery fixes (tests_tuimenus.cpp)
    TestClaudeStatus(); // MESSAGING.md §21.40 — /status shows what Claude Code's own /status shows: the readers, the transcript fold, the report's layout, the file read, the child runner (tests_claude_status.cpp)
    TestAskQuestion(); // MESSAGING.md §21.30 — Claude's AskUserQuestion answered from Telegram: the answers, the card, the ask pipe (tests_ask.cpp)
    TestLaunchPresets(); // HARNESSES.md — PRESETS: templates, tiers, the launchArgs snapshot, the compile, refusals, menus (tests_presets.cpp)
    TestTabCloseSuccessor();
    TestTaskbarBadge(); // NOTIFICATIONS.md section 8 — the taskbar unread badge's renderer (tests_taskbar.cpp)
    TestUnreadCensus(); // ...and the process-wide unread count behind it
    TestTaskbarThumbnail(); // NOTIFICATIONS.md section 9 — the unread frame on a window's taskbar / Alt+Tab preview (tests_taskbar.cpp)
    TestTabTools(); // SESSIONS.md 9.14 — the AI search's window and tab tools + its system prompts' structure (tests_tabtools.cpp)
    TestApiErrorRewind(); // HOOKS.md "API-error turns" — the rewind that lets a resumed session continue a turn an API error ended (tests_rewind.cpp)
    TestInterruptedTurns(); // HOOKS.md "Interrupted turns" — the restart question's rewind, the fork question's classifier and switch, the fork stop watch (tests_rewind.cpp)
    TestConnectionLostRestart(); // HOOKS.md "Connection lost mid-response — the automatic restart" — its two gates, its outcome, the runner give-back, the ledger (tests_rewind.cpp)
    TestBundledMods(); // BUNDLED_MODS.md — the Claude Code mods Agentmaster ships: the catalog, the gates, the user's own copies, the folders, the provider seam (tests_bundled_mods.cpp)
    TestMessagingQueue(); // MESSAGING.md §21.57 — queue management from a topic: the tickets, their buttons, why a message waits, the merge, the X / plus replies, an edit's reading, the /queue list, the left-over rule, the new prompt fields (tests_messaging_queue.cpp)
    TestMessagingNote(); // MESSAGING.md §21.59 — the session's note in Telegram: the note prompt's window and its verdicts, the expiry, /note, the composed note, the texts, the card's note block and its Note pages (tests_messaging_note.cpp)
    TestSideQuestion(); // MESSAGING.md §21.56 — /btw: the btw thread, the fork's prompt, the headless lines, the cost guard, the session link (reader, hub, a real loopback round trip), the topic's forms and texts, the stream runner (tests_side_question.cpp)
    TestRestoreWake(); // PERSISTENCE.md §14 — after a restart, the restored tabs that were busy wake once every window's focused tab launched (tests_restorewake.cpp)
    TestBackgroundWorkWake(); // HOOKS.md "Background work a restart stopped — the wake" — the notices, the reading that decides the wake, the kinds, the windows, the context and the link command (tests_bgwake.cpp)
    TestBackgroundWorkJudge(); // HOOKS.md "Background work at the error — continue in place" (2026-12-21) — the live work, the verdicts, the judge's words, the gate's method, the scanner's settle (tests_bgjudge.cpp)
    TestLowRamPark(); // AGENT_MANAGER.md "The low-RAM park" — which tab a low-RAM park may take, the RAM line, the clamps, the settings (tests_lowrampark.cpp)
    TestMessagingStateDb(); // MESSAGING.md §21.64 — the Telegram bot's state store, state.db (tests_messaging_statedb.cpp)
    TestTabLanes(); // UI_THREAD.md §20e — the tab lanes' pure rules: liveness, started, the first panes (tests_tab_lanes.cpp)
    TestBoardVirtualList(); // UI_THREAD.md §20j item 4 — the Agent Manager page's card key and default strides (tests_board_virtual.cpp)
    TestLogAppender(); // UI_THREAD.md §20j item 5 — the logs' held append handles on real files (tests_log_appender.cpp)
    TestIncrementalSummaryAnalysis(); // UI_THREAD.md §20j item 6 — the incremental summary analysis vs the classic one (tests_incremental_summary.cpp)
    TestSummaryPacing(); // UI_THREAD.md §20j item 6 — the summary panel's pacing and sleep rules (tests_summary_pacing.cpp)
    TestWindowNormalRect(); // PERSISTENCE.md §21 — the window record's normal rectangle rules (tests_window_normal_rect.cpp)
    TestSessionFolderMove(); // FOLDER_GATE.md — the missing-folder gate's engine half: the project name, the probe, the move and its rollback (tests_folder_move.cpp)
    TestKeepAwake(); // AGENT_MANAGER.md "Keep Awake" — the app-wide Keep Awake: the pure rule and the hub on a fake power backend (tests_keepawake.cpp)
    TestHeldTabRefs(); // PERSISTENCE.md §16 — a saved tab a restore could not bring back stays in the record (tests_restorewake.cpp)
    TestEngineHeldSessions(); // PERSISTENCE.md §16 — the engine's held-session set, the Telegram bot's window hold (tests_persistence.cpp)
    TestVoiceVocabulary(); // MESSAGING.md §21.43 / VOICE.md §5.5 — the voice notes' session vocabulary vs the POC's goldens (tests_voice.cpp)
    TestVoiceProtocol(); // VOICE.md §6.2 — the voice worker protocol's lines and its answer reader (tests_voice.cpp)
    TestVoiceCorrection(); // VOICE.md §5.5 — the correction layer's prompts, guard, command line and output reader (tests_voice.cpp)
    TestVoiceRewrite(); // MESSAGING.md §21.66.8 — "say the change": the prompts, the command line, the answer's readers (tests_voice.cpp)
    TestVoiceNoteRoute(); // MESSAGING.md §21.43 — a voice note goes where a typed message of its thread goes (tests_voice.cpp)
    TestVoiceEchoPages(); // MESSAGING.md §21.43 / §21.30 — the 🎤 echo shows the whole transcript, over several messages when it must (tests_voice.cpp)
    TestVoiceTextTopic(); // MESSAGING.md §21.66 — the 🎤 voice2text topic: its name, the buttons' data, the words, the records, the route, the state (tests_voice_text.cpp)
    TestVoiceTextLook(); // MESSAGING.md §21.66.8 — what a text's message shows: the short form, the buttons, the plans, the edits' addresses, every text (tests_voice_text.cpp)
    TestMessagingDrop(); // MESSAGING.md §21.68 — files dropped in Telegram: the names, the mentions, the caption's reading, the records (tests_messaging_drop.cpp)
    TestMessagingDropService(); // MESSAGING.md §21.68 — the real service from a file's message to the queued prompt (tests_messaging_drop.cpp)
    TestVoiceTextService(); // MESSAGING.md §21.66 — the real service against a stand-in Telegram, by the buttons the chat shows (tests_voice_text.cpp)
    TestVoiceTextCrash(); // MESSAGING.md §21.66.8 — the app ends in the middle of every step; the next start shows every word (tests_voice_text.cpp)
    TestVoiceTextChat(); // MESSAGING.md §21.66.8 — anything pressed in any order, beside a plain model of the texts (tests_voice_text.cpp)
    TestAiSessionTitle(); // AI_TITLES.md - a new session named by AI at its first prompt: the pure half, the registry read, the round trips, the hook tap (tests_ai_title.cpp)
    TestTitleSuggest(); // AI_TITLES.md §14 - the titles suggested in the launch dialogs: what is asked and when, the prompts, the answer, the box and the pills, a launch's decision (tests_title_suggest.cpp)
    TestTitleSuggestRequests(); // AI_TITLES.md §14 - the requests on a real registry, without a model: refused, answered with why, handed to a session, cancelled (tests_title_suggest.cpp)
    TestSessionOpening(); // AI_TITLES.md §14 - the title and the first message on their way to the session: the message as sent, the command line, a fork's wait, the hand-over (tests_title_suggest.cpp)
    TestBackgroundSessionRules(); // OBSERVER.md §21 - Claude Code background sessions: the verbs, the shown job, the parent, the followed name, the sticky order (tests_background.cpp)
    TestBackgroundPresenceFacts(); // OBSERVER.md §21 - the presence rows' background fields and the parent's process facts (tests_background.cpp)
    TestBackgroundAttachSpawn(); // OBSERVER.md §21 - `claude attach <job>` and the spawn builders' background-job lookup (tests_background.cpp)
    TestBackgroundRegistry(); // OBSERVER.md §21 - detached jobs, the kept tab title, spares, the end of a tab-less record, /branch (tests_background.cpp)
    TestNotifyCard(); // NOTIFICATIONS.md §11 - the card notifications' engine half: style, route, payload, stack, clock, summary, icon picture (tests_notify_card.cpp)

    BenchPromptAnchor();
    BenchPromptAnchorRealSession(); // SUMMARY_JUMP.md §4: full batch resolve on a real heavy session (AM_BENCH_SESSION)

    std::wprintf(L"\n%d checks, %d failures - %S\n", g_checks, g_failures, g_failures == 0 ? "ALL PASS" : "FAILURES");
    return g_failures == 0 ? 0 : 1;
}
