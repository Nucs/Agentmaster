// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — HOW FAR the collapsed side panel's card reaches for the pointer (SIDE_PANEL.md §2t): the whole docked edge
// while the user keeps opening the panel, only the card's own neighborhood once a window's panel went unopened for more
// than 5 days of use.
//
// The user's request of 2026-11-27: "The sidemenu reacts onto the mouse on a full vertical bar. I want if user did not
// open it for more than 5 days (each distinct day used is) then stop using the vertical bar and only with proximity to the
// card." Their picks the same day, from two questions with live mocks: "Each window its own" (each window counts its own
// days, kept in its window record) and "Within 25 DIPs of the card" with the comment "15 DIP" (the reach around the card).
//
// THE RULE, per window:
//   - A DAY OF USE is a local calendar day on which the pointer moved or pressed over the window's content area while its
//     side panel was collapsed. Each such day counts once, however long the window was used that day; a day on which the
//     window was not used (the app closed, the PC off, the window never touched) counts nothing.
//   - The count runs from the last day the panel was OPEN in that window: expanding the panel (the card's click, or a tab
//     menu's Filter pick that brings the cards on screen) starts it over, and so does collapsing it — a collapse ends a time
//     the panel was open, so its day is a day the panel was open, never a day of use without opening.
//   - While the count is at most kSidePanelCardEdgeDays (5), the card keeps the reach of SidePanelStripReveal.h: the whole
//     edge band, 25 DIPs from the card's inner edge at ANY height (the user's "full vertical bar").
//   - From the 6th day of use without opening (the user's "more than 5 days"), only a pointer within kSidePanelCardNearReach
//     (15) DIPs of the card itself brings it in: a zone rounded around the card, 27 DIPs from the docked edge, 65 to 135 DIPs
//     below the content's top. Everything else about the card — the linger after a collapse, stepping aside at a press, a
//     drag passing by, the watch that hides it — is SidePanelStripReveal.h's rule, unchanged; only "near" changes.
//
// This header is the rule alone — the local day numbers and their "yyyy-mm-dd" text in the window record, the count's two
// events, which reach applies, and the zone around the card — as pure functions the m5 harness pins
// (TestSidePanelCardReach, tests_sidepanel.cpp). TerminalPage applies it (TerminalPage.AgentSidePanel.cpp:
// _SidePanelCardNoteDayOfUse, _SidePanelCardNotePanelOpen, and the two "near" reads of the auto-hide) and keeps the count
// per window (WindowRecord::sidePanelCardLastDay / sidePanelCardDaysUnopened, written by Persistence.cpp).
//
// Plain C++, header-only (the engine idiom of SidePanelStripReveal.h): no WinRT, no XAML, no <windows.h> — the caller reads
// the local date (GetLocalTime) and passes its year, month and day. ⚠ No identifier here is named `near`, `far` or `small`:
// all three are macros under <windows.h> (CLAUDE.md, Gotchas), and the app's translation units include this header after it.

#pragma once

#include "SidePanelLeatherCard.h" // kSidePanelCardWidth / kSidePanelCardHeight / kSidePanelCardTop — the card's size and place
#include "SidePanelStripReveal.h" // SidePanelStripPointerNear — the whole-edge reach the card keeps for 5 days of use

#include <cstdint>
#include <string>
#include <string_view>

namespace Agentmaster
{
    /// <summary>
    /// How many days of use without opening the panel keep the whole-edge reach: the user's "more than 5 days", so the 6th
    /// such day is the first on which only the card's own neighborhood brings it in.
    /// </summary>
    /// <remarks>
    /// Tradeoff: a smaller number quiets the edge sooner for someone who never opens the panel, and takes the easy way back
    /// sooner from someone who opens it once a week; opening the panel once gives the whole edge back for this many days of
    /// use again.
    /// </remarks>
    inline constexpr int32_t kSidePanelCardEdgeDays = 5;

    /// <summary>
    /// How near the card the pointer must come once the card-only reach applies, in DIPs: the user's "15 DIP", measured from
    /// the card's rectangle in every direction, so the zone is the card with rounded 15 DIP margins on its three free sides.
    /// </summary>
    /// <remarks>
    /// Tradeoff: the card stays invisible until the pointer is this close, so a smaller reach means aiming at the spot
    /// kSidePanelCardTop DIPs below the content's top; a larger one brings the card in more often while working beside it.
    /// </remarks>
    inline constexpr double kSidePanelCardNearReach = 15.0;

