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
//     session whose claude is not running, in the closed cards' gray — counting the closed sessions the header's Closed toggle
//     brings below the cards. Clicked like a state's since By State has a Closed row (below);
//   - WHICH: "Only states with sessions" — a state with no session takes no room (a PICKED state keeps its circle at 0, so
//     the pick can still be dropped from the row);
//   - and "rename Sess button to 'Closed' as it shows closed tabs" (the header's toggle; its AutomationId stays am.side.sess).
//
// THE CLOSED CIRCLE IS A STATE'S CIRCLE (SIDE_PANEL.md §2l "Closed tabs" — the user's request of 2026-12-24, "Add to sidemenu's
// filter a row for Closed Tabs which allows to only show closed tabs or exclude filterwise closed tabs", whose row they put
// "Inside By State"): it stands for the funnel's Closed tabs row as the other circles stand for theirs — a click picks or
// drops Closed in By State, a right-click leaves the closed sessions out or brings them back, and it is ringed, dimmed and
// counted by the same rules. ⚠ Neither click moves the header's Closed toggle, which alone decides whether the list holds
// closed sessions at all (their "it stays working as today while filter is ontop of it filtering it"): with the toggle off
// the circle counts 0 and shows only while Closed is picked or left out, so the pick can still be dropped from the row.
//
// THE QUEUE'S CIRCLE (SIDE_PANEL.md §2l "By Queue" — the user's pick of 2026-12-25, "Counts line + right-click menus"): last on
// the line, the app's ⏳ in place of a dot, counting the sessions with at least one prompt waiting in their Prompt Queue. It
// stands for the funnel's Queued row as a state's circle stands for its own: a click picks or drops every number but 0, a
// right-click leaves the queued sessions out or brings them back. It is no state — a queued session is counted in its state's
// circle as well —, so it answers to By Queue's numbers alone: they ring it and dim it, By State never does.
//
// THE COUNTS are the funnel's By State counts (faceted): a state's circle — the closed one too — counts the sessions in that
// state that EVERY filter but By State and its ⊘ twin keeps — the typed text included. So with no state picked the circles
// count exactly the cards the list shows (they add up to the N of "N of M"), and with states picked an unpicked circle says
// how many cards a click on it would add. Only what APPLIES counts (a paused row and a switched-off chip narrow
// nothing): the caller judges every session with the list's own matcher (SidePanelFilterMatcher::Passed +
// SidePanelPassesAllButMask(…, SidePanelFacetPairBits(State))).
//
// NOT (SIDE_PANEL.md §2l "NOT: leave out" — the user's pick of 2026-12-05, "+ menu + stats circles"): a RIGHT-click on a
// state's circle leaves that state out (⊘ By State: TerminalPage::_SidePanelToggleStatsNotState, the funnel row's ⊘), or
// brings it back. A ⊘ state's circle wears the NOT ring (bright while it applies, faint while paused) and a ⊘ mark before its
// number, and keeps its count — how many a left-click would bring back as the state's ✓ pick (a ✓ lifts the ⊘).
//
// The queue's circle counts the same way with By Queue's numbers left out instead (SidePanelFacetPairBits(Queued)).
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
    // How many circles the row can hold in all: the states, the closed sessions' circle, the queue's.
    inline constexpr size_t kSidePanelStatsCircleCount = kSidePanelStatsStateCount + 2;
    // The closed sessions' circle's place: last of By State's, as the closed cards come last in the list (below the open ones).
    inline constexpr size_t kSidePanelStatsClosedIndex = kSidePanelStatsStateCount;
    // The queue's circle's place: after them all, because it counts sessions the circles before it have counted already.
    inline constexpr size_t kSidePanelStatsQueuedIndex = kSidePanelStatsStateCount + 1;
    // The closed circle's id word (am.side.stats.closed): Closed's own word, as the state circles use their By State token
    // (am.side.stats.running).
    inline constexpr const wchar_t* kSidePanelStatsClosedToken = kSidePanelClosedToken;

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

    // What ONE list update counts for the row: per state, and for Closed, the sessions every filter but By State keeps. Plain
    // values, filled by TerminalPage::_SidePanelRebuildCards while it judges the sessions.
    struct SidePanelStatsCounts
    {
        size_t states[kSidePanelStatsStateCount]{}; // per kSidePanelStateChoices entry (same order)
        // The closed sessions every filter but By State keeps, loaded into the list or not: what the closed list's query found
        // (it is asked without By State: SidePanelHistory.h's SidePanelHistoryQueryFilters). So it is also what the list
        // shows of them — unless a state pick hides them (SidePanelStatesKeepClosed), and then it says what a click on the
        // circle would bring back. 0 while the header's Closed toggle is off: the filter alone never brings one.
        size_t closed{ 0 };
        // The sessions with at least one prompt waiting, open or closed, that every filter but By Queue's numbers keeps: what a
        // click on the queue's circle would list. Each is in a state's count (or in `closed`) as well: never add this to them.
        size_t queued{ 0 };

        // Count one OPEN session in its state's circle (a closed one is `closed`'s, whatever state its record carries).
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
        bool shown{ false }; // the circle takes its place in the row (a session counts in it, or its state is picked or left out)
        bool closed{ false }; // the closed sessions' circle: drawn as the tab's half-filled dot, and `state` means nothing on it
        bool queued{ false }; // the queue's circle: drawn as the app's ⏳, and neither `state` nor By State means anything on it
        SessionState state{ SessionState::Idle }; // the state (a state circle; Idle for the closed circle and the queue's, never read for them)
        // What its two clicks toggle: its By State bit (SidePanelFilters::states; the closed circle's is kSidePanelClosedStateBit) —
        // but on the queue's circle By Queue's NUMBERS (kSidePanelSomeQueuedBits, SidePanelFilters::queued). ⚠ Ask `queued` first:
        // the two masks share their low bits, and the queue's would toggle session states.
        uint32_t bit{ 0 };
        const wchar_t* label{ L"" }; // the words the tooltip and the accessible name use ("Waiting for you", "Closed", "Queued")
        const wchar_t* token{ L"" }; // the id word (am.side.stats.<token>): the By State token, "closed" or "queued"
        size_t count{ 0 }; // the number beside the dot
        SidePanelStatsPick pick{ SidePanelStatsPick::None }; // how the state is picked in By State or left out by its ⊘
        // Its sessions are NOT listed: the state filter applies and does not pick this state (the queue's circle: the numbers
        // apply and are "0" alone). Never set on a ⊘ circle: its NOT ring and ⊘ mark say why its sessions are gone, and dimming
        // them would fade the very marks that say it.
        bool dimmed{ false };
    };

    // The row's circles, every one of them in its fixed place (the caller keeps one cell per place and only shows, hides and
    // rewrites it — no element is made or dropped per update).
    //   counts  - what the list update counted (SidePanelStatsCounts).
    //   filters - the window's filter record as it is (picked AND applied state: SidePanelFacetInEffect decides the latter).
    //   returns - kSidePanelStatsCircleCount circles: the states in kSidePanelStateChoices order, then the closed circle, then
    //             the queue's. Each shows while its count is non-zero, or its value is picked or left out (the user's "Only
    //             states with sessions", with the dropped-pick escape).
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
        // One circle's count and its look, from its By State bit: the same for a session state and for Closed, so the two can
        // never be ringed, dimmed or hidden by different rules.
        const auto stand = [&](SidePanelStatsCircle& circle, uint32_t bit, size_t count) noexcept {
            const bool picked = (filters.states & bit) != 0;
            const bool leftOut = (filters.notStates & bit) != 0; // never with `picked` (a value is ✓ or ⊘, never both)
            circle.bit = bit;
            circle.count = count;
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
        };
        for (size_t i = 0; i < kSidePanelStatsStateCount; ++i)
        {
            const auto& choice = kSidePanelStateChoices[i];
            auto& circle = circles[i];
            circle.state = choice.state;
            circle.label = choice.label;
            circle.token = choice.token;
            stand(circle, choice.bit, counts.states[i]);
        }
        // Closed, By State's seventh value (SIDE_PANEL.md §2l "Closed tabs"): while other states are picked its sessions are
        // hidden, and the circle stays, dimmed with its count, because a click on it brings them back.
        auto& closed = circles[kSidePanelStatsClosedIndex];
        closed.closed = true;
        closed.label = kSidePanelClosedLabel;
        closed.token = kSidePanelStatsClosedToken;
        stand(closed, kSidePanelClosedStateBit, counts.closed);
        // The queue's circle: the funnel's Queued row, which is three numbers at once. It is ringed only while ALL of them are
        // picked (the row's own ✓). With one or two of them picked it stays plain, neither ringed nor dimmed: some of its
        // sessions are listed, and a click adds the rest.
        auto& queue = circles[kSidePanelStatsQueuedIndex];
        queue.queued = true;
        queue.label = kSidePanelQueuedLabel;
        queue.token = kSidePanelQueuedToken;
        queue.bit = kSidePanelSomeQueuedBits;
        queue.count = counts.queued;
        const SidePanelQueuedRowPick queuePicked = SidePanelQueuedRowPickOf(filters.queued);
        const SidePanelQueuedRowPick queueLeftOut = SidePanelQueuedRowPickOf(filters.notQueued);
        const bool numbersApply = SidePanelFacetInEffect(filters, SidePanelFacet::Queued);
        if (queueLeftOut == SidePanelQueuedRowPick::All)
        {
            queue.pick = SidePanelFacetInEffect(filters, SidePanelFacet::NotQueued) ? SidePanelStatsPick::NotApplied : SidePanelStatsPick::NotOff;
        }
        else
        {
            queue.pick = queuePicked != SidePanelQueuedRowPick::All ? SidePanelStatsPick::None : (numbersApply ? SidePanelStatsPick::Applied : SidePanelStatsPick::Off);
            queue.dimmed = numbersApply && queuePicked == SidePanelQueuedRowPick::None; // "0" alone: no queued session is listed
        }
        queue.shown = queue.count > 0 || queuePicked != SidePanelQueuedRowPick::None || queueLeftOut != SidePanelQueuedRowPick::None;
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
    //              included" while the Closed toggle is on; " closed on this computer" in the "only closed" view, SIDE_PANEL.md
    //              §2w) — the caller's.
    //   scoped   - whether the card scope decides what is counted. False in the "only closed" view: the closed sessions are the
    //              whole computer's in either scope, so naming the scope there would send the user to a switch that does nothing.
    //   returns  - the text.
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCountTip(bool filtered, std::wstring_view where, bool scoped = true)
    {
        return (filtered ? std::wstring{ L"Cards listed of the sessions" } : std::wstring{ L"All the sessions" }) + std::wstring{ where } +
               (scoped ? L" (Card scope in the \x22EF menu)." : L".");
    }

    // The queue's circle's tooltip: what it counts, then what a click on it does NOW — the funnel's Queued row's click
    // (SidePanelToggleQueued through the one writer) — and what a right-click does. SidePanelStatsCircleTip's words, about the
    // queue filter instead of the state filter.
    //   circle  - the queue's circle (SidePanelStatsCircles).
    //   filters - the record the circles were computed from.
    //   returns - the text.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsQueueTip(const SidePanelStatsCircle& circle, const SidePanelFilters& filters)
    {
        const std::wstring head = std::wstring{ circle.label } + L" \x00B7 " + SidePanelStatsSessions(circle.count) + L" with a prompt waiting in the Prompt Queue";
        const std::wstring rightClick = L" Right-click to leave the queued sessions out of the list.";
        switch (circle.pick)
        {
        case SidePanelStatsPick::Applied:
            return head + L", listed by the queue filter. Click to drop Queued from it." + rightClick;
        case SidePanelStatsPick::Off:
            return head + (filters.paused ? L". Queued is in the queue filter, which is paused." : L". Queued is in the queue filter, whose chip is switched off.") +
                   L" Click to drop it from the filter." + rightClick;
        case SidePanelStatsPick::NotApplied:
            return head + L", left out of the list (not queued). Right-click to bring " + (circle.count == 1 ? L"it" : L"them") +
                   L" back; click to list only the queued sessions instead.";
        case SidePanelStatsPick::NotOff:
            return head + (filters.paused ? L". They are left out by a filter that is paused." : L". They are left out by the \x201Cnot\x201D chip, which is switched off.") +
                   L" Right-click to drop that; click to list the queued sessions instead.";
        case SidePanelStatsPick::None:
        default:
            break;
        }
        if (circle.dimmed)
        {
            return head + L", not listed now: the queue filter lists the sessions with nothing queued. Click to add Queued to it." + rightClick;
        }
        // With one or two of the numbers picked, or a pick that is off, the click completes Queued: said with what it does to a
        // paused row (a pick resumes it).
        const std::wstring resumes = filters.paused ? L" The paused filters apply again with it." : L"";
        if (filters.queued != 0)
        {
            return head + L". The queue filter holds " + SidePanelQueuedWords(filters.queued) + L": click to add every queued session to it." + resumes + rightClick;
        }
        return head + L". Click to list only the queued sessions." + resumes + rightClick;
    }

    // A circle's tooltip: its state and count, then what a click on it does NOW — the same edit as the funnel's By State row
    // (TerminalPage::_SidePanelToggleStatsState: SidePanelToggleState through the one writer, which resumes a paused row
    // when the click ADDS a state). The closed circle says it in the same words, and ends with what no state needs to say:
    // that the header's Closed toggle, not this circle, brings the closed sessions into the list.
    //   circle  - the circle (SidePanelStatsCircles). The queue's answers with SidePanelStatsQueueTip.
    //   filters - the record the circles were computed from (whether any state is picked, whether the row is paused).
    //   returns - the text.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStatsCircleTip(const SidePanelStatsCircle& circle, const SidePanelFilters& filters)
    {
        if (circle.queued)
        {
            return SidePanelStatsQueueTip(circle, filters);
        }
        const std::wstring head = std::wstring{ circle.label } + L" \x00B7 " + SidePanelStatsSessions(circle.count) + (circle.closed ? L" open in no tab" : L"");
        const std::wstring label{ circle.label };
        // The closed circle's last words: a click here filters, the header's toggle lists — so a circle at 0 with Closed picked
        // says where its sessions went.
        const std::wstring closedNote = circle.closed ? std::wstring{ L" The list holds closed sessions only while Closed in the header is on." } : std::wstring{};
        // What a RIGHT-click does (SIDE_PANEL.md §2l "NOT: leave out"): it leaves the state out, or brings a left-out one back.
        const std::wstring rightClick = L" Right-click to leave " + label + L" out of the list." + closedNote;
        switch (circle.pick)
        {
        case SidePanelStatsPick::Applied:
            return head + L", listed by the state filter. Click to drop " + label + L" from it." + rightClick;
        case SidePanelStatsPick::Off:
            return head + L". " + label + (filters.paused ? L" is in the state filter, which is paused." : L" is in the state filter, whose chip is switched off.") +
                   L" Click to drop it from the filter." + rightClick;
        case SidePanelStatsPick::NotApplied:
            return head + L", left out of the list (not " + label + L"). Right-click to bring " + (circle.count == 1 ? L"it" : L"them") +
                   L" back; click to list only the " + label + L" sessions instead." + closedNote;
        case SidePanelStatsPick::NotOff:
            return head + L". " + label + (filters.paused ? L" is left out by a filter that is paused." : L" is left out by the \x201Cnot\x201D chip, which is switched off.") +
                   L" Right-click to drop that; click to list the " + label + L" sessions instead." + closedNote;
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
