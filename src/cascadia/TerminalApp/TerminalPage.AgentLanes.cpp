// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (UI_THREAD.md §20e, item 2): THE TAB LANES ON A WORKER.
//
// Every liveness tick (the shared SessionScanner's, ~2.5 s) used to run four lanes on each window's UI thread: the reconcile
// (bind the sessions whose hosting ConPTY is one of ours), the Fleet Observer probe (publish the window's tab roster, then
// bind through the observer's correlation table), the liveness sweep (archive a session whose claude is gone, reconcile the
// started flag) and the pending-input scan (the unsent drafts). Each walked every tab's panes, formatted each connection's
// GUID and copied registry records per tab: at ~960 tabs, ~10 ms/s of the UI thread and ~75 stretches of 40 ms or more per
// 15 minutes, every one of them a delay for a key press in every window (production 0.8.0.21, 2026-12-04, UI_THREAD.md §20e).
// The owner's pick among five ways: "Move the lanes to a worker".
//
// One tick now (_RunAgentLanesTickImpl):
//   1. UI thread, cheap: the heartbeat and the note belt; the TAB TABLE brought up to date (_LaneRefreshTable: only the tabs an
//      event marked; all of them after a structural change and every 30 s — a connection's token is formatted once and kept
//      while the same connection object stays); one pass over _claudeTabs (the bound sessions, their tab keys and whether the
//      reconcile would call them set up); the probe's tab list for the bind pass.
//   2. Worker: the panes' connection states (an atomic in the connection) and the ConPTY shell pids; the registry's shared
//      lean copies (SharedLiveForCards — no per-tab copy); the decisions (AgentMaster/TabLanes.h, the old rules): started
//      changes, deaths, adoption candidates, the pending scan's sorting; the roster published to the observer.
//   3. UI thread, rare: only what changed is applied, and every binding, archive, started change and box-state change is
//      checked against the LIVE tab first (a fresh walk of that one tab, the controls' own states) — a stale table can delay
//      an action by a tick or two, never cause a wrong one. Not-started tabs' dots are painted only when they change (and all
//      of them every 30 s, the belt for a recolor nobody repainted); started tabs keep their old per-tab read on this thread.
//   4. The probe's 300-ms settle and its copies of the observer's tables (and the two maps built from them) on the worker,
//      then the bind pass on the UI thread (_ObserverProbeBindPass, the old pass).
// The worker never touches a Tab, a control or XAML: it gets plain values and agile connection references, and the tick's
// frame ends on the UI thread, so the last reference to anything UI-bound is released there.

#include "pch.h"
#include "TerminalPage.h"

#include "../../types/inc/utils.hpp" // GuidToPlainString — a connection's WT_SESSION
#include "AgentCatchLog.h" // AgentLogCaughtException (Rule #18)
#include "AgentClaudeTabIndex.h" // the bind pass's tab -> bound session index (UI_THREAD.md §19)
#include "AgentManagerContent.h" // SetExternalClaudes — the External census on the Agent Manager page
#include "AgentTabOverlay.h" // the bind pass hides a pruned observe badge (_pendingOverlays' overlays)
#include "Tab.h" // _GetTabImpl's Tab — GetRootPane, ClearAgentToolTip
#include "AgentMaster/Activity.h" // CorrelationRow / TabActivityRow / ExternalClaudeRow / TabRosterEntry
#include "AgentMaster/ClaudeSpawn.h" // AppendStateLog, ShortId
#include "AgentMaster/Engine.h" // NoteUiHeartbeat — the UI lane's beat for the [ui-stall] watchdog
#include "AgentMaster/FleetDb.h" // PersistFleetNow — the archive's commit, the draft belt
#include "AgentMaster/PendingPaste.h" // FindPasteMarkers — the started read's cheap pre-check
#include "AgentMaster/Persistence.h" // DirColorIndex / LoadDirColorIndex — one folder-color snapshot per tick
#include "AgentMaster/ProcessObserver.h" // PublishRoster / Correlation / Activity / External
#include "AgentMaster/SessionRegistry.h"
#include "AgentMaster/TabLanes.h"

#include <chrono>
#include <optional>
#include <unordered_map>
#include <unordered_set>

using namespace winrt;
using namespace winrt::Microsoft::Terminal;
using namespace winrt::Microsoft::Terminal::Control;
using namespace winrt::Microsoft::Terminal::TerminalConnection;

namespace
{
    /// <summary>
    /// Unix-ms "now" (the registry's clock): the started read's draft-store and save throttles (the clock the code used in
    /// TerminalPage.AgentObserver.cpp, whose helper of this name is local to that file).
    /// </summary>
    /// <returns>Milliseconds since the Unix epoch.</returns>
    int64_t TtNowMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    /// <summary>How long the tab table may go without a full walk: the belt for a pane or connection change no event marked.</summary>
    constexpr int64_t kLaneFullRefreshMs = 30000;

    /// <summary>How often every not-started tab's dots are painted again, changed or not: the belt for a recolor that missed them.</summary>
    constexpr int64_t kLaneDotsFullMs = 30000;

    /// <summary>The probe's settle: a roster publish wakes the observer's survey, and its answer is read this long after.</summary>
    constexpr auto kProbeSettle = std::chrono::milliseconds(300);

    /// <summary>A TerminalConnection state as the pure rules spell it (the two enums share their values).</summary>
    /// <param name="state">The connection's state.</param>
    /// <returns>The same value as a TabLanes::ConnState.</returns>
    ::Agentmaster::TabLanes::ConnState ToLaneState(ConnectionState state) noexcept
    {
        return static_cast<::Agentmaster::TabLanes::ConnState>(static_cast<int32_t>(state));
    }
}

namespace winrt::TerminalApp::implementation
{
    // The tab table's identity of a tab: the ABI pointer of its projection. Stable while the Tab lives — and every tab in
    // _tabs lives. An address reused by a NEW tab arrives with a _tabs change, which walks the whole table again, so a key
    // never carries a dead tab's panes past one refresh.
    //   tab     - the tab (null allowed).
    //   returns - the key; 0 for null.
    uint64_t TerminalPage::_LaneKey(const TerminalApp::Tab& tab) noexcept
    {
        return tab ? static_cast<uint64_t>(reinterpret_cast<uintptr_t>(winrt::get_abi(tab))) : 0;
    }

    // A structural change (a tab added, removed or moved: _tabs' VectorChanged) or a swap that replaced a pane's content or a
    // control's connection: the next tick walks every tab. Cheap (a flag), so the rare events that call it need no precision.
    void TerminalPage::_LaneMarkAllDirty() noexcept
    {
        _laneAllDirty = true;
    }

    // One tab's panes changed (its ActivePaneChanged: a split, a pane closed or focused): the next tick walks this tab again.
    //   tab - the tab (null ignored).
    void TerminalPage::_LaneMarkTabDirty(const TerminalApp::Tab& tab) noexcept
    {
        if (!tab)
        {
            return;
        }
        try
        {
            _laneDirtyTabKeys.insert(_LaneKey(tab));
        }
        catch (...)
        {
            _laneAllDirty = true; // an allocation that failed: walk everything at the next tick instead
        }
    }