    /// <summary>
    /// The largest count kept. A count grows by one per distinct day at most, so no real use reaches it; it bounds a
    /// hand-edited window record and keeps the increment from overflowing.
    /// </summary>
    inline constexpr int32_t kSidePanelCardMaxDays = 1000000;

    /// <summary>
    /// The last local day this header numbers: 9999-12-31 (days since 1970-01-01). A later date has no four-digit text, so
    /// it reads as "no day" (0) everywhere.
    /// </summary>
    inline constexpr int32_t kSidePanelCardLastDayNumber = 2932896;

    /// <summary>Which zone brings the collapsed card in.</summary>
    enum class SidePanelCardReach : uint8_t
    {
        /// <summary>The whole edge band (SidePanelStripReveal.h): within 25 DIPs of the card's inner edge at any height.
        /// Applies while the panel was open within the window's last kSidePanelCardEdgeDays days of use.</summary>
        Edge,
        /// <summary>Only near the card itself: within kSidePanelCardNearReach DIPs of its rectangle. Applies from the
        /// (kSidePanelCardEdgeDays + 1)th day of use without opening the panel.</summary>
        Card,
    };

    /// <summary>A calendar date (proleptic Gregorian), as SidePanelCardCivilFromDayNumber gives it back.</summary>
    struct SidePanelCardCivilDate
    {
        int32_t year{ 0 }; // e.g. 2026
        int32_t month{ 0 }; // 1 .. 12
        int32_t day{ 0 }; // 1 .. 31

        /// <summary>Field-wise equality (the harness compares dates).</summary>
        /// <returns>Whether year, month and day are all equal.</returns>
        constexpr bool operator==(const SidePanelCardCivilDate&) const noexcept = default;
    };

    /// <summary>
    /// Is <paramref name="year"/> a leap year of the Gregorian calendar (every 4th year, but not every 100th, yet every
    /// 400th)?
    /// </summary>
    /// <param name="year">The year, e.g. 2024.</param>
    /// <returns>True for a leap year (2000, 2024), false otherwise (1900, 2026).</returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr bool SidePanelCardIsLeapYear(int32_t year) noexcept
    {
        return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    }

    /// <summary>
    /// The local calendar day as this header numbers it: days since 1970-01-01. Use it for every day the count compares, so
    /// "the same day" and "a later day" are integer comparisons.
    /// </summary>
    /// <param name="year">The year, 1970 .. 9999 (GetLocalTime's wYear).</param>
    /// <param name="month">The month, 1 .. 12 (wMonth).</param>
    /// <param name="day">The day of the month, 1 .. the month's length (wDay).</param>
    /// <returns>
    /// 1 for 1970-01-02 up to kSidePanelCardLastDayNumber for 9999-12-31; 0 ("no day") for an impossible date (month 13,
    /// February 30, a 29 February outside a leap year), for a year outside 1970 .. 9999, and for 1970-01-01 itself, whose
    /// number 0 is the "no day" every reader skips — no real clock reads that day any more.
    /// </returns>
    /// <remarks>
    /// Howard Hinnant's days_from_civil, in 64-bit integers so no step can overflow. Never throws (<c>constexpr</c>,
    /// <c>noexcept</c>).
    /// </remarks>
    [[nodiscard]] constexpr int32_t SidePanelCardDayNumber(int32_t year, int32_t month, int32_t day) noexcept
    {
        if (year < 1970 || year > 9999 || month < 1 || month > 12 || day < 1)
        {
            return 0;
        }
        constexpr int32_t kLengths[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
        const int32_t length = (month == 2 && SidePanelCardIsLeapYear(year)) ? 29 : kLengths[month - 1];
        if (day > length)
        {
            return 0;
        }
        // March-based year, so the leap day is the year's last day and every month's start is a fixed formula.
        int64_t y = year;
        y -= (month <= 2) ? 1 : 0;
        const int64_t era = (y >= 0 ? y : y - 399) / 400;
        const int64_t yoe = y - era * 400; // [0, 399]
        const int64_t mp = (month > 2) ? month - 3 : month + 9; // March = 0 .. February = 11
        const int64_t doy = (153 * mp + 2) / 5 + day - 1; // [0, 365]
        const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy; // [0, 146096]
        const int64_t number = era * 146097 + doe - 719468; // 719468 = days from 0000-03-01 to 1970-01-01
        return number >= 1 ? static_cast<int32_t>(number) : 0;
    }

    /// <summary>The calendar date of a day number (the inverse of SidePanelCardDayNumber).</summary>
    /// <param name="dayNumber">Days since 1970-01-01, 1 .. kSidePanelCardLastDayNumber.</param>
    /// <returns>The date; an all-zero date for a number outside that range ("no day").</returns>
    /// <remarks>Howard Hinnant's civil_from_days, in 64-bit integers. Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr SidePanelCardCivilDate SidePanelCardCivilFromDayNumber(int32_t dayNumber) noexcept
    {
        if (dayNumber < 1 || dayNumber > kSidePanelCardLastDayNumber)
        {
            return {};
        }
        const int64_t z = static_cast<int64_t>(dayNumber) + 719468; // days since 0000-03-01 (never negative here)
        const int64_t era = z / 146097;
        const int64_t doe = z - era * 146097; // [0, 146096]
        const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; // [0, 399]
        const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100); // [0, 365]
        const int64_t mp = (5 * doy + 2) / 153; // [0, 11], March = 0
        const int64_t day = doy - (153 * mp + 2) / 5 + 1; // [1, 31]
        const int64_t month = mp < 10 ? mp + 3 : mp - 9; // [1, 12]
        const int64_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
        return { static_cast<int32_t>(year), static_cast<int32_t>(month), static_cast<int32_t>(day) };
    }

