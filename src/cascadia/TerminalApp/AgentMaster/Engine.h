// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — Engine: the ONE process-wide session-management engine (M9).
//
// v1.24 Windows Terminal is a WindowEmperor — every window lives in a single process on its
// own thread. The session engine must therefore be a PROCESS singleton, not a per-window
// (per-TerminalPage) object: there is exactly one SessionRegistry (the single source of
// truth), one HooksBridge (the local named pipe `\\.\pipe\agentmaster.<pid>` — the PID is
// unambiguous only because there is one bridge), and one Scheduler (Autorunner). Every
// window's Manager tab is an independent VIEW (lens) over this one shared fleet.
//
// Before M9 each TerminalPage stood up its own engine, so two windows raced two registries
// on one pipe and clobbered one sessions.json (last-writer-wins). SharedEngine() fixes that:
// the first window to ask constructs + wires + starts the engine; every later window receives
// the same instance.
//
// Plain C++ (no WinRT), like the rest of AgentMaster/. The wiring it performs (logging /
// scheduler / persistence observers, the bridge, bridge-discovery + shared hook files + the
// PATH shim for `+`-tab adoption) is exactly what TerminalPage::_InitAgentmasterEngine used
// to do inline — hoisted here so it happens once.

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "InterruptedTurns.h" // RestartTurnChoice — what a restart does about a turn the user interrupted (HOOKS.md "Interrupted turns")
#include "RemoteLaunch.h" // RemoteLaunchRequest — what a remote surface asks a window to open (MESSAGING.md)
#include "SessionModels.h" // WindowRecord (M10 window-record claiming)
#include "UiLatency.h" // UiPingResult — what one check of a UI thread answers (the latency monitor, UI_THREAD.md §19)
#include "WindowTabTools.h" // WindowToolRequest / WindowToolOutcome / WindowCensus — the AI search's window and tab tools (SESSIONS.md §9.14)

namespace Agentmaster
{
    class SessionRegistry;
    class HooksBridge;
    class AskRegistry; // INTERACTIVE_TOOLS.md §6 — the open AskUserQuestion dialogs whose question hook waits (HooksBridge.h)
    class AskBridge; // the question hooks' pipe server (HooksBridge.h)
    class Scheduler;
    class SessionScanner;
    class ProcessObserver;
    class CommandWatch; // COMMANDS.md — slash-command bindings + awaited follow-up activity
    class SessionDbRefresher; // SESSIONS_DB.md §7.6 — the session database's refresh tick (D16)
    struct PowerShell7Found; // ClaudeSpawn.h — the PowerShell 7 sessions run in (POWERSHELL7.md)
    namespace Msg
    {
        class MessagingService; // MESSAGING.md — the fleet in Telegram (the bot runs inside this process, D1)
    }
    namespace Teams
    {
        class TeamsService; // TEAMS_CHANNEL.md — the fleet in a Teams channel, posted as the owner (no bot, no administrator)
    }

    // Agentmaster (cross-window tab DOCKING — the pointer-owned gesture's replacement for the OLE
    // docking that died with CanDragTabs(false); see Engine::DockTargetSink). What a dragging window
    // asks a dock TARGET about a screen point.
    enum class DockProbeMode : int
    {
        Query, // hit-test only (the release path)
        Preview, // hit-test + light/track the target's OWN insertion caret (the drag-time preview)
        HideCaret, // clear the target's caret (the pointer left it / the gesture ended); point args ignored
    };

    // A dock probe's answer: slot >= 0 == the screen point is over the target's tab-strip row — dock
    // at this INSERTION slot (0..itemCount over the target's tabs, floored past its pinned Manager
    // tab), with windowId == the target's numeric WT window id (what _MoveContent/AppHost route by).
    // slot < 0 == miss (not this window's strip / target torn down).
    struct DockProbeResult
    {
        int slot{ -1 };
        unsigned long long windowId{ 0 };
    };

    // The shared engine's three long-lived owners. Held by the process singleton; windows copy
    // the shared_ptrs into their TerminalPage so the registry/bridge/scheduler outlive any one
    // window.
    struct Engine
    {
        std::shared_ptr<SessionRegistry> registry;
        std::shared_ptr<HooksBridge> bridge;
        std::shared_ptr<Scheduler> scheduler;
        std::shared_ptr<SessionScanner> scanner; // the interval reconciler (PULL; complements the bridge's PUSH)
        std::shared_ptr<ProcessObserver> observer; // the Fleet Observer S-lane (PULL census/correlation; OBSERVER.md §8)
        std::shared_ptr<CommandWatch> commandWatch; // slash-command bindings + async awaits, fed by the scanner (COMMANDS.md)
        // The session database's refresh tick (SESSIONS_DB.md §7.6, D16): runs while AppSettings::sessionDbMode is
        // Shadow or On, drains the scanner's transcript-change set into the service every refresh interval. The
        // cog's Save re-applies the settings to it (Apply). Never null after init.
        std::shared_ptr<SessionDbRefresher> sessionDb;
        // Agentmaster (MESSAGING.md): the fleet in Telegram — the bot that runs inside this process (D1): one topic per
        // Claude Code tab whose session is not Idle, the whole session mirrored into it, a message in a topic a queued
        // prompt. Runs while AppSettings::messagingEnabled with a stored token and a paired owner; the cog's Save
        // re-applies the settings to it (Apply). Never null after init.
        std::shared_ptr<Msg::MessagingService> messaging;
        // Agentmaster (TEAMS_CHANNEL.md): the fleet in ONE Teams channel the owner picks, written AS THE OWNER through Microsoft
        // Graph (a thread per session, emoji reactions as the buttons, an @mention of the owner as the alert) — no bot, no
        // administrator. Runs beside the Telegram bot, with the same window-hosted seams, while AppSettings::teamsEnabled with a
        // team and a channel; the cog's Save re-applies the settings to it (Apply). Never null after init.
        std::shared_ptr<Teams::TeamsService> teams;
        // Agentmaster (INTERACTIVE_TOOLS.md §6, MESSAGING.md §21.30): Claude Code's AskUserQuestion dialogs, ANSWERED FROM
        // TELEGRAM. Every question hook (<profile>\agentmaster-ask.ps1, wired in hooks-settings.json while the bot is on) sends its
        // dialog over the question pipe (`askBridge`, `\\.\pipe\agentmaster.<pid>.ask`) into `asks`; the messaging service is its
        // acceptor and shows each one as a question card in the session's topic. Never null after init.
        std::shared_ptr<AskRegistry> asks;
        std::shared_ptr<AskBridge> askBridge;

        // Agentmaster (Fleet Observer, OBSERVER.md §7): the per-PROCESS ownership stamp. Minted once
        // in SharedEngine() and exported as the AM_SESSION env var on our process, so every ConPTY
        // child carries it — a Manager-Launched claude AND a hand-typed `+`-tab claude both inherit
        // our env block (reloadEnvironmentVariables is forced OFF; see SharedEngine). The
        // ProcessObserver (S-lane) reads a claude's AM_SESSION to classify RunningApp: == ours ->
        // Agentmaster (correlate + bind); a bare WT_SESSION with no/foreign AM_SESSION ->
        // WindowsTerminal/Other (external, observe-only). Per-process GUID, so two Agentmaster
        // instances stay cleanly separable (each binds only its own).
        std::wstring amSession;

        // Agentmaster (native-exe-only policy). The NATIVE claude.exe to launch, resolved at engine
        // init via ResolveClaudeExe(settings.claudeExePath) and re-resolved by RefreshClaudeExe when
        // the Settings override changes. ALWAYS a real claude.exe full path, or EMPTY when none is
        // found anywhere (PATH claude.exe / ~/.local/bin / a claude.cmd's npm binary / the override).
        // Empty == "Claude not detected": the app GATES every claude interaction (launch / new / fork
        // / resume / adopt) behind the install prompt. Threaded into the Launch/Restore command line
        // by full path (BuildClaudeSpawn -> BuildClaudeCommandline). ConPTY's CreateProcessW appends
        // only ".exe" and ignores PATHEXT, so launching by full path is mandatory (a bare `claude`
        // would miss the npm install and die 0x80070002). UI-thread-owned (set at init + on Settings
        // save); gating reads it through ClaudeAvailable().
        std::wstring claudeExePath;

        // Agentmaster (Codex managed-session support). The codex launcher to spawn, resolved once at
        // engine init via ResolveCodexLauncher(): the full path to codex.exe / codex.cmd / codex.bat
        // (on PATH or ~/.local/bin), or EMPTY when none is found. Threaded into the managed-Codex
        // launch command line by full path (BuildCodexCommandline) — ConPTY's CreateProcessW appends
        // only ".exe" and ignores PATHEXT, so a bare `codex` token would miss an npm codex.cmd and die
        // 0x80070002 (ERROR_FILE_NOT_FOUND). Unlike claudeExePath there is NO native-exe-only gate: the
        // Fleet Observer finds codex.exe as a descendant, so a .cmd/.bat (run via `cmd /c`) is fine, and
        // empty just means the spawn falls back to the bare token and surfaces the not-found error.
        std::wstring codexExePath;

        // Agentmaster. The PowerShell host that wraps every managed agent (Claude/Codex) session, so
        // quitting the agent (Ctrl+C / /exit) drops to a live `PS <cwd>>` prompt at the working dir
        // instead of the ConPTY root dying into a dead "press Enter to restart" pane (see
        // BuildPwshHostedCommandline). The full path to a PowerShell 7 pwsh.exe (FindPowerShell7), or
        // EMPTY when this PC has none: then NO session starts (POWERSHELL7.md; the gate is
        // EnsurePowerShell7Available). Windows PowerShell 5.1 never stands in: it passes a double quote
        // to a program unescaped, so a first message was cut at its first quote there. UI-thread-owned
        // (engine init, the gate's re-check, a Settings save); other threads read powerShell7Ready.
        std::wstring pwshExePath;
        // Whether pwshExePath names one, for the threads that must not touch the string (the Telegram bot
        // refuses a phone's start by it). Written with it.
        std::atomic<bool> powerShell7Ready{ false };
        // When the last search that found nothing ran (GetTickCount64), so that a gate asked once per tab
        // searches at most once a second. UI thread.
        uint64_t powerShell7SearchedTickMs{ 0 };

        // Restore (loading sessions.json + re-launching the saved fleet) is a PROCESS-once
        // action — the registry is now shared, so if every window's _OnFirstLayout restored,
        // a second window would re-launch the same conversations into the one registry (dup
        // tabs + a blind `claude --resume` on an already-running id). The first window to
        // restore flips this; later windows skip. (M9; superseded by per-window records in M10.)
        std::atomic<bool> restored{ false };

