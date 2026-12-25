// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — THE TAB TRAIL (doc/agentmaster/TAB_TRAIL.md): the browser-like history of the tabs the user looked at,
// across every window, that Back / Forward walk and the "Tab history" list shows.
//
// The user's request of 2026-11-25: "I want moving between tabs history to be recorded so we can go back or forward like in
// browser. can you please suggest me where/how user can use the history to navigate". Their picks the same day (live
// mockups): ‹ › buttons left of Home with the browser's right-click / press-and-hold list; the whole trail as a list (the ▾
// menu's "Tab history…", the command palette); Alt+[ / Alt+] (keys Windows Terminal does not bind); ONE trail across every
// window; a tab passed through in under a second is not a stop; a closed session stays in the lists, and a click on it asks
// first, with what it is, before it opens; the trail survives a restart. The Agent Manager page is NOT a stop.
//
// This header is the PURE half (no WinRT, no Win32), so the engine harness checks every rule (tests_tabtrail.cpp): what a
// visit does to the trail (the browser's rule, the pass-through rule, a close's successor), where Back and Forward go, how a
// session's new id or a shell's restored tab finds its stops again, the lists' rows, the relative time, and the profile
// document (tab-trail.json). TerminalPage.AgentTabTrail.cpp owns the process-wide trail and every window's half.

#pragma once