    /// <summary>
    /// The text a window record stores for a day: "yyyy-mm-dd" (the local date, readable in the file). Use it for every
    /// write, so a day is never spelled two ways.
    /// </summary>
    /// <param name="dayNumber">Days since 1970-01-01 (SidePanelCardDayNumber).</param>
    /// <returns>Ten characters, e.g. L"2026-11-27"; an empty string for "no day" (0, a negative number, or a number past
    /// kSidePanelCardLastDayNumber).</returns>
    /// <exception cref="std::bad_alloc">The string's allocation failed.</exception>
    [[nodiscard]] inline std::wstring SidePanelCardDayText(int32_t dayNumber)
    {
        const auto date = SidePanelCardCivilFromDayNumber(dayNumber);
        if (date.year == 0)
        {
            return {};
        }
        std::wstring text(10, L'-');
        const auto put = [&text](size_t at, int32_t value, size_t width) {
            // Right to left, zero-padded: the year has four digits (1970 .. 9999), the month and the day two.
            for (size_t i = 0; i < width; ++i)
            {
                text[at + width - 1 - i] = static_cast<wchar_t>(L'0' + value % 10);
                value /= 10;
            }
        };
        put(0, date.year, 4);
        put(5, date.month, 2);
        put(8, date.day, 2);
        return text;
    }

    /// <summary>
    /// The day a window record's text stands for: the inverse of SidePanelCardDayText. Use it for every read.
    /// </summary>
    /// <param name="text">The stored text, exactly "yyyy-mm-dd" with ASCII digits.</param>
    /// <returns>
    /// The day number; 0 ("no day") for anything else — an empty or missing value, another length or separator ("2026/11/27",
    /// "2026-1-27", a trailing space), a digit that is not ASCII, or an impossible date ("2026-02-30"). A hand-edited or
    /// damaged record therefore starts its count afresh: its next day of use counts as the first.
    /// </returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr int32_t SidePanelCardDayFromText(std::wstring_view text) noexcept
    {
        if (text.size() != 10 || text[4] != L'-' || text[7] != L'-')
        {
            return 0;
        }
        int32_t parts[3] = { 0, 0, 0 };
        constexpr size_t kStarts[3] = { 0, 5, 8 };
        constexpr size_t kWidths[3] = { 4, 2, 2 };
        for (size_t p = 0; p < 3; ++p)
        {
            for (size_t i = 0; i < kWidths[p]; ++i)
            {
                const wchar_t c = text[kStarts[p] + i];
                if (c < L'0' || c > L'9')
                {
                    return 0; // only ASCII digits: a full-width or Arabic-Indic digit is not this format
                }
                parts[p] = parts[p] * 10 + static_cast<int32_t>(c - L'0');
            }
        }
        return SidePanelCardDayNumber(parts[0], parts[1], parts[2]);
    }

    /// <summary>
    /// The count a window record's number stands for, bounded. Use it for every read of the stored count.
    /// </summary>
    /// <param name="stored">The stored number (JSON numbers are doubles).</param>
    /// <returns>The whole number of days, 0 .. kSidePanelCardMaxDays: a fraction is cut off, and a negative, NaN or missing
    /// value (the reader's default 0) reads 0 — the whole edge, the rule before this feature.</returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr int32_t SidePanelCardDaysFromNumber(double stored) noexcept
    {
        if (!(stored >= 1.0))
        {
            return 0; // below one day, negative, or NaN (every comparison with NaN is false)
        }
        if (stored >= static_cast<double>(kSidePanelCardMaxDays))
        {
            return kSidePanelCardMaxDays;
        }
        return static_cast<int32_t>(stored); // truncates toward zero: a stored 6.9 is 6 days
    }

