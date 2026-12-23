// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel's STATS ROW (SIDE_PANEL.md §2s): the line right under the filter box that counts the cards by
// state — one circle per state in the card's own status color, with its number — then the number of sessions ("12 sessions",
// or "7 of 12" while a filter is picked or text is typed).
//
// The user's request of 2026-11-26: "In side menu, below the filter sessions text box, I would like to have a whole row
// dedicated to stats: the 1119 of 1119 stays, rest moves to newline. '1119 of 1119' -> 'o4 o1 o5 o2  1119 of 1119', each o is
// a circle colored like in the card's status, colored by the status and numbered how many. suggest how and implement".
// Their picks the same day (design-ask with mockups):
//   - WHEN: "Always, in card mode" — a row of its own also with no filter; the chips, Pause filter and Clear move to a line of
//     their own below it, shown while a filter is picked or text is typed (as the whole chips row was before);
//   - A CLICK on a state's circle "Toggle[s] that state filter": it picks or drops that state in the funnel's By State (picks
//     add up; a pick resumes a paused row — the one writer's rule, SidePanelFiltersAfterPick). Picked circles wear a ring;
//     while the state filter applies, the circles of the states it does not list are dimmed but keep their counts, so a
//     click adds them;
//   - CLOSED: "A gray 'closed' circle" — "Same as in the tab status indicator": the tab's HALF-FILLED dot, its sign for a
//     session whose claude is not running, in the closed cards' gray — counting the closed sessions the Closed toggle lists
//     below the cards. Not clickable: a closed session is in no state, so no state pick can list it;
//   - WHICH: "Only states with sessions" — a state with no session takes no room (a PICKED state keeps its circle at 0, so
//     the pick can still be dropped from the row);
//   - and "rename Sess button to 'Closed' as it shows closed tabs" (the header's toggle; its AutomationId stays am.side.sess).
//
// THE COUNTS are the funnel's By State counts (faceted): a state's circle counts the sessions in that state that EVERY filter
// but By State and its ⊘ twin keeps — the typed text included. So with no state picked the circles count exactly the cards
// the list shows (the state circles plus the closed circle add up to the N of "N of M"), and with states picked an unpicked
// circle says how many cards a click on it would add. Only what APPLIES counts (a paused row and a switched-off chip narrow
// nothing): the caller judges every session with the list's own matcher (SidePanelFilterMatcher::Passed +
// SidePanelPassesAllButMask(…, SidePanelFacetPairBits(State))).
//
// NOT (SIDE_PANEL.md §2l "NOT: leave out" — the user's pick of 2026-12-05, "+ menu + stats circles"): a RIGHT-click on a
// state's circle leaves that state out (⊘ By State: TerminalPage::_SidePanelToggleStatsNotState, the funnel row's ⊘), or
// brings it back. A ⊘ state's circle wears the NOT ring (bright while it applies, faint while paused) and a ⊘ mark before its
// number, and keeps its count — how many a left-click would bring back as the state's ✓ pick (a ✓ lifts the ⊘).
//
// WHAT lives here (no WinRT, no XAML, no IO): the counts one list update gathers (SidePanelStatsCounts), the circles the row
// shows and how each looks (SidePanelStatsCircles), the count's words and tooltip, and every circle's tooltip, accessible
// name and UI Automation item status. The app draws them (TerminalPage::_SidePanelUpdateStatsLine, TerminalPage.
// AgentSidePanel.cpp); the m5 harness pins them (TestSidePanelStats, tests_sidepanel.cpp).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator> // std::size — the states' table
#include <string>
#include <string_view>

#include "SidePanelFilters.h" // kSidePanelStateChoices (the states, their bits and words), SidePanelFilters + SidePanelFacetInEffect

namespace Agentmaster
{
    // How many STATE circles the row can hold: one per By State entry, in the board's column order (Running · Waiting for you
    // · Needs approval · Error · Idle · Done — kSidePanelStateChoices).
    inline constexpr size_t kSidePanelStatsStateCount = std::size(kSidePanelStateChoices);
    // How many circles the row can hold in all: the states, then the closed sessions' circle.
    inline constexpr size_t kSidePanelStatsCircleCount = kSidePanelStatsStateCount + 1;
    // The closed sessions' circle's place: LAST, as the closed cards come last in the list (below the open ones).
    inline constexpr size_t kSidePanelStatsClosedIndex = kSidePanelStatsStateCount;
    // The closed circle's id word (am.side.stats.closed) — the state circles use their By State token (am.side.stats.running).
    inline constexpr const wchar_t* kSidePanelStatsClosedToken = L"closed";

