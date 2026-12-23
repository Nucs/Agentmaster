// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — UI_THREAD.md §20e (item 2: the tab lanes on a worker), the pure half (TabLanes.h):
//   1. the liveness rule, case by case, against the old sweep's branches: the session's own pane alive / closed /
//      gone, a live sibling split no longer protecting a dead session pane, the no-token fallback, the fully dormant
//      tab never dead, a connection-less control (reads Closed: started and not alive), no terminal at all;
//   2. the started reconcile: the matched pane decides, else "any pane started", else nothing to reconcile;
//   3. the first-pane helpers: the pending scan's first terminal pane (connection or not) and the roster's first
//      CONNECTED pane;
//   4. LowerAscii.
// TerminalPage's worker tick (the snapshot, the worker, the re-check on the UI thread) is checked live after the build.

#include "m5_tests.h"

#include <string>

#include "../TabLanes.h"

namespace
{
    using namespace Agentmaster::TabLanes;

    /// <summary>A terminal pane with a connection.</summary>
    /// <param name="token">The connection's token, lowercased.</param>
    /// <param name="state">Its state.</param>
    /// <returns>The facts.</returns>
    PaneFacts Pane(const std::wstring& token, ConnState state)
    {
        PaneFacts p;
        p.tokenLower = token;
        p.state = state;
        p.hasConnection = true;
        return p;
    }

    /// <summary>A terminal pane whose control holds no connection (reads Closed, like ControlCore).</summary>
    /// <returns>The facts.</returns>
    PaneFacts NoConnection()
    {
        return PaneFacts{};
    }

    /// <summary>A tab of the given panes.</summary>
    /// <param name="panes">Its terminal panes, WalkTree order.</param>
    /// <returns>The facts.</returns>
    TabFacts Tab(std::initializer_list<PaneFacts> panes)
    {
        TabFacts t;
        t.panes.assign(panes.begin(), panes.end());
        return t;
    }
}

