// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (SIDE_PANEL.md section 2x - the card of the tab on screen is always in view): the decisions behind it.
//
// WHAT: the side panel lists every session as a card, and the user wants to see the card of the tab they are in ("When user
// changes the selected tab, the cards in sidemenu needs to scroll to the selected to have it in view", 2026-12-26). Their
// four picks, made on working mock-ups:
//   - "A third down, if needed": a tab change takes the list to the card. A card out of view comes to rest a third of the
//     way down, so cards show above and below it; a card that already shows whole stays where it is.
//   - "Glide, then a glow": the list glides there, and the card then lights up. A card far away is first hopped to, so no
//     glide is longer than about a screen.
//   - "Stick it to the edge": between two tab changes the list never moves by itself. A card that leaves the view (a sent
//     prompt puts it first, the user scrolls) stands in at the edge it left by.
//   - "Its card on top": a card that the typed text or a filter keeps out of the list stands at the list's top.
//
// HOW IT IS SPLIT: SidePanelTabCardSideOf says whether a row shows whole; PlanSidePanelTabCardScroll says where a tab change
// takes the list; SidePanelTabCardPlaceFor says where the stand-in card is; NextSidePanelTabCardGlideStep says when a glide is
// over. The first is used by the next two on purpose: a card that the list was just taken to can never also stand at an edge.
//
// The caller (TerminalPage.AgentSidePanel.cpp) reads the ScrollViewer, moves it and draws; nothing here knows XAML.
//
// Pure, header-only, pure-ASCII source (the VirtualListWindow.h idiom): no Windows, no WinRT, so the m5 harness tests it
// without a build of the app. Every std::min / std::max is written (std::min)(...): the harness includes <windows.h> without
// NOMINMAX, whose macros would otherwise eat the calls (C2589).
// Unit-tested: tests_sidepanel.cpp (TestSidePanelTabCard).

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Agentmaster
{
    // How much of a row may be cut off at an edge while it still counts as showing whole (DIPs). A row is a card plus 2 DIPs of
    // margin above and below it, so a row cut by this much still shows its whole card; it also absorbs layout rounding.
    inline constexpr double kSidePanelTabCardSlackDip = 2.0;

    // Where a card that was out of view comes to rest: this share of the view stays above it (the user's "a third of the way
    // down"), so the newer cards above it are in sight as well as the older ones below.
    inline constexpr double kSidePanelTabCardRestViewports = 1.0 / 3.0;

    // The longest way the list glides, in views. For a card farther than this the list first hops to within
    // kSidePanelTabCardHopViewports of its goal and glides from there: the user still sees which way it went, and a glide
    // neither races past hundreds of cards nor has to build them (only the rows near the view have cards, SIDE_PANEL.md
    // section 2f).
    inline constexpr double kSidePanelTabCardGlideViewports = 1.3;

    // How far from its goal a hop leaves the list, in views, on the side the list comes from. NOTE: never more than 1. The caller
    // builds the cards around the row before it hops (RowsAroundRow: a view past either edge the row could end at), and those
    // fill the view a hop of up to one view lands in, so no blank list is ever on screen. TestSidePanelTabCard checks it against
    // the real planner, at both ends of the list too.
    inline constexpr double kSidePanelTabCardHopViewports = 0.8;

    // The list must be at least this many rows tall for a card to stand at its edge or on its top. In a smaller one the
    // stand-in would cover most of what is left to see, and the list could hardly be used.
    inline constexpr double kSidePanelTabCardMinListRows = 2.0;

    // The list counts as moved, or as being at an offset, within this many DIPs: a ScrollViewer reports offsets that differ
    // from the asked one in the last digits, and a scroll shorter than this shows nothing.
    inline constexpr double kSidePanelTabCardOffsetEpsilonDip = 1.0;

    // A glide that was asked for this long ago and has not arrived is looked at (ms): a ScrollViewer's own animated scroll is
    // over well before it.
    inline constexpr uint64_t kSidePanelTabCardGlideDueMs = 900;

    // ...and it counts as over once the list has stood still for this long (ms): shorter pauses are the frames of a glide, or
    // the notches of a wheel the user is turning.
    inline constexpr uint64_t kSidePanelTabCardGlideStillMs = 200;

    // Where a row is, seen from the view.
    enum class SidePanelTabCardSide : uint8_t
    {
        InView, // it shows whole (within the slack), or nothing is known about it yet
        Above, // some of it is past the view's top edge
        Below, // some of it is past the view's bottom edge
    };

    // Does the row show whole, and if not, which way is it? The one rule of "in view" for the scroll and for the stand-in.
    // A row that sticks out at both edges (a view smaller than a row) counts as above when its top is cut off, else as below.
    //   rowTop    - the row's top, DIPs from the top of the list's content.
    //   rowHeight - the row's height with its margins (the list's stride).
    //   offset    - how far the list is scrolled (the ScrollViewer's VerticalOffset).
    //   viewport  - the height the rows show in (its ViewportHeight).
    //   returns   - the side. InView for a list without a size and for any number that is not finite: nothing then moves, and
    //               nothing is drawn, on a guess.
    //   throws    - nothing.
    [[nodiscard]] inline SidePanelTabCardSide SidePanelTabCardSideOf(double rowTop, double rowHeight, double offset, double viewport) noexcept
    {
        if (!std::isfinite(rowTop) || !std::isfinite(rowHeight) || !std::isfinite(offset) || !std::isfinite(viewport) ||
            rowHeight <= 0.0 || viewport <= 0.0)
        {
            return SidePanelTabCardSide::InView;
        }
        if (rowTop < offset - kSidePanelTabCardSlackDip)
        {
            return SidePanelTabCardSide::Above;
        }
        if (rowTop + rowHeight > offset + viewport + kSidePanelTabCardSlackDip)
        {
            return SidePanelTabCardSide::Below;
        }
        return SidePanelTabCardSide::InView;
    }

    // Where a tab change takes the list.
    struct SidePanelTabCardScroll
    {
        bool move{ false }; // the list has to move; false: the card shows whole, or the list cannot bring it any closer
        bool hop{ false }; // the card is far away: be at `hopTo` first, at once, then glide to `to`
        double hopTo{ 0.0 }; // read only with `hop`
        double to{ 0.0 }; // the offset the list comes to rest at (the current one when it does not move)

        bool operator==(const SidePanelTabCardScroll& other) const noexcept = default;
    };

    // Plan the scroll that brings the tab's card into view (the user's "A third down, if needed").
    //   rowTop, rowHeight, offset, viewport - as in SidePanelTabCardSideOf.
    //   scrollable - the list's greatest offset (the ScrollViewer's ScrollableHeight); less than 0 or not finite counts as 0.
    //   returns    - the plan. Its offsets are always inside [0, scrollable], so near the list's ends the card rests higher or
    //                lower than a third: at the very top the first card stays first.
    //   throws     - nothing.
    // NOTE: ask again after a hop, with the offset the hop left. The plan is then a plain glide.
    [[nodiscard]] inline SidePanelTabCardScroll PlanSidePanelTabCardScroll(double rowTop, double rowHeight, double offset, double viewport, double scrollable) noexcept
    {
        SidePanelTabCardScroll plan;
        plan.to = offset;
        if (SidePanelTabCardSideOf(rowTop, rowHeight, offset, viewport) == SidePanelTabCardSide::InView)
        {
            return plan;
        }
        const double greatest = std::isfinite(scrollable) ? (std::max)(0.0, scrollable) : 0.0;
        // A third of the view above the card, but never so much that its own bottom would be cut off (a very low list).
        const double above = (std::min)(viewport * kSidePanelTabCardRestViewports, (std::max)(0.0, viewport - rowHeight));
        const double to = (std::min)((std::max)(0.0, rowTop - above), greatest);
        const double way = std::abs(to - offset);
        if (way < kSidePanelTabCardOffsetEpsilonDip)
        {
            return plan; // the list already is where it would go (it is at its end, or smaller than the card)
        }
        plan.move = true;
        plan.to = to;
        if (way > viewport * kSidePanelTabCardGlideViewports)
        {
            // Between the offset it leaves and its goal, so inside the list like both of them.
            const double back = viewport * kSidePanelTabCardHopViewports;
            plan.hop = true;
            plan.hopTo = to > offset ? to - back : to + back;
        }
        return plan;
    }

    // Where the stand-in for the tab's card is drawn.
    enum class SidePanelTabCardPlace : uint8_t
    {
        None, // nowhere: the card shows whole in the list, or there is no card to stand in for
        Top, // at the list's top edge: the card's own row is above the view
        Bottom, // at the list's bottom edge: its row is below the view
        OnTop, // above the first row, in a room made for it: the typed text or a filter keeps the card out of the list
    };

    // What the place is decided from. The defaults give None.
    struct SidePanelTabCardFacts
    {
        bool on{ false }; // the setting is on, and the tab on screen shows a session
        bool listShown{ false }; // the card list is on screen: the panel is expanded and the AI view does not cover it
        bool listed{ false }; // the session has a row
        // It has no row because the typed text or a filter hides it. False for a session the list has not heard of yet, and in
        // the view that lists closed sessions only: that view is not a filter, and an open session's card has no place in it.
        bool leftOut{ false };
        double rowTop{ 0.0 }; // read only when listed; this and the next three as in SidePanelTabCardSideOf
        double rowHeight{ 0.0 };
        double offset{ 0.0 };
        double viewport{ 0.0 };
        // The list's whole height on screen, with the room made for a card on top. NOTE: not `viewport`, which shrinks by that
        // room: judged by it, a list of just over two rows would make the room, become too small, take it back, and so on.
        double listHeight{ 0.0 };
    };

    // Where the stand-in card goes now (the user's "Stick it to the edge" and "Its card on top"). Asked at every scroll step, so
    // it is a handful of comparisons.
    //   facts   - the state of the list and of the tab's session.
    //   returns - the place.
    //   throws  - nothing.
    [[nodiscard]] inline SidePanelTabCardPlace SidePanelTabCardPlaceFor(const SidePanelTabCardFacts& facts) noexcept
    {
        // Written as "not at least": a height that is not a number fails it as well.
        if (!facts.on || !facts.listShown || !(facts.rowHeight > 0.0) || !(facts.listHeight >= facts.rowHeight * kSidePanelTabCardMinListRows))
        {
            return SidePanelTabCardPlace::None;
        }
        if (!facts.listed)
        {
            return facts.leftOut ? SidePanelTabCardPlace::OnTop : SidePanelTabCardPlace::None;
        }
        switch (SidePanelTabCardSideOf(facts.rowTop, facts.rowHeight, facts.offset, facts.viewport))
        {
        case SidePanelTabCardSide::Above:
            return SidePanelTabCardPlace::Top;
        case SidePanelTabCardSide::Below:
            return SidePanelTabCardPlace::Bottom;
        case SidePanelTabCardSide::InView:
            break;
        }
        return SidePanelTabCardPlace::None;
    }

    // A glide under way: what was asked, and when the list last moved.
    struct SidePanelTabCardGlide
    {
        double from{ 0.0 }; // the offset it started at
        double to{ 0.0 }; // the offset it was asked to come to rest at
        uint64_t askedMs{ 0 }; // when it was asked (GetTickCount64)
        uint64_t movedMs{ 0 }; // when the list last reported a move, whoever moved it (0 = not yet)
        bool jumped{ false }; // the glide never started, and the list was sent there without one: sent once, never again
    };

    // What to do about a glide.
    enum class SidePanelTabCardGlideStep : uint8_t
    {
        Wait, // it is still on its way
        Jump, // the list never moved: put it at `to` without an animation, then ask again
        Over, // it arrived, or the user took the list elsewhere: the card lights up where it is now
    };

    // Is the glide over? The card's light waits for this, so that it comes on when the card has stopped, not while it passes by.
    // The ScrollViewer says when a scroll has settled, but that alone is not enough: the hop before a glide settles too (and
    // its event can arrive after the glide was asked for), and a refused animation says nothing at all. So a settled event
    // counts only at the goal, and a slow clock (settled = false) catches the rest.
    //   glide   - what was asked.
    //   offset  - where the list is now.
    //   nowMs   - the clock now (GetTickCount64).
    //   settled - the ScrollViewer has just reported that it stopped; false when the clock asks.
    //   returns - the step.
    //   throws  - nothing.
    [[nodiscard]] inline SidePanelTabCardGlideStep NextSidePanelTabCardGlideStep(const SidePanelTabCardGlide& glide, double offset, uint64_t nowMs, bool settled) noexcept
    {
        if (std::abs(offset - glide.to) <= kSidePanelTabCardOffsetEpsilonDip)
        {
            return SidePanelTabCardGlideStep::Over;
        }
        // Elsewhere. A settled event says nothing about the glide then (it is the hop's, or the user's wheel): the clock decides.
        // The subtraction is safe: both times come from the same clock, and `nowMs` is read later.
        if (settled || nowMs - glide.askedMs < kSidePanelTabCardGlideDueMs)
        {
            return SidePanelTabCardGlideStep::Wait;
        }
        if (!glide.jumped && std::abs(offset - glide.from) <= kSidePanelTabCardOffsetEpsilonDip)
        {
            return SidePanelTabCardGlideStep::Jump;
        }
        if (glide.movedMs != 0 && nowMs - glide.movedMs < kSidePanelTabCardGlideStillMs)
        {
            return SidePanelTabCardGlideStep::Wait; // a long glide, or the user is scrolling right now
        }
        return SidePanelTabCardGlideStep::Over;
    }
}