    // Where a session state's circle sits in the row (its kSidePanelStateChoices index).
    //   state   - the session's state.
    //   returns - the index, or kSidePanelStatsStateCount for a value no entry owns (none today: a future state is counted in
    //             no circle — never in a wrong one — until the table names it).
    //   throws  - nothing.
    [[nodiscard]] constexpr size_t SidePanelStatsStateIndex(SessionState state) noexcept
    {
        for (size_t i = 0; i < kSidePanelStatsStateCount; ++i)
        {
            if (kSidePanelStateChoices[i].state == state)
            {
                return i;
            }
        }
        return kSidePanelStatsStateCount;
    }

    // What ONE list update counts for the row: per state, the sessions every filter but By State keeps; and the closed
    // sessions the list holds. Plain values, filled by TerminalPage::_SidePanelRebuildCards while it judges the sessions.
    struct SidePanelStatsCounts
    {
        size_t states[kSidePanelStatsStateCount]{}; // per kSidePanelStateChoices entry (same order)
        size_t closed{ 0 }; // the closed sessions listed below the open cards (the Closed toggle's), loaded or not

        // Count one session in its state's circle.
        //   state  - the session's state (a value no entry owns is counted nowhere — see SidePanelStatsStateIndex).
        //   throws - nothing.
        void Note(SessionState state) noexcept
        {
            const size_t i = SidePanelStatsStateIndex(state);
            if (i < kSidePanelStatsStateCount)
            {
                ++states[i];
            }
        }
    };

    // How a state's circle stands in By State — what its RING says. Picked-but-off is told apart from applied on purpose: a
    // paused row (or a switched-off state chip) lists every state, so its picked circles are not dimmed or ringed brightly,
    // but they ARE picked (a click drops them, like the funnel's checked row).
    enum class SidePanelStatsPick : uint8_t
    {
        None, // the state is not picked: no ring
        Applied, // picked, and the state filter applies now: a bright ring
        Off, // picked, but the state filter does not apply (the whole row is paused, or the state chip is switched off): a faint ring
        // ⊘ (SIDE_PANEL.md §2l "NOT: leave out"): the state is LEFT OUT by ⊘ By State —
        NotApplied, // ...and the ⊘ applies now: a bright NOT ring and the ⊘ mark
        NotOff, // ...but the ⊘ does not apply (the row paused, or the "not <state>" chip switched off): a faint NOT ring and the ⊘ mark
    };

    // Is a circle's pick one of the ⊘ ones (its state left out, applied or not)?
    //   pick    - the circle's pick.
    //   returns - true for NotApplied and NotOff.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelStatsPickIsNot(SidePanelStatsPick pick) noexcept
    {
        return pick == SidePanelStatsPick::NotApplied || pick == SidePanelStatsPick::NotOff;
    }

    // ONE circle of the row, as the row shows it.
    struct SidePanelStatsCircle
    {
        bool shown{ false }; // the circle takes its place in the row (a session counts in it, or its state is picked)
        bool closed{ false }; // the closed sessions' circle (the tab's half-filled dot; not clickable), not a state's
        SessionState state{ SessionState::Idle }; // the state (a state circle; Idle for the closed circle, never read for it)
        uint32_t bit{ 0 }; // the state's By State bit (SidePanelFilters::states); 0 for the closed circle
        const wchar_t* label{ L"" }; // the words the tooltip and the accessible name use ("Waiting for you", "closed")
        const wchar_t* token{ L"" }; // the id word (am.side.stats.<token>): the By State token, or "closed"
        size_t count{ 0 }; // the number beside the dot
        SidePanelStatsPick pick{ SidePanelStatsPick::None }; // how the state is picked in By State or left out by its ⊘ (always None for closed)
        // Its sessions are NOT listed: the state filter applies and does not pick this state. Never set on a ⊘ circle: its NOT
        // ring and ⊘ mark say why its sessions are gone, and dimming them would fade the very marks that say it.
        bool dimmed{ false };
    };