    /// <summary>One window's count: the days of use without opening its panel, and the day the count last moved.</summary>
    struct SidePanelCardDays
    {
        // The local day (SidePanelCardDayNumber) the count last moved: the last day of use it counted, or the last day the
        // panel was open. 0 = no day yet (a new window, or a record from before the feature): the next day of use counts.
        int32_t lastDay{ 0 };
        // The distinct days of use with the panel collapsed since the last day it was open, 0 .. kSidePanelCardMaxDays.
        int32_t unopened{ 0 };

        /// <summary>Field-wise equality: the app writes the record and the log only when the count actually moved.</summary>
        /// <returns>Whether both fields are equal.</returns>
        constexpr bool operator==(const SidePanelCardDays&) const noexcept = default;
    };

    /// <summary>
    /// The count after a DAY OF USE: the pointer moved or pressed over the window's content area while its panel was
    /// collapsed, on the local day <paramref name="today"/>. Call it for every such event (the app reads the date at most
    /// once a minute); only the first of each day changes anything.
    /// </summary>
    /// <param name="now">The count before the event.</param>
    /// <param name="today">The local day number now (SidePanelCardDayNumber of the local date); 0 when unknown.</param>
    /// <returns>
    /// A later day than <c>now.lastDay</c>: one more day counted, anchored on today (capped at kSidePanelCardMaxDays). The
    /// same day: unchanged (a day counts once). An EARLIER day — the clock or the time zone went back — re-anchors on today
    /// without counting: the next later day counts as usual. Re-anchoring is the safe side of a clock that was once set far
    /// ahead: keeping that future anchor would stop every count until the clock caught up, and the cost of re-anchoring is
    /// at most one day counted twice after a westward trip. An unknown today (0): unchanged.
    /// </returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr SidePanelCardDays SidePanelCardDaysAfterUse(SidePanelCardDays now, int32_t today) noexcept
    {
        if (today <= 0)
        {
            return now; // no date to count
        }
        if (today > now.lastDay)
        {
            return { today, now.unopened < kSidePanelCardMaxDays ? now.unopened + 1 : kSidePanelCardMaxDays };
        }
        if (today < now.lastDay)
        {
            return { today, now.unopened }; // the clock went back: re-anchor, count nothing
        }
        return now; // this day is counted already
    }

    /// <summary>
    /// The count after the panel was OPEN on the local day <paramref name="today"/>: the user expanded it (the card's
    /// click, a tab menu's Filter pick that brings the cards on screen), or collapsed it (a time it was open just ended).
    /// Both start the count over, so the card has the whole edge again for kSidePanelCardEdgeDays days of use.
    /// </summary>
    /// <param name="now">The count before.</param>
    /// <param name="today">The local day number now; 0 when unknown.</param>
    /// <returns>No days counted, anchored on today (so later events that day count nothing). With an unknown today the count
    /// still starts over, on the anchor it had.</returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr SidePanelCardDays SidePanelCardDaysAfterOpen(SidePanelCardDays now, int32_t today) noexcept
    {
        return { today > 0 ? today : now.lastDay, 0 };
    }

    /// <summary>Which zone brings the card in, for a window whose panel went unopened for <paramref name="unopened"/> days
    /// of use.</summary>
    /// <param name="unopened">SidePanelCardDays::unopened.</param>
    /// <returns>SidePanelCardReach::Edge up to kSidePanelCardEdgeDays (a negative count too: the rule before this feature),
    /// SidePanelCardReach::Card above it.</returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr SidePanelCardReach SidePanelCardReachFor(int32_t unopened) noexcept
    {
        return unopened > kSidePanelCardEdgeDays ? SidePanelCardReach::Card : SidePanelCardReach::Edge;
    }

