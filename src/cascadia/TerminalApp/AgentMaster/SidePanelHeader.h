// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel's HEADER LINE (SIDE_PANEL.md §2w): which buttons it has, where each one stands in both docks,
// which of them the user hid, how narrow the panel may get, and what the Search button says about the filters it hides.
//
// The user's requests of 2026-12-25: "make the search bar on the sidemenu can be hidden via a search icon. it also hides the
// filters and only cards remain", "i want Sum to become a paper emoji and Closed we need to figure what", "Also lets add the
// < > buttons to the sidemenu and have the toggleable visibility from menu (and also toggleable visibility to any other which
// persists across all windows)". Their picks the same day, from live mockups: a Search button beside the funnel ("Keep
// filtering": a hidden box filters on, and a blue dot on the button says so); pictures on every button; ‹ › "By the terminal",
// at the far end of the line, where hiding them moves nothing else; and "Strip in the menu", every button side by side in the
// ⋯ menu, shown or hidden there by a click, in every window at once.
//
// THE LINE, from the window's edge to the terminal:
//     docked left:   ⋯ · Sum · Closed · Search · Filter · New ····· ‹ ›
//     docked right:  ‹ › ····· New · Filter · Search · Closed · Sum · ⋯
// The six TOOLS mirror with the dock, so ⋯ is always at the window's edge. ‹ › do not mirror between themselves: Back is left
// of Forward in both docks, as in every browser. Between the tools and ‹ › lies the line's free room (the star column).
//
// WHAT CAN BE HIDDEN is an ITEM (SidePanelHeaderItem): each tool but ⋯, and ‹ › as ONE item, since one arrow without the other
// is half a control. ⋯ is no item: it holds the strip that brings the others back. Hiding a button only takes it off the line —
// a list that shows closed sessions keeps showing them with the Closed button hidden.
//
// Plain C++, header-only, no WinRT and no XAML: TerminalPage.AgentSidePanel.cpp applies it, Persistence.cpp stores the hidden
// items' words, and the m5 harness pins every rule (TestSidePanelHeader, tests_sidepanel.cpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Agentmaster
{
    /// <summary>
    /// One button of the header line, in the order the six tools stand from the window's edge inward; the two arrows last.
    /// </summary>
    enum class SidePanelHeaderButton : uint8_t
    {
        More = 0, // ⋯, the panel's menu: always on the line
        Summary, // 📃, the summary area under the cards
        Closed, // the pile of cards: open sessions, open and closed, only closed (SidePanelHistory.h's SidePanelClosedView)
        Search, // the magnifier: shows and hides the filter box, the stats line and the chips
        Filter, // the funnel
        New, // the "+" launcher
        Back, // ‹
        Forward, // ›
    };

    /// <summary>How many buttons the line has with nothing hidden.</summary>
    inline constexpr size_t kSidePanelHeaderButtonCount = 8;

    /// <summary>
    /// One thing the ⋯ menu's strip shows or hides, in the strip's order. ⚠ Its value is the bit of the hidden mask
    /// (SidePanelHeaderItemBit) and is never stored: settings.json holds the words of kSidePanelHeaderItems.
    /// </summary>
    enum class SidePanelHeaderItem : uint8_t
    {
        Trail = 0, // ‹ and ›, together
        Summary,
        Closed,
        Search,
        Filter,
        New,
    };

    /// <summary>What an item is called, and how it is stored.</summary>
    struct SidePanelHeaderItemInfo
    {
        SidePanelHeaderItem item; // the item this row describes
        const wchar_t* token; // the word settings.json stores while the item is hidden; never renamed, so a saved choice survives a new label
        const wchar_t* label; // the short word under its picture in the ⋯ menu's strip
        const wchar_t* name; // its full name, for the strip's tooltip and a screen reader ("Back and Forward")
    };

    /// <summary>Every item, in the strip's order (the picked mockup's: ‹ › first, then the tools from the window's edge in).</summary>
    inline constexpr SidePanelHeaderItemInfo kSidePanelHeaderItems[] = {
        { SidePanelHeaderItem::Trail, L"trail", L"Back", L"Back and Forward" },
        { SidePanelHeaderItem::Summary, L"sum", L"Sum", L"Summary" },
        { SidePanelHeaderItem::Closed, L"closed", L"Closed", L"Closed sessions" },
        { SidePanelHeaderItem::Search, L"search", L"Search", L"Search box" },
        { SidePanelHeaderItem::Filter, L"filter", L"Filter", L"Filter" },
        { SidePanelHeaderItem::New, L"new", L"New", L"New session" },
    };

    /// <summary>How many items the strip has.</summary>
    inline constexpr size_t kSidePanelHeaderItemCount = sizeof(kSidePanelHeaderItems) / sizeof(kSidePanelHeaderItems[0]);

    // ===== The hidden items: a mask in memory, words on disk ==============================================================

    /// <summary>An item's bit in the hidden mask.</summary>
    /// <param name="item">The item.</param>
    /// <returns>One bit. Never throws.</returns>
    [[nodiscard]] constexpr uint32_t SidePanelHeaderItemBit(SidePanelHeaderItem item) noexcept
    {
        return 1u << static_cast<uint32_t>(item);
    }

    /// <summary>The mask with every item hidden: the line is ⋯ alone.</summary>
    inline constexpr uint32_t kSidePanelHeaderAllItems = (1u << kSidePanelHeaderItemCount) - 1u;

    namespace detail
    {
        /// <summary>Is a character between two stored words (a space, a tab, a comma or a semicolon)?</summary>
        /// <param name="c">The character.</param>
        /// <returns>Whether it separates words. Never throws.</returns>
        [[nodiscard]] constexpr bool SidePanelHeaderIsSeparator(wchar_t c) noexcept
        {
            return c == L' ' || c == L'\t' || c == L',' || c == L';';
        }

        /// <summary>Compare a stored word with one of ours, without regard to ASCII case (a hand-edited "Sum" is "sum").</summary>
        /// <param name="stored">The word as stored.</param>
        /// <param name="known">One of kSidePanelHeaderItems' tokens (lowercase ASCII).</param>
        /// <returns>Whether they are the same word. Never throws.</returns>
        [[nodiscard]] constexpr bool SidePanelHeaderWordIs(std::wstring_view stored, std::wstring_view known) noexcept
        {
            if (stored.size() != known.size())
            {
                return false;
            }
            for (size_t i = 0; i < stored.size(); ++i)
            {
                const wchar_t c = stored[i];
                const wchar_t folded = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c;
                if (folded != known[i])
                {
                    return false;
                }
            }
            return true;
        }

        /// <summary>Call `each` with every word of a stored list, in order.</summary>
        /// <typeparam name="TEach">A callable taking a std::wstring_view into `text`.</typeparam>
        /// <param name="text">The stored list.</param>
        /// <param name="each">Called once per non-empty word; what it throws passes through.</param>
        template<typename TEach>
        constexpr void SidePanelHeaderForEachWord(std::wstring_view text, TEach&& each)
        {
            size_t i = 0;
            while (i < text.size())
            {
                while (i < text.size() && SidePanelHeaderIsSeparator(text[i]))
                {
                    ++i;
                }
                const size_t start = i;
                while (i < text.size() && !SidePanelHeaderIsSeparator(text[i]))
                {
                    ++i;
                }
                if (i > start)
                {
                    each(text.substr(start, i - start));
                }
            }
        }

        /// <summary>The bit of a stored word, or 0 for a word no item of this build owns.</summary>
        /// <param name="word">The word as stored.</param>
        /// <returns>The item's bit, or 0. Never throws.</returns>
        [[nodiscard]] constexpr uint32_t SidePanelHeaderBitOfWord(std::wstring_view word) noexcept
        {
            for (const auto& info : kSidePanelHeaderItems)
            {
                if (SidePanelHeaderWordIs(word, info.token))
                {
                    return SidePanelHeaderItemBit(info.item);
                }
            }
            return 0u;
        }
    }

    /// <summary>
    /// The hidden mask of a stored list (AppSettings::sidePanelHiddenButtons). An unknown word — a newer build's button, a hand
    /// edit — hides nothing here, so a damaged value can only show more buttons, never take one away.
    /// </summary>
    /// <param name="text">The stored words ("" = every button shown).</param>
    /// <returns>The mask of the items to hide. Never throws.</returns>
    [[nodiscard]] constexpr uint32_t ParseSidePanelHiddenButtons(std::wstring_view text) noexcept
    {
        uint32_t mask = 0;
        detail::SidePanelHeaderForEachWord(text, [&mask](std::wstring_view word) { mask |= detail::SidePanelHeaderBitOfWord(word); });
        return mask;
    }

    /// <summary>
    /// The stored list after one item is hidden or shown: the known words once each in the strip's order, then every word this
    /// build does not know, kept as it stands — so a click here never forgets a button that a newer build let the user hide.
    /// </summary>
    /// <param name="text">The list as stored now.</param>
    /// <param name="item">The item the user clicked in the strip.</param>
    /// <param name="hide">True to hide it, false to put it back on the line.</param>
    /// <returns>The new list ("" when nothing is hidden).</returns>
    /// <exception cref="std::bad_alloc">When the text cannot be allocated.</exception>
    [[nodiscard]] inline std::wstring SidePanelHiddenButtonsWith(std::wstring_view text, SidePanelHeaderItem item, bool hide)
    {
        const uint32_t bit = SidePanelHeaderItemBit(item);
        const uint32_t before = ParseSidePanelHiddenButtons(text);
        const uint32_t mask = hide ? (before | bit) : (before & ~bit);
        std::wstring out;
        const auto add = [&out](std::wstring_view word) {
            if (!out.empty())
            {
                out += L' ';
            }
            out += word;
        };
        for (const auto& info : kSidePanelHeaderItems)
        {
            if ((mask & SidePanelHeaderItemBit(info.item)) != 0)
            {
                add(info.token);
            }
        }
        detail::SidePanelHeaderForEachWord(text, [&add](std::wstring_view word) {
            if (detail::SidePanelHeaderBitOfWord(word) == 0)
            {
                add(word);
            }
        });
        return out;
    }

    /// <summary>Is a button off the line?</summary>
    /// <param name="button">The button.</param>
    /// <param name="hidden">The hidden mask.</param>
    /// <returns>Whether the user hid its item; always false for ⋯, whatever the mask holds. Never throws.</returns>
    [[nodiscard]] constexpr bool SidePanelHeaderButtonHidden(SidePanelHeaderButton button, uint32_t hidden) noexcept
    {
        SidePanelHeaderItem item = SidePanelHeaderItem::Trail;
        switch (button)
        {
        case SidePanelHeaderButton::Summary:
            item = SidePanelHeaderItem::Summary;
            break;
        case SidePanelHeaderButton::Closed:
            item = SidePanelHeaderItem::Closed;
            break;
        case SidePanelHeaderButton::Search:
            item = SidePanelHeaderItem::Search;
            break;
        case SidePanelHeaderButton::Filter:
            item = SidePanelHeaderItem::Filter;
            break;
        case SidePanelHeaderButton::New:
            item = SidePanelHeaderItem::New;
            break;
        case SidePanelHeaderButton::Back:
        case SidePanelHeaderButton::Forward:
            break; // the pair's one item, Trail
        case SidePanelHeaderButton::More:
        default:
            return false; // the menu holds the way back for every other button
        }
        return (hidden & SidePanelHeaderItemBit(item)) != 0;
    }

    // ===== Where each button stands ========================================================================================

    /// <summary>The line's columns: one per button, and the star column between the tools and ‹ › that takes the free room.</summary>
    inline constexpr int32_t kSidePanelHeaderColumns = static_cast<int32_t>(kSidePanelHeaderButtonCount) + 1;

    /// <summary>The star column: right of the six tools docked left, left of them docked right.</summary>
    /// <param name="dockLeft">Whether the panel docks left.</param>
    /// <returns>Its index. Never throws.</returns>
    [[nodiscard]] constexpr int32_t SidePanelHeaderStarColumn(bool dockLeft) noexcept
    {
        return dockLeft ? 6 : 2;
    }

    /// <summary>
    /// A button's column. The tools stand side by side from the window's edge, with no gap where one is hidden: the ones after
    /// it move up, and the empty columns end up beside the star, where nobody sees them. ‹ › keep the two columns by the
    /// terminal whatever is hidden.
    /// </summary>
    /// <param name="button">The button.</param>
    /// <param name="hidden">The hidden mask.</param>
    /// <param name="dockLeft">Whether the panel docks left.</param>
    /// <returns>Its column, 0 … kSidePanelHeaderColumns - 1. A hidden button gets the star's column: it is collapsed there, so
    /// it takes no room and moves nothing. Never throws.</returns>
    [[nodiscard]] constexpr int32_t SidePanelHeaderColumnOf(SidePanelHeaderButton button, uint32_t hidden, bool dockLeft) noexcept
    {
        if (SidePanelHeaderButtonHidden(button, hidden))
        {
            return SidePanelHeaderStarColumn(dockLeft);
        }
        if (button == SidePanelHeaderButton::Back)
        {
            return dockLeft ? kSidePanelHeaderColumns - 2 : 0;
        }
        if (button == SidePanelHeaderButton::Forward)
        {
            return dockLeft ? kSidePanelHeaderColumns - 1 : 1;
        }
        // A tool: as many places from the window's edge as there are tools shown before it.
        int32_t place = 0;
        for (uint8_t b = 0; b < static_cast<uint8_t>(button); ++b)
        {
            place += SidePanelHeaderButtonHidden(static_cast<SidePanelHeaderButton>(b), hidden) ? 0 : 1;
        }
        return dockLeft ? place : kSidePanelHeaderColumns - 1 - place;
    }

    // ===== Sizes ===========================================================================================================

    /// <summary>
    /// A button picture's square (DIPs): every picture is drawn on a grid of 16 units, one unit to a pixel at 100%, so its
    /// strokes stay as crisp as the mockups the user picked from.
    /// </summary>
    inline constexpr double kSidePanelHeaderFacePx = 16.0;
    /// <summary>The air left and right of a tool's picture (DIPs): 26 wide with the border, the size the funnel and "+" had.</summary>
    inline constexpr double kSidePanelHeaderToolPadX = 4.0;
    /// <summary>The air left and right of an arrow (DIPs): 22 wide with the border, as the drawing holds its own side room.</summary>
    inline constexpr double kSidePanelHeaderArrowPadX = 2.0;
    /// <summary>The air above and below every picture (DIPs): 20 tall with the border, the height the worded buttons had.</summary>
    inline constexpr double kSidePanelHeaderPadY = 1.0;
    /// <summary>A header button's border (DIPs).</summary>
    inline constexpr double kSidePanelHeaderBorderPx = 1.0;
    /// <summary>The gap between two columns (DIPs). XAML puts it beside an empty column too.</summary>
    inline constexpr double kSidePanelHeaderGapPx = 3.0;
    /// <summary>The header's own padding at its left and right (DIPs).</summary>
    inline constexpr double kSidePanelHeaderPadPx = 4.0;
    /// <summary>
    /// Room kept beyond the line's own width (DIPs): at a display scale of 125% or 150% every button and gap is rounded up to a
    /// whole pixel, up to half a DIP each, and a line sized to the DIP would lose its last button's edge.
    /// </summary>
    inline constexpr double kSidePanelHeaderSlackPx = 5.0;

    /// <summary>A button's width (DIPs).</summary>
    /// <param name="button">The button.</param>
    /// <returns>22 for an arrow, 26 for a tool. Never throws.</returns>
    [[nodiscard]] constexpr double SidePanelHeaderButtonWidth(SidePanelHeaderButton button) noexcept
    {
        const bool arrow = button == SidePanelHeaderButton::Back || button == SidePanelHeaderButton::Forward;
        return kSidePanelHeaderFacePx + 2.0 * ((arrow ? kSidePanelHeaderArrowPadX : kSidePanelHeaderToolPadX) + kSidePanelHeaderBorderPx);
    }

    /// <summary>
    /// The narrowest the header may be with these buttons hidden: 237 DIPs with all of them on the line. The panel's floor is
    /// the larger of this and the width its cards need, so a button can never be pushed out of the panel by a narrow drag.
    /// </summary>
    /// <param name="hidden">The hidden mask.</param>
    /// <returns>The width (DIPs), kSidePanelHeaderSlackPx included. Never throws.</returns>
    [[nodiscard]] constexpr double SidePanelHeaderMinWidth(uint32_t hidden) noexcept
    {
        double width = 2.0 * kSidePanelHeaderPadPx + (kSidePanelHeaderColumns - 1) * kSidePanelHeaderGapPx + kSidePanelHeaderSlackPx;
        for (uint8_t b = 0; b < kSidePanelHeaderButtonCount; ++b)
        {
            const auto button = static_cast<SidePanelHeaderButton>(b);
            width += SidePanelHeaderButtonHidden(button, hidden) ? 0.0 : SidePanelHeaderButtonWidth(button);
        }
        return width;
    }

    // ===== The strip's keyboard ============================================================================================

    /// <summary>
    /// The strip's cell that ← or → moves the keyboard to. It stops at the ends: running past the last cell onto the first one
    /// would put a cell far from the key press under the next Space.
    /// </summary>
    /// <param name="cell">The cell the keyboard is on (an index into kSidePanelHeaderItems); anything past the last one = none
    /// yet.</param>
    /// <param name="step">Negative = ←, positive = →; 0 stays.</param>
    /// <returns>The new cell. From none, → starts at the first cell and ← at the last. Never throws.</returns>
    [[nodiscard]] constexpr size_t SidePanelStripCellAfter(size_t cell, int step) noexcept
    {
        if (step == 0)
        {
            return cell;
        }
        if (cell >= kSidePanelHeaderItemCount)
        {
            return step > 0 ? 0 : kSidePanelHeaderItemCount - 1;
        }
        if (step < 0)
        {
            return cell > 0 ? cell - 1 : 0;
        }
        return cell + 1 < kSidePanelHeaderItemCount ? cell + 1 : cell;
    }

    // ===== The Search button ===============================================================================================

    /// <summary>
    /// Does the Search button wear its blue dot? Only while the box is hidden AND something in it still narrows the list: the
    /// chips that would say so are hidden with it, and a list that is short for no visible reason reads as lost sessions.
    /// </summary>
    /// <param name="barHidden">The filter box, the stats line and the chips are hidden.</param>
    /// <param name="narrowed">A picked filter or the typed text applies now (SidePanelFilters.h's SidePanelAnyChipOn).</param>
    /// <returns>Whether the dot shows. Never throws.</returns>
    [[nodiscard]] constexpr bool SidePanelSearchDotShown(bool barHidden, bool narrowed) noexcept
    {
        return barHidden && narrowed;
    }

    /// <summary>The Search button's state in words (its UI Automation item status: the accent and the dot are pixels only).</summary>
    /// <param name="barHidden">As for SidePanelSearchDotShown.</param>
    /// <param name="narrowed">As for SidePanelSearchDotShown.</param>
    /// <returns>"shown", "hidden", or "hidden; still filtering" (a literal). Never throws.</returns>
    [[nodiscard]] constexpr std::wstring_view SidePanelSearchStatus(bool barHidden, bool narrowed) noexcept
    {
        if (!barHidden)
        {
            return L"shown";
        }
        return narrowed ? std::wstring_view{ L"hidden; still filtering" } : std::wstring_view{ L"hidden" };
    }

    /// <summary>The Search button's tooltip: what a click does now, and what the dot means while it shows.</summary>
    /// <param name="barHidden">As for SidePanelSearchDotShown.</param>
    /// <param name="narrowed">As for SidePanelSearchDotShown.</param>
    /// <returns>The text (a literal). Never throws.</returns>
    [[nodiscard]] constexpr std::wstring_view SidePanelSearchTip(bool barHidden, bool narrowed) noexcept
    {
        if (!barHidden)
        {
            return L"Hide the search box, the counts and the filter chips, so only the cards stay.\nYour text and filters keep filtering the list; a blue dot here says so.\nThis window remembers it, and the last change becomes the default for new windows.";
        }
        return narrowed ? std::wstring_view{ L"Show the search box.\nThe blue dot: your text or a filter still narrows the list." } :
                          std::wstring_view{ L"Show the search box, the counts and the filter chips." };
    }
}