void TestTabLanes()
{
    std::wprintf(L"TestTabLanes (UI_THREAD.md §20e: the tab lanes' pure rules)\n");

    // 1. Liveness with a known token.
    {
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::Connected) }));
        CHECK(!v.dead && v.judgeStarted && v.started, "liveness: the session's own pane connected: alive, started");
    }
    {
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::Closed) }));
        CHECK(v.dead && v.judgeStarted && v.started, "liveness: the session's own pane Closed: dead (it had started)");
    }
    {
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::Failed) }));
        CHECK(v.dead, "liveness: Failed is not alive either");
    }
    {
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::Closing) }));
        CHECK(!v.dead, "liveness: Closing is still alive");
    }
    {
        // A user split: a live shell beside the session's closed pane no longer protects the session.
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"bbb", ConnState::Connected), Pane(L"aaa", ConnState::Closed) }));
        CHECK(v.dead, "liveness: a live sibling split does not protect a dead session pane");
    }
    {
        // The session's pane closed away (gone from the tab) while a live terminal remains.
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"bbb", ConnState::Connected) }));
        CHECK(v.dead && v.judgeStarted && v.started, "liveness: the session's pane gone from a started tab: dead");
    }
    {
        // The fully dormant tab: a deactivated session's never-started connection, token not on it.
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"zzz", ConnState::NotConnected) }));
        CHECK(!v.dead, "liveness: a fully dormant tab is never dead (no claude to have died)");
        CHECK(v.judgeStarted && !v.started, "liveness: ... and its started flag reconciles to dormant");
    }
    {
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::NotConnected) }));
        CHECK(!v.dead && v.judgeStarted && !v.started, "liveness: the session's own pane not started: alive, dormant");
    }
    {
        // Two panes with the session's token (never in practice): the LAST one decides, as in the old loop.
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"aaa", ConnState::Connected), Pane(L"aaa", ConnState::Closed) }));
        CHECK(v.dead && v.started, "liveness: two matching panes, the last one decides");
    }

    // 1b. Liveness without a token: the whole tab.
    {
        const auto v = JudgeLiveness(L"", Tab({ Pane(L"bbb", ConnState::Connected) }));
        CHECK(!v.dead && v.judgeStarted && v.started, "liveness (no token): a live terminal: alive, started by any pane");
    }
    {
        const auto v = JudgeLiveness(L"", Tab({ Pane(L"bbb", ConnState::Closed), Pane(L"ccc", ConnState::Failed) }));
        CHECK(v.dead, "liveness (no token): every terminal dead: dead");
    }
    {
        const auto v = JudgeLiveness(L"", Tab({ Pane(L"bbb", ConnState::Closed), Pane(L"ccc", ConnState::Connected) }));
        CHECK(!v.dead, "liveness (no token): one live terminal keeps the tab");
    }
    {
        const auto v = JudgeLiveness(L"", Tab({ Pane(L"bbb", ConnState::NotConnected) }));
        CHECK(!v.dead && !v.started, "liveness (no token): a dormant tab: alive, dormant");
    }

    // 1c. No terminal at all, and a connection-less control.
    {
        const auto v = JudgeLiveness(L"aaa", Tab({}));
        CHECK(!v.dead && !v.judgeStarted, "liveness: no terminal read: never dead, the started flag left alone");
    }
    {
        // ControlCore answers Closed for a control without a connection: started, not alive, no token to match.
        const auto v = JudgeLiveness(L"aaa", Tab({ NoConnection() }));
        CHECK(v.dead && v.judgeStarted && v.started, "liveness: a connection-less control reads Closed: dead, started");
        const auto w = JudgeLiveness(L"", Tab({ NoConnection() }));
        CHECK(w.dead, "liveness (no token): a connection-less control alone: dead");
        const auto x = JudgeLiveness(L"aaa", Tab({ NoConnection(), Pane(L"aaa", ConnState::Connected) }));
        CHECK(!x.dead && x.started, "liveness: a connection-less pane beside the session's live pane: alive");
    }
    {
        // A token in another case never matches here: the caller lowercases both sides.
        const auto v = JudgeLiveness(L"aaa", Tab({ Pane(L"AAA", ConnState::Connected) }));
        CHECK(v.dead, "liveness: the caller lowercases (an upper-case pane token does not match)");
    }

    // 3. The first-pane helpers.
    {
        CHECK(!FirstPaneStarted(Tab({})), "first pane: no terminal: not started");
        CHECK(!FirstPaneStarted(Tab({ Pane(L"a", ConnState::NotConnected), Pane(L"b", ConnState::Connected) })),
              "first pane: the FIRST terminal decides (dormant first pane, started second)");
        CHECK(FirstPaneStarted(Tab({ Pane(L"a", ConnState::Connected) })), "first pane: connected: started");
        CHECK(FirstPaneStarted(Tab({ NoConnection() })), "first pane: a connection-less control reads Closed: started (the old check went on to read the box)");
        CHECK(FirstPaneStarted(Tab({ Pane(L"a", ConnState::Closed) })), "first pane: Closed is started");
    }
    {
        CHECK(FirstConnectedPaneToken(Tab({})) == nullptr, "first connected token: none without panes");
        CHECK(FirstConnectedPaneToken(Tab({ NoConnection() })) == nullptr, "first connected token: none without a connection");
        const auto t = Tab({ NoConnection(), Pane(L"bbb", ConnState::NotConnected), Pane(L"ccc", ConnState::Connected) });
        const auto* tok = FirstConnectedPaneToken(t);
        CHECK(tok && *tok == L"bbb", "first connected token: skips a connection-less control, takes the first connected pane in any state");
    }

    // 4. LowerAscii.
    {
        CHECK(LowerAscii(L"ABCdef-0123-XYZ") == L"abcdef-0123-xyz", "LowerAscii: A-Z lowered, the rest kept");
        CHECK(LowerAscii(L"") == L"", "LowerAscii: empty");
        CHECK(LowerAscii(L"É") == L"É", "LowerAscii: non-ASCII untouched (a GUID never holds any)");
    }
}