    // A tab's TERMINAL panes, in Pane::WalkTree order (the order every lane used), for the tab table. A pane's token is reused
    // from `previous` when its connection is the same object, so a GUID is formatted once per connection, not once per tick.
    //   tab      - the tab; a tab with no implementation or root pane yields no pane.
    //   previous - the tab's last entry (null: none), for the token and shell-pid reuse.
    //   returns  - the panes; a control without a connection is listed with a null connection (it reads Closed).
    //   throws   - what the pane walk's WinRT calls throw (a control torn down mid-walk); the caller contains it.
    std::vector<TerminalPage::AgentLanePane> TerminalPage::_LaneWalkTab(const TerminalApp::Tab& tab, const std::vector<AgentLanePane>* previous)
    {
        std::vector<AgentLanePane> panes;
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return panes;
        }
        const auto root = tabImpl->GetRootPane();
        if (!root)
        {
            return panes;
        }
        root->WalkTree([&](auto&& pane) {
            const auto content = pane->GetContent();
            if (!content)
            {
                return;
            }
            const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
            if (!term)
            {
                return;
            }
            const auto ctrl = term.GetTermControl();
            if (!ctrl)
            {
                return;
            }
            AgentLanePane p;
            p.connection = ctrl.Connection();
            if (p.connection)
            {
                if (previous)
                {
                    for (const auto& q : *previous)
                    {
                        if (q.connection == p.connection)
                        {
                            p.tokenLower = q.tokenLower;
                            p.shellPid = q.shellPid;
                            break;
                        }
                    }
                }
                if (p.tokenLower.empty())
                {
                    p.tokenLower = ::Agentmaster::TabLanes::LowerAscii(::Microsoft::Console::Utils::GuidToPlainString(p.connection.SessionId()));
                }
            }
            panes.push_back(std::move(p));
        });
        return panes;
    }

    // Bring the tab table up to date with _tabs: an entry per tab in _tabs' order; a tab walked again only when an event
    // marked it (or every tab: a structural change, a swap, or 30 s since the last full walk); every other entry kept as is.
    // UI thread. A tab whose walk throws keeps an empty entry for this tick (its lanes then see no terminal, which never
    // archives and never flips a flag) and is walked again at the next one.
    void TerminalPage::_LaneRefreshTable()
    {
        const auto now = static_cast<int64_t>(::GetTickCount64());
        const bool full = _laneAllDirty || now - _laneFullRefreshMs >= kLaneFullRefreshMs;
        std::unordered_map<uint64_t, size_t> oldIndex;
        oldIndex.reserve(_laneTabs.size());
        for (size_t i = 0; i < _laneTabs.size(); ++i)
        {
            oldIndex.emplace(_laneTabs[i].key, i);
        }
        std::vector<AgentLaneTab> next;
        next.reserve(_tabs.Size());
        bool walkFailed = false;
        for (const auto& t : _tabs)
        {
            const uint64_t key = _LaneKey(t);
            const auto oi = oldIndex.find(key);
            AgentLaneTab* const old = oi != oldIndex.end() ? &_laneTabs[oi->second] : nullptr;
            if (old && !full && !_laneDirtyTabKeys.contains(key))
            {
                next.push_back(std::move(*old));
                continue;
            }
            AgentLaneTab e;
            e.tab = winrt::make_weak(t);
            e.key = key;
            try
            {
                e.panes = _LaneWalkTab(t, old ? &old->panes : nullptr);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_LaneRefreshTable (one tab's walk)");
                walkFailed = true;
            }
            next.push_back(std::move(e));
        }
        _laneTabs = std::move(next);
        _laneDirtyTabKeys.clear();
        if (full)
        {
            _laneFullRefreshMs = now;
        }
        _laneAllDirty = walkFailed; // a failed walk is tried again at the next tick
    }

    // The LIVE facts of one tab: a fresh walk, each control's OWN state (TermControl::ConnectionState, which reads Closed for
    // a control without a connection) and its connection's token — exactly what the old sweep read. The re-check before any
    // binding, archive or started change, so the worker's verdict from the table is never acted on unconfirmed. UI thread.
    //   tab     - the tab.
    //   returns - its terminal panes' facts (none for a tab without an implementation or root pane).
    //   throws  - what the walk's WinRT calls throw; the callers contain it.
    ::Agentmaster::TabLanes::TabFacts TerminalPage::_LaneLiveFacts(const TerminalApp::Tab& tab)
    {
        ::Agentmaster::TabLanes::TabFacts facts;
        const auto tabImpl = _GetTabImpl(tab);
        if (!tabImpl)
        {
            return facts;
        }
        const auto root = tabImpl->GetRootPane();
        if (!root)
        {
            return facts;
        }
        root->WalkTree([&](auto&& pane) {
            const auto content = pane->GetContent();
            if (!content)
            {
                return;
            }
            const auto term = content.try_as<TerminalApp::TerminalPaneContent>();
            if (!term)
            {
                return;
            }
            const auto ctrl = term.GetTermControl();
            if (!ctrl)
            {
                return;
            }
            ::Agentmaster::TabLanes::PaneFacts p;
            p.state = ToLaneState(ctrl.ConnectionState());
            if (const auto cc = ctrl.Connection())
            {
                p.hasConnection = true;
                p.tokenLower = ::Agentmaster::TabLanes::LowerAscii(::Microsoft::Console::Utils::GuidToPlainString(cc.SessionId()));
            }
            facts.panes.push_back(std::move(p));
        });
        return facts;
    }

    // The liveness tick's lanes (see the top of this file). Never throws: a fire_and_forget's escaping exception ends the
    // process, so the body runs as an awaited IAsyncAction inside this catch (the terminate-net idiom).
    winrt::fire_and_forget TerminalPage::_RunAgentLanesTick()
    {
        auto strongThis{ get_strong() };
        try
        {
            co_await _RunAgentLanesTickImpl();
        }
        catch (...)
        {
            // The body clears its own latch whatever happens inside it (see _RunAgentLanesTickImpl); what reaches here is
            // a throw before the latch was taken, or from the dispatcher hop back (the window going away).
            ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_RunAgentLanesTick");
        }
    }

    // The Manager's "refresh now" (_RefreshObserverData) asked the probe to publish the roster and bind at once. Both are
    // part of the lanes tick now, so it runs one — or, while one runs, one more right after it (_laneTickAgain).
    winrt::fire_and_forget TerminalPage::_ObserverProbe()
    {
        _RunAgentLanesTick();
        co_return;
    }

    // The tick's body: the four steps at the top of this file. On the UI thread at its start and its end, on the thread pool
    // in between (steps 2 and 4's reads); a tick that finds another in flight only asks for one more (_laneTickAgain) and
    // returns, so ticks never overlap and a slow one never queues a backlog behind it.
    //   returns - the awaitable _RunAgentLanesTick waits on (the terminate-net).
    //   throws  - only a failed hop back to the dispatcher (the window going away) escapes: every other throw after the
    //             latch is caught here, logged, and the latch still cleared; the caller's catch logs the escaped one.
    winrt::Windows::Foundation::IAsyncAction TerminalPage::_RunAgentLanesTickImpl()
    {
        auto strongThis{ get_strong() };
        co_await wil::resume_foreground(Dispatcher());
        if (!_sessionRegistry)
        {
            co_return;
        }
        if (_laneTickInFlight)
        {
            _laneTickAgain = true; // one more tick when the running one ends (a refresh asked for now is not lost)
            co_return;
        }
        _laneTickInFlight = true;
        // Everything after the latch runs in this try: a throw anywhere below (a registry or XAML call on the UI
        // thread, an observer read) is logged and the latch is still cleared after it, or the lanes would stop for
        // good. co_await is allowed in a try block, not in a catch block: the hop back to the UI thread for a throw
        // that happened on the worker is made after the catch.
        bool tickFailed = false;
        try
        {

            // ---- 1. UI thread: the cheap part ----
            // The UI lane's heartbeat for the engine's [ui-stall] watchdog (the probe's, moved): this coroutine is ON the UI
            // thread here, dispatched off the scanner's tick, so a beat proves the window's dispatcher drains.
            ::Agentmaster::NoteUiHeartbeat(_windowId);
            // SESSION_NOTES.md §4b: the cross-window belt of the tab note markers (the sweep's, moved): one atomic load per tick
            // while nothing changed. noexcept.
            _RefreshAllTabNotesIfChanged();
            _LaneRefreshTable();

            /// The worker's inputs: plain copies, agile connection references, no Tab.
            struct LaneTabIn
            {
                uint64_t key{ 0 };
                std::vector<AgentLanePane> panes;
            };
            struct LaneBoundIn
            {
                std::wstring id;
                uint64_t key{ 0 }; // 0: the session's tab is gone (the weak reference lapsed)
                bool overlayOk{ false }; // the reconcile's "set up here": a badge made, or deferred for THIS tab, or badges off
            };
            std::vector<LaneTabIn> tabsIn;
            tabsIn.reserve(_laneTabs.size());
            std::vector<AgentProbeTab> probeTabs; // the bind pass's tabs (UI side: weak tabs), from the same table
            for (const auto& t : _laneTabs)
            {
                tabsIn.push_back({ t.key, t.panes });
                for (const auto& p : t.panes)
                {
                    if (p.connection)
                    {
                        probeTabs.push_back({ t.tab, p.connection, p.tokenLower }); // the first connected pane, as PASS 1 took it
                        break;
                    }
                }
            }
            std::vector<LaneBoundIn> boundIn;
            boundIn.reserve(_claudeTabs.size());
            for (const auto& [id, weakTab] : _claudeTabs)
            {
                LaneBoundIn b;
                b.id = id;
                if (const auto tab = weakTab.get())
                {
                    // LAZY tab tooltip (the sweep's, moved): self-heal the hover ARM of a tab that entered _claudeTabs without
                    // the bind funnel (a window-restored dormant tab, a re-home). Already armed = one flag probe.
                    _ArmTabAgentToolTipHover(tab);
                    b.key = _LaneKey(tab);
                    const auto deferred = _deferredOverlays.find(id);
                    b.overlayOk = _claudeOverlays.find(id) != _claudeOverlays.end() ||
                                  (deferred != _deferredOverlays.end() && deferred->second.get() == tab) ||
                                  !_appSettings.showTabOverlay;
                }
                boundIn.push_back(std::move(b));
            }
            std::unordered_set<std::wstring> swapsIn;
            for (const auto& [id, wasReadOnly] : _draftSwapsInFlight)
            {
                swapsIn.insert(id);
            }
            std::unordered_set<std::wstring> restoresIn;
            for (const auto& [id, restore] : _pendingDraftRestores)
            {
                restoresIn.insert(id);
            }
            const std::wstring windowId = _windowId;
            const auto registry = _sessionRegistry;
            const auto observer = _observer;

            /// The worker's outputs.
            std::vector<std::pair<std::wstring, bool>> startedOut; // proposals: the started flag differs from the record
            std::vector<std::wstring> deadOut; // proposals: the session's claude is gone
            std::vector<::Agentmaster::SessionTabBinding> adoptOut; // reconcile candidates (id, folder, token as stored)
            std::vector<std::wstring> eraseStreakOut; // bound sessions the pending scan does not watch (not Claude)
            std::vector<std::wstring> boxUnknownOut; // not started, the record's box state still something else
            std::vector<std::pair<std::wstring, bool>> dotsOut; // not started / restore pending: the pending dots wanted
            std::vector<std::wstring> readOut; // started Claude sessions: their input box is read on the UI thread
            std::vector<std::pair<uint64_t, uint32_t>> pidsOut; // shell pids learned this tick (tab key, pid), cached in the table
            size_t liveCount = 0; // for the [reconcile] line, as before
            size_t windowTabCount = 0;

            // ---- 2. Worker: the facts and the decisions ----
            co_await winrt::resume_background();
            try
            {
                using namespace ::Agentmaster::TabLanes;
                std::unordered_map<uint64_t, size_t> keyIndex;
                keyIndex.reserve(tabsIn.size());
                std::vector<TabFacts> facts(tabsIn.size());
                std::vector<uint32_t> pidOf(tabsIn.size(), 0);
                for (size_t i = 0; i < tabsIn.size(); ++i)
                {
                    keyIndex.emplace(tabsIn[i].key, i);
                    bool firstConnected = true;
                    for (const auto& p : tabsIn[i].panes)
                    {
                        PaneFacts f;
                        if (p.connection)
                        {
                            f.hasConnection = true;
                            f.tokenLower = p.tokenLower;
                            f.state = ToLaneState(p.connection.State()); // an atomic in the connection: safe off the UI thread
                            if (firstConnected)
                            {
                                // The roster's shell pid: the ConPTY root process of the tab's first connected pane, learned once.
                                firstConnected = false;
                                if (p.shellPid != 0)
                                {
                                    pidOf[i] = p.shellPid;
                                }
                                else if (const auto cpc = p.connection.try_as<ConptyConnection>())
                                {
                                    if (const auto h = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(cpc.RootProcessHandle())))
                                    {
                                        if (const auto pid = ::GetProcessId(h); pid != 0)
                                        {
                                            pidOf[i] = pid;
                                            pidsOut.emplace_back(tabsIn[i].key, pid);
                                        }
                                    }
                                }
                            }
                        }
                        facts[i].panes.push_back(std::move(f));
                    }
                }

                // The registry's shared lean copies: one shared_ptr per live session, no per-tab copy (PRESSURE_POINTS.md item 6).
                const auto live = registry->SharedLiveForCards();
                liveCount = live.size();
                std::unordered_map<std::wstring_view, const ::Agentmaster::SessionInfo*> byId;
                byId.reserve(live.size());
                for (const auto& r : live)
                {
                    byId.emplace(r->id, r.get());
                }
                // A bound session missing from the live list (never in practice: a bound session is live) is read alone.
                std::vector<std::optional<::Agentmaster::SessionInfo>> fallbackRecords;
                const auto recordOf = [&](const std::wstring& id) -> const ::Agentmaster::SessionInfo* {
                    if (const auto it = byId.find(id); it != byId.end())
                    {
                        return it->second;
                    }
                    fallbackRecords.push_back(registry->GetForCards(id));
                    return fallbackRecords.back() ? &*fallbackRecords.back() : nullptr;
                };

                // The liveness sweep's verdicts (JudgeLiveness: the old rule) - proposals only; the UI thread re-checks each.
                for (const auto& b : boundIn)
                {
                    if (b.key == 0)
                    {
                        continue; // the tab is gone: the close path owns it (the old sweep skipped it too)
                    }
                    const auto fi = keyIndex.find(b.key);
                    if (fi == keyIndex.end())
                    {
                        continue; // bound to a tab that is not in this window's table (no implementation): nothing to judge
                    }
                    const auto* rec = recordOf(b.id);
                    const std::wstring token = LowerAscii(rec ? rec->tabToken : registry->GetTabToken(b.id));
                    const auto v = JudgeLiveness(token, facts[fi->second]);
                    if (v.judgeStarted && (!rec || rec->started != v.started))
                    {
                        startedOut.emplace_back(b.id, v.started);
                    }
                    if (v.dead)
                    {
                        deadOut.push_back(b.id);
                    }
                }

                // The reconcile's candidates: a live session whose hosting ConPTY is one of this window's tabs and that is not
                // set up here (bound to a tab with its badge in place).
                std::unordered_set<std::wstring> windowTokens;
                for (const auto& f : facts)
                {
                    if (const auto* t = FirstConnectedPaneToken(f))
                    {
                        windowTokens.insert(*t);
                    }
                }
                windowTabCount = windowTokens.size();
                std::unordered_map<std::wstring_view, const LaneBoundIn*> boundById;
                boundById.reserve(boundIn.size());
                for (const auto& b : boundIn)
                {
                    boundById.emplace(b.id, &b);
                }
                for (const auto& r : live)
                {
                    if (r->tabToken.empty())
                    {
                        continue; // no hook has revealed a hosting ConPTY yet
                    }
                    if (windowTokens.find(LowerAscii(r->tabToken)) == windowTokens.end())
                    {
                        continue;
                    }
                    const auto bi = boundById.find(r->id);
                    const bool boundHere = bi != boundById.end() && bi->second->key != 0;
                    if (boundHere && bi->second->overlayOk)
                    {
                        continue;
                    }
                    adoptOut.push_back(::Agentmaster::SessionTabBinding{ r->id, r->workingDir, r->tabToken });
                }

                // The pending scan's sorting: what the UI thread must read, what it only paints.
                for (const auto& b : boundIn)
                {
                    const auto* rec = recordOf(b.id);
                    if (!rec || rec->kind != ::Agentmaster::AgentKind::Claude)
                    {
                        eraseStreakOut.push_back(b.id); // Codex's TUI has no input box to read
                        continue;
                    }
                    if (swapsIn.contains(b.id))
                    {
                        continue; // a draft swap owns the box: the old scan left the tab alone too
                    }
                    if (restoresIn.contains(b.id))
                    {
                        dotsOut.emplace_back(b.id, !rec->pendingInput.empty()); // a remembered draft waits to be typed back: show it
                        continue;
                    }
                    bool started = false;
                    if (b.key != 0)
                    {
                        if (const auto fi = keyIndex.find(b.key); fi != keyIndex.end())
                        {
                            started = FirstPaneStarted(facts[fi->second]);
                        }
                    }
                    if (!started)
                    {
                        if (rec->pendingBoxState != ::Agentmaster::InputBoxState::Unknown)
                        {
                            boxUnknownOut.push_back(b.id);
                        }
                        dotsOut.emplace_back(b.id, !rec->pendingInput.empty());
                        continue;
                    }
                    readOut.push_back(b.id);
                }

                // The probe's roster (its old PASS 1): the tab's WT_SESSION, its shell pid, and the session the window binds to
                // it — the FIRST in _claudeTabs' order, as AgentClaudeTabIndex::Find answered.
                std::unordered_map<uint64_t, const std::wstring*> boundByKey;
                for (const auto& b : boundIn)
                {
                    if (b.key != 0)
                    {
                        boundByKey.emplace(b.key, &b.id);
                    }
                }
                std::vector<::Agentmaster::TabRosterEntry> roster;
                roster.reserve(facts.size());
                for (size_t i = 0; i < facts.size(); ++i)
                {
                    const auto* t = FirstConnectedPaneToken(facts[i]);
                    if (!t)
                    {
                        continue; // not a terminal tab
                    }
                    ::Agentmaster::TabRosterEntry e;
                    e.wtSession = *t;
                    e.shellPid = pidOf[i];
                    if (const auto bk = boundByKey.find(tabsIn[i].key); bk != boundByKey.end())
                    {
                        e.bound = true;
                        e.boundSessionId = *bk->second;
                    }
                    roster.push_back(std::move(e));
                }
                if (observer)
                {
                    observer->PublishRoster(windowId, std::move(roster)); // the observer diffs and wakes its survey on a change
                }
            }
            catch (...)
            {
                // A connection torn down mid-read, an allocation: this tick decides nothing; the next one tries again.
                ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_RunAgentLanesTickImpl (worker)");
                startedOut.clear();
                deadOut.clear();
                adoptOut.clear();
                eraseStreakOut.clear();
                boxUnknownOut.clear();
                dotsOut.clear();
                readOut.clear();
            }

            // ---- 3. UI thread: apply what changed, each change re-checked live ----
            co_await wil::resume_foreground(Dispatcher());
            if (!_sessionRegistry)
            {
                _laneTickInFlight = false;
                co_return;
            }
            for (const auto& [key, pid] : pidsOut)
            {
                for (auto& t : _laneTabs)
                {
                    if (t.key != key)
                    {
                        continue;
                    }
                    for (auto& p : t.panes)
                    {
                        if (p.connection)
                        {
                            p.shellPid = pid; // the first connected pane's, as the worker read it
                            break;
                        }
                    }
                    break;
                }
            }

            // The reconcile (the old lanes' order: the reconcile first, then the sweep, then the pending scan). Re-checked
            // against _claudeTabs now: a bind since the snapshot may have set the session up already.
            size_t attempts = 0;
            for (const auto& a : adoptOut)
            {
                const auto it = _claudeTabs.find(a.id);
                const auto boundTab = (it != _claudeTabs.end()) ? it->second.get() : TerminalApp::Tab{ nullptr };
                const bool boundHere = boundTab != nullptr;
                const auto deferred = _deferredOverlays.find(a.id);
                const bool overlayOk = (_claudeOverlays.find(a.id) != _claudeOverlays.end()) ||
                                       (boundHere && deferred != _deferredOverlays.end() && deferred->second.get() == boundTab) ||
                                       !_appSettings.showTabOverlay;
                if (boundHere && overlayOk)
                {
                    continue;
                }
                ++attempts;
                _AdoptExternalSession(winrt::hstring{ a.id }, winrt::hstring{ a.workingDir }, winrt::hstring{ a.tabToken });
            }
            if (attempts > 0)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log",
                                              L"[reconcile] sessions=" + std::to_wstring(liveCount) +
                                                  L" windowTabs=" + std::to_wstring(windowTabCount) +
                                                  L" attempts=" + std::to_wstring(attempts) +
                                                  L" boundTabs=" + std::to_wstring(_claudeTabs.size()) + L"\n");
            }

            // The sweep: a started change or a death is acted on only when the LIVE tab agrees (the same rule over a fresh walk).
            const auto liveVerdict = [this](const std::wstring& id) -> std::optional<::Agentmaster::TabLanes::LivenessVerdict> {
                const auto it = _claudeTabs.find(id);
                if (it == _claudeTabs.end())
                {
                    return std::nullopt;
                }
                const auto tab = it->second.get();
                if (!tab)
                {
                    return std::nullopt;
                }
                try
                {
                    return ::Agentmaster::TabLanes::JudgeLiveness(::Agentmaster::TabLanes::LowerAscii(_sessionRegistry->GetTabToken(id)), _LaneLiveFacts(tab));
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_RunAgentLanesTickImpl (a live re-check)");
                    return std::nullopt; // unreadable now: no action this tick
                }
            };
            for (const auto& [id, proposed] : startedOut)
            {
                if (const auto v = liveVerdict(id); v && v->judgeStarted)
                {
                    _sessionRegistry->SetStarted(id, v->started); // the live value (change-gated in the registry)
                }
            }
            std::vector<std::wstring> dead;
            for (const auto& id : deadOut)
            {
                if (const auto v = liveVerdict(id); v && v->dead)
                {
                    dead.push_back(id);
                }
            }
            if (!dead.empty())
            {
                _LaneArchiveDead(dead);
            }
            // AGENT_MANAGER.md "The low-RAM park" (the sweep's last step, moved): after the archives, never while _claudeTabs is
            // walked; throttled inside (one RAM read per 30 s per window, nothing while the setting is off). noexcept.
            _MaybeParkIdleTabForLowRam();

            // The pending scan. Not started: the box state and the dots, only when they change. Started: the old per-tab read.
            for (const auto& id : eraseStreakOut)
            {
                _pendingClearStreak.erase(id);
            }
            for (const auto& id : boxUnknownOut)
            {
                const auto control = _ControlForSession(id);
                if (!control || control.ConnectionState() == ConnectionState::NotConnected)
                {
                    _sessionRegistry->SetPendingBoxState(id, ::Agentmaster::InputBoxState::Unknown);
                }
            }
            std::optional<::Agentmaster::DirColorIndex> dirColors;
            const std::function<const ::Agentmaster::DirColorIndex*()> passDirColors = [&dirColors]() -> const ::Agentmaster::DirColorIndex* {
                if (!dirColors)
                {
                    dirColors = ::Agentmaster::LoadDirColorIndex(); // one folder-color snapshot per tick, read only when a dot needs it
                }
                return &*dirColors;
            };
            const auto nowTick = static_cast<int64_t>(::GetTickCount64());
            const bool dotsBelt = nowTick - _laneDotsFullMs >= kLaneDotsFullMs;
            if (dotsBelt)
            {
                _laneDotsFullMs = nowTick;
            }
            for (const auto& [id, want] : dotsOut)
            {
                const auto applied = _laneDotsApplied.find(id);
                if (!dotsBelt && applied != _laneDotsApplied.end() && applied->second == want)
                {
                    continue; // unchanged since this pipeline last painted it
                }
                TerminalApp::Tab hostTab{ nullptr };
                if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
                {
                    hostTab = it->second.get();
                }
                if (hostTab)
                {
                    std::optional<winrt::Windows::UI::Color> dotsColor;
                    if (want)
                    {
                        if (const auto info = _sessionRegistry->GetForCards(id))
                        {
                            dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                        }
                    }
                    _SetTabPending(hostTab, want, dotsColor);
                }
                _laneDotsApplied[id] = want;
            }
            for (const auto& id : readOut)
            {
                _laneDotsApplied.erase(id); // a started tab paints its own dots below; when it parks, its next dots apply at once
                _PendingScanStarted(id, passDirColors);
            }
            if (dotsBelt)
            {
                for (auto it = _laneDotsApplied.begin(); it != _laneDotsApplied.end();)
                {
                    it = _claudeTabs.contains(it->first) ? std::next(it) : _laneDotsApplied.erase(it); // a session that left the window
                }
            }

            // ---- 4. The probe's settle and the observer's tables on the worker, then the binds here ----
            if (observer)
            {
                co_await winrt::resume_after(kProbeSettle); // resumes on the thread pool
                std::unordered_map<std::wstring, ::Agentmaster::CorrelationRow> byWt;
                std::unordered_map<std::wstring, ::Agentmaster::TabActivityRow> actByWt;
                std::vector<::Agentmaster::ExternalClaudeRow> external;
                bool anyObserverRows = false;
                try
                {
                    auto corr = observer->Correlation();
                    auto act = observer->Activity(); // every tab's foreground activity (pwsh / cmd / claude / codex)
                    anyObserverRows = !corr.empty() || !act.empty();
                    for (auto& c : corr)
                    {
                        auto wt = c.wtSession;
                        byWt[std::move(wt)] = std::move(c); // the last row of a WT_SESSION wins, as the old map's assignment did
                    }
                    for (auto& a : act)
                    {
                        auto wt = a.wtSession;
                        actByWt[std::move(wt)] = std::move(a); // the whole row (Codex carries its model, to enrich the badge)
                    }
                    external = observer->External();
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_RunAgentLanesTickImpl (observer tables)");
                    byWt.clear();
                    actByWt.clear();
                    anyObserverRows = false;
                }
                co_await wil::resume_foreground(Dispatcher());
                if (_sessionRegistry && _observer)
                {
                    // External (WindowsTerminal) claudes aren't in any roster, so push them regardless (a window with zero OUR
                    // tabs can still surface the external group). The setter diffs.
                    if (const auto ipc = _agentManagerContent.get())
                    {
                        if (auto* const mgr = winrt::get_self<implementation::AgentManagerContent>(ipc))
                        {
                            mgr->SetExternalClaudes(std::move(external));
                        }
                    }
                    _ObserverProbeBindPass(probeTabs, byWt, actByWt, anyObserverRows);
                }
            }

        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"TerminalPage::_RunAgentLanesTickImpl");
            tickFailed = true;
        }
        if (tickFailed)
        {
            co_await wil::resume_foreground(Dispatcher()); // the latch is the UI thread's (a throw may have come from the worker)
        }
        _laneTickInFlight = false;
        if (_laneTickAgain)
        {
            _laneTickAgain = false;
            _RunAgentLanesTick(); // a tick asked for while this one ran (a manual refresh)
        }
        co_return;
    }

    // Archive the sessions whose claude is gone (the liveness sweep's archive, moved here unchanged): flip each record to
    // Archived (live=false), unbind its stdin injector, drop the sessionId->tab mapping and the tab's badge, and commit. The
    // (now-dead) tab is LEFT for the user to read or close; the session leaves the Triage Board and lists under "Archived",
    // restorable via `claude --resume`. No confirm dialog — the process is already gone. UI thread; every id was re-checked
    // live by the caller.
    //   dead   - the session ids to archive.
    //   throws - what the registry / XAML calls throw (the tick's catch contains it).
    void TerminalPage::_LaneArchiveDead(const std::vector<std::wstring>& dead)
    {
        for (const auto& id : dead)
        {
            // Tab status dot: clear it BEFORE dropping the _claudeTabs entry — the sweep leaves the
            // dead tab open for the user to read, and the registry-observer path can't reach it
            // after the map erase (its Update bounce would land on a map miss).
            if (const auto deadIt = _claudeTabs.find(id); deadIt != _claudeTabs.end())
            {
                if (const auto t = deadIt->second.get())
                {
                    _SetTabAgentDot(t, std::nullopt, /*dormant*/ false, /*sessionId*/ {}, /*stateWord*/ {}); // the dot AND its accessible facts go
                    if (const auto ti = _GetTabImpl(t))
                    {
                        ti->ClearAgentToolTip(); // revert the dead tab to the default tooltip
                    }
                }
            }
            _sessionRegistry->Update(id, [](::Agentmaster::SessionInfo& s) {
                s.live = false;
                // PENDING_INPUT.md §5: the draft is deliberately KEPT. The dead claude's input box is
                // gone, so this record is the ONLY copy of an unsent message — archiving must not be
                // the erasure ("persist and load on startup the message"; Rule #16's never-lose
                // spirit). The frozen pendingInputUnixMs marks it a stale MEMORY for display, and a
                // later resume revalidates: the new claude's empty box debounce-clears it honestly.
            });
            _sessionRegistry->SetInjector(id, nullptr);
            _sessionRegistry->SetPromptSubmitter(id, nullptr); // PENDING_INPUT.md §9 — same lifetime as the injector
            _sessionRegistry->SetEnterPresser(id, nullptr); // DELIVERY_PLAN.md R8 — same lifetime as the submitter
            _claudeTabs.erase(id);
            _claudeOverlays.erase(id); // drop the per-tab overlay (detaches its registry observer)
            _deferredOverlays.erase(id); // Agentmaster (PRESSURE_POINTS.md item 4, stage 2): a badge not made yet goes too
            _pendingClearStreak.erase(id); // PENDING_INPUT.md: drop the debounce counter with the tab
            ::Agentmaster::AppendStateLog(L"hooks.log", L"[liveness] dead -> archived " + id + L"\n");
        }
        // SESSIONS_STORE.md §4.4: the archives above are critical — committed now (the changed records only).
        ::Agentmaster::PersistFleetNow();
    }

    // Agentmaster (PENDING_INPUT.md): once per scanner tick, read the BOTTOM of each bound, started
    // CLAUDE session's terminal buffer and detect an UNSENT draft in Claude's input box — the
    // bottom-most ❯ line wrapped by ── rules (PendingInput.h). This is the ONE session fact hooks can
    // never carry: they fire on SUBMIT, but a draft is by definition not yet submitted, so the only
    // way to know a tab holds an unsent message is to read the rendered buffer. Strictly READ-ONLY —
    // a transient draft FACT, never SessionState (Rule #7/#13). BACKGROUND (unfocused) tabs are scanned
    // too — the whole point is to notice a draft left in a tab the user switched away from.
    //
    // The (debounced) draft is committed via SetPendingInput, which NOTIFIES on the empty<->non-empty
    // FLIP — that drives the Triage-Board card's "3 dots" pulse (it rebuilds on the notify) and, cross-
    // window, every other window's board. THIS window's tab-strip pulse is driven directly here
    // (_SetTabPending — we hold the tab), every tick + idempotently, so a re-homed tab re-asserts. The
    // flip is logged ([pending]). CLEAR DEBOUNCE (eager show / lazy hide): a non-empty read shows the
    // dots immediately; an empty read only CLEARS after kPendingClearConfirmTicks consecutive empty
    // scans, so a single mid-repaint frame (Claude's Ink TUI redraws the box constantly) can't flicker
    // the indicator off. UI thread (the only place a control's buffer is readable).
    //
    // Agentmaster (UI_THREAD.md §20e): the per-session read of that scan, moved here unchanged — the tick's worker sorts the
    // bound sessions and only the STARTED Claude ones come here (the not-started ones get their box state and dots from the
    // tick, painted only when they change). It still checks everything itself (the kind, a swap in flight, a restore
    // pending, the control's state), so a session that changed since the worker looked is handled as before.
    //   id            - the session.
    //   passDirColors - the tick's lazily loaded folder-color snapshot (one per tick, read only when a dot needs a color).
    //   throws        - what the registry / control calls throw outside the read's own catch (the tick's catch contains it).
    void TerminalPage::_PendingScanStarted(const std::wstring& id, const std::function<const ::Agentmaster::DirColorIndex*()>& passDirColors)
    {
        constexpr int kPendingClearConfirmTicks = 2; // consecutive empty reads required to CLEAR (anti-flicker)
        // The card list's lean copy (UI_THREAD.md §19): this pass reads kind, the draft (pendingInput, kept) and the
        // color fields, never the queue or the transcript texts. The full Get it made for every tab of every window,
        // every ~2.5 s, copied each session's whole queue history.
        const auto info = _sessionRegistry->GetForCards(id);
        if (!info || info->kind != ::Agentmaster::AgentKind::Claude)
        {
            _pendingClearStreak.erase(id);
            return; // Codex's TUI has no ❯ input box — only Claude is monitored in v1
        }
        // Agentmaster (PENDING_INPUT.md §9): a DRAFT SWAP is holding this session's box right now.
        // Mid-swap the box is deliberately empty — that is the whole point — so letting this scan
        // observe it would run the clear debounce down and ERASE the very draft the swap is
        // carrying for the user (and drop the "3 dots" for a second). The swap re-records the
        // draft itself when it finishes; until then, leave every pending-input fact alone.
        if (_draftSwapsInFlight.count(id) != 0)
        {
            return;
        }
        // This session's tab (for the local tab-strip pulse) — a weak_ref in _claudeTabs.
        TerminalApp::Tab hostTab{ nullptr };
        if (const auto it = _claudeTabs.find(id); it != _claudeTabs.end())
        {
            hostTab = it->second.get();
        }
        // Agentmaster (PENDING_INPUT.md §10): a restore RE-FILL is armed/in flight for this
        // session. The freshly resumed box is EMPTY until the pump types the remembered draft
        // back in — letting the clear debounce observe those first empty reads would erase the
        // very memory the re-fill is about to deliver (and a read landing mid-paste could commit
        // a half-filled body as the draft). Drive the dots from the memory (the NotConnected
        // branch's rule below) and leave every stored fact + the streak alone until the pump
        // resolves the entry (verified / refused / abandoned); the next tick then revalidates
        // against the live box as usual. The §11 FORK CARRY rides the same entry map, so a fork
        // whose copied prompt is still being typed (piece by piece) is held exactly the same way —
        // its SEEDED memory drives the dots, and no half-typed box is ever recorded as its draft.
        if (_pendingDraftRestores.count(id) != 0)
        {
            if (hostTab)
            {
                const bool restoredPending = !info->pendingInput.empty();
                std::optional<winrt::Windows::UI::Color> dotsColor;
                if (restoredPending)
                {
                    dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                }
                _SetTabPending(hostTab, restoredPending, dotsColor);
            }
            return;
        }
        const auto control = _ControlForSession(id);
        // The buffer exists only once the control has STARTED (left NotConnected). A dormant
        // window-restored tab has no claude running -> no LIVE draft readable. Leave the stored
        // draft + streak untouched so a momentarily-unreadable tab doesn't drop a real pending
        // state — but DO drive the tab-strip dots from the stored value: a RESTORED record may
        // carry a persisted draft MEMORY (PENDING_INPUT.md §5), and this branch is the only one
        // that runs before the tab first starts. Once the tab starts, the live read below either
        // confirms it or the clear debounce honestly erases it (claude never restores its own
        // input box across a restart).
        if (!control || control.ConnectionState() == TerminalConnection::ConnectionState::NotConnected)
        {
            // R5: a dormant tab has no box to have a state — record Unknown so a stale
            // NoBox/MenuOpen from before the restart-swap/teardown can't keep holding advances.
            _sessionRegistry->SetPendingBoxState(id, ::Agentmaster::InputBoxState::Unknown);
            if (hostTab)
            {
                const bool restoredPending = !info->pendingInput.empty();
                std::optional<winrt::Windows::UI::Color> dotsColor;
                if (restoredPending)
                {
                    dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
                }
                _SetTabPending(hostTab, restoredPending, dotsColor);
            }
            return;
        }
        std::wstring draft;
        auto boxState = ::Agentmaster::InputBoxState::Unknown;
        try
        {
            const auto h = control.ReadPendingInputDraft();
            draft.assign(h.c_str(), h.size());
            // R5: the verdict of the SAME cached scan (a second view over one mutation-gated
            // read — ~free in steady state). Recorded beside the draft so the pure deciders
            // (DecideAdvance's hold, DecideEnterRetry's refusal) see what the screen shows.
            boxState = static_cast<::Agentmaster::InputBoxState>(control.ReadPendingInputBoxState());
        }
        catch (...)
        {
            ::Agentmaster::AgentLogCaughtException(L"_PendingScanStarted read (skip tab)");
            return; // a control torn down mid-tick — skip it
        }
        _sessionRegistry->SetPendingBoxState(id, boxState);

        // Clear debounce: decide what the registry should hold THIS tick.
        std::wstring effectiveDraft;
        if (!draft.empty())
        {
            _pendingClearStreak.erase(id);
            effectiveDraft = draft; // a real draft takes effect immediately
        }
        else if (info->pendingInput.empty())
        {
            effectiveDraft.clear(); // already clear; nothing to do
        }
        else if (++_pendingClearStreak[id] >= kPendingClearConfirmTicks)
        {
            _pendingClearStreak.erase(id);
            effectiveDraft.clear(); // empty confirmed over consecutive scans -> CLEAR
        }
        else
        {
            effectiveDraft = info->pendingInput; // keep showing during the confirm window
        }

        // Commit (SetPendingInput notifies only on the boolean flip — appear/clear) + drive the
        // local tab-strip pulse every tick (idempotent).
        const bool textChanged = info->pendingInput != effectiveDraft; // pre-set snapshot vs committed
        const bool flipped = _sessionRegistry->SetPendingInput(id, effectiveDraft);
        const bool hasPending = !effectiveDraft.empty();
        if (textChanged && hasPending)
        {
            // Paste placeholders ("[Pasted text #N +M lines]" / "[...Truncated ...]") resolve to
            // their real paste-cache file OFF-THREAD (content-anchored + arithmetic-verified,
            // PendingPaste.h) and land quietly on the record; no markers clears a stale annotation
            // synchronously (cheap pure scan).
            if (::Agentmaster::FindPasteMarkers(effectiveDraft).empty())
            {
                _sessionRegistry->SetPendingPasteRefs(id, L"");
            }
            else
            {
                _ResolvePendingPasteRefsFor(id, effectiveDraft);
            }
        }
        // Agentmaster (PENDING_INPUT.md §8c): mirror the draft into the DURABLE PER-SESSION store
        // — "if the observer finds out there was a change then empty the cache or upsert the cache
        // in the per session persistence". This is the ONE seam that writes it (the same seam that
        // already knows a change happened), so the fleet record and the per-session file can never
        // disagree about what a session's unsent message is. The registry stays AUTHORITATIVE; the
        // store is the copy that survives the fleet record being dropped and is readable by id
        // alone. The write (and the paste EXPANSION it does first) happens off-thread.
        if (textChanged)
        {
            if (!hasPending)
            {
                // "Empty the cache." Deliberately NOT throttled: a clear is rare (turn cadence) and
                // it is the correctness-relevant half — a stale stored draft would keep being
                // offered for a message the user already sent.
                _pendingDraftStoreMs.erase(id);
                _PersistSessionDraft(id, std::wstring{});
            }
            else
            {
                // "Upsert the cache." Throttled PER SESSION at the same ~10s as the sessions.json
                // drift save above (the draft moves per keystroke; the durable copy only has to stay
                // within a throttle window of the live box), so one busy session cannot starve
                // another's.
                const int64_t nowMs = TtNowMs();
                auto& lastStoreMs = _pendingDraftStoreMs[id];
                if (nowMs - lastStoreMs >= 10000)
                {
                    lastStoreMs = nowMs;
                    _PersistSessionDraft(id, effectiveDraft);
                }
            }
        }
        if (textChanged && hasPending && !flipped)
        {
            // A text-only edit is QUIET (no notify), so the PERSISTED draft would otherwise freeze
            // at its appear-flip snapshot — the staleness the [pending] log already exhibits must
            // not leak into the on-disk memory (PENDING_INPUT.md §5). The registry marks such an
            // edit for the fleet store anyway (SetPendingInput → the writer's 250-ms commit,
            // SESSIONS_STORE.md §4.3); this throttled critical commit is the belt that keeps the
            // durable copy within ~10s of the live box even when the writer thread is behind, and
            // the teardown/close archive persists once more, so a graceful exit always lands the
            // final text. It commits only the records marked dirty (never the whole fleet).
            const int64_t nowMs = TtNowMs();
            if (nowMs - _pendingDraftSaveMs >= 10000)
            {
                _pendingDraftSaveMs = nowMs;
                ::Agentmaster::PersistFleetNow();
            }
        }
        else if (flipped)
        {
            _pendingDraftSaveMs = TtNowMs(); // the flip notify just autosaved — restart the window
        }
        if (hostTab)
        {
            // Contrast-pick the "3 dots" color from the tab's CURRENT effective header background
            // (_PendingDotsColorForTab), so the dots are never invisible: the LIGHT pending color on a
            // dark background, the DARK one on a light one. The background is the per-dir tab color
            // (Rule #12) AS RENDERED — which SHIFTS with the selected/unselected state (an unfocused
            // colored tab draws at 30% over the dark tab row, much darker than its full color), so the
            // dots re-pick on a focus change too (also refreshed eagerly from _OnTabSelectionChanged).
            // Only computed when actually showing (cleared tabs don't need it).
            std::optional<winrt::Windows::UI::Color> dotsColor;
            if (hasPending)
            {
                dotsColor = _PendingDotsColorForTab(hostTab, *info, passDirColors());
            }
            _SetTabPending(hostTab, hasPending, dotsColor);
        }
        if (flipped)
        {
            if (!hasPending)
            {
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[pending] " + ::Agentmaster::ShortId(id) + L" cleared\n");
                // PENDING_INPUT.md §2c: the box emptied (the prompt was sent or discarded), so no paste in
                // the journal can back a placeholder any more — prune it, or an OLD same-length paste could
                // later be assigned to a NEW placeholder whose own paste went unrecorded (a drag-dropped
                // text). Only a CONFIRMED clear lands here (the 2-tick debounce), and a §9 swap's deliberate
                // mid-send empty box never does (this scan skips a session while its swap is in flight).
                _sessionRegistry->ClearPasteJournal(id);
            }
            else
            {
                auto firstLine = effectiveDraft.substr(0, effectiveDraft.find(L'\n'));
                if (firstLine.size() > 80)
                {
                    firstLine = firstLine.substr(0, 80) + L"...";
                }
                // Diagnostic: the leading code points (hex) of the draft. If an EMPTY box ever still
                // appears as "pending" (a cursor/placeholder glyph the detector didn't strip), this
                // names the exact culprit char from the log — no extra deploy needed to diagnose.
                std::wstring cp;
                for (size_t i = 0; i < firstLine.size() && i < 6; ++i)
                {
                    wchar_t b[8];
                    ::swprintf(b, 8, L"%04X ", static_cast<unsigned>(firstLine[i]));
                    cp += b;
                }
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[pending] " + ::Agentmaster::ShortId(id) + L" draft (chars=" + std::to_wstring(effectiveDraft.size()) + L" cp: " + cp + L"): " + firstLine + L"\n");
            }
        }
    }

    // The probe's second pass (moved here; its two maps are built on the tick's worker now): push the binds the Fleet
    // Observer's correlation table names, show an observe badge on a tab running something we do not bind, prune the badges
    // of tabs that left, and keep the duplicate-conversation log's live pairs. UI thread, after the settle.
    //   probeTabs       - this window's terminal tabs (weak), their first connected pane's connection and WT_SESSION.
    //   byWt            - the correlation table by WT_SESSION.
    //   actByWt         - every tab's activity row by WT_SESSION.
    //   anyObserverRows - whether the observer reported any row at all (an empty survey never drops a badge).
    //   throws          - what the bind / XAML calls throw (the tick's catch contains it).
    void TerminalPage::_ObserverProbeBindPass(const std::vector<AgentProbeTab>& probeTabs,
                                              const std::unordered_map<std::wstring, ::Agentmaster::CorrelationRow>& byWt,
                                              const std::unordered_map<std::wstring, ::Agentmaster::TabActivityRow>& actByWt,
                                              bool anyObserverRows)
    {
        std::unordered_set<std::wstring> rosterWts; // this window's tabs this tick (for observe-badge pruning)
        // "<session id>|<WT_SESSION>" of every tab this tick left unbound because another tab hosts its
        // conversation (OBSERVER.md §20) — keeps their _duplicateConversationLogged entries alive below.
        std::unordered_set<std::wstring> duplicateSkipsNow;
        std::optional<AgentClaudeTabIndex> boundSessions;
        // Which session each tab is bound to (UI_THREAD.md §19): an index built at the first question. Unlike
        // PASS 1, this pass CHANGES _claudeTabs while it walks the tabs: a bind gives a session a tab (and can take it from
        // another), and a Codex reconcile updates a record whose observers run now. The old per-tab scan saw each change
        // at the next tab, so the index is dropped after either call and built again before the next question: binds are
        // rare and Codex tabs few, so the pass stays linear. Nothing below awaits, so the tab references it holds last
        // only as long as this synchronous loop and delay no teardown.
        for (const auto& pt : probeTabs)
        {
            rosterWts.insert(pt.wt);
            const auto hostTab = pt.tab.get();
            if (!hostTab)
            {
                continue; // tab torn down during the settle
            }
            // One session per tab; is this tab already bound (has a real overlay)?
            if (!boundSessions)
            {
                boundSessions.emplace(_claudeTabs);
            }
            const std::wstring boundId = boundSessions->SessionFor(hostTab);
            if (!boundId.empty())
            {
                _DropPendingOverlay(pt.wt); // bound -> the real overlay owns the slot now
                // Managed Codex (Codex-launch, lifecycle + state): a Codex record has NO hook/scanner
                // feed, so the C2 rollout-tail is its state authority. Pull the resolved rollout uuid +
                // the turn-state from the observer's activity row onto the record (cheap no-op when
                // unchanged); also stamps tabToken so the census dedups it out of the External group.
                if (const auto ait = actByWt.find(pt.wt); ait != actByWt.end() && ait->second.activity == ::Agentmaster::TabActivity::Codex)
                {
                    _ReconcileManagedCodex(boundId, ait->second);
                    boundSessions.reset(); // the registry update's observers ran just now: ask _claudeTabs afresh
                }
                continue;
            }

            const auto it = byWt.find(pt.wt);
            const bool oursClaude = (it != byWt.end()) && it->second.runningApp == ::Agentmaster::RunningApp::Agentmaster;

            if (oursClaude && !it->second.sessionId.empty())
            {
                // Agentmaster (duplicate conversations, OBSERVER.md §20): never bind a tab whose claude runs a
                // conversation that ANOTHER tab hosts. Claude Code lets one conversation run in several
                // processes (a `/resume` of a conversation that is already open, a second `claude -c`, a
                // Restart beside a copy that keeps running); a session binds to ONE tab, so binding this tab
                // would MOVE the session off a tab whose claude still runs it, and the next tick would move it
                // back. On the release of 2026-10-11..14 that loop bound one session ~175,000 times in 2.8
                // days; every bind built a new overlay and saved sessions.json, and the registry change
                // rebuilt the Agent Manager page each time (UI_THREAD.md §12).
                //   * The observer marks such a row (duplicateOfWt = the host tab), from the facts of every
                //     window: the tab already bound to the conversation keeps it.
                //   * The belt: the conversation is bound to ANOTHER tab of this window whose claude still
                //     runs it (the observer did not group the two rows — a survey that predates the roster
                //     publish, an id spelled differently). Moving it is the same loop.
                // A row whose host stopped running the conversation is no duplicate any more, so the session
                // then follows the remaining tab through the ordinary bind below.
                std::wstring hostOfConversation = it->second.duplicateOfWt;
                if (hostOfConversation.empty())
                {
                    if (const auto bit = _claudeTabs.find(it->second.sessionId); bit != _claudeTabs.end())
                    {
                        if (const auto boundTab = bit->second.get(); boundTab && boundTab != hostTab)
                        {
                            for (const auto& other : probeTabs)
                            {
                                if (other.wt == pt.wt || other.tab.get() != boundTab)
                                {
                                    continue;
                                }
                                if (const auto oit = byWt.find(other.wt); oit != byWt.end() && oit->second.sessionId == it->second.sessionId)
                                {
                                    hostOfConversation = other.wt; // its claude still runs the conversation
                                }
                                break; // found the bound tab's row (or learned that its claude moved on)
                            }
                        }
                    }
                }
                if (!hostOfConversation.empty())
                {
                    const std::wstring pairKey = it->second.sessionId + L"|" + pt.wt;
                    duplicateSkipsNow.insert(pairKey);
                    if (_duplicateConversationLogged.insert(pairKey).second)
                    {
                        ::Agentmaster::AppendStateLog(L"hooks.log",
                                                      L"[discover] " + it->second.sessionId + L" wt=" + pt.wt + L" (pid " + std::to_wstring(it->second.claudePid) +
                                                          L") not bound: tab wt=" + hostOfConversation +
                                                          L" hosts the same conversation; this tab shows an observe badge until it runs a conversation of its own\n");
                    }
                    _SetTabActivityBadge(hostTab, pt.wt, L"claude  \x00B7  same conversation as another tab");
                    continue;
                }

                // This window hosts the connection NOW (it's in OUR roster, walked from _tabs), so we are
                // its rightful local owner. Bind via the shared tail — keyed on the exact WT_SESSION, so a
                // hand-typed claude after a `cd` binds to the right id even with no hook; the bound overlay
                // replaces any pending badge in the slot.
                //
                // HasInjector here does NOT mean "skip". Reaching this point means the tab is NOT in our
                // _claudeTabs (the alreadyBound check above already `continue`d if it were). If the session
                // ALSO already has an injector, it was bound by ANOTHER window and the tab just arrived
                // here via a cross-window tear-out / move-to-window: WT moves the live ConPTY between
                // TerminalPages, the origin evicted its stale entry in _DetachClaudeTabForMove, and
                // WT_SESSION is stable across the move. RE-HOME it — a connection lives in exactly one
                // window at a time, so this window provably owns it now and binding can't double-bind.
                // _BindClaudeSessionToTab re-points the injector to THIS tab's surviving connection and
                // recreates the local _claudeTabs entry + overlay, giving Activate / Archive / Rename a
                // handle. (The old behavior — skipping on HasInjector — left a moved session headless in
                // the destination: a visible card with no local control.)
                const bool moved = _sessionRegistry->HasInjector(it->second.sessionId);
                _DropPendingOverlay(pt.wt);
                const std::wstring why = (moved ? L"observer re-home (moved) wt=" : L"observer wt=") + pt.wt;
                ::Agentmaster::AppendStateLog(L"hooks.log", L"[discover] " + it->second.sessionId + L" cwd=" + it->second.cwd + L" (" + why + L")\n");
                _BindClaudeSessionToTab(hostTab, pt.conn, it->second.sessionId, it->second.cwd, why);
                boundSessions.reset(); // the bind changed _claudeTabs: the next tab asks a fresh index
                continue;
            }

            // Non-bound and not a resolved claude -> show an "observe" badge for whatever the observer
            // classified this tab as: an unresolved claude (no transcript id yet, §11d), or a shell /
            // codex from the activity table. So a pwsh / cmd tab carries "○ pwsh · unlinked" too, and
            // it flips to "claude" the instant the user runs claude (then to the linked overlay on the
            // first prompt).
            std::wstring kind;
            if (oursClaude)
            {
                kind = L"claude"; // correlated to a claude, but no conversation id yet
            }
            else if (const auto ait = actByWt.find(pt.wt); ait != actByWt.end())
            {
                const auto& arow = ait->second;
                switch (arow.activity)
                {
                case ::Agentmaster::TabActivity::Powershell:
                    kind = L"pwsh";
                    break;
                case ::Agentmaster::TabActivity::Cmd:
                    kind = L"cmd";
                    break;
                case ::Agentmaster::TabActivity::Codex:
                {
                    // Codex is observe-only — enrich the badge with the model + turn state (Phase C2):
                    // "○ codex · gpt-5.5 · running · unlinked" (the kind string is the badge's
                    // idempotency key, so it re-renders as the model lands / the turn flips).
                    std::wstring k = arow.model.empty() ? std::wstring{ L"codex" } : (std::wstring{ L"codex  \x00B7  " } + arow.model);
                    if (arow.codexState == ::Agentmaster::CodexState::Running)
                    {
                        k += L"  \x00B7  running";
                    }
                    else if (arow.codexState == ::Agentmaster::CodexState::Waiting)
                    {
                        k += L"  \x00B7  waiting";
                    }
                    kind = std::move(k);
                    break;
                }
                case ::Agentmaster::TabActivity::ClaudeCode:
                    kind = L"claude"; // activity caught the claude before correlation did
                    break;
                default:
                    break; // Other / Unknown -> no badge
                }
            }
            if (!kind.empty())
            {
                _SetTabActivityBadge(hostTab, pt.wt, kind);
            }
            else if (anyObserverRows)
            {
                // A fresh survey says this tab is nothing we badge (or its claude exited) -> drop the badge.
                _DropPendingOverlay(pt.wt);
            }
        }
        // Tabs that left THIS window's roster (closed / moved) -> drop their pending badge.
        for (auto pit = _pendingOverlays.begin(); pit != _pendingOverlays.end();)
        {
            if (rosterWts.count(pit->first))
            {
                ++pit;
            }
            else
            {
                if (pit->second)
                {
                    pit->second->Root().Visibility(winrt::Windows::UI::Xaml::Visibility::Collapsed);
                }
                pit = _pendingOverlays.erase(pit);
            }
        }
        // Agentmaster (duplicate conversations, OBSERVER.md §20): forget a logged pair when nothing reports it
        // as a duplicate any more — neither this tick's skips above nor the registry's duplicate set, which
        // the bind chokepoint (_BindClaudeSessionToTab) logs against. A pair that returns later logs again.
        // Empty in the normal case, so this costs nothing then.
        for (auto lit = _duplicateConversationLogged.begin(); lit != _duplicateConversationLogged.end();)
        {
            const auto bar = lit->find(L'|');
            const bool stillDuplicate =
                duplicateSkipsNow.count(*lit) != 0 ||
                (bar != std::wstring::npos && _sessionRegistry->IsDuplicateConversationHost(lit->substr(0, bar), lit->substr(bar + 1)));
            lit = stillDuplicate ? std::next(lit) : _duplicateConversationLogged.erase(lit);
        }
    }
}