#include "Json.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Agentmaster
{
    /// <summary>
    /// What a stop of the trail names. A SESSION stop survives everything a session survives (a restart, a move to another
    /// window, a Deactivate), because it is named by the session's id; a SHELL stop is named by a WT_SESSION that lives
    /// exactly as long as the tab's first terminal, so it is good for one run (tab-trail.json keeps it by its place among
    /// its window's shell tabs instead, TabTrailStop::restoreShellIndex).
    /// </summary>
    enum class TabTrailStopKind : uint8_t
    {
        Session = 0, // a managed Claude / Codex tab: TabTrailStop::key is SessionInfo::id
        Shell = 1, // any other tab: TabTrailStop::key is its first terminal's WT_SESSION, lowercased
    };

    /// <summary>
    /// One stop of the trail: a tab the user arrived at and stayed on. The display facts (title, folder) are the ones the tab
    /// showed at the latest arrival, so a CLOSED session's row still reads like the tab it was; a live tab's row asks the tab
    /// for fresh ones. ⚠ Two stops are the same stop by identity (TabTrailSameStop), never by these facts.
    /// </summary>
    struct TabTrailStop
    {
        TabTrailStopKind kind{ TabTrailStopKind::Session };
        // Session: SessionInfo::id. Shell: its first terminal's WT_SESSION, lowercased; EMPTY for a shell stop read back from
        // tab-trail.json whose tab has not been restored yet (then restoreShellIndex names it). An empty key never matches.
        std::wstring key;
        // The window that showed the tab at the latest arrival (WindowRecord::windowId). For a session stop it is only a
        // display fact (the session may live in another window by now); for a pending shell stop it is half of its name.
        std::wstring windowId;
        std::wstring title; // the tab's title at the latest arrival
        std::wstring folder; // the tab's folder at the latest arrival (a session's effective folder; a shell's cwd), may be empty
        int64_t arrivedAtUnixMs{ 0 }; // the latest arrival (wall clock)
        int64_t leftAtUnixMs{ 0 }; // the latest departure; 0 while the user is on it
        // A shell stop read back from tab-trail.json: its place among its window's shell tabs (strip order) when the trail was
        // saved, until that window restores its tabs (TabTrailResolveRestoredShells). -1 for every live stop.
        int32_t restoreShellIndex{ -1 };

        bool operator==(const TabTrailStop&) const = default;
    };

    /// <summary>
    /// The trail: the stops oldest first, and the one the user arrived at last. Back walks toward the front, Forward toward
    /// the back, and a new arrival from the middle drops the stops ahead (the browser's rule). One per process
    /// (TerminalPage.AgentTabTrail.cpp), shared by every window.
    /// </summary>
    struct TabTrail
    {
        std::vector<TabTrailStop> stops; // oldest first, at most kTabTrailMaxStops
        int32_t cursor{ -1 }; // the stop arrived at last; -1 only for an empty trail
        // The pass-through rule's memory (transient, never saved): the stop the latest ordinary visit ADDED, and when. Only
        // that stop may be replaced as a pass-through, so a stop the user returned to — one that was already in the trail —
        // is never thrown away by a quick move on. -1 when the latest change was anything else.
        int32_t freshIndex{ -1 };
        int64_t freshAddedAtUnixMs{ 0 };

        bool operator==(const TabTrail&) const = default;
    };

    /// <summary>
    /// What the window that holds a stop's tab tells about it NOW — the live facts a list row and a tooltip show (a renamed
    /// tab reads its new name, a tab moved to another window names that window). Answered by that window
    /// (TerminalPage::_TabTrailFactsHere); never saved.
    /// </summary>
    struct TabTrailStopFacts
    {
        std::wstring title; // the title the tab shows now
        std::wstring folder; // its folder now (a session's effective folder, a shell's reported cwd); may be empty
        std::wstring windowId; // the window that holds it
        std::wstring windowName; // that window's name (Windows Terminal's window name); "" while unnamed
        uint32_t dotArgb{ 0 }; // its state dot, 0xAARRGGBB (the tab strip's colors); 0 = no dot (a shell)
        bool dormant{ false }; // a restored or deactivated tab: going there starts its claude, as a click on it does
    };

    /// <summary>How many stops the trail keeps; the oldest goes when a new one would pass it.</summary>
    inline constexpr size_t kTabTrailMaxStops = 50;

    /// <summary>
    /// The pass-through rule's threshold: a stop the user leaves less than this long after an ordinary visit added it is
    /// replaced by the next stop (stepping with Alt+→ or Ctrl+Tab through tabs to reach one). ⚠ The user's pick of 2026-11-25
    /// ("under 1 s"); TAB_TRAIL.md and the cog's words name it — change them together.
    /// </summary>
    inline constexpr int64_t kTabTrailPassThroughMs = 1000;

    /// <summary>At most how many rows the ‹ › buttons' right-click lists show (the browser's back-button menu).</summary>
    inline constexpr size_t kTabTrailMenuRows = 15;

    /// <summary>What a visit did to the trail — for the caller's log line and whether anything needs saving.</summary>
    enum class TabTrailVisitResult : uint8_t
    {
        Ignored, // the stop had no key: nothing changed
        Refreshed, // the user was on that stop already (a window brought forward, a re-selection): only its facts moved
        Returned, // the trail already ended on that stop (A, a pass-through X, then A again), or a close returned to it
        Added, // a new stop at the end (the stops ahead of the old cursor dropped first)
    };

    namespace detail
    {
        /// <summary>
        /// An ASCII case-insensitive comparison of two keys or window ids — GUID strings, which are compared without regard
        /// to case everywhere else in the engine too. Non-ASCII characters compare exactly.
        /// </summary>
        /// <param name="a">One key.</param>
        /// <param name="b">The other key.</param>
        /// <returns>Whether they are the same key.</returns>
        [[nodiscard]] inline bool TabTrailKeyEq(std::wstring_view a, std::wstring_view b) noexcept
        {
            if (a.size() != b.size())
            {
                return false;
            }
            for (size_t i = 0; i < a.size(); ++i)
            {
                wchar_t x = a[i];
                wchar_t y = b[i];
                // ASCII folding only: a locale-aware fold here would make two GUID-shaped keys equal on one machine and not on
                // another.
                if (x >= L'A' && x <= L'Z')
                {
                    x = static_cast<wchar_t>(x + 32);
                }
                if (y >= L'A' && y <= L'Z')
                {
                    y = static_cast<wchar_t>(y + 32);
                }
                if (x != y)
                {
                    return false;
                }
            }
            return true;
        }

        /// <summary>
        /// The cursor made valid: -1 for an empty trail, else clamped into the stops. Every operation starts from it, so a
        /// hand-edited or older document can never index past the vector.
        /// </summary>
        /// <param name="trail">The trail whose cursor is checked; its cursor and freshIndex are corrected in place.</param>
        inline void TabTrailNormalize(TabTrail& trail) noexcept
        {
            const auto size = static_cast<int32_t>(trail.stops.size());
            if (size == 0)
            {
                trail.cursor = -1;
                trail.freshIndex = -1;
                return;
            }
            trail.cursor = std::clamp(trail.cursor, int32_t{ 0 }, size - 1);
            if (trail.freshIndex >= size)
            {
                trail.freshIndex = -1;
            }
        }

        /// <summary>
        /// Copy a visit's display facts onto the stop it lands on — a rename, a move to another window or a new folder is shown
        /// from then on. An empty fact keeps the old one (a tab whose title or folder could not be read must not blank a row).
        /// </summary>
        /// <param name="target">The stop in the trail.</param>
        /// <param name="facts">The visit's stop.</param>
        /// <exception cref="std::bad_alloc">If a string cannot be copied.</exception>
        inline void TabTrailRefreshFacts(TabTrailStop& target, const TabTrailStop& facts)
        {
            if (!facts.title.empty())
            {
                target.title = facts.title;
            }
            if (!facts.folder.empty())
            {
                target.folder = facts.folder;
            }
            if (!facts.windowId.empty())
            {
                target.windowId = facts.windowId;
            }
        }
    }

    /// <summary>
    /// Whether two stops name the same tab: the same kind and the same key, or — two shell stops both still waiting for their
    /// window's restore — the same window and the same place among its shell tabs. A stop with neither (an empty key, no
    /// restore index) matches nothing, itself included, so a tab whose key could not be read never merges with another.
    /// </summary>
    /// <param name="a">One stop.</param>
    /// <param name="b">The other stop.</param>
    /// <returns>Whether they are the same stop.</returns>
    [[nodiscard]] inline bool TabTrailSameStop(const TabTrailStop& a, const TabTrailStop& b) noexcept
    {
        if (a.kind != b.kind)
        {
            return false;
        }
        if (!a.key.empty() && !b.key.empty())
        {
            return detail::TabTrailKeyEq(a.key, b.key);
        }
        if (a.key.empty() && b.key.empty() && a.restoreShellIndex >= 0 && b.restoreShellIndex >= 0)
        {
            return a.restoreShellIndex == b.restoreShellIndex && detail::TabTrailKeyEq(a.windowId, b.windowId);
        }
        return false;
    }

    /// <summary>
    /// Merge neighbors that name the same tab into one stop (the later one, with the cursor and the fresh mark moved along).
    /// Needed after anything that renames or removes stops: [A, X, A] with X removed would otherwise make Back land on the tab
    /// already on screen.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <returns>How many stops were merged away.</returns>
    /// <exception cref="std::bad_alloc">If the new vector cannot be allocated (the trail is then unchanged).</exception>
    inline size_t TabTrailCollapseNeighbors(TabTrail& trail)
    {
        detail::TabTrailNormalize(trail);
        if (trail.stops.size() < 2)
        {
            return 0;
        }
        std::vector<TabTrailStop> kept;
        kept.reserve(trail.stops.size());
        int32_t cursor = -1;
        int32_t fresh = -1;
        for (size_t i = 0; i < trail.stops.size(); ++i)
        {
            const auto index = static_cast<int32_t>(i);
            if (!kept.empty() && TabTrailSameStop(kept.back(), trail.stops[i]))
            {
                // The later stop replaces its twin: it holds the newer arrival and facts. Whatever pointed at the twin points
                // at the merged stop.
                kept.back() = trail.stops[i];
            }
            else
            {
                kept.push_back(trail.stops[i]);
            }
            const auto at = static_cast<int32_t>(kept.size()) - 1;
            if (index == trail.cursor)
            {
                cursor = at;
            }
            if (index == trail.freshIndex)
            {
                fresh = at;
            }
        }
        const size_t merged = trail.stops.size() - kept.size();
        trail.stops = std::move(kept);
        trail.cursor = cursor;
        trail.freshIndex = fresh;
        detail::TabTrailNormalize(trail);
        return merged;
    }

    /// <summary>
    /// Remove every stop `drop` picks — a shell tab that is gone, a pending shell its window did not restore — keeping the
    /// cursor on the nearest stop at or before it that stays (the first stop when none before it stays), then merge the
    /// neighbors the removal brought together. ⚠ Never use it for a CLOSED session: its stop stays, dimmed in the lists, so
    /// the user can reopen it.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="drop">Whether a stop goes. Called once per stop, in order.</param>
    /// <returns>How many stops were removed (merges not counted).</returns>
    /// <exception cref="std::bad_alloc">If the new vector cannot be allocated.</exception>
    /// <exception>Whatever `drop` throws propagates, and the trail is then unchanged.</exception>
    inline size_t TabTrailRemoveIf(TabTrail& trail, const std::function<bool(const TabTrailStop&)>& drop)
    {
        detail::TabTrailNormalize(trail);
        if (trail.stops.empty() || !drop)
        {
            return 0;
        }
        std::vector<TabTrailStop> kept;
        kept.reserve(trail.stops.size());
        int32_t cursor = -1;
        int32_t fresh = -1;
        for (size_t i = 0; i < trail.stops.size(); ++i)
        {
            const auto index = static_cast<int32_t>(i);
            if (drop(trail.stops[i]))
            {
                continue;
            }
            kept.push_back(trail.stops[i]);
            const auto at = static_cast<int32_t>(kept.size()) - 1;
            if (index <= trail.cursor)
            {
                cursor = at; // the last kept stop at or before the old cursor
            }
            if (index == trail.freshIndex)
            {
                fresh = at;
            }
        }
        const size_t removed = trail.stops.size() - kept.size();
        if (removed == 0)
        {
            return 0;
        }
        if (cursor < 0 && !kept.empty())
        {
            cursor = 0; // every stop up to the cursor went: the oldest one left is where the user is now taken to be
        }
        trail.stops = std::move(kept);
        trail.cursor = cursor;
        trail.freshIndex = fresh;
        detail::TabTrailNormalize(trail);
        TabTrailCollapseNeighbors(trail);
        return removed;
    }

    /// <summary>
    /// Record an ORDINARY visit — the user arrived at a tab by anything but the trail itself: a click on a tab, Ctrl+Tab,
    /// Alt+→, a card's double-click, a toast, a launch, a window brought forward. The browser's rule plus the pass-through rule:
    ///   1. the stop the user is on already → only its facts are refreshed (a window brought forward is not a new stop);
    ///   2. the stop being left is stamped, and the stops AHEAD of it are dropped (going somewhere new from the middle);
    ///   3. the stop being left goes too when the latest ordinary visit ADDED it less than kTabTrailPassThroughMs ago (a
    ///      tab only passed through);
    ///   4. a trail that now ends on the same tab returns there (A, a passed-through X, A again = A);
    ///   5. otherwise the stop is added at the end, and the oldest goes past kTabTrailMaxStops.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="stop">The tab arrived at, with its display facts (its arrival and departure stamps are ignored).</param>
    /// <param name="nowUnixMs">The wall clock now; a clock that went backwards never counts as a pass-through.</param>
    /// <returns>What the visit did.</returns>
    /// <exception cref="std::bad_alloc">If a stop cannot be copied; the trail may then hold the departure stamp only.</exception>
    inline TabTrailVisitResult TabTrailVisit(TabTrail& trail, const TabTrailStop& stop, int64_t nowUnixMs)
    {
        if (stop.key.empty())
        {
            return TabTrailVisitResult::Ignored; // a tab whose key could not be read is no stop (TabTrailSameStop would never match it)
        }
        detail::TabTrailNormalize(trail);
        if (trail.cursor >= 0 && TabTrailSameStop(trail.stops[static_cast<size_t>(trail.cursor)], stop))
        {
            detail::TabTrailRefreshFacts(trail.stops[static_cast<size_t>(trail.cursor)], stop);
            return TabTrailVisitResult::Refreshed;
        }
        if (trail.cursor >= 0)
        {
            trail.stops[static_cast<size_t>(trail.cursor)].leftAtUnixMs = nowUnixMs;
            // The browser's rule: a new arrival from the middle of the trail drops what was ahead of it.
            const auto keep = static_cast<size_t>(trail.cursor) + 1;
            if (keep < trail.stops.size())
            {
                trail.stops.erase(trail.stops.begin() + static_cast<std::ptrdiff_t>(keep), trail.stops.end());
            }
            // The pass-through rule: only the stop the latest ordinary visit ADDED, and only within the threshold. A negative
            // span (the wall clock went back) is no pass-through: better a spare stop than a lost one.
            const int64_t stayedMs = nowUnixMs - trail.freshAddedAtUnixMs;
            if (trail.freshIndex == trail.cursor && stayedMs >= 0 && stayedMs < kTabTrailPassThroughMs)
            {
                trail.stops.erase(trail.stops.begin() + trail.cursor);
                --trail.cursor; // -1 when it was the only stop: the trail is empty now
            }
        }
        trail.freshIndex = -1;
        if (trail.cursor >= 0 && TabTrailSameStop(trail.stops[static_cast<size_t>(trail.cursor)], stop))
        {
            auto& back = trail.stops[static_cast<size_t>(trail.cursor)];
            detail::TabTrailRefreshFacts(back, stop);
            back.arrivedAtUnixMs = nowUnixMs;
            back.leftAtUnixMs = 0;
            return TabTrailVisitResult::Returned;
        }
        TabTrailStop added = stop;
        added.arrivedAtUnixMs = nowUnixMs;
        added.leftAtUnixMs = 0;
        added.restoreShellIndex = -1;
        trail.stops.push_back(std::move(added));
        trail.cursor = static_cast<int32_t>(trail.stops.size()) - 1;
        trail.freshIndex = trail.cursor;
        trail.freshAddedAtUnixMs = nowUnixMs;
        while (trail.stops.size() > kTabTrailMaxStops)
        {
            trail.stops.erase(trail.stops.begin());
            --trail.cursor;
            --trail.freshIndex;
        }
        detail::TabTrailNormalize(trail);
        return TabTrailVisitResult::Added;
    }

    /// <summary>
    /// A trail jump landed — Back, Forward or a pick in a list moved the user to `index`. The cursor moves there and nothing is
    /// dropped (Forward still leads back, the browser's rule); the stop left is stamped. A stop reached this way is never a
    /// pass-through, however quickly the user moves on.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="index">The stop arrived at; an index past the end does nothing.</param>
    /// <param name="nowUnixMs">The wall clock now.</param>
    inline void TabTrailArrive(TabTrail& trail, size_t index, int64_t nowUnixMs) noexcept
    {
        detail::TabTrailNormalize(trail);
        if (index >= trail.stops.size())
        {
            return;
        }
        const auto at = static_cast<int32_t>(index);
        if (trail.cursor >= 0 && trail.cursor != at)
        {
            trail.stops[static_cast<size_t>(trail.cursor)].leftAtUnixMs = nowUnixMs;
        }
        trail.cursor = at;
        trail.stops[index].arrivedAtUnixMs = nowUnixMs;
        trail.stops[index].leftAtUnixMs = 0;
        trail.freshIndex = -1;
    }

    /// <summary>
    /// Record the tab Windows Terminal shows after the tab the user was on CLOSED. Nobody chose it, so when it is the nearest
    /// stop behind the closed one that can still be shown, the trail simply steps back to it — the closed stop stays ahead,
    /// dimmed in the lists, and no duplicate of the successor is added. Any other successor is an ordinary visit.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="stop">The successor tab, with its display facts.</param>
    /// <param name="nowUnixMs">The wall clock now.</param>
    /// <param name="showable">Whether a stop's tab exists now; the closed tab's stop answers false.</param>
    /// <returns>What the visit did.</returns>
    /// <exception cref="std::bad_alloc">As TabTrailVisit.</exception>
    /// <exception>Whatever `showable` throws propagates; the trail is then unchanged.</exception>
    inline TabTrailVisitResult TabTrailVisitAfterClose(TabTrail& trail, const TabTrailStop& stop, int64_t nowUnixMs, const std::function<bool(const TabTrailStop&)>& showable)
    {
        if (stop.key.empty())
        {
            return TabTrailVisitResult::Ignored;
        }
        detail::TabTrailNormalize(trail);
        if (trail.cursor >= 0 && TabTrailSameStop(trail.stops[static_cast<size_t>(trail.cursor)], stop))
        {
            detail::TabTrailRefreshFacts(trail.stops[static_cast<size_t>(trail.cursor)], stop);
            return TabTrailVisitResult::Refreshed;
        }
        if (showable)
        {
            for (int32_t i = trail.cursor - 1; i >= 0; --i)
            {
                const auto& candidate = trail.stops[static_cast<size_t>(i)];
                if (!showable(candidate))
                {
                    continue; // another closed or gone stop: Back would step over it too
                }
                if (TabTrailSameStop(candidate, stop))
                {
                    TabTrailArrive(trail, static_cast<size_t>(i), nowUnixMs);
                    detail::TabTrailRefreshFacts(trail.stops[static_cast<size_t>(i)], stop);
                    return TabTrailVisitResult::Returned;
                }
                break; // the nearest stop behind is another tab: the successor is a new stop
            }
        }
        return TabTrailVisit(trail, stop, nowUnixMs);
    }

    /// <summary>
    /// Where Back (direction &lt; 0) or Forward (direction &gt; 0) goes: the nearest stop in that direction whose tab can be
    /// shown and is not the one on screen. Closed sessions and gone shells are stepped over. While the stop arrived at last is
    /// NOT on screen (the Agent Manager page shows, which is no stop), Back goes to that stop first — back to where you were.
    /// </summary>
    /// <param name="trail">The trail (read only).</param>
    /// <param name="direction">Negative = Back, positive = Forward; 0 answers nothing.</param>
    /// <param name="onScreen">The stop the asking window shows, or null when it shows no tab (the Agent Manager page).</param>
    /// <param name="showable">Whether a stop's tab exists now in some window.</param>
    /// <returns>The index to go to, or nothing when there is nowhere to go.</returns>
    /// <exception>Whatever `showable` throws propagates.</exception>
    [[nodiscard]] inline std::optional<size_t> TabTrailStepTarget(const TabTrail& trail, int direction, const TabTrailStop* onScreen, const std::function<bool(const TabTrailStop&)>& showable)
    {
        const auto size = static_cast<int32_t>(trail.stops.size());
        if (size == 0 || direction == 0 || !showable)
        {
            return std::nullopt;
        }
        const int32_t cursor = std::clamp(trail.cursor, int32_t{ 0 }, size - 1);
        const auto isOnScreen = [onScreen](const TabTrailStop& s) { return onScreen && TabTrailSameStop(s, *onScreen); };
        if (direction < 0)
        {
            const int32_t start = isOnScreen(trail.stops[static_cast<size_t>(cursor)]) ? cursor - 1 : cursor;
            for (int32_t i = start; i >= 0; --i)
            {
                const auto& s = trail.stops[static_cast<size_t>(i)];
                if (!isOnScreen(s) && showable(s))
                {
                    return static_cast<size_t>(i);
                }
            }
            return std::nullopt;
        }
        for (int32_t i = cursor + 1; i < size; ++i)
        {
            const auto& s = trail.stops[static_cast<size_t>(i)];
            if (!isOnScreen(s) && showable(s))
            {
                return static_cast<size_t>(i);
            }
        }
        return std::nullopt;
    }

    /// <summary>
    /// Where a CLICK on ‹ or › goes while the user has set the arrows to move through the tab row itself, instead of along the
    /// trail (AppSettings::tabArrowsNeighbor, TAB_TRAIL.md "What a click on ‹ › does"; the user's request of 2026-12-25: "have
    /// a configuration if left and right actually on click moves to previous tab you were at or moves literally the left tab or
    /// right tab. where the default is previous approach"): the tab right beside the one on screen, in this window's strip.
    /// </summary>
    /// <remarks>
    /// It stops at the ends rather than wrapping round: "the tab on the left" of the first tab is no tab, and a jump from one
    /// end of a 700-tab strip to the other is never what a click on an arrow asked for. The keys (Alt+[ / Alt+]) and the
    /// right-click lists stay the trail's in both settings.
    /// </remarks>
    /// <param name="count">How many tabs the window's strip holds.</param>
    /// <param name="onScreen">The strip index of the tab on screen; nothing while the window shows no tab (the Agent Manager
    /// page): › then goes to the first tab and ‹ to the last, as the next-tab and previous-tab keys do from there.</param>
    /// <param name="direction">Negative = ‹, positive = ›; 0 answers nothing.</param>
    /// <returns>The strip index to go to, or nothing when there is no tab on that side. Never throws.</returns>
    [[nodiscard]] constexpr std::optional<uint32_t> TabArrowNeighbor(uint32_t count, std::optional<uint32_t> onScreen, int direction) noexcept
    {
        if (count == 0 || direction == 0)
        {
            return std::nullopt;
        }
        if (!onScreen)
        {
            return direction < 0 ? count - 1 : 0u;
        }
        if (*onScreen >= count)
        {
            return std::nullopt; // an index read from a strip that has shrunk since: no answer beats a wrong tab
        }
        if (direction < 0)
        {
            return *onScreen > 0 ? std::optional<uint32_t>{ *onScreen - 1 } : std::nullopt;
        }
        return *onScreen + 1 < count ? std::optional<uint32_t>{ *onScreen + 1 } : std::nullopt;
    }

    /// <summary>
    /// A session's id changed under its tab — an in-session /clear or /resume, /handover-here's successor — so its stops now
    /// name the new id (the tab is the same; a stop is a tab the user looked at). Neighbors that now name the same tab merge.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="oldId">The superseded session id.</param>
    /// <param name="newId">The id the tab hosts now.</param>
    /// <returns>Whether any stop changed.</returns>
    /// <exception cref="std::bad_alloc">If a key cannot be copied.</exception>
    inline bool TabTrailRekeySession(TabTrail& trail, std::wstring_view oldId, std::wstring_view newId)
    {
        if (oldId.empty() || newId.empty() || detail::TabTrailKeyEq(oldId, newId))
        {
            return false;
        }
        bool changed = false;
        for (auto& s : trail.stops)
        {
            if (s.kind == TabTrailStopKind::Session && detail::TabTrailKeyEq(s.key, oldId))
            {
                s.key = std::wstring{ newId };
                changed = true;
            }
        }
        if (changed)
        {
            TabTrailCollapseNeighbors(trail);
        }
        return changed;
    }

    /// <summary>
    /// A shell tab became a managed session's tab — a `claude` typed into it was adopted — so its stops become session stops
    /// (the same tab; from now on it is named by the session, which survives what a WT_SESSION does not).
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="shellKey">The tab's shell key (its first terminal's WT_SESSION, lowercased).</param>
    /// <param name="sessionId">The session now bound to the tab.</param>
    /// <returns>Whether any stop changed.</returns>
    /// <exception cref="std::bad_alloc">If a key cannot be copied.</exception>
    inline bool TabTrailConvertShellToSession(TabTrail& trail, std::wstring_view shellKey, std::wstring_view sessionId)
    {
        if (shellKey.empty() || sessionId.empty())
        {
            return false;
        }
        bool changed = false;
        for (auto& s : trail.stops)
        {
            if (s.kind == TabTrailStopKind::Shell && detail::TabTrailKeyEq(s.key, shellKey))
            {
                s.kind = TabTrailStopKind::Session;
                s.key = std::wstring{ sessionId };
                changed = true;
            }
        }
        if (changed)
        {
            TabTrailCollapseNeighbors(trail);
        }
        return changed;
    }

    /// <summary>
    /// A window restored its tabs after a start: its shell stops read back from tab-trail.json (pending, named by their place
    /// among the window's shell tabs) get the keys of the shells it restored, in strip order — the order the window record
    /// recreates them in. A pending stop whose place the window did not restore is removed.
    /// </summary>
    /// <param name="trail">The trail, changed in place.</param>
    /// <param name="windowId">The restored window (its record id, the windowId the stops were saved with).</param>
    /// <param name="shellKeysInStripOrder">The keys of the window's shell tabs, left to right.</param>
    /// <returns>How many pending stops got their tab.</returns>
    /// <exception cref="std::bad_alloc">If a key cannot be copied.</exception>
    inline size_t TabTrailResolveRestoredShells(TabTrail& trail, std::wstring_view windowId, const std::vector<std::wstring>& shellKeysInStripOrder)
    {
        if (windowId.empty())
        {
            return 0;
        }
        size_t resolved = 0;
        bool anyUnplaced = false;
        for (auto& s : trail.stops)
        {
            if (s.kind != TabTrailStopKind::Shell || s.restoreShellIndex < 0 || !s.key.empty() || !detail::TabTrailKeyEq(s.windowId, windowId))
            {
                continue;
            }
            const auto place = static_cast<size_t>(s.restoreShellIndex);
            if (place < shellKeysInStripOrder.size() && !shellKeysInStripOrder[place].empty())
            {
                s.key = shellKeysInStripOrder[place];
                s.restoreShellIndex = -1;
                ++resolved;
            }
            else
            {
                anyUnplaced = true;
            }
        }
        if (anyUnplaced)
        {
            const std::wstring window{ windowId };
            TabTrailRemoveIf(trail, [&window](const TabTrailStop& s) {
                return s.kind == TabTrailStopKind::Shell && s.restoreShellIndex >= 0 && s.key.empty() && detail::TabTrailKeyEq(s.windowId, window);
            });
        }
        else if (resolved > 0)
        {
            TabTrailCollapseNeighbors(trail);
        }
        return resolved;
    }

    /// <summary>
    /// The rows of a list, as indices into the stops:
    ///   - direction &lt; 0 (‹'s right-click): the stops behind the user, nearest first — the cursor's own stop too while it is
    ///     not on screen, since Back goes there first;
    ///   - direction &gt; 0 (›'s right-click): the stops ahead, nearest first;
    ///   - direction == 0 (Tab history…): every stop, newest first, the cursor's included.
    /// </summary>
    /// <param name="trail">The trail (read only).</param>
    /// <param name="direction">Which list.</param>
    /// <param name="cursorOnScreen">Whether the asking window shows the cursor's stop.</param>
    /// <param name="maxRows">At most this many rows (0 = none).</param>
    /// <param name="listed">Whether a stop has a row at all — a live tab or a CLOSED session does; a gone shell does not.</param>
    /// <returns>The rows' stop indices, in display order.</returns>
    /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
    /// <exception>Whatever `listed` throws propagates.</exception>
    [[nodiscard]] inline std::vector<size_t> TabTrailListIndices(const TabTrail& trail, int direction, bool cursorOnScreen, size_t maxRows, const std::function<bool(const TabTrailStop&)>& listed)
    {
        std::vector<size_t> rows;
        const auto size = static_cast<int32_t>(trail.stops.size());
        if (size == 0 || maxRows == 0 || !listed)
        {
            return rows;
        }
        const int32_t cursor = std::clamp(trail.cursor, int32_t{ 0 }, size - 1);
        const auto take = [&](int32_t i) {
            if (rows.size() < maxRows && listed(trail.stops[static_cast<size_t>(i)]))
            {
                rows.push_back(static_cast<size_t>(i));
            }
        };
        if (direction < 0)
        {
            for (int32_t i = cursorOnScreen ? cursor - 1 : cursor; i >= 0 && rows.size() < maxRows; --i)
            {
                take(i);
            }
        }
        else if (direction > 0)
        {
            for (int32_t i = cursor + 1; i < size && rows.size() < maxRows; ++i)
            {
                take(i);
            }
        }
        else
        {
            for (int32_t i = size - 1; i >= 0 && rows.size() < maxRows; --i)
            {
                take(i);
            }
        }
        return rows;
    }

    /// <summary>
    /// How long ago, in the words a list row shows: "just now" under 10 s, then "40 s ago", "3 min ago", "2 h ago", "5 d ago"
    /// — the largest whole unit, cut, never rounded up (59 min reads "59 min ago", not "1 h ago").
    /// </summary>
    /// <param name="agoMs">How long ago, in ms; a negative span (a clock that went back) reads "just now".</param>
    /// <returns>The words; never empty.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be built.</exception>
    [[nodiscard]] inline std::wstring TabTrailAgoText(int64_t agoMs)
    {
        constexpr int64_t kSecond = 1000;
        constexpr int64_t kMinute = 60 * kSecond;
        constexpr int64_t kHour = 60 * kMinute;
        constexpr int64_t kDay = 24 * kHour;
        if (agoMs < 10 * kSecond)
        {
            return L"just now";
        }
        if (agoMs < kMinute)
        {
            return std::to_wstring(agoMs / kSecond) + L" s ago";
        }
        if (agoMs < kHour)
        {
            return std::to_wstring(agoMs / kMinute) + L" min ago";
        }
        if (agoMs < kDay)
        {
            return std::to_wstring(agoMs / kHour) + L" h ago";
        }
        return std::to_wstring(agoMs / kDay) + L" d ago";
    }

    /// <summary>
    /// The profile document tab-trail.json: {"version":1,"cursor":N,"stops":[…]}, each stop {"kind","key"|"shellIndex",
    /// "window","title","folder","arrived","left"}. A session stop is saved by its id; a shell stop by its window and its
    /// place among that window's shell tabs (its WT_SESSION means nothing to the next run). A live shell whose place cannot
    /// be told (`shellPlaceOf` answers nothing: its tab is gone) is left out, and the cursor follows the stops written.
    /// </summary>
    /// <param name="trail">The trail to save.</param>
    /// <param name="shellPlaceOf">For a LIVE shell stop: the window that holds its tab now and its place among that
    /// window's shell tabs (strip order), or nothing. May be empty (every live shell is then left out). A pending shell keeps
    /// the place it was read with.</param>
    /// <returns>The document (WriteStateDocument adds the writer stamp).</returns>
    /// <exception cref="std::bad_alloc">If the document cannot be built.</exception>
    /// <exception>Whatever `shellPlaceOf` throws propagates.</exception>
    [[nodiscard]] inline json::Value TabTrailDocument(const TabTrail& trail, const std::function<std::optional<std::pair<std::wstring, int32_t>>(const TabTrailStop&)>& shellPlaceOf)
    {
        auto root = json::Value::MkObj();
        root.Set(L"version", json::Value::MkNum(1));
        auto stops = json::Value::MkArr();
        int32_t written = 0;
        int32_t docCursor = -1;
        const auto cursor = trail.stops.empty() ? -1 : std::clamp(trail.cursor, int32_t{ 0 }, static_cast<int32_t>(trail.stops.size()) - 1);
        for (size_t i = 0; i < trail.stops.size(); ++i)
        {
            const auto& s = trail.stops[i];
            auto item = json::Value::MkObj();
            if (s.kind == TabTrailStopKind::Session)
            {
                if (s.key.empty())
                {
                    continue;
                }
                item.Set(L"kind", json::Value::MkStr(L"session"));
                item.Set(L"key", json::Value::MkStr(s.key));
                item.Set(L"window", json::Value::MkStr(s.windowId));
            }
            else
            {
                std::wstring window = s.windowId;
                int32_t place = s.restoreShellIndex;
                if (place < 0 || !s.key.empty())
                {
                    // A live shell: where its tab is NOW (it may have moved to another window since the stop was made).
                    const auto where = shellPlaceOf ? shellPlaceOf(s) : std::nullopt;
                    if (!where || where->first.empty() || where->second < 0)
                    {
                        continue; // its tab is gone: a stop the next run could never find
                    }
                    window = where->first;
                    place = where->second;
                }
                if (window.empty())
                {
                    continue;
                }
                item.Set(L"kind", json::Value::MkStr(L"shell"));
                item.Set(L"shellIndex", json::Value::MkNum(static_cast<double>(place)));
                item.Set(L"window", json::Value::MkStr(window));
            }
            item.Set(L"title", json::Value::MkStr(s.title));
            item.Set(L"folder", json::Value::MkStr(s.folder));
            item.Set(L"arrived", json::Value::MkNum(static_cast<double>(s.arrivedAtUnixMs)));
            item.Set(L"left", json::Value::MkNum(static_cast<double>(s.leftAtUnixMs)));
            stops.Push(std::move(item));
            if (static_cast<int32_t>(i) <= cursor)
            {
                docCursor = written; // the last written stop at or before the cursor
            }
            ++written;
        }
        if (docCursor < 0 && written > 0)
        {
            docCursor = 0;
        }
        root.Set(L"cursor", json::Value::MkNum(static_cast<double>(docCursor)));
        root.Set(L"stops", std::move(stops));
        return root;
    }

    /// <summary>
    /// The trail a parsed tab-trail.json holds, normalized: entries of an unknown kind, a session without an id and a shell
    /// without a window or place are skipped; shells come back PENDING (no key, their place kept) until their window restores
    /// its tabs; only the newest kTabTrailMaxStops are kept; neighbors that name the same tab merge; the cursor follows the
    /// stops kept. Anything that is not such an object reads as an empty trail.
    /// </summary>
    /// <param name="doc">The parsed document.</param>
    /// <returns>The trail (its pass-through memory empty).</returns>
    /// <exception cref="std::bad_alloc">If the trail cannot be built.</exception>
    [[nodiscard]] inline TabTrail TabTrailFromDocument(const json::Value& doc)
    {
        TabTrail trail;
        if (doc.type != json::Value::Type::Obj)
        {
            return trail;
        }
        const int64_t savedCursor = doc.I64At(L"cursor", -1);
        const auto* stops = doc.Find(L"stops");
        if (!stops || stops->type != json::Value::Type::Arr)
        {
            return trail;
        }
        int32_t cursor = -1;
        for (size_t i = 0; i < stops->arr.size(); ++i)
        {
            const auto& item = stops->arr[i];
            if (item.type != json::Value::Type::Obj)
            {
                continue;
            }
            TabTrailStop s;
            const auto kind = item.StrAt(L"kind");
            s.windowId = item.StrAt(L"window");
            if (kind == L"session")
            {
                s.kind = TabTrailStopKind::Session;
                s.key = item.StrAt(L"key");
                if (s.key.empty())
                {
                    continue;
                }
            }
            else if (kind == L"shell")
            {
                s.kind = TabTrailStopKind::Shell;
                const int64_t place = item.I64At(L"shellIndex", -1);
                // A place past any real strip is a damaged entry, not a tab to wait for.
                if (place < 0 || place > 100000 || s.windowId.empty())
                {
                    continue;
                }
                s.restoreShellIndex = static_cast<int32_t>(place);
            }
            else
            {
                continue; // a kind this build does not know (a newer build's): its window never offers it
            }
            s.title = item.StrAt(L"title");
            s.folder = item.StrAt(L"folder");
            s.arrivedAtUnixMs = item.I64At(L"arrived", 0);
            s.leftAtUnixMs = item.I64At(L"left", 0);
            trail.stops.push_back(std::move(s));
            if (static_cast<int64_t>(i) <= savedCursor)
            {
                cursor = static_cast<int32_t>(trail.stops.size()) - 1; // the last kept stop at or before the saved cursor
            }
        }
        if (trail.stops.empty())
        {
            return trail;
        }
        trail.cursor = cursor < 0 ? 0 : cursor;
        while (trail.stops.size() > kTabTrailMaxStops)
        {
            trail.stops.erase(trail.stops.begin());
            --trail.cursor;
        }
        detail::TabTrailNormalize(trail);
        TabTrailCollapseNeighbors(trail);
        return trail;
    }
}
