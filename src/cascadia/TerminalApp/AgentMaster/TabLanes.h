// Agentmaster (UI_THREAD.md §20e, item 2): the decisions of the four tab lanes — the liveness sweep, the reconcile, the
// observer probe's roster, the pending-input scan — as pure functions over plain FACTS about a tab, so the same rule runs
// on a worker over a snapshot of the tab table and on the UI thread over a live walk of one tab (the re-check before any
// action), and the engine's test harness pins it.
//
// Why: every ~2.5 s each window ran these four lanes on its UI thread, each walking every tab's panes and formatting each
// connection's GUID, copying registry records per tab; at ~960 tabs that was ~10 ms/s and ~75 stretches of 40 ms or more
// per 15 minutes in the way of every key press (measured on production 0.8.0.21, 2026-12-04). The lanes now decide on a
// worker; only the rare actions (a bind, an archive, a changed dot) come back to the UI thread.
//
// Plain C++ (no WinRT): the facts are copied out of the connections by the caller.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Agentmaster::TabLanes
{
    /// <summary>
    /// A terminal connection's state, with the values of TerminalConnection::ConnectionState (ITerminalConnection.idl:
    /// NotConnected = 0, Connecting, Connected, Closing, Closed, Failed), so a caller converts with a static_cast.
    /// </summary>
    /// <remarks>
    /// "Alive" is anything below Closed; "started" is anything but NotConnected. ⚠ A terminal whose control holds NO
    /// connection reads Closed — ControlCore::ConnectionState() answers Closed for a null connection — so it is
    /// started and not alive; PaneFacts' default mirrors that.
    /// </remarks>
    enum class ConnState : uint8_t
    {
        NotConnected = 0,
        Connecting = 1,
        Connected = 2,
        Closing = 3,
        Closed = 4,
        Failed = 5,
    };

    /// <summary>One terminal pane of a tab, as the lanes need it.</summary>
    struct PaneFacts
    {
        /// <summary>The connection's WT_SESSION (its SessionId as a plain GUID), lowercased; empty without a connection.</summary>
        std::wstring tokenLower;
        /// <summary>The connection's state; Closed for a control without a connection (see ConnState).</summary>
        ConnState state{ ConnState::Closed };
        /// <summary>Whether the pane's control holds a connection (a connection-less control has no token to match).</summary>
        bool hasConnection{ false };
    };

    /// <summary>A tab's TERMINAL panes, in Pane::WalkTree order (panes of other content — the Agent Manager, a scratchpad — are left out).</summary>
    struct TabFacts
    {
        std::vector<PaneFacts> panes;
    };

    /// <summary>
    /// ASCII-lowercases a token: WT_SESSION and tabToken are compared case-insensitively everywhere (the observer's roster
    /// keys are lowercased too), and a GUID holds only ASCII.
    /// </summary>
    /// <param name="s">The text (taken by value and changed in place).</param>
    /// <returns>The text with A-Z lowered; every other character unchanged.</returns>
    /// <exception cref="std::bad_alloc">Only through the caller's copy into the parameter.</exception>
    inline std::wstring LowerAscii(std::wstring s)
    {
        for (auto& c : s)
        {
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        return s;
    }

    /// <summary>The liveness sweep's verdict for one bound session.</summary>
    struct LivenessVerdict
    {
        /// <summary>Whether the sweep may reconcile the session's started flag at all (false: no terminal could be read — leave the flag).</summary>
        bool judgeStarted{ false };
        /// <summary>The started flag to reconcile to (meaningful only with judgeStarted).</summary>
        bool started{ false };
        /// <summary>Whether the session's claude is gone and the session is to be archived.</summary>
        bool dead{ false };
    };

    /// <summary>
    /// The liveness rule of the sweep (TerminalPage::_SweepClaudeLivenessImpl until 2026-12-04), unchanged: judge the
    /// session by ITS OWN connection (the pane whose token is the session's tabToken) when the token is known, else by
    /// the whole tab; never call a fully dormant tab dead.
    /// </summary>
    /// <param name="sessionTokenLower">The session's tabToken, lowercased; empty while no hook or survey revealed it.</param>
    /// <param name="tab">The facts of the tab the session is bound to.</param>
    /// <returns>The verdict.</returns>
    /// <remarks>
    /// - Started: the matched pane's started-ness when the session's connection is found, else "any pane started" when the
    ///   tab has a terminal, else nothing to reconcile (an unreadable tab never flips a started session to dormant). With
    ///   several panes matching the token (never in practice), the last one wins, as in the old loop.
    /// - Dead with a token: the session's pane is gone from the tab, or its connection reached Closed / Failed — a live
    ///   sibling pane (a user split) no longer protects it. Without a token: a terminal was seen and none is alive.
    /// - Never dead while no pane started (anyStarted == false): a deactivated or window-restored tab sits on a
    ///   NotConnected connection; there is no claude to have died (the 2026-08-26 "every tab became a PowerShell" bug).
    /// </remarks>
    inline LivenessVerdict JudgeLiveness(std::wstring_view sessionTokenLower, const TabFacts& tab) noexcept
    {
        const bool sawTerminal = !tab.panes.empty();
        bool anyAlive = false;
        bool anyStarted = false;
        bool foundSessionConn = false;
        bool sessionConnAlive = false;
        bool sessionStarted = false;
        for (const auto& p : tab.panes)
        {
            const bool alive = p.state < ConnState::Closed;
            const bool startedThis = p.state != ConnState::NotConnected;
            anyAlive = anyAlive || alive;
            anyStarted = anyStarted || startedThis;
            if (!sessionTokenLower.empty() && p.hasConnection && p.tokenLower == sessionTokenLower)
            {
                foundSessionConn = true;
                sessionConnAlive = alive;
                sessionStarted = startedThis;
            }
        }
        LivenessVerdict v;
        if (foundSessionConn)
        {
            v.judgeStarted = true;
            v.started = sessionStarted;
        }
        else if (sawTerminal)
        {
            v.judgeStarted = true;
            v.started = anyStarted;
        }
        if (!sessionTokenLower.empty() && sawTerminal)
        {
            v.dead = !foundSessionConn || !sessionConnAlive;
        }
        else
        {
            v.dead = sawTerminal && !anyAlive;
        }
        if (v.dead && !anyStarted)
        {
            v.dead = false;
        }
        return v;
    }

    /// <summary>
    /// Whether the session's terminal has started, the pending-input scan's way: its tab's FIRST terminal pane (the control
    /// TerminalPage::_ControlForSession returns) exists and its state is not NotConnected.
    /// </summary>
    /// <param name="tab">The tab's facts.</param>
    /// <returns>True when the first terminal pane exists and left NotConnected (a connection-less control reads Closed: true).</returns>
    inline bool FirstPaneStarted(const TabFacts& tab) noexcept
    {
        return !tab.panes.empty() && tab.panes.front().state != ConnState::NotConnected;
    }

    /// <summary>
    /// The tab's WT_SESSION as the reconcile and the observer probe read it: the token of the first terminal pane that
    /// HOLDS a connection (a connection-less control is skipped, not taken as the end of the search).
    /// </summary>
    /// <param name="tab">The tab's facts.</param>
    /// <returns>A pointer into `tab` to that token, or null when no pane holds a connection (not a terminal tab for the roster).</returns>
    inline const std::wstring* FirstConnectedPaneToken(const TabFacts& tab) noexcept
    {
        for (const auto& p : tab.panes)
        {
            if (p.hasConnection)
            {
                return &p.tokenLower;
            }
        }
        return nullptr;
    }
}