        // Agentmaster: the load BARRIER. `restored` alone (a flag the first window flips) lets a SECOND
        // window's _RestoreClaudeSessions return early — but that window then races its _RestoreWindowTabs
        // (which runs immediately after, on its own thread) against a still-loading registry: it sees its
        // sessions as "unknown", skips them all, and the end-of-startup flush writes an EMPTY record over
        // its saved workspace. This mutex turns the load into a real barrier — the loader holds it for the
        // WHOLE LoadSessions + Upsert pass, and a concurrent window BLOCKS on it until the fleet is fully
        // populated, then sees restored==true and proceeds. Guards only `restored` + the one-time load.
        std::mutex restoreMutex;

        // Agentmaster (PERSISTENCE.md §16 — held tab refs): whether THIS start's read of sessions.json could be used
        // (LoadSessionsForStartup's `usable`). False makes every reopened window HOLD the saved refs of sessions it does not
        // know (ShouldHoldRestoreRef, HeldTabRefs.h): they are unknown because the fleet did not load, not because they are
        // gone, and dropping them would write each window's record without its Claude tabs. Written once by the loader
        // (TerminalPage::_RestoreClaudeSessions, under restoreMutex); read by every window's restore after that barrier.
        std::atomic<bool> startupFleetLoadUsable{ true };

        // M10 (window-record claiming; PERSISTENCE.md §13). Each window claims at most ONE
        // persisted WindowRecord at startup so two windows never adopt the same windowId and
        // clobber each other's windows/<id>.json. The set is loaded once (lazily, under the
        // mutex); ClaimWindowRecord() pops the next unclaimed record, and when empty a window
        // mints a fresh id. Forward-compatible with multi-window restore (each window claims a
        // distinct record).
        std::mutex windowMutex;
        bool windowRecordsLoaded{ false };
        std::vector<WindowRecord> unclaimedWindowRecords;

        // M10 Increment 3 (in-session re-claim; PERSISTENCE.md §13.5). Records that were CLAIMED
        // earlier this session and then CLOSED — returned here (loaded from disk) by
        // UnregisterLiveWindow. The startup pool above only ever shrinks, so without this a window
        // reopened DURING a session (the "Reopen Windows" recover button) could not re-claim its record
        // and would mint a fresh, lens-less duplicate, orphaning the original + never clearing it from
        // the recoverable set. Drawn from by id ONLY (ClaimWindowRecord(windowId) searches both pools);
        // the no-arg front-pop claim never touches it, so a plain "+ new window" never silently adopts a
        // closed window's geometry/lens. Cross-session is unaffected (the next launch reloads the
        // startup pool from disk). Guarded by windowMutex.
        std::vector<WindowRecord> reclaimableWindowRecords;

        // M10 Increment 3 (open-at-exit manifest; PERSISTENCE.md §13.5). The set of windowIds with a
        // LIVE window in THIS process right now. Each TerminalPage registers its id at engine init and
        // unregisters at teardown; every change rewrites open-windows.json (the manifest the next run's
        // WindowEmperor reads to auto-reopen exactly the last-open windows) — EXCEPT a change that
        // empties the set is NOT written, so the file preserves the final "open at exit" snapshot rather
        // than being cleared by the last window's teardown. Guarded by windowMutex (same lock as the
        // record-claim set; the two are touched at disjoint times so there is no re-entrancy).
        std::set<std::wstring> liveWindowIds;

        // Agentmaster (messaging, MESSAGING.md §21.4): the live windows whose FIRST-LAYOUT RESTORE has not
        // finished — every id enters with RegisterLiveWindow and leaves with NoteWindowRestoreDone (the end
        // of TerminalPage::_RestoreWindowTabs, early returns included) or UnregisterLiveWindow. While a
        // window is in here, a session that reads live=false may simply not have been re-homed yet (the
        // fleet loads as archived; a window flips its own tabs live one by one, measured 72 s of fleet load
        // + 68 s of re-home for 56 tabs on 2026-10-16), so the Telegram bot holds its "closed" topic
        // deletes. Guarded by windowMutex.
        std::set<std::wstring> restoringWindowIds;

        // Agentmaster (PERSISTENCE.md §16 — held tab refs): per live window, the sessions of the saved tabs it HOLDS: refs
        // its restore could not bring back (Claude Code not found, a preset that cannot launch, a pane that failed to build)
        // and keeps in its record until the tab exists again (HeldTabRefs.h). The Telegram bot asks it
        // (IsSessionHeldByAWindow) before it deletes a topic as "closed": such a session reads live=false only because its
        // tab could not be made at this start, and deleteForumTopic would take the topic's whole history with it.
        // Replaced per window by NoteWindowHeldSessions; a window's entry goes with it in UnregisterLiveWindow (closing a
        // window is the user's close of its tabs). Guarded by windowMutex.
        std::map<std::wstring, std::set<std::wstring>> heldSessionIdsByWindow;

        // Agentmaster (discard Manager-only windows): the windowIds that have RESERVED a Manager-only
        // self-close (ReserveManagerOnlyClose returned true for them) but haven't finished tearing down
        // yet. A window that ends up holding ONLY the pinned Manager tab self-closes UNLESS it is the
        // last Agentmaster window — but several windows can become Manager-only on their own threads at
        // once, and each one reading liveWindowIds.size()>1 independently would let them ALL close,
        // quitting the app. The reservation serializes that decision under windowMutex: the effective
        // remaining-live count subtracts the already-reserved ids, so the last window to ask sees
        // remaining==1 and STAYS. Cleared in UnregisterLiveWindow (the close completes) — a lingering
        // reservation only ever makes OTHER windows MORE likely to stay (the conservative direction).
        std::set<std::wstring> closingWindowIds;

        // Agentmaster (cross-window activate; Linked Lenses): per-window "focus this session's tab"
        // sinks. The Manager's Triage Board / Explorer Tree (GLOBAL) show the WHOLE fleet, but a
        // session's tab lives in exactly ONE window (its _claudeTabs) — so Activate (board/tree
        // double-click, tree Enter, the Auto Testing's eye) on a session hosted ELSEWHERE must reach
        // that window. Each TerminalPage registers a sink at engine init — "select this session's
        // tab + bring your window to the foreground if YOU host it"; the sink hops to its own UI
        // thread and no-ops on a miss — and detaches it at teardown (Rule #10). Guarded by its own
        // mutex, taken only to snapshot/mutate the list; sinks are invoked OUTSIDE it (the
        // registry's _notify pattern), since each one marshals into a window dispatcher.
        struct WindowActivateSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            std::function<void(const std::wstring& sessionId)> fn;
        };
        std::mutex activateMutex;
        std::vector<WindowActivateSink> activateSinks;
        uint64_t nextActivateToken{ 1 };