    // The row's circles, every one of them in its fixed place (the caller keeps one cell per place and only shows, hides and
    // rewrites it — no element is made or dropped per update).
    //   counts  - what the list update counted (SidePanelStatsCounts).
    //   filters - the window's filter record as it is (picked AND applied state: SidePanelFacetInEffect decides the latter).
    //   returns - kSidePanelStatsCircleCount circles: the states in kSidePanelStateChoices order, then the closed circle.
    //             A state circle shows while its count is non-zero or its state is picked (the user's "Only states with
    //             sessions", with the dropped-pick escape); the closed circle shows while closed sessions are listed.
    //   throws  - nothing.
    [[nodiscard]] inline std::array<SidePanelStatsCircle, kSidePanelStatsCircleCount> SidePanelStatsCircles(const SidePanelStatsCounts& counts, const SidePanelFilters& filters) noexcept
    {
        std::array<SidePanelStatsCircle, kSidePanelStatsCircleCount> circles{};
        // Does the State facet narrow the list NOW (picked, not paused, its chip on)? Only then are unpicked states dimmed
        // and the picked ones ringed brightly; otherwise every state is listed and a pick is merely held.
        const bool stateApplies = SidePanelFacetInEffect(filters, SidePanelFacet::State);
        // ...and does ⊘ By State leave its states out NOW? A ⊘ state's circle is marked either way; only its ring's brightness
        // follows this.
        const bool notApplies = SidePanelFacetInEffect(filters, SidePanelFacet::NotState);
        for (size_t i = 0; i < kSidePanelStatsStateCount; ++i)
        {
            const auto& choice = kSidePanelStateChoices[i];
            auto& circle = circles[i];
            const bool picked = (filters.states & choice.bit) != 0;
            const bool leftOut = (filters.notStates & choice.bit) != 0; // never with `picked` (a value is ✓ or ⊘, never both)
            circle.state = choice.state;
            circle.bit = choice.bit;
            circle.label = choice.label;
            circle.token = choice.token;
            circle.count = counts.states[i];
            if (leftOut)
            {
                circle.pick = notApplies ? SidePanelStatsPick::NotApplied : SidePanelStatsPick::NotOff;
                circle.dimmed = false; // its NOT ring says why its sessions are gone (see SidePanelStatsCircle::dimmed)
            }
            else
            {
                circle.pick = !picked ? SidePanelStatsPick::None : (stateApplies ? SidePanelStatsPick::Applied : SidePanelStatsPick::Off);
                circle.dimmed = stateApplies && !picked;
            }
            // A picked — or left-out — state with no session keeps its circle: dropping a pick must never need the funnel.
            circle.shown = circle.count > 0 || picked || leftOut;
        }
        auto& closed = circles[kSidePanelStatsClosedIndex];
        closed.closed = true;
        closed.label = kSidePanelStatsClosedToken;
        closed.token = kSidePanelStatsClosedToken;
        closed.count = counts.closed;
        // Never dimmed: the closed rows' count is what the LIST holds (a state pick hides every closed session — "a closed
        // session is in no state" — so it then counts 0 and the circle leaves the row instead of promising rows no click adds).
        closed.shown = counts.closed > 0;
        return circles;
    }

    // "1 session" / "12 sessions": a count and its noun.
    //   n       - the count.
    //   returns - the words.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsSessions(size_t n)
    {
        return std::to_wstring(n) + (n == 1 ? L" session" : L" sessions");
    }

    // The row's count, after the circles: "N of M" while something in the chips line could narrow the list (a filter picked
    // or text typed — paused or not, as the old chips row read it: a paused row says "M of M"), else "N sessions".
    //   shown    - the cards listed (open + closed).
    //   total    - the sessions of the scope (open + closed while the Closed toggle is on).
    //   filtered - a filter is picked or text is typed (the chips line shows).
    //   returns  - the words. No thousands separator: the row's numbers read as the user wrote them ("1119 of 1119").
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCountWords(size_t shown, size_t total, bool filtered)
    {
        return filtered ? std::to_wstring(shown) + L" of " + std::to_wstring(total) : SidePanelStatsSessions(shown);
    }

    // The count's tooltip: what the number counts and where the scope is set — "Cards listed of the sessions in this window
    // (Card scope in the ⋯ menu)." while filtered, "All the sessions in this window (…)." while not. The scope's words end the
    // phrase, so ", closed ones included" reads right after either.
    //   filtered - as for SidePanelStatsCountWords.
    //   where    - the scope's words with their leading space (" in this window", " across all windows", plus ", closed ones
    //              included" while the Closed toggle is on) — the caller's SidePanelScopeWords.
    //   returns  - the text.
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCountTip(bool filtered, std::wstring_view where)
    {
        return (filtered ? std::wstring{ L"Cards listed of the sessions" } : std::wstring{ L"All the sessions" }) + std::wstring{ where } +
               L" (Card scope in the \x22EF menu).";
    }