    /// <summary>
    /// Is the pointer NEAR THE CARD ITSELF: inside the content area, and within <paramref name="reach"/> DIPs of the card's
    /// rectangle (the shortest distance, so the zone's corners are rounded)? The card-only reach's "near"; the whole-edge
    /// reach's is SidePanelStripPointerNear.
    /// </summary>
    /// <param name="dockLeft">True = the panel docks left (the card sits on the area's left edge), false = right.</param>
    /// <param name="areaWidth">The content area's width, DIPs (ContentArea().ActualWidth()).</param>
    /// <param name="areaHeight">The content area's height, DIPs.</param>
    /// <param name="x">The pointer's x relative to the area's top-left corner, DIPs. Half-open like pixels: [0, width) is
    /// inside.</param>
    /// <param name="y">The pointer's y, DIPs; [0, height) is inside.</param>
    /// <param name="cardWidth">The card's width, DIPs (kSidePanelCardWidth); a negative or NaN width counts as 0.</param>
    /// <param name="cardTop">How far below the area's top the card's top edge sits, DIPs (kSidePanelCardTop). NaN: the
    /// card has no place, so nothing is near it.</param>
    /// <param name="cardHeight">The card's height, DIPs (kSidePanelCardHeight); a negative or NaN height counts as 0.</param>
    /// <param name="reach">How near the pointer must come, DIPs (kSidePanelCardNearReach). A negative or NaN reach counts as
    /// 0: then only a pointer over the card's own rectangle is near.</param>
    /// <returns>
    /// True when near, the boundary included. False for an unmeasured area (a width or height that is not above 0), for any
    /// NaN coordinate, and for a pointer OUTSIDE the area — over the tab row, or past the window's edge, which is usually
    /// the card's own edge: a pointer that left the window through it must hide the card, as in SidePanelStripPointerNear.
    /// </returns>
    /// <remarks>Every test is written so that a NaN operand fails it. Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr bool SidePanelCardPointerNear(bool dockLeft,
                                                          double areaWidth,
                                                          double areaHeight,
                                                          double x,
                                                          double y,
                                                          double cardWidth,
                                                          double cardTop,
                                                          double cardHeight,
                                                          double reach) noexcept
    {
        if (!(areaWidth > 0.0) || !(areaHeight > 0.0))
        {
            return false; // not laid out yet: no edge to be near
        }
        if (!(x >= 0.0) || !(x < areaWidth) || !(y >= 0.0) || !(y < areaHeight))
        {
            return false; // outside the content area (or NaN)
        }
        if (!(cardTop <= 0.0) && !(cardTop > 0.0))
        {
            return false; // NaN: neither at most 0 nor above it — the card has no place to be near
        }
        const double w = cardWidth > 0.0 ? cardWidth : 0.0;
        const double h = cardHeight > 0.0 ? cardHeight : 0.0;
        const double r = reach > 0.0 ? reach : 0.0;
        // The distance to the docked edge, never negative here (x is inside [0, areaWidth)), then the gaps to the card's
        // rectangle on each axis: 0 while the pointer is level with the card on that axis.
        const double toEdge = dockLeft ? x : areaWidth - x;
        const double dx = toEdge > w ? toEdge - w : 0.0;
        const double dy = y < cardTop ? cardTop - y : (y > cardTop + h ? y - (cardTop + h) : 0.0);
        return dx * dx + dy * dy <= r * r;
    }

    /// <summary>
    /// Is the pointer near enough to bring the collapsed card in, under the reach that applies? The one "near" both of the
    /// app's reads use (a pointer event over the content area, and the watch's read of the cursor), so the two can never
    /// judge the same point differently.
    /// </summary>
    /// <param name="reach">The reach that applies (SidePanelCardReachFor of the window's count).</param>
    /// <param name="dockLeft">True = the panel docks left, false = right.</param>
    /// <param name="areaWidth">The content area's width, DIPs.</param>
    /// <param name="areaHeight">The content area's height, DIPs.</param>
    /// <param name="x">The pointer's x relative to the area's top-left corner, DIPs.</param>
    /// <param name="y">The pointer's y, DIPs.</param>
    /// <returns>Edge: SidePanelStripPointerNear with the card's width (the whole edge band, any height). Card:
    /// SidePanelCardPointerNear with the card's size and place and kSidePanelCardNearReach.</returns>
    /// <remarks>Never throws (<c>constexpr</c>, <c>noexcept</c>).</remarks>
    [[nodiscard]] constexpr bool SidePanelCardPointerInReach(SidePanelCardReach reach, bool dockLeft, double areaWidth, double areaHeight, double x, double y) noexcept
    {
        if (reach == SidePanelCardReach::Card)
        {
            return SidePanelCardPointerNear(dockLeft, areaWidth, areaHeight, x, y, kSidePanelCardWidth, kSidePanelCardTop, kSidePanelCardHeight, kSidePanelCardNearReach);
        }
        return SidePanelStripPointerNear(dockLeft, areaWidth, areaHeight, x, y, kSidePanelCardWidth);
    }
}