        // Agentmaster (cross-window restart): per-window "restart this session's connection in place"
        // sinks — same shape + lifetime as activateSinks. A managed Claude/Codex session's "Restart
        // session" (offered on the Triage Board card / Explorer-tree row, mirroring the WT tab menu)
        // rebuilds the LIVE ConPTY connection, which can only happen in the window that HOSTS the tab.
        // The board's GLOBAL scope shows the whole fleet, so a restart there must reach the hosting
        // window: each TerminalPage registers a sink at engine init ("restart this session if YOU host
        // its tab; no-op on a miss") and detaches it at teardown (Rule #10). Snapshot-under-lock /
        // invoke-outside-it, like activateSinks (each sink marshals into its own window's dispatcher).
        struct WindowRestartSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            // sessionId: the session to restart; turnChoice: the answer to either "restart interrupted or
            // uninterrupted?" question (a turn the user interrupted; a turn that would go on or stopped on an API
            // error) when the caller already has one (the window the user clicked in, Telegram) — Ask lets the
            // hosting window ask (HOOKS.md "Interrupted turns").
            std::function<void(const std::wstring& sessionId, RestartTurnChoice turnChoice)> fn;
        };
        std::mutex restartMutex;
        std::vector<WindowRestartSink> restartSinks;
        uint64_t nextRestartToken{ 1 };

        // Agentmaster (cross-window settings broadcast): per-window "global settings changed" sinks.
        // The Settings cog AND the Explorer-Tree / Triage-Board sort toggles all write the GLOBAL
        // AppSettings (settings.json) from whichever window the user is in. To keep every OPEN window in
        // sync LIVE (not only on its next launch), the changing window broadcasts the merged settings
        // through here; each OTHER window's sink hops to its own UI thread and re-applies them (its
        // _appSettings + the sort toggles + a board/tree re-sort). Same shape + lifetime as activateSinks:
        // registered at engine init, token-detached in ~TerminalPage (Rule #10), snapshot-under-lock /
        // invoke-outside-it (each sink marshals into a foreign window's dispatcher).
        struct SettingsSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            std::function<void(const AppSettings& settings)> fn;
        };
        std::mutex settingsMutex;
        std::vector<SettingsSink> settingsSinks;
        uint64_t nextSettingsToken{ 1 };

        // Agentmaster (eager-init / "Activate All Tabs"): per-window "wake all your DORMANT managed tabs"
        // sinks. A dormant tab (window-restored / re-homed, never focused) can only be started in the
        // window that HOSTS it (its TermControl lives on that window's UI thread). The Manager's "Activate
        // All Tabs (N)" can target the whole fleet (its board shows every window's sessions), so the
        // request must reach every window: each TerminalPage registers a sink at engine init ("eager-init
        // all of YOUR dormant controls") and detaches it at teardown (Rule #10). Same shape + lifetime as
        // activateSinks; snapshot-under-lock / invoke-outside-it (each sink hops to its own UI thread).
        struct ActivateAllSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            std::function<void()> fn;
        };
        std::mutex activateAllMutex;
        std::vector<ActivateAllSink> activateAllSinks;
        uint64_t nextActivateAllToken{ 1 };

        // Agentmaster (COMMANDS.md — command actions): per-window "a bound slash command's await
        // resolved" sinks. A CommandWatch binding fires on the SCANNER thread with a session id +
        // a payload (the /handover binding's payload is the handover markdown's path); the ACTION
        // — spawn the successor tab beside the origin — can only run in the window that HOSTS the
        // origin session's tab. The watch's engine-level binding fans out here to EVERY window
        // (there is no source window to exclude — the fire originates off-window); each sink hops
        // to its own UI thread, checks its _claudeTabs, and only the (single) host acts. Same
        // shape + lifetime as activateSinks: registered at engine init, token-detached in
        // ~TerminalPage (Rule #10), snapshot-under-lock / invoke-outside-it.
        struct CommandActionSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            // sessionId · the canonical command action ("handover"/"handover-here") · the fired
            // await's payload (the '|'-joined md path set) · the typed command's ARGS verbatim
            // (the §6b per-message model hint parses out of their leading words at action time).
            std::function<void(const std::wstring& sessionId, const std::wstring& command, const std::wstring& payload, const std::wstring& args)> fn;
        };
        std::mutex commandActionMutex;
        std::vector<CommandActionSink> commandActionSinks;
        uint64_t nextCommandActionToken{ 1 };

        // Agentmaster (cross-window "Close ▸ Of Same Folder"): per-window "close this session's tab"
        // sinks — same shape + lifetime as restartSinks. The Manager's board/tree session menu's
        // "Close ▸ Of Same Folder" / "Other of Same Folder" closes EVERY live managed session sharing
        // the clicked session's effective work dir, but each session's tab lives in exactly ONE window;
        // the initiating window closes the ones it hosts directly and fans the rest out here (the ONE
        // confirm already ran, so the receiving side skips its own confirm). Each TerminalPage registers
        // a sink at engine init ("close this session if YOU host its tab; no-op on a miss") and detaches
        // it at teardown (Rule #10). Snapshot-under-lock / invoke-outside-it, like restartSinks (each
        // sink marshals into its own window's dispatcher). Placed LAST in the struct on purpose, so
        // adding it can't shift any existing member's offset — keeps incremental rebuilds layout-safe.
        struct WindowCloseSessionSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            std::function<void(const std::wstring& sessionId)> fn;
        };
        std::mutex closeSessionMutex;
        std::vector<WindowCloseSessionSink> closeSessionSinks;
        uint64_t nextCloseSessionToken{ 1 };

        // Agentmaster (cross-window tab DOCKING): per-window DOCK TARGETS — the pointer-owned
        // gesture's replacement for the retired OLE cross-window docking. Each TerminalPage
        // registers {its top-level HWND, a probe} at engine init and detaches in ~TerminalPage
        // (Rule #10). A dragging window resolves the top-level HWND under the cursor
        // (WindowFromPoint — z-order-true by construction, so an overlapped background window is
        // never mis-targeted) to a registered probe via FindWindowDockProbe and invokes it
        // SYNCHRONOUSLY: every window lives on the Emperor's ONE UI thread (WindowEmperor::
        // CreateNewWindow), the same architecture fact the native OLE receive path relied on
        // (AppHost::_handleMoveContent calls the target window's AttachContent directly). The
        // probe computes strip-hit + insertion slot FRESH from its own XAML tree (no published-
        // rect staleness) and — in Preview mode — lights its own insertion caret so the drag is
        // aimed, not blind; it self-guards, answering a MISS on any failure. HWND is carried as
        // void* so this header stays Win32-type-free. Placed LAST in the struct (layout-safe
        // incremental rebuilds, like closeSessionSinks).
        struct DockTargetSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            void* topLevelHwnd{ nullptr };
            std::function<DockProbeResult(long screenX, long screenY, DockProbeMode mode)> probe;
        };
        std::mutex dockTargetMutex;
        std::vector<DockTargetSink> dockTargetSinks;
        uint64_t nextDockTargetToken{ 1 };

        // Agentmaster (TASKBAR UNREAD BADGE; NOTIFICATIONS.md section 8): the process-wide UNREAD CENSUS behind the
        // count every window paints on its taskbar button. "Unread" is the tab status dot's own definition: a
        // session whose tab carries the flash ring (it left Running for a needs-you state while you weren't looking)
        // or a manual Mark Unread — state that lives per window, in each TerminalPage's _flashingSessions /
        // _manualUnreadSessions, because only the hosting window knows whether the tab was visited. Each window
        // therefore PUBLISHES its set here (PublishWindowUnreadSessions), the census unions them (a session is
        // counted once even while a moving tab briefly sits in two windows' sets), and every registered sink is
        // told the new count when — and only when — it changes. Process-wide rather than per window because the
        // taskbar combines every Agentmaster window into ONE button whose overlay is "the last one received"
        // (TaskbarBadge.h): all windows must paint the same number. unreadByWindow holds only NON-empty sets (an
        // empty publish erases its window), and unreadCount is the last count the sinks were told. Guarded by
        // unreadMutex; sinks are invoked OUTSIDE it (each marshals into its own window's dispatcher). Placed LAST
        // (layout-safe incremental rebuilds, like dockTargetSinks).
        struct UnreadCountSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            std::function<void(uint32_t count)> fn;
        };
        std::mutex unreadMutex;
        std::map<std::wstring, std::vector<std::wstring>> unreadByWindow;
        uint32_t unreadCount{ 0 };
        std::vector<UnreadCountSink> unreadCountSinks;
        uint64_t nextUnreadCountToken{ 1 };

        // Agentmaster (cross-window "Deactivate ▸ Of Same Folder"): per-window "park this session's tab"
        // sinks — same shape + lifetime as closeSessionSinks. The tab menu's "Deactivate ▸ Of Same Folder"
        // / "Other of Same Folder" parks EVERY live managed session sharing the clicked tab's effective
        // work dir, but each session's tab lives in exactly ONE window, and a park swaps that window's
        // terminal control — so it must run there. The initiating window parks the tabs it hosts and fans
        // the rest out here. Each TerminalPage registers a sink at engine init ("park this session if YOU
        // host its tab; no-op on a miss") and detaches it at teardown (Rule #10). Snapshot-under-lock /
        // invoke-outside-it, like closeSessionSinks (each sink marshals into its own window's dispatcher).
        // ⚠ A sink that stays registered after its window is gone is harmless only because every sink
        // captures a weak page reference; the detach is what keeps this list bounded. Placed LAST in the
        // struct (layout-safe incremental rebuilds, like unreadCountSinks).
        struct WindowDeactivateSessionSink
        {
            uint64_t token{ 0 }; // the handle RegisterWindowDeactivateSessionHandler returned; 0 is never issued
            std::wstring windowId; // the registering window, so a fan-out can skip its own source window
            std::function<void(const std::wstring& sessionId)> fn; // parks sessionId's tab if this window hosts it; must not throw across the engine
        };
        std::mutex deactivateSessionMutex; // guards deactivateSessionSinks + nextDeactivateSessionToken; never held while a sink runs
        std::vector<WindowDeactivateSessionSink> deactivateSessionSinks; // registration order; at most one entry per open window
        uint64_t nextDeactivateSessionToken{ 1 }; // monotonic, never reused, so a stale token can never detach a younger sink

        // Agentmaster (MESSAGING.md §8.2 — window-hosted actions for a REMOTE surface): per-window "do this on a
        // session's tab" sinks — same shape + lifetime as deactivateSessionSinks. The Telegram bot runs on engine
        // threads and can read the registry, but a tab's terminal (start it, read its screen), its unread ring and
        // its badges live in the ONE window that hosts it. A request names the session, an action word ("start",
        // "screen", "markunread", "rename", "refresh-tags", "refresh-favorite") and an argument; it is fanned out
        // to every window, each hops to its own UI thread, and only the host acts — answering through `reply`
        // when the action has a text answer (the screen's text). A window that does not host the session calls
        // nothing. Snapshot-under-lock / invoke-outside-it, like the rest. Placed LAST (layout-safe incremental
        // rebuilds, like deactivateSessionSinks).
        struct WindowSessionActionSink
        {
            uint64_t token{ 0 }; // the handle RegisterWindowSessionActionHandler returned; 0 is never issued
            std::wstring windowId; // the registering window
            std::function<void(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, std::function<void(std::wstring)> reply)> fn;
        };
        std::mutex sessionActionMutex; // guards sessionActionSinks + nextSessionActionToken; never held while a sink runs
        std::vector<WindowSessionActionSink> sessionActionSinks;
        uint64_t nextSessionActionToken{ 1 };

        // Agentmaster (MESSAGING.md §5.4 / §8.2 — open a session into a tab from a REMOTE surface): per-window
        // LAUNCH sinks. Unlike the session-action fan-out, a launch has no host: the request goes to ONE window —
        // the most recently ACTIVATED one (lastActiveWindowId, stamped by NoteWindowActivated), else the others in
        // registration order — which opens the session as a background tab (no focus change). Every request a sink
        // TAKES is ANSWERED (MESSAGING.md §21.23): the sink marshals to its UI thread, acts, and calls the reply with a
        // RemoteLaunchOutcome — the session the tab hosts, or why nothing opened — because the phone that asked must hear
        // what happened (before §21.23 the sink answered nothing, and a refused launch reached the phone only as a
        // 3-minute timeout, or never). Same lifetime as the other sinks. Placed LAST.
        struct WindowLaunchSink
        {
            uint64_t token{ 0 };
            std::wstring windowId;
            // Called from ANY thread with (request, reply). Returns true when it handed the request to its window — the
            // reply is then called exactly once, later — and false (or throws) when it could not: the reply is then never
            // called, and RequestLaunchInWindow asks the next window.
            std::function<bool(const RemoteLaunchRequest& request, RemoteLaunchReply reply)> fn;
        };
        std::mutex launchMutex; // guards launchSinks, nextLaunchToken and lastActiveWindowId
        std::vector<WindowLaunchSink> launchSinks;
        uint64_t nextLaunchToken{ 1 };
        std::wstring lastActiveWindowId; // the window the user activated last (NoteWindowActivated); "" until one did

        // Agentmaster (SESSIONS.md §9.14 — the AI search's WINDOW AND TAB TOOLS): per-window AGENT-TOOL sinks. The
        // two search conversations (the Sessions page's, the Telegram Search topic's) list the windows' tabs, open a
        // resumed / forked session at a chosen place in a chosen window, and park one tab — and each of those needs the
        // window's own UI thread. Unlike the fire-and-forget sinks above, every request here is ANSWERED: the sink hops
        // to its UI thread, acts, and calls `reply` with a WindowToolOutcome, because the model must be told what
        // happened (which window, which position, the fork's new id, why a park was refused). The engine's
        // CollectWindowCensus / RunWindowTool / RunWindowToolOnHost wait for those replies with a timeout, OFF the UI
        // thread (the SDK's reader thread): called on the UI thread they would wait out their timeout, since the
        // replies run on that very thread. Registration order is the windows' creation order in this run, which is
        // the order the model numbers them in (window 1, 2, ...). Same lifetime as the other sinks (registered at
        // engine init, detached in ~TerminalPage, Rule #10); snapshot-under-lock / invoke-outside-it. Placed LAST
        // (layout-safe incremental rebuilds, like launchSinks).
        struct WindowAgentToolSink
        {
            uint64_t token{ 0 }; // the handle RegisterWindowAgentToolHandler returned; 0 is never issued
            std::wstring windowId; // the registering window (what RunWindowTool targets, and the census's windowId)
            // Called from ANY thread; must marshal to its own UI thread, act, call `reply` exactly once (an outcome with
            // handled == false when the request is not this window's business), and must not throw.
            std::function<void(const WindowToolRequest& request, std::function<void(WindowToolOutcome)> reply)> fn;
        };
        std::mutex agentToolMutex; // guards agentToolSinks + nextAgentToolToken; never held while a sink runs
        std::vector<WindowAgentToolSink> agentToolSinks; // registration order == the windows' creation order
        uint64_t nextAgentToolToken{ 1 }; // monotonic, never reused, so a stale token can never detach a younger sink
        // Agentmaster (AGENT_MANAGER.md "The low-RAM park"): when ANY window last parked a tab for low RAM (unix ms; 0 =
        // never). Every window checks the RAM on its own UI thread; a window parks only after a compare-exchange from the
        // value it read moves this to "now", so two windows cannot both park within kLowRamParkGapMs (LowRamPark.h).
        std::atomic<int64_t> lowRamParkLastUnixMs{ 0 };
    };

    // The one process-wide engine. The FIRST call constructs it (creates the registry, wires
    // the logging / scheduler / persistence observers, starts the scheduler, opens the hooks
    // pipe, publishes bridge discovery + the shared hook files + the claude PATH shim) and
    // returns it; every later call returns the same instance. Thread-safe — windows run on
    // different threads, so this may be called concurrently; a function-local static makes the
    // construction race-free and happen exactly once. Intentionally never torn down (process
    // lifetime: the bridge/scheduler threads stop when the process exits), which also sidesteps
    // static-destruction-order hazards with the WinRT shutdown of the windows that observe it.
    Engine& SharedEngine();

    // Agentmaster (native-exe-only policy). True iff a native claude.exe was resolved (== the engine
    // may launch/fork/resume) — i.e. SharedEngine().claudeExePath is non-empty. False => "Claude not
    // detected", and the Manager gates every claude interaction behind the install prompt. Reads the
    // value cached at engine init / last RefreshClaudeExe — it does NOT re-scan (use the auto-recover
    // gate EnsureClaudeAvailable() below for that).
    bool ClaudeAvailable();

    // Agentmaster: the AUTO-RECOVERING gate for every UI launch path. True if a native claude.exe is
    // already cached; otherwise re-resolves ONCE (honoring the Settings override) and reports whether
    // one is now present. This is what lets a claude installed WHILE Agentmaster is running clear the
    // gate on the user's next attempt — no manual Re-check, no restart — so the "Claude not detected"
    // prompt stops popping and the action just proceeds. The re-scan cost is paid only on the
    // not-detected path (the cache-hit case is a cheap emptiness check). UI-thread-only, like
    // RefreshClaudeExe (it is the only other writer of claudeExePath after init).
    bool EnsureClaudeAvailable();

    // Re-resolve the native claude.exe with a (possibly new) explicit override — called when the
    // Settings cog's claude-path override is saved, so a Browse/override takes effect WITHOUT a
    // restart. Updates SharedEngine().claudeExePath and returns it ("" => still not detected).
    std::wstring RefreshClaudeExe(std::wstring_view overridePath);

    /// <summary>Whether PowerShell 7 was there at the last look, so whether sessions can start. From any thread; never searches.</summary>
    /// <returns>The cached answer.</returns>
    bool PowerShell7Available() noexcept;

    /// <summary>
    /// The gate in front of every session start: whether PowerShell 7 is there, looking again when it was not. UI thread.
    /// </summary>
    /// <remarks>
    /// It heals itself in both directions. A PowerShell installed while Agentmaster runs (its own install, winget, the Store) is
    /// found at the next ask, and its folder goes on this process's PATH, because tabs restored without it name a bare `pwsh.exe`.
    /// One that vanished (uninstalled, or a folder that moved with an update) is searched for again. Asked once per tab by the bulk
    /// starts, so a search that finds nothing is not repeated within a second.
    /// </remarks>
    /// <param name="searchNow">Search although the last one was a moment ago: an install has just finished.</param>
    /// <returns>True when sessions can start.</returns>
    bool EnsurePowerShell7Available(bool searchNow = false);

    /// <summary>Looks again after the path in Settings changed. UI thread.</summary>
    /// <param name="overridePath">AppSettings::powerShell7Path as it is now.</param>
    /// <returns>What sessions use from now on; `exe` is "" when there is none.</returns>
    PowerShell7Found RefreshPowerShell7(std::wstring_view overridePath);

    /// <summary>Why a session cannot start on this PC, for whoever asked from elsewhere: a Telegram topic, the AI search.</summary>
    /// <returns>Two sentences; a dialog at the PC has its own words.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring PowerShell7MissingText();

    // Agentmaster (QUESTION TOOLS — HOOKS.md "Question tools", QuestionTools.h): install the question tools of a
    // settings text as this process's list (SetQuestionToolPatterns), the one the scanner and the summary analyzer judge
    // a tool call by. Called by the engine's init (before the scanner's first pass) and by the cog's
    // Save (any thread may call it: the list is swapped atomically, and the scanner picks it up on its next pass, a
    // question that is already open included). Logs one `[question-tools]` line to hooks.log on the first install and
    // whenever the applied list changes, naming the tools; an unchanged Save logs nothing.
    //   text   - AppSettings::questionTools (the cog box's text verbatim; LexQuestionToolsText decides what applies).
    //   reason - what installs it, for the log line ("engine init", "settings saved").
    // Never throws: a failure (std::bad_alloc) is logged as a swallowed exception and leaves the previous list in effect.
    void ApplyQuestionToolsSetting(std::wstring_view text, std::wstring_view reason) noexcept;

    // Agentmaster (native-exe-only policy — the "Claude not detected" install prompt). Which install
    // situation the user is in, so the not-found UI can offer the RIGHT one-click fix:
    //   Native    — a native claude.exe is resolved (the prompt never shows; here only defensively).
    //   LegacyNpm — no native .exe, but a real npm/Node `claude.cmd`/`.bat` is on PATH: the fix is
    //               `<that launcher> install` (npm -> native migration; claude is already on PATH).
    //   None      — no claude at all: the fix is the official claude.ai native bootstrap.
    enum class ClaudeInstallState
    {
        Native,
        LegacyNpm,
        None,
    };

    // Classify the current install situation (reads the cached claudeExePath — the not-found gates that
    // call this have already re-resolved via EnsureClaudeAvailable — then a fresh PATH scan for a real
    // npm launcher, excluding our shim). Cheap; UI-thread-called at prompt/settings render time.
    ClaudeInstallState ClaudeInstallKind();

    // Open a VISIBLE PowerShell window that runs the official install/migrate command for `state`, so the
    // user watches it + can answer any prompts, then returns to Agentmaster and clicks Re-check (the gate
    // auto-recovers on the next launch attempt anyway). LegacyNpm -> `& '<npm launcher>' install` (run by
    // full path, bypassing our --settings shim); None (and the defensive default) -> `irm
    // https://claude.ai/install.ps1 | iex` (the official claude.ai bootstrap — the ONLY online source, per
    // the setup docs). Not elevated (the installer needs no admin). Best-effort; returns false if the
    // shell couldn't be launched. Pure Win32 (ShellExecuteW) — safe to call from the UI thread.
    bool LaunchClaudeInstall(ClaudeInstallState state);

    // M10: claim this window's persisted record (geometry + Manager lens + ordered tab refs), or
    // nullopt if none remains — in which case the window mints a fresh id. Pops from the shared
    // engine's unclaimed set under lock (loading windows/*.json once on first call). Each window
    // calls this exactly once at init. See PERSISTENCE.md §13.
    std::optional<WindowRecord> ClaimWindowRecord();

    // M10 Increment 3 (multi-window restore): claim a SPECIFIC record by windowId — the Emperor
    // assigns each restored window its record (via -s <idx> -> TerminalWindow -> TerminalPage), so
    // geometry and lens come from the same record with no cross-thread pop-order race. Removes the
    // matching record from the unclaimed set and returns it; nullopt if not present (already
    // claimed / absent) -> the window mints a fresh id. See PERSISTENCE.md §13.5.
    std::optional<WindowRecord> ClaimWindowRecord(const std::wstring& windowId);

    // M10 Increment 3 (open-at-exit manifest; PERSISTENCE.md §13.5). Register/unregister this window's
    // id in the process-wide live set and refresh open-windows.json. RegisterLiveWindow adds + writes;
    // UnregisterLiveWindow removes + writes UNLESS the set is now empty (skip-empty keeps the last
    // snapshot = "windows open at exit"). LiveWindowIds() snapshots the set — used by the Manager's
    // "Reopen Windows (N)" recover button to filter records to those NOT currently open.
    void RegisterLiveWindow(const std::wstring& windowId);
    void UnregisterLiveWindow(const std::wstring& windowId);
    std::vector<std::wstring> LiveWindowIds();

    /// <summary>
    /// Marks a registered window's first-layout restore as FINISHED (TerminalPage::_RestoreWindowTabs calls it on
    /// every exit, a fresh window with no record included). Until then the window counts in
    /// <see cref="WindowsStillRestoring"/>, which the Telegram bot reads before it deletes a topic as "closed":
    /// during a restore a session reads live=false only because its tab has not been re-homed yet. An unknown
    /// or empty id is ignored; calling it twice is harmless.
    /// </summary>
    /// <param name="windowId">The window's id (the one it registered with).</param>
    void NoteWindowRestoreDone(const std::wstring& windowId);
    /// <summary>
    /// How many live windows have not finished their first-layout restore yet (registered, not yet
    /// <see cref="NoteWindowRestoreDone"/>). 0 once every open window has re-homed its tabs. A window that
    /// opens LATER (the Emperor's second reopened window registers only when the first one's restore has
    /// released the shared UI thread) is not counted before it registers — a caller that needs a floor
    /// adds its own time minimum.
    /// </summary>
    /// <returns>The count; 0 when no window is restoring.</returns>
    size_t WindowsStillRestoring();

    /// <summary>
    /// Publishes the sessions whose saved tabs a window HOLDS (PERSISTENCE.md §16): refs its restore could not bring back
    /// and keeps in its record (TerminalPage::_RestoreWindowTabs; HeldTabRefs.h HeldSessionIds). It replaces whatever the
    /// window published before, so the window calls it again whenever its held set changes (a held tab came back, the
    /// window closed one of its refs' sessions elsewhere). While a session is in a live window's set the Telegram bot keeps
    /// its topic (<see cref="IsSessionHeldByAWindow"/>): without this, a start without Claude Code would delete the topic
    /// (and its history) of every tab the restore could not make.
    /// </summary>
    /// <param name="windowId">The window's id (the one it registered with). An empty id is ignored.</param>
    /// <param name="sessionIds">The held sessions; empty ids are skipped, and an empty list clears the window's entry.</param>
    /// <exception cref="std::bad_alloc">The set could not be built; the window's previous entry then stays.</exception>
    void NoteWindowHeldSessions(const std::wstring& windowId, const std::vector<std::wstring>& sessionIds);

    /// <summary>
    /// Whether a live window holds a saved tab of this session (<see cref="NoteWindowHeldSessions"/>). The Telegram bot reads
    /// it before it deletes a topic as "closed" (ServiceHooks::sessionHeld): a held session is not closed — its tab could not
    /// be made at this start, and it comes back when it can. Cheap: one lock and a lookup per live window.
    /// </summary>
    /// <param name="sessionId">The session id. An empty id is never held.</param>
    /// <returns>True when at least one live window holds it.</returns>
    /// <remarks>Never throws.</remarks>
    bool IsSessionHeldByAWindow(const std::wstring& sessionId) noexcept;

    // Agentmaster: UI-thread stall WATCHDOG (the 2026-08-14 RDP freeze's observability gap — the UI
    // thread ground for 20+ minutes while every engine lane logged normally, so hooks.log contained
    // no line SAYING the window was dead). Each window's UI lane stamps NoteUiHeartbeat from
    // _RunAgentLanesTickImpl once it is ON the UI thread (every ~2s scanner tick, dispatched as a
    // dispatcher item — so a beat PROVES dispatcher items are draining); a lazy background checker
    // logs [ui-stall] into hooks.log when a window that has beaten before goes 20s+ silent, re-logs
    // each minute, and logs the recovery with its duration. The checker thread starts on the FIRST
    // beat only — the standalone test harness / CLI (which link this TU but host no UI) never spawn
    // it. DropUiHeartbeat runs from UnregisterLiveWindow: a closing window stops beating by design
    // and must never be reported stalled.
    void NoteUiHeartbeat(const std::wstring& windowId);
    void DropUiHeartbeat(const std::wstring& windowId);

    // Agentmaster: UI-stall ESCALATION — rescue, then self-restart (the 2026-08-22 release freeze).
    // Dump-proven incident shape: during a machine-wide commit-exhaustion episode (192/249 GB
    // committed, in-process bad_allocs, the observer census degraded fleet-wide), XAML's
    // CoreMessaging dispatch delivery LATCHED DEAD for the process's single UI thread while the
    // Win32 message pump stayed perfectly alive — the UI thread sat idle in the Emperor's
    // GetMessageW, answered SENT messages (WM_NULL probes returned within 3s, IsHungAppWindow
    // FALSE), yet CoreDispatcher.RunAsync work was accepted-but-never-delivered for 18+ minutes
    // (~550 queued beats) and every window's XAML INPUT — which rides the same delivery — was dead
    // with it ("window stopped accepting clicks"). Plain re-enqueue can never revive that state
    // (the ~2s beats ARE re-enqueues; 550 of them changed nothing), so the watchdog escalates:
    //   1. RESCUE (>=45s observed, retried every 30s): the app-side rescuer SENDS a message to a
    //      per-window message-only HWND — sent messages are dispatched even while posted work is
    //      jammed, so reaching the handler PROVES the pump is alive — and the handler, ON the UI
    //      thread, attempts a CoreDispatcher.ProcessEvents drain of the backed-up queue.
    //   2. RESTART (>=180s observed + >=3 rescues + the LAST rescue proved the pump alive + EVERY
    //      beaten window stalled + AppSettings::uiStallAutoRestart + once per process): the
    //      registered restart handler logs + toasts + relaunches the app and terminates. A hard
    //      exit is the durability-designed path (open-windows.json keeps the full window set,
    //      sessions/drafts/records are autosaved), so restarting loses nothing — unlike a frozen
    //      window the user has to notice and kill by hand.
    // "Observed" spans are stamped by a RUNNING checker pass (firstObservedMs), never derived from
    // the beat's age alone — GetTickCount64 counts through standby, so a wake-from-sleep sees a
    // huge quiet span but zero OBSERVED span and can never restart-storm (the revived dispatcher
    // lands a beat within ~2s and clears the stall organically). Pump-DEAD stalls (the probe times
    // out — a genuinely blocked UI thread, e.g. mid-restore) are deliberately NEVER auto-restarted:
    // they may finish on their own, and Windows' own not-responding UX already covers them.
    // The registries are WinRT-free (std::function) so this TU keeps compiling in the harness/CLI.
    struct UiRescueOutcome
    {
        bool pumpAlive = false; // the sent probe reached the UI thread's wndproc within the timeout
        bool drainRan = false; // the ProcessEvents drain executed without throwing
    };
    enum class UiStallAction
    {
        None,
        Rescue,
        Restart,
    };
    struct UiStallEscalation // per-window ladder state (public so the harness can drive the decision)
    {
        uint64_t firstObservedMs = 0; // first checker PASS that saw this window stalled (0 = not yet)
        uint64_t lastRescueMs = 0; // when the last rescue attempt was dispatched
        int rescueAttempts = 0;
        bool lastPumpAlive = false; // the most recent rescue's probe verdict
    };
    inline constexpr uint64_t kUiStallDeclareMs = 20 * 1000; // a UI lane beats every ~2s; 20s of silence is a stall, not jitter
    inline constexpr uint64_t kUiStallRescueAfterMs = 45 * 1000;
    inline constexpr uint64_t kUiStallRescueRetryMs = 30 * 1000;
    inline constexpr uint64_t kUiStallRestartAfterMs = 180 * 1000;
    inline constexpr int kUiStallRestartMinRescues = 3;
    UiStallAction DecideUiStallAction(uint64_t nowMs, uint64_t quietMs, const UiStallEscalation& e, bool allWindowsStalled, bool restartEnabled, bool restartAlreadyFired) noexcept;

    // The LIMP guard: a drain can deliver the queued beats (the stall "recovers") while the
    // underlying delivery stays latched — the window then re-stalls, gets drained again, recovers
    // again... Each recovery resets the per-episode ladder, so without this the app would limp in
    // 45s-stall/drain/recover cycles forever and the restart tier could never fire. A recovery that
    // only happened AFTER rescues ran is counted per window; hitting
    // kUiStallMaxRescuedEpisodes of them inside kUiStallEpisodeWindowMs says the dispatcher is
    // limping, not healed => restart-worthy (same setting/debugger/handler gates). An ORGANIC
    // recovery (no rescues that episode) clears the history — the dispatcher healed itself.
    struct UiStallEpisodeHistory
    {
        int rescuedRecoveries = 0;
        uint64_t firstMs = 0; // when the counting window opened
    };
    inline constexpr uint64_t kUiStallEpisodeWindowMs = 10 * 60 * 1000;
    inline constexpr int kUiStallMaxRescuedEpisodes = 3;
    // Fold one drain-assisted recovery into the history; true => the limp bar is crossed.
    bool NoteUiStallRescuedRecovery(UiStallEpisodeHistory& h, uint64_t nowMs) noexcept;
    void RegisterUiStallRescuer(const std::wstring& windowId, std::function<UiRescueOutcome()> rescuer);
    void UnregisterUiStallRescuer(const std::wstring& windowId);
    void SetUiStallRestartHandler(std::function<void(const std::wstring& reason)> handler);

    // Agentmaster (UI_THREAD.md §19, LOGGING.md "[ui-latency]"): the LATENCY monitor, the watchdog's fine-grained sibling.
    // The watchdog above sees only stalls of 20 s or more (its beats ride the ~2.5 s sweep); the stalls a key press feels
    // last 50 ms to a few seconds, and on 2026-11-15 they left no line in hooks.log. A window registers a PING here — a
    // sent no-op message to a window its UI thread owns (the per-window rescue window) — and one engine thread checks
    // each UI thread every kUiLatencyCheckGapMs, times the round trip on a clock that skips sleep, and writes a
    // [ui-latency] summary for each minute that kept input waiting kUiLatencyStallMs or more, plus a line of its own
    // for each wait of kUiLatencyLongStallMs or more (UiLatency.h). Windows that share a UI thread are checked once.
    // Lazy like the watchdog: the thread starts at the first registration, so the harness and the CLI, which link this
    // TU and host no UI, never start it.
    //   The ping: called on the monitor thread with the timeout to wait. It must SEND (never post) to a window of the
    //   registering UI thread and answer Answered, TimedOut (no answer within the timeout: SendMessageTimeoutW fails
    //   with ERROR_TIMEOUT) or Failed (no measurement: the window is gone, ERROR_INVALID_WINDOW_HANDLE). Send with
    //   SMTO_NORMAL alone: SMTO_ABORTIFHUNG is documented to give up early on a thread that appears hung, which would
    //   hide the long stalls this measures. (A probe on Windows 11, 2026-11-15: to a message-only window whose thread
    //   IsHungAppWindow called hung, ABORTIFHUNG and ERRORONEXIT still waited for the answer, so that early return is
    //   not reliable either way; SMTO_NORMAL waits by definition.)
    using UiLatencyPing = std::function<UiPingResult(uint32_t timeoutMs)>;

    // Registers (or replaces) a window's latency ping and starts the monitor thread at the first registration.
    // Parameters:
    //   windowId   - the window's id (the key the watchdog uses too); empty is ignored.
    //   uiThreadId - GetCurrentThreadId() of the UI thread that owns the pinged window: windows that share a UI thread
    //                are checked once per round, through any one of their pings.
    //   ping       - the check (see UiLatencyPing). Held until UnregisterUiLatencyPing or DropUiHeartbeat.
    // Exceptions: std::bad_alloc while storing it. A thread that cannot be started is logged (Rule #18) and retried at
    //   the next registration; nothing is thrown.
    void RegisterUiLatencyPing(const std::wstring& windowId, uint32_t uiThreadId, UiLatencyPing ping);

    // Removes a window's latency ping. Call it BEFORE the pinged window is destroyed; a check already copied may still
    // send once to the destroyed window, which fails at once and counts as no measurement.
    // Parameters: windowId - the window's id. Never throws in practice (a map erase under a mutex).
    void UnregisterUiLatencyPing(const std::wstring& windowId);

    // Agentmaster (discard Manager-only windows): race-safe "may THIS window self-close because it is
    // now Manager-only?" Returns true (and reserves the close) iff more than one live Agentmaster window
    // would remain after it goes — counting live windows MINUS those that have already reserved a close
    // this tick (see closingWindowIds), so two windows that become Manager-only simultaneously on
    // different threads never both close and leave the app window-less. Returns false for the LAST
    // window, which then stays open (but discards its record so it isn't restored as Manager-only).
    bool ReserveManagerOnlyClose(const std::wstring& windowId);

    // Agentmaster (cross-window activate): register THIS window's activate sink (returns a
    // monotonic token; detach with UnregisterWindowActivateHandler — removing a stale token is a
    // no-op, the registry-token pattern). ActivateSessionInOtherWindows fans `sessionId` out to
    // every registered sink EXCEPT `sourceWindowId`'s (the caller already checked its own
    // _claudeTabs): exactly one window hosts a session's tab (cross-window moves evict the old
    // binding), so at most one sink acts; with no host anywhere (archived / mid-bind) every sink
    // misses and the call is a no-op, matching the old local-only behavior.
    uint64_t RegisterWindowActivateHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId)> handler);
    void UnregisterWindowActivateHandler(uint64_t token);
    void ActivateSessionInOtherWindows(const std::wstring& sessionId, const std::wstring& sourceWindowId);

    // Agentmaster (eager-init / "Activate All Tabs"): register THIS window's "wake all dormant tabs" sink
    // (monotonic token; detach with UnregisterActivateAllDormantHandler — removing a stale token is a
    // no-op, the registry-token pattern). ActivateAllDormantInOtherWindows fans the request out to every
    // registered sink EXCEPT `sourceWindowId`'s (the caller already woke its own tabs), so the Manager's
    // fleet-wide "Activate All Tabs" reaches every other open window; each sink hops to its own UI thread
    // and eager-inits its dormant controls. Snapshot-under-lock / invoke-outside, like the activate sink.
    uint64_t RegisterActivateAllDormantHandler(const std::wstring& windowId, std::function<void()> handler);
    void UnregisterActivateAllDormantHandler(uint64_t token);
    void ActivateAllDormantInOtherWindows(const std::wstring& sourceWindowId);

    // Agentmaster (COMMANDS.md — command actions): register THIS window's command-action sink
    // (monotonic token; detach with UnregisterCommandActionHandler — removing a stale token is a
    // no-op, the registry-token pattern). RaiseCommandActionInWindows fans (sessionId, command,
    // payload, args) out to EVERY registered sink — the fire originates on the engine's scanner
    // thread, so there is no source window to exclude; exactly one window hosts the session's tab,
    // so at most one sink acts (each hops to its own UI thread and checks its _claudeTabs; a miss
    // is a no-op). Commands: "handover"/"handover-here" (payload == the '|'-joined absolute md
    // path set; args == the typed command's <command-args> verbatim — the §6b per-message model +
    // title hints parse out of their leading words at action time, ParseHandoverArgsHints).
    uint64_t RegisterCommandActionHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId, const std::wstring& command, const std::wstring& payload, const std::wstring& args)> handler);
    void UnregisterCommandActionHandler(uint64_t token);
    void RaiseCommandActionInWindows(const std::wstring& sessionId, const std::wstring& command, const std::wstring& payload, const std::wstring& args = {});

    // Agentmaster (cross-window restart): register THIS window's restart sink (monotonic token; detach
    // with UnregisterWindowRestartHandler — removing a stale token is a no-op, the registry-token
    // pattern). RestartSessionInOtherWindows fans `sessionId` out to every registered sink EXCEPT
    // `sourceWindowId`'s (the caller already tried its own _claudeTabs): exactly one window hosts a
    // session's tab, so at most one sink acts; with no host anywhere (archived / mid-bind) every sink
    // misses and the call is a no-op. Used by the Triage Board / Explorer-tree "Restart session".
    // HOOKS.md "Interrupted turns": `turnChoice` rides along to the hosting window — the answer the caller got to
    // "continue the turn you interrupted?" (KeepInterrupted / Uninterrupt) or to "restart interrupted or
    // uninterrupted?" (StopContinuedTurn / LetTurnContinue), or Ask to let that window ask. The default keeps a
    // restart that never heard of the questions exactly as it was.
    uint64_t RegisterWindowRestartHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId, RestartTurnChoice turnChoice)> handler);
    void UnregisterWindowRestartHandler(uint64_t token);
    void RestartSessionInOtherWindows(const std::wstring& sessionId, const std::wstring& sourceWindowId, RestartTurnChoice turnChoice = RestartTurnChoice::KeepInterrupted);

    // Agentmaster (cross-window "Close ▸ Of Same Folder"): register THIS window's close-session sink
    // (monotonic token; detach with UnregisterWindowCloseSessionHandler — removing a stale token is a
    // no-op, the registry-token pattern). CloseSessionInOtherWindows fans `sessionId` out to every
    // registered sink EXCEPT `sourceWindowId`'s (the caller already closed the tabs IT hosts): exactly
    // one window hosts a session's tab, so at most one sink acts; with no host anywhere the call is a
    // no-op. The receiving window closes the tab WITHOUT its own confirm — the initiating window's
    // "Close N sessions in this folder?" dialog already covered the whole batch.
    uint64_t RegisterWindowCloseSessionHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId)> handler);
    void UnregisterWindowCloseSessionHandler(uint64_t token);
    void CloseSessionInOtherWindows(const std::wstring& sessionId, const std::wstring& sourceWindowId);

    // Agentmaster (cross-window "Deactivate ▸ Of Same Folder"): register THIS window's park-session sink.
    // Each window registers one at engine init, so a folder-scoped Deactivate started in another window
    // can reach the session tabs this window hosts. The registry-token pattern: keep the returned token
    // and pass it to UnregisterWindowDeactivateSessionHandler at teardown (Rule #10).
    //   windowId — the registering window's id; DeactivateSessionInOtherWindows skips the sink whose
    //              windowId equals its sourceWindowId.
    //   handler  — called with a session id from ANY thread; it must marshal to its own UI thread, park
    //              the session's tab when this window hosts it, and do nothing on a miss. It must not throw.
    //   returns  — a non-zero token, or 0 when `handler` is empty (nothing was registered).
    //   throws   — std::bad_alloc on allocation failure; std::system_error if the mutex cannot be locked.
    uint64_t RegisterWindowDeactivateSessionHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId)> handler);

    // Agentmaster (cross-window "Deactivate ▸ Of Same Folder"): detach the sink a
    // RegisterWindowDeactivateSessionHandler call returned. Call it from the window's teardown; a sink left
    // behind keeps receiving fan-outs for a window that no longer exists.
    //   token  — the token to remove. 0 and a token that was already removed are no-ops.
    //   throws — std::system_error if the mutex cannot be locked.
    void UnregisterWindowDeactivateSessionHandler(uint64_t token);

    // Agentmaster (cross-window "Deactivate ▸ Of Same Folder"): ask every OTHER window to park
    // `sessionId`'s tab. Exactly one window hosts a session's tab, so at most one sink acts; with no host
    // anywhere (an archived session, a session still binding, an external one) every sink misses and the
    // call does nothing. Fire-and-forget: it returns before any window has parked anything, and it reports
    // no result — the hosting window logs its own [nav] deactivate-begin / deactivate-done pair.
    // ⚠ No confirmation happens on the receiving side, and a turn in progress there is cut off, exactly as
    // for a park in the initiating window.
    //   sessionId      — the session to park; an empty id is a no-op.
    //   sourceWindowId — the calling window, whose own sink is skipped (it already handled its own tabs).
    //   throws         — std::bad_alloc on allocation failure; std::system_error if the mutex cannot be
    //                    locked; anything a sink throws (a sink must not throw).
    void DeactivateSessionInOtherWindows(const std::wstring& sessionId, const std::wstring& sourceWindowId);

    /// <summary>
    /// Agentmaster (MESSAGING.md §8.2): register THIS window's session-action sink — the receiving half of a
    /// remote surface's window-hosted actions (start a dormant tab, read its screen, mark it unread, rename it,
    /// repaint its tag badges or favorite marker). The registry-token pattern: keep the token for
    /// UnregisterWindowSessionActionHandler at teardown (Rule #10).
    /// </summary>
    /// <param name="windowId">The registering window's id.</param>
    /// <param name="handler">Called from ANY thread with (sessionId, action, arg, reply); it must marshal to its own
    /// UI thread, act only when this window hosts the session, call `reply` (which may be empty) with the action's
    /// text answer when it acted and the action has one, and must not throw.</param>
    /// <returns>A non-zero token, or 0 when `handler` is empty.</returns>
    /// <exception cref="std::bad_alloc">If the sink list cannot grow.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    uint64_t RegisterWindowSessionActionHandler(const std::wstring& windowId, std::function<void(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, std::function<void(std::wstring)> reply)> handler);

    /// <summary>Agentmaster (MESSAGING.md §8.2): detach a session-action sink; 0 and a removed token are no-ops.</summary>
    /// <param name="token">The token RegisterWindowSessionActionHandler returned.</param>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    void UnregisterWindowSessionActionHandler(uint64_t token);

    /// <summary>
    /// Agentmaster (MESSAGING.md §8.2): ask every window to run `action` on `sessionId`'s tab. Exactly one window
    /// hosts a session's tab, so at most one sink acts and calls `reply`; with no host anywhere nothing is called —
    /// a caller that needs an answer must time out on its own. Fire-and-forget; sinks run OUTSIDE the lock.
    /// </summary>
    /// <param name="sessionId">The session; empty is a no-op.</param>
    /// <param name="action">The action word ("start", "screen", "markunread", "rename", "refresh-tags", "refresh-favorite").</param>
    /// <param name="arg">The action's argument (the new title for "rename"; "" otherwise).</param>
    /// <param name="reply">The answer sink (may be empty); called by the host, on its UI thread.</param>
    /// <exception cref="std::bad_alloc">If the sink snapshot cannot be allocated.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    void RequestSessionActionInWindows(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, std::function<void(std::wstring)> reply);

    /// <summary>
    /// Agentmaster (MESSAGING.md §5.4 / §8.2 / §21.23): register THIS window's launch sink — "open this session (resume /
    /// fork / new) as a background tab in my strip, and say what came of it". The registry-token pattern
    /// (UnregisterWindowLaunchHandler at teardown, Rule #10).
    /// </summary>
    /// <param name="windowId">The registering window's id.</param>
    /// <param name="handler">Called from ANY thread with (request, reply). It must hand the request to its own UI thread and
    /// return true — the reply is then due exactly once, with the launch's RemoteLaunchOutcome — or return false (or throw)
    /// when it cannot (a dispatcher that refuses the work item): the reply is then never called and the engine asks the next
    /// window. It must not block.</param>
    /// <returns>A non-zero token, or 0 when `handler` is empty.</returns>
    /// <exception cref="std::bad_alloc">If the sink list cannot grow.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    uint64_t RegisterWindowLaunchHandler(const std::wstring& windowId, std::function<bool(const RemoteLaunchRequest& request, RemoteLaunchReply reply)> handler);

    /// <summary>
    /// Agentmaster (MESSAGING.md §21.23): RegisterWindowLaunchHandler on a given Engine — the seam the m5 suite drives with a
    /// local Engine (no window, no shared engine). The app calls the SharedEngine() form above.
    /// </summary>
    /// <param name="e">The engine whose launch sinks to extend.</param>
    /// <param name="windowId">The registering window's id.</param>
    /// <param name="handler">As RegisterWindowLaunchHandler's.</param>
    /// <returns>A non-zero token, or 0 when `handler` is empty.</returns>
    /// <exception cref="std::bad_alloc">If the sink list cannot grow.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    uint64_t RegisterWindowLaunchHandlerIn(Engine& e, const std::wstring& windowId, std::function<bool(const RemoteLaunchRequest& request, RemoteLaunchReply reply)> handler);

    /// <summary>Agentmaster (MESSAGING.md §8.2): detach a launch sink; 0 and a removed token are no-ops.</summary>
    /// <param name="token">The token RegisterWindowLaunchHandler returned.</param>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    void UnregisterWindowLaunchHandler(uint64_t token);

    /// <summary>Agentmaster (MESSAGING.md §21.23): UnregisterWindowLaunchHandler on a given Engine (the m5 suite's seam).</summary>
    /// <param name="e">The engine whose launch sinks to shrink.</param>
    /// <param name="token">The token RegisterWindowLaunchHandlerIn returned; 0 and a removed token are no-ops.</param>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    void UnregisterWindowLaunchHandlerIn(Engine& e, uint64_t token);

    /// <summary>
    /// Agentmaster (MESSAGING.md D27 / §21.23): open a session into ONE window — the most recently activated one
    /// (NoteWindowActivated), else the other windows in registration order (a window whose sink cannot take the request is
    /// skipped) — and hand the launch's ANSWER to `reply`: the session the new tab hosts, or why nothing opened. §21.25: a
    /// request that names its window (RemoteLaunchRequest::windowId — the new-thread wizard's window step) is offered to THAT
    /// window only; when it is not registered any more (it closed since the census), nothing opens and this returns false.
    /// </summary>
    /// <param name="request">What to open.</param>
    /// <param name="reply">The answer's receiver (may be empty: the launch still runs, its answer is dropped). Called EXACTLY
    /// ONCE when this returns true: by the window when it acted, or by the engine with WindowClosed when the window dropped
    /// the request without running it (the last copy of the reply died unanswered). From ANY thread, possibly before this
    /// returns — see RemoteLaunchReply. Never called when this returns false.</param>
    /// <returns>True when a window took the request; false when no window could (none registered, or every sink refused or
    /// threw): nothing opened, and no answer follows.</returns>
    /// <exception cref="std::bad_alloc">If the sink copy or the answer's state cannot be allocated.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    /// <remarks>
    /// Before §21.23 this was fire-and-forget: it answered true as soon as a window had a sink, the sink answered nothing,
    /// and a launch the window refused (no claude.exe, a refused preset — each shown as a dialog on the PC, where nobody may
    /// be) reached the phone only as a 3-minute timeout, or never. A sink that throws is logged (Rule #18) and counts as a
    /// refusal, so the next window is tried.
    /// </remarks>
    bool RequestLaunchInWindow(const RemoteLaunchRequest& request, RemoteLaunchReply reply);

    /// <summary>Agentmaster (MESSAGING.md §21.23): RequestLaunchInWindow on a given Engine (the m5 suite's seam).</summary>
    /// <param name="e">The engine whose launch sinks to use.</param>
    /// <param name="request">What to open.</param>
    /// <param name="reply">As RequestLaunchInWindow's.</param>
    /// <returns>As RequestLaunchInWindow's.</returns>
    /// <exception cref="std::bad_alloc">If the sink copy or the answer's state cannot be allocated.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    bool RequestLaunchInWindowIn(Engine& e, const RemoteLaunchRequest& request, RemoteLaunchReply reply);

    /// <summary>
    /// Agentmaster (MESSAGING.md D27): record that `windowId` was just activated (brought to the foreground) — the
    /// window a remote launch opens into. Called by every TerminalPage from its WindowActivated seam. Never throws.
    /// </summary>
    /// <param name="windowId">The activated window's id; empty is ignored.</param>
    void NoteWindowActivated(const std::wstring& windowId) noexcept;

    /// <summary>
    /// Agentmaster (SESSIONS.md §9.14): register THIS window's agent-tool sink — the receiving half of the AI search's
    /// window and tab tools (list the strip, open a resumed / forked session at a chosen place, park one tab). The
    /// registry-token pattern: keep the token for UnregisterWindowAgentToolHandler at teardown (Rule #10).
    /// </summary>
    /// <param name="windowId">The registering window's id; RunWindowTool targets a window by it.</param>
    /// <param name="handler">Called from ANY thread with (request, reply). It must marshal to its own UI thread, act,
    /// call `reply` exactly once — with handled == false when the request is not this window's business (a Deactivate
    /// of a session another window hosts) — and must not throw. A handler that never replies costs its caller the
    /// whole timeout.</param>
    /// <returns>A non-zero token, or 0 when `handler` is empty (nothing was registered).</returns>
    /// <exception cref="std::bad_alloc">If the sink list cannot grow.</exception>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    uint64_t RegisterWindowAgentToolHandler(const std::wstring& windowId, std::function<void(const WindowToolRequest& request, std::function<void(WindowToolOutcome)> reply)> handler);

    /// <summary>Agentmaster (SESSIONS.md §9.14): detach an agent-tool sink; 0 and a removed token are no-ops.</summary>
    /// <param name="token">The token RegisterWindowAgentToolHandler returned.</param>
    /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
    void UnregisterWindowAgentToolHandler(uint64_t token);

    /// <summary>
    /// Agentmaster (SESSIONS.md §9.14): every window's tab strip, for the AI search's `list` tool and for its window
    /// choice. Sends a Census request to every registered window and waits for their answers.
    /// </summary>
    /// <param name="timeoutMs">How long to wait for the slowest window. A window whose UI thread is busy longer is left
    /// out of the answer (the tool then names fewer windows than are open — better than a model that waits on a
    /// wedged window).</param>
    /// <returns>The windows that answered, in registration (= creation) order, the last-activated one flagged
    /// (WindowCensus::lastActive). Empty when no window is registered or none answered in time.</returns>
    /// <exception cref="std::bad_alloc">If the answers cannot be allocated.</exception>
    /// <exception cref="std::system_error">If a mutex cannot be locked.</exception>
    /// <remarks>⚠ Never call it on a window's UI thread: the windows answer on that thread, so the call would wait out
    /// its whole timeout and then return nothing. The AI search calls it on the SDK's reader thread.</remarks>
    std::vector<WindowCensus> CollectWindowCensus(uint32_t timeoutMs);

    /// <summary>
    /// Agentmaster (SESSIONS.md §9.14): run one request (Census, Resume, Fork) in ONE window and wait for its answer —
    /// the AI search's `resume` and `fork` tools after the model (or the user) chose the window.
    /// </summary>
    /// <param name="windowId">The target window's id (WindowCensus::windowId).</param>
    /// <param name="request">What to do there.</param>
    /// <param name="timeoutMs">How long to wait for the window's answer.</param>
    /// <returns>The window's outcome; nullopt when no such window is registered (it closed meanwhile) or it did not
    /// answer in time — the caller must then not assume that nothing happened: a late open still lands.</returns>
    /// <exception cref="std::bad_alloc">If the answer cannot be allocated.</exception>
    /// <exception cref="std::system_error">If a mutex cannot be locked.</exception>
    /// <remarks>⚠ Never on a UI thread (see CollectWindowCensus).</remarks>
    std::optional<WindowToolOutcome> RunWindowTool(const std::wstring& windowId, const WindowToolRequest& request, uint32_t timeoutMs);

    /// <summary>
    /// Agentmaster (SESSIONS.md §9.14): run a request in every window and return the answer of the one that HOSTS the
    /// request's session (handled == true) — the AI search's `deactivate` tool. Exactly one window hosts a session's
    /// tab, so at most one answer is handled; the wait ends at that answer, or when every window said "not mine".
    /// </summary>
    /// <param name="request">What to do (a Deactivate with its sessionId).</param>
    /// <param name="timeoutMs">How long to wait for the host's answer.</param>
    /// <returns>The host's outcome; nullopt when no window hosts the session's tab or none answered in time.</returns>
    /// <exception cref="std::bad_alloc">If the answers cannot be allocated.</exception>
    /// <exception cref="std::system_error">If a mutex cannot be locked.</exception>
    /// <remarks>⚠ Never on a UI thread (see CollectWindowCensus).</remarks>
    std::optional<WindowToolOutcome> RunWindowToolOnHost(const WindowToolRequest& request, uint32_t timeoutMs);

    // Agentmaster (cross-window tab DOCKING): register THIS window as a dock TARGET — its top-level
    // HWND + a probe ("is this screen point over MY tab-strip row, and at which insertion slot?";
    // Preview mode also lights the target's own insertion caret, HideCaret clears it). Monotonic
    // token; detach with UnregisterWindowDockTarget (a stale token is a no-op, the registry-token
    // pattern). FindWindowDockProbe resolves the top-level HWND under a drag's cursor to the
    // registered probe (empty when unknown — a foreign process's window, or the caller excluded its
    // own): returned BY COPY, invoked outside the lock. Same-thread by architecture (one Emperor UI
    // thread); the probe self-guards, answering a MISS on any failure.
    uint64_t RegisterWindowDockTarget(const std::wstring& windowId, void* topLevelHwnd, std::function<DockProbeResult(long, long, DockProbeMode)> probe);
    void UnregisterWindowDockTarget(uint64_t token);
    std::function<DockProbeResult(long, long, DockProbeMode)> FindWindowDockProbe(void* topLevelHwnd);

    // Agentmaster (cross-window settings broadcast): register THIS window's settings sink (monotonic
    // token; detach with UnregisterSettingsChangedHandler — removing a stale token is a no-op, the
    // registry-token pattern). BroadcastSettingsChanged fans the merged AppSettings out to every
    // registered sink EXCEPT `sourceWindowId`'s (the source window already applied + persisted it), so a
    // GLOBAL settings change — the cog Save, or the Explorer-Tree / Triage-Board sort toggle — reaches
    // every OTHER open window LIVE instead of only on its next launch. Each sink marshals onto its own
    // window's UI thread; snapshot-under-lock / invoke-outside, like ActivateSessionInOtherWindows.
    uint64_t RegisterSettingsChangedHandler(const std::wstring& windowId, std::function<void(const AppSettings& settings)> handler);
    void UnregisterSettingsChangedHandler(uint64_t token);
    void BroadcastSettingsChanged(const AppSettings& settings, const std::wstring& sourceWindowId);

    /// <summary>
    /// Agentmaster (taskbar unread badge; NOTIFICATIONS.md section 8): how many DISTINCT sessions the windows' published
    /// unread sets hold together — the number on the taskbar button.
    /// </summary>
    /// <param name="unreadByWindow">windowId -> that window's unread session ids (any order, duplicates tolerated).</param>
    /// <returns>The size of the union; empty ids are not counted.</returns>
    /// <remarks>
    /// A UNION, not a sum: a tab being dragged to another window can sit in both windows' sets for a flash tick (the
    /// source prunes it on its next 600 ms tick), and it is still one unread session. Pure; exported for the harness.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the scratch id list cannot be allocated.</exception>
    uint32_t CountDistinctUnreadSessions(const std::map<std::wstring, std::vector<std::wstring>>& unreadByWindow);

    /// <summary>
    /// Agentmaster (taskbar unread badge): REPLACE this window's unread-session set in the process-wide census, and
    /// tell every registered count sink when the union's size changed. Called by a TerminalPage whenever its flash /
    /// Mark-Unread sets change, and with an EMPTY set from ~TerminalPage so a closed window stops counting.
    /// </summary>
    /// <param name="windowId">The publishing window's id (its WindowRecord id).</param>
    /// <param name="sessionIds">The window's unread session ids; normalized here (empties dropped, sorted, deduped).</param>
    /// <remarks>
    /// Never throws: callable from a destructor running on a pool thread (the fire_and_forget teardown class — see
    /// CLAUDE.md), so any failure is logged (Rule #18) and dropped. Sinks run OUTSIDE the census lock, each in its own
    /// try, so one dead window's dispatcher can't stop the rest; a change logs one "[unread] N -> M" hooks.log line.
    /// </remarks>
    void PublishWindowUnreadSessions(const std::wstring& windowId, std::vector<std::wstring> sessionIds) noexcept;

    /// <summary>
    /// Agentmaster (taskbar unread badge): the census's current count — what a sink should paint. A sink reads THIS at
    /// apply time rather than trusting the value it was called with, so out-of-order dispatcher hops can't regress it.
    /// </summary>
    /// <returns>The distinct unread-session count across every window.</returns>
    uint32_t CurrentUnreadCount() noexcept;

    /// <summary>
    /// Agentmaster (side panel status icon, SIDE_PANEL.md §2g): the union of the windows' published unread sets as a
    /// SORTED, deduplicated id list — the sessions whose tab's red flash ring is up right now, whichever window hosts the
    /// tab. Pure; exported for the harness. CountDistinctUnreadSessions is this list's size.
    /// </summary>
    /// <param name="unreadByWindow">windowId -> that window's unread session ids (any order, duplicates tolerated).</param>
    /// <returns>The ids, sorted ascending (std::wstring's operator&lt;), each once; empty ids are left out.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    std::vector<std::wstring> UnreadSessionUnion(const std::map<std::wstring, std::vector<std::wstring>>& unreadByWindow);

    /// <summary>
    /// Agentmaster (side panel status icon, SIDE_PANEL.md §2g): WHICH sessions the census counts as unread right now (the
    /// union above, read under the census lock). The side panel's cards ring for exactly these — a card in a GLOBAL list
    /// shows another window's session, whose flash state only that window's page holds, and every page publishes it here.
    /// Read it at apply time, like the count: the census sinks carry only a count.
    /// </summary>
    /// <returns>The sorted, deduplicated unread session ids; empty when nothing is unread.</returns>
    /// <remarks>
    /// Never throws: an allocation failure is logged (Rule #18) and answers EMPTY — the cards then show no ring until the
    /// next read, the honest degradation for a cosmetic copy of the tab's alert (the tab's own ring is unaffected).
    /// </remarks>
    std::vector<std::wstring> CurrentUnreadSessionIds() noexcept;

    /// <summary>
    /// Agentmaster (taskbar unread badge): register THIS window's count sink, the registry-token pattern of the other
    /// window sinks. Every census change is fanned out to EVERY sink (the source window included: its own taskbar
    /// button needs the new number too).
    /// </summary>
    /// <param name="windowId">The registering window's id (diagnostics only).</param>
    /// <param name="handler">Called with the new count, on the publishing thread; it must marshal to its own UI thread.</param>
    /// <returns>A monotonic token for UnregisterUnreadCountHandler; 0 for an empty handler.</returns>
    /// <exception cref="std::bad_alloc">If the sink list cannot grow.</exception>
    uint64_t RegisterUnreadCountHandler(const std::wstring& windowId, std::function<void(uint32_t count)> handler);

    /// <summary>Agentmaster (taskbar unread badge): detach a count sink (Rule #10); a stale or 0 token is a no-op.</summary>
    /// <param name="token">The token RegisterUnreadCountHandler returned.</param>
    void UnregisterUnreadCountHandler(uint64_t token) noexcept;

    // M10 Increment 3 (recover button). A saved window record that is NOT currently open, paired with
    // its `-s <idx>` (its index in the canonical sorted LoadWindowRecords order) so the Manager can
    // reopen it the same way the Emperor does at startup (wt -w -1 -s <idx>). See PERSISTENCE.md §13.5.
    // Records with NO tab refs (a window that held only the Manager tab) are EXCLUDED — reopening one
    // reconstructs exactly what "+ new window" gives, so it is never offered; UnregisterLiveWindow
    // additionally DELETES such a record on a mid-session close (the last window out keeps its —
    // possibly empty — record: it is the open-at-exit snapshot the next launch claims for geometry).
    struct RecoverableWindow
    {
        int index{ 0 };
        WindowRecord record;
    };
    std::vector<RecoverableWindow> RecoverableWindows();

    // Agentmaster (test seam — the SessionStore `...In` idiom): the window-record / manifest /
    // reserve primitives above, parameterized on the Engine INSTANCE. The public functions delegate
    // here with SharedEngine(); the standalone harness (tests/run-m5-tests.bat links Engine.cpp)
    // pins the PERSISTENCE.md §13.5 / Rule #16 invariants — claim-by-id vs front-pop, the
    // open-at-exit manifest's skip-empty rule, the reclaimable pool, Manager-only record deletion,
    // ReserveManagerOnlyClose's last-window count — on a LOCAL Engine value, because
    // SharedEngine()'s first access wires + STARTS the bridge/observer/scheduler (in the test
    // process the bridge would collide with the harness's own HooksBridge round-trip on the same
    // `\\.\pipe\agentmaster.<pid>` name). Production code keeps calling the SharedEngine() forms.
    std::optional<WindowRecord> ClaimWindowRecordIn(Engine& e);
    std::optional<WindowRecord> ClaimWindowRecordIn(Engine& e, const std::wstring& windowId);
    void RegisterLiveWindowIn(Engine& e, const std::wstring& windowId);
    void UnregisterLiveWindowIn(Engine& e, const std::wstring& windowId);
    std::vector<std::wstring> LiveWindowIdsIn(Engine& e);
    void NoteWindowRestoreDoneIn(Engine& e, const std::wstring& windowId);
    size_t WindowsStillRestoringIn(Engine& e);
    void NoteWindowHeldSessionsIn(Engine& e, const std::wstring& windowId, const std::vector<std::wstring>& sessionIds);
    bool IsSessionHeldByAWindowIn(Engine& e, const std::wstring& sessionId) noexcept;
    bool ReserveManagerOnlyCloseIn(Engine& e, const std::wstring& windowId);
    std::vector<RecoverableWindow> RecoverableWindowsIn(Engine& e);
    // The taskbar unread census on a LOCAL Engine (tests_taskbar.cpp): same contracts as the SharedEngine() forms above.
    void PublishWindowUnreadSessionsIn(Engine& e, const std::wstring& windowId, std::vector<std::wstring> sessionIds) noexcept;
    uint32_t CurrentUnreadCountIn(Engine& e) noexcept;
    std::vector<std::wstring> CurrentUnreadSessionIdsIn(Engine& e) noexcept;
    uint64_t RegisterUnreadCountHandlerIn(Engine& e, const std::wstring& windowId, std::function<void(uint32_t count)> handler);
    void UnregisterUnreadCountHandlerIn(Engine& e, uint64_t token) noexcept;
    // The AI search's window-tool fan-outs on a LOCAL Engine (tests_tabtools.cpp): same contracts as the SharedEngine()
    // forms above (RegisterWindowAgentToolHandler ... RunWindowToolOnHost). The test registers fake windows whose
    // sinks answer on another thread, late, twice or never, and pins the waits, the order and the host rule.
    uint64_t RegisterWindowAgentToolHandlerIn(Engine& e, const std::wstring& windowId, std::function<void(const WindowToolRequest& request, std::function<void(WindowToolOutcome)> reply)> handler);
    void UnregisterWindowAgentToolHandlerIn(Engine& e, uint64_t token);
    std::vector<WindowCensus> CollectWindowCensusIn(Engine& e, uint32_t timeoutMs);
    std::optional<WindowToolOutcome> RunWindowToolIn(Engine& e, const std::wstring& windowId, const WindowToolRequest& request, uint32_t timeoutMs);
    std::optional<WindowToolOutcome> RunWindowToolOnHostIn(Engine& e, const WindowToolRequest& request, uint32_t timeoutMs);
}