    // A circle's tooltip: its state and count, then what a click on it does NOW — the same edit as the funnel's By State row
    // (TerminalPage::_SidePanelToggleStatsState: SidePanelToggleState through the one writer, which resumes a paused row
    // when the click ADDS a state).
    //   circle  - the circle (SidePanelStatsCircles).
    //   filters - the record the circles were computed from (whether any state is picked, whether the row is paused).
    //   returns - the text.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCircleTip(const SidePanelStatsCircle& circle, const SidePanelFilters& filters)
    {
        if (circle.closed)
        {
            // What it counts and why no click: the closed rows are the header's Closed toggle's, and no state pick lists them.
            const bool one = circle.count == 1;
            return std::to_wstring(circle.count) + (one ? L" closed session, open in no tab: listed" : L" closed sessions, open in no tab: listed") +
                   L" below the open cards while Closed in the header is on. A state filter hides " + (one ? L"it" : L"them") +
                   L": a closed session is in no state.";
        }
        const std::wstring head = std::wstring{ circle.label } + L" \x00B7 " + SidePanelStatsSessions(circle.count);
        const std::wstring label{ circle.label };
        // What a RIGHT-click does (SIDE_PANEL.md §2l "NOT: leave out"): it leaves the state out, or brings a left-out one back.
        const std::wstring rightClick = L" Right-click to leave " + label + L" out of the list.";
        switch (circle.pick)
        {
        case SidePanelStatsPick::Applied:
            return head + L", listed by the state filter. Click to drop " + label + L" from it." + rightClick;
        case SidePanelStatsPick::Off:
            return head + L". " + label + (filters.paused ? L" is in the state filter, which is paused." : L" is in the state filter, whose chip is switched off.") +
                   L" Click to drop it from the filter." + rightClick;
        case SidePanelStatsPick::NotApplied:
            return head + L", left out of the list (not " + label + L"). Right-click to bring " + (circle.count == 1 ? L"it" : L"them") +
                   L" back; click to list only the " + label + L" sessions instead.";
        case SidePanelStatsPick::NotOff:
            return head + L". " + label + (filters.paused ? L" is left out by a filter that is paused." : L" is left out by the \x201Cnot\x201D chip, which is switched off.") +
                   L" Right-click to drop that; click to list the " + label + L" sessions instead.";
        case SidePanelStatsPick::None:
        default:
            break;
        }
        if (circle.dimmed)
        {
            return head + L", not listed now: the state filter lists other states. Click to add " + label + L" to it." + rightClick;
        }
        if (filters.states != 0)
        {
            // Picks are held but off (paused, or the state chip switched off): a click ADDS this state, which switches the state
            // filter on again with every state it held — never "only this one" — and, in a paused row, resumes the whole row.
            return head + L". Click to add " + label + L" to the state filter" +
                   (filters.paused ? L": the paused filters apply again with it." : L", which then applies again.") + rightClick;
        }
        // In a paused row the click is a pick, and a pick resumes the row (the user's "A pick resumes"): whatever the pause
        // covers — other filters, or only the typed text — applies again with the new state. (A pause with nothing left to
        // cover never stays on the record: SidePanelSettlePause drops it, so `paused` always covers something here.)
        return head + L". Click to list only the " + label + L" sessions; click more circles to add their states." +
               (filters.paused ? L" The paused filters apply again with it." : L"") + rightClick;
    }

    // A circle's accessible name (its content is a dot and a number, which name nothing): "Running, 4 sessions".
    //   circle  - the circle.
    //   returns - the name.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCircleName(const SidePanelStatsCircle& circle)
    {
        return std::wstring{ circle.label } + L", " + SidePanelStatsSessions(circle.count);
    }

    // A circle's UI Automation item status — the ring and the dimming are pixels only: "checked" (picked, applied),
    // "checked; paused" (picked, the state filter not applying), "left out" / "left out; paused" (⊘), "not listed" (dimmed),
    // "" otherwise. The funnel's pick rows say "checked" / "left out" and the chips "paused" in the same sense.
    //   circle  - the circle.
    //   returns - the status.
    //   throws  - nothing (a view of a literal).
    [[nodiscard]] inline std::wstring_view SidePanelStatsCircleStatus(const SidePanelStatsCircle& circle) noexcept
    {
        switch (circle.pick)
        {
        case SidePanelStatsPick::Applied:
            return L"checked";
        case SidePanelStatsPick::Off:
            return L"checked; paused";
        case SidePanelStatsPick::NotApplied:
            return L"left out";
        case SidePanelStatsPick::NotOff:
            return L"left out; paused";
        case SidePanelStatsPick::None:
        default:
            return circle.dimmed ? std::wstring_view{ L"not listed" } : std::wstring_view{};
        }
    }
}
