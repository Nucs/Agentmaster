// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel's FILTERS (SIDE_PANEL.md §2l): what the header's funnel button narrows the card list by,
// as plain data and pure rules.
//
// The user's request of 2026-11-08: "In sidemenu, we need to introduce ability to filter, filter by folder [...] a button
// for FILTER and in it have menu appear on click and then By Folder -> <the picker of +>. The row below the filter with N
// sessions across all window, shall be replaced by a row only shown when filter is on and in that row we show what we
// filter based on. Add other filterables." Their picks the same day (design-ask with mockups):
//   - By Folder opens the "+" launcher's own card in a folder-picking mode (AgentLaunchBar's pick mode);
//   - a folder keeps the folder AND everything under it by default, "and have some way to get Exactly that folder" (the
//     card's "Include subfolders" check box: each picked folder keeps its own choice — SidePanelFolderFilter);
//   - the other filters: By State, By Tag, the four flags (Unsent draft · Unread · Pinned to top · Favorite) and Active
//     within — "Multiselect enabled, menu shouldnt close on clicking" (the funnel's panel stays open while you pick);
//   - the row under the filter box: the count, one chip per filter (its ✕ drops that filter), Clear — shown only while a
//     filter narrows the list; the filters are kept per window (WindowRecord::sidePanelFilters).
//
// THE RULES (one facet per kind of filter):
//   - Different facets narrow TOGETHER (AND): a session is listed only when it passes every active facet.
//   - Picks inside one facet combine with OR: "Running or Waiting for you", "release or bug or untagged", folder A or B.
//   - The four flags are four facets: two checked flags mean both must hold (an unsent draft AND unread).
//   - An inactive facet passes everything. No filter at all = the list as before (only the scope and the typed text).
//   - The typed text in the filter box is a facet too (Text): its matching stays the box's own (ParseSessionQuery over
//     title / folder / branch / id, SidePanelSessionMatches); the matcher only takes its verdict.
//
// PICKED IS NOT APPLIED (the user's request of 2026-11-12: "Next to the clear button add clickable 'pause filter' and
// 'resume filter' which disables toggles the filter", and their picks the same day: the pause covers "Everything in the
// row" — the typed text too —, "and clicking each filter item with x toggle it", "Dimmed chips", "A pick resumes"):
//   - a CHIP's click switches that one filter off and on again (SidePanelFilters::offFacets, SidePanelFolderFilter::off,
//     the caller's flag for the typed text); its ✕ still drops it;
//   - "Pause filter" switches the WHOLE ROW off (SidePanelFilters::paused) and keeps every pick and every chip's own
//     switch, so "Resume filter" brings back exactly what applied before;
//   - whatever is off keeps its chip (dimmed) and constrains nothing: the list reads the record through
//     SidePanelFiltersInEffect, and the matcher does so itself;
//   - a pick that ADDS a filter, and typing in the filter box, resume a paused row; removing a pick never does.
//
// THE CARD'S FILTER MENU (the user's request of 2026-11-12: "Now add filters to right-click menu on cards. You need to
// suggest me what we can put there", and their picks the same day from six suggestions): the menu offers THIS card's
// folder and each folder above it, its state, its tags, its git branch and its fork family ("Folder, state, tags",
// "Parent folders too", "Branch and fork family" — two NEW facets, set from a card alone), plus Pause filter / Resume
// filter and Clear ("Pause / Resume and Clear"); the line sits under Tags ("Under Tags").
// Two more requests of 2026-11-14: a click on the Folder line ITSELF picks the card's whole working folder with its
// subfolders, without going into its submenu (SidePanelFolderLinePick); and a TAB's right-click menu holds the same Filter
// line under its Tags, for the tab's session, which also brings the cards on screen (SidePanelFilterMenu,
// SidePanelRevealForTabMenuPick).
// A PICK ADDS (the user's request of 2026-11-28, replacing the 11-12 "Start over": "When I right click a card in sidemenu
// and pick filter, ALL those filters there should not be replacing but appending themselves to existing filter", then
// "Also tab menu context filter should be fixed"): a line's pick joins the filter as a funnel pick does — every other pick,
// every chip's switch and the typed text stay; picks of one kind widen it (OR: a second state, folder, tag, branch or
// fork family), picks of different kinds narrow it together (AND). So Branch and Fork family hold SEVERAL values now. A
// line whose pick is in effect shows a check, and its click takes that one pick out (SidePanelApplyCardPick).
//
// NOT — LEAVE OUT (the user's request of 2026-12-05: "Suggest me via questions html tool how should we filter with a NOT, so
// we can NOT active somehow"; their picks the same day, from live mockups: "⊘ beside each row", the Active NOT's chip "not
// active in 1 h", a NOT chip "“not” + red edge", and "+ menu + stats circles"): every kind of filter has a ⊘ TWIN — a facet
// of its own (SidePanelFacet::Not*) that hides EXACTLY the sessions the same ✓ pick alone would keep:
//   - a ⊘ narrows together (AND) with every other filter, ✓ and ⊘ alike; the ⊘ picks of one kind each hide theirs (a session
//     is listed only when it matches NONE of them);
//   - a value is ✓ or ⊘, never both: every edit that picks one takes its twin out (SidePanelToggleState and the others), and
//     normalizing drops the ⊘ of a value also picked ✓ (only a hand-edited record holds both);
//   - ✓ Active within 24 h + ⊘ 1 h is a RANGE (active today, quiet this hour); a ⊘ window that is not shorter than the ✓
//     window would list nothing, so the newer pick replaces the older (SidePanelSetActiveWithin, SidePanelSetNotActiveWithin);
//   - each ⊘ kind has its chip ("not" + the words its ✓ twin's chip would show: SidePanelChipWords), its own switch and pause
//     like any chip, and its keys in the window record (all new keys, so an older build keeps them as residue);
//   - the funnel's counts stay "what a ✓ pick would list": a row's count leaves out its facet AND its twin (the ✓ click
//     lifts the row's own ⊘), and By Tag's and By Folder's counts keep every OTHER ⊘ of theirs (SidePanelFilterMatcher::
//     CarriesOtherNotTag, OtherNotFolderCovers).
//
// CLOSED TABS (the user's request of 2026-12-24: "Add to sidemenu's filter a row for Closed Tabs which allows to only show
// closed tabs or exclude filterwise closed tabs"; their picks the same day, from live mockups: the row goes "Inside By State",
// and while Closed in the header is off "it stays working as today while filter is ontop of it filtering it"): By State has a
// SEVENTH value beside the six session states, Closed (kSidePanelClosedStateBit) — the sessions with no open tab, which the
// header's Closed toggle lists below the open cards (SIDE_PANEL.md §2r, SidePanelHistory.h):
//   - it is picked like a state: it widens the others (✓ Idle + ✓ Closed lists both), has its ⊘, and shares their chip, its
//     switch and the pause;
//   - a closed session is in Closed and in NO session state: ✓ Running alone hides it (as before the row existed), ⊘ Running
//     never does;
//   - the TOGGLE ALONE decides whether closed sessions are in the list at all; the filter only narrows what the list holds.
//     Neither ever moves the other, so ✓ Closed with the toggle off lists nothing (SidePanelHistory.h's
//     SidePanelClosedOffHint says why at the end of the list);
//   - By State gives EVERY closed session the same verdict, so the list asks it once for all of them and shows or hides them
//     at the click (SidePanelStatesKeepClosed); the query that finds them, which can take seconds on a busy PC, is built
//     without By State (SidePanelHistory.h's SidePanelHistoryQueryFilters);
//   - it is saved under keys of its own ("closed", "notClosed"), never as a word in "states": an older build rewrites
//     "states" from the words it knows at every save, and would drop it there.
//
// BY QUEUE (the user's request of 2026-12-25: "I want filters about queue, suggest via html questions"; their picks the same
// day, from live mockups, are at the head of SidePanelQueue.h, which holds the numbers, the statuses and every word): one
// SECTION of the panel holding TWO facets — Queued, how many prompts wait, and QueueState, how the queue goes —, each with its
// ⊘ twin, its chip and its switch like any other:
//   - every session is in exactly ONE number, so Queued behaves like By State; a session can be in SEVERAL statuses (or none),
//     so QueueState behaves like By Tag: a row's count must leave out a session that another ⊘ status still hides
//     (SidePanelFilterMatcher::OtherNotQueueStateHides);
//   - the panel's Queued row and the counts line's circle stand for three numbers at once: one click, and one pick in the counts;
//   - a card's (or a tab's) Filter menu offers its session's most telling status alone (SidePanelQueueMenuState).
//
// WHAT lives here (no WinRT, no XAML, no file IO): the facets and their bits, the six states, Closed, the four "active within"
// windows the panel offers, the filter record and its edits, the per-session facts the predicate reads, the compiled
// matcher (folder keys and tag names folded once per list update), the chips the row shows and what each chip's ✕ leaves,
// and the record's JSON (normalized on load: a hand-edited file can never make a filter that hides cards for a reason the
// row cannot show), the rules of the pause and of a chip's click (what applies, what each click leaves, what a pick and a
// typed text resume), and By Folder's PICK HISTORY with the rules of its hover submenu (the user's request of 2026-11-10: the
// folders picked, the last on top, one list for the app; each line toggles that folder in this window's record). The app
// applies it (TerminalPage::_SidePanelRebuildCards, the funnel's panel and its By Folder submenu, the chips row; the history
// file is Persistence.h's RememberFilterFolderPicks); the m5 harness pins it (TestSidePanelFilters, tests_sidepanel.cpp).

#pragma once

#include <algorithm>
#include <cstddef> // std::ptrdiff_t — a folder chip's erase offset
#include <cstdint>
#include <cwctype> // std::iswspace — an AI box that holds only blanks holds no request (SidePanelRevealForTabMenuPick)
#include <string>
#include <string_view>
#include <unordered_map> // the fork links' adjacency (SidePanelForkFamily)
#include <unordered_set> // a fork family's member ids
#include <utility> // std::pair — a flag's ✓ and ⊘ members (SidePanelFlagMembers)
#include <vector>

#include "Json.h" // json::Value — the window record's "sidePanelFilters" object
#include "SessionFolderFilter.h" // FolderKeyCovers / IsAbsoluteFolderPath / TrimFolderPath (+ NormDirKey through Persistence.h)
#include "SessionModels.h" // SessionState — the By State facet
#include "SessionStore.h" // NormalizeTagName / FoldTagName — a tag's identity is its folded name (TAGS.md)
#include "SidePanelQueue.h" // By Queue: the numbers and the statuses, their bits, words and stored tokens

namespace Agentmaster
{
    // ===== The facets ===================================================================================================

    // One kind of filter. Each facet is one bit of a facet mask (SidePanelFacetBit): the matcher answers with the mask of the
    // facets a session passes, so the funnel's panel can count "how many would be listed if this were picked" for one facet
    // with every OTHER facet applied (SidePanelPassesAllBut). The first nine are in the chips row's order; what came later was
    // added at the END of the enum, so no value moved — in the ROW a branch's and a fork family's chips stand right after the
    // folders', and By Queue's after the states' (SidePanelFilterChips decides the row's order, never the enum's).
    enum class SidePanelFacet : uint8_t
    {
        Folder, // By Folder (the "+" card in pick mode): the session works in a picked folder (or under it)
        State, // By State: the session's state is one of the picked ones (a closed session's only state here is Closed: SidePanelStateBitOf)
        Tag, // By Tag: the session carries a picked tag, or carries none while "Untagged" is picked
        Draft, // the flag "Unsent draft": the session's input box holds a draft (the 3 dots)
        Unread, // the flag "Unread": the session is in the unread census (its tab's red ring)
        Pinned, // the flag "Pinned to top": the card is pinned (SIDE_PANEL.md §2j)
        Favorite, // the flag "Favorite": the session carries the ★ (FAVORITES.md)
        Active, // Active within: the session's last activity is younger than the picked window
        Text, // the typed text in the filter box (its verdict is the caller's: SidePanelSessionMatches)
        Branch, // By Branch (a card's Filter menu): the session is on the picked git branch
        ForkFamily, // Fork family (a card's Filter menu): the session belongs to the fork family of the picked session
        // ===== The NOT twins (SIDE_PANEL.md §2l "NOT: leave out"; the user's picks of 2026-12-05) =====
        // Each passes a session that matches NONE of its ⊘ picks — exactly the sessions its ✓ twin would NOT keep — and an
        // empty one passes everything. After ForkFamily, so no earlier value moved; SidePanelFacetTwin pairs them up.
        NotFolder, // ⊘ By Folder (the panel's By Folder submenu, a card's menu): no ⊘ folder covers the session
        NotState, // ⊘ By State: the session is in none of the ⊘ states (a closed session is in Closed alone, so only ⊘ Closed hides it)
        NotTag, // ⊘ By Tag: the session carries none of the ⊘ tags, and carries one while ⊘ Untagged is picked
        NotDraft, // ⊘ Unsent draft: the session's input box holds no draft
        NotUnread, // ⊘ Unread: the session is not in the unread census
        NotPinned, // ⊘ Pinned to top: the card is not pinned
        NotFavorite, // ⊘ Favorite: the session carries no ★
        NotActive, // ⊘ Active within (the user's "NOT active"): the session was NOT active in the ⊘ window (quiet longer)
        NotBranch, // ⊘ By Branch (a card's menu): the session is on none of the ⊘ branches
        NotForkFamily, // ⊘ Fork family (a card's menu): the session belongs to none of the ⊘ fork families
        // ===== By Queue (SIDE_PANEL.md §2l "By Queue"; the user's picks of 2026-12-25): two facets, each with its twin =====
        Queued, // how many prompts wait: the session's queue is in a picked number (0 · 1 · 2 · 3 or more)
        QueueState, // how the queue goes: the session is in a picked status (on hold, on its way, failed prompt, all sent, runner paused)
        NotQueued, // ⊘ the numbers: the session's queue is in none of the ⊘ ones
        NotQueueState, // ⊘ the statuses: the session is in NONE of the ⊘ ones, whatever else it is in
    };
    // How many facets there are (the enum's size); the all-pass mask has this many bits. 25 bits: a uint32_t mask holds them.
    inline constexpr uint32_t kSidePanelFacetCount = 25;

    // The bit of one facet in a facet mask.
    //   facet   - the facet.
    //   returns - 1 << its index.
    //   throws  - nothing.
    [[nodiscard]] constexpr uint32_t SidePanelFacetBit(SidePanelFacet facet) noexcept
    {
        return 1u << static_cast<uint32_t>(facet);
    }

    // The mask of a session that passes every facet: what SidePanelFilterMatcher::Passed answers for a listed session.
    inline constexpr uint32_t kSidePanelAllFacets = (1u << kSidePanelFacetCount) - 1u;

    // Does a session pass every facet except `facet`? The question behind the funnel panel's counts: "how many sessions would
    // be listed if this pick were added to the facet", with the other facets as they are.
    //   passed  - SidePanelFilterMatcher::Passed for the session.
    //   facet   - the facet whose own verdict is ignored.
    //   returns - true when every other facet passes.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelPassesAllBut(uint32_t passed, SidePanelFacet facet) noexcept
    {
        return (passed | SidePanelFacetBit(facet)) == kSidePanelAllFacets;
    }

    // Does a session pass every facet except the ones of `ignored`? The question behind a count whose pick moves TWO facets: a
    // funnel row's ✓ click picks its value AND lifts that value's ⊘ (SidePanelFacetPairBits), so the row's count judges the
    // session with both left out.
    //   passed  - SidePanelFilterMatcher::Passed for the session.
    //   ignored - the facet bits whose verdicts are ignored.
    //   returns - true when every other facet passes.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelPassesAllButMask(uint32_t passed, uint32_t ignored) noexcept
    {
        return (passed | ignored) == kSidePanelAllFacets;
    }

    // Is a facet one of the NOT twins — a facet of ⊘ picks, which hide what they match?
    //   facet   - the facet.
    //   returns - true for NotFolder … NotForkFamily, NotQueued and NotQueueState.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelIsNotFacet(SidePanelFacet facet) noexcept
    {
        // By Queue's pair stands after the others' run (the enum only grows at its end), so it is asked by name.
        return (static_cast<uint32_t>(facet) >= static_cast<uint32_t>(SidePanelFacet::NotFolder) &&
                static_cast<uint32_t>(facet) <= static_cast<uint32_t>(SidePanelFacet::NotForkFamily)) ||
               facet == SidePanelFacet::NotQueued || facet == SidePanelFacet::NotQueueState;
    }

    // The TWIN of a facet: a ✓ facet's ⊘ facet (State -> NotState) and a ⊘ facet's ✓ facet (NotState -> State) — the pair
    // whose picks of one value exclude each other (a value is ✓ or ⊘, never both). The typed text has no twin.
    //   facet   - the facet.
    //   returns - its twin; Text answers Text (and so does a value no entry owns).
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelFacet SidePanelFacetTwin(SidePanelFacet facet) noexcept
    {
        switch (facet)
        {
        case SidePanelFacet::Folder:
            return SidePanelFacet::NotFolder;
        case SidePanelFacet::State:
            return SidePanelFacet::NotState;
        case SidePanelFacet::Tag:
            return SidePanelFacet::NotTag;
        case SidePanelFacet::Draft:
            return SidePanelFacet::NotDraft;
        case SidePanelFacet::Unread:
            return SidePanelFacet::NotUnread;
        case SidePanelFacet::Pinned:
            return SidePanelFacet::NotPinned;
        case SidePanelFacet::Favorite:
            return SidePanelFacet::NotFavorite;
        case SidePanelFacet::Active:
            return SidePanelFacet::NotActive;
        case SidePanelFacet::Branch:
            return SidePanelFacet::NotBranch;
        case SidePanelFacet::ForkFamily:
            return SidePanelFacet::NotForkFamily;
        case SidePanelFacet::Queued:
            return SidePanelFacet::NotQueued;
        case SidePanelFacet::QueueState:
            return SidePanelFacet::NotQueueState;
        case SidePanelFacet::NotFolder:
            return SidePanelFacet::Folder;
        case SidePanelFacet::NotState:
            return SidePanelFacet::State;
        case SidePanelFacet::NotTag:
            return SidePanelFacet::Tag;
        case SidePanelFacet::NotDraft:
            return SidePanelFacet::Draft;
        case SidePanelFacet::NotUnread:
            return SidePanelFacet::Unread;
        case SidePanelFacet::NotPinned:
            return SidePanelFacet::Pinned;
        case SidePanelFacet::NotFavorite:
            return SidePanelFacet::Favorite;
        case SidePanelFacet::NotActive:
            return SidePanelFacet::Active;
        case SidePanelFacet::NotBranch:
            return SidePanelFacet::Branch;
        case SidePanelFacet::NotForkFamily:
            return SidePanelFacet::ForkFamily;
        case SidePanelFacet::NotQueued:
            return SidePanelFacet::Queued;
        case SidePanelFacet::NotQueueState:
            return SidePanelFacet::QueueState;
        case SidePanelFacet::Text:
        default:
            return SidePanelFacet::Text;
        }
    }

    // The bits of a facet AND its twin: what a funnel row's count leaves out (SidePanelPassesAllButMask), because the row's ✓
    // click picks its value and lifts that value's ⊘ in one go. For Text, its one bit.
    //   facet   - the facet (either of the pair).
    //   returns - the two bits.
    //   throws  - nothing.
    [[nodiscard]] constexpr uint32_t SidePanelFacetPairBits(SidePanelFacet facet) noexcept
    {
        return SidePanelFacetBit(facet) | SidePanelFacetBit(SidePanelFacetTwin(facet));
    }

    // ===== The panel's sections: which are expanded (SIDE_PANEL.md §2l "The sections remember") ========================
    // The funnel's panel shows By State, By Queue, By Tag and Active within as SECTIONS: a header row whose click expands or folds
    // the rows under it. Which ones are expanded is ONE app-wide memory, AppSettings::sidePanelFilterSections (the user's request
    // of 2026-12-04): a mask of the sections' facet bits, stored in settings.json as tokens.

    // One section of the panel: its facet (whose bit marks it expanded) and the token settings.json stores for it.
    struct SidePanelFilterSectionChoice
    {
        SidePanelFacet facet; // the section's facet: State, Queued (for By Queue, which holds two: its first names it), Tag or Active
        const wchar_t* token; // its stored word ("state"); never the label, so a renamed section keeps a saved choice
    };
    // The four sections, in the panel's order (the stored form lists them in this order too).
    inline constexpr SidePanelFilterSectionChoice kSidePanelFilterSectionChoices[] = {
        { SidePanelFacet::State, L"state" },
        { SidePanelFacet::Queued, L"queue" },
        { SidePanelFacet::Tag, L"tag" },
        { SidePanelFacet::Active, L"active" },
    };
    // The bits a section mask may hold: every other bit is dropped on the way in, so a stray bit can never be stored.
    inline constexpr uint32_t kSidePanelFilterSectionBits = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::Queued) |
                                                            SidePanelFacetBit(SidePanelFacet::Tag) | SidePanelFacetBit(SidePanelFacet::Active);
    // SessionModels.h spells the default (Active within open) as a number, because it cannot include this header: the two must
    // agree, or a renumbered facet would silently open another section by default.
    static_assert(kDefaultSidePanelFilterSections == SidePanelFacetBit(SidePanelFacet::Active),
                  "AppSettings::sidePanelFilterSections' default must be Active within's facet bit");

    // Is `facet`'s section a section at all (State, Queued, Tag or Active)?
    //   facet   - the facet.
    //   returns - true for the four section facets.
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelIsFilterSection(SidePanelFacet facet) noexcept
    {
        return (kSidePanelFilterSectionBits & SidePanelFacetBit(facet)) != 0;
    }

    // Fold or expand one section: the mask after a click on `facet`'s header.
    //   mask    - the sections expanded now (AppSettings::sidePanelFilterSections).
    //   facet   - the clicked section; a facet that is no section changes nothing.
    //   returns - the new mask, holding section bits only.
    //   throws  - nothing.
    [[nodiscard]] constexpr uint32_t SidePanelToggleFilterSection(uint32_t mask, SidePanelFacet facet) noexcept
    {
        const uint32_t sections = mask & kSidePanelFilterSectionBits;
        return SidePanelIsFilterSection(facet) ? (sections ^ SidePanelFacetBit(facet)) : sections;
    }

    // The stored form of a section mask: its sections' tokens, space-separated, in the panel's order ("" = every section folded).
    //   mask    - the mask; bits that are no section are ignored.
    //   returns - e.g. "state active".
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFilterSectionTokens(uint32_t mask)
    {
        std::wstring out;
        for (const auto& choice : kSidePanelFilterSectionChoices)
        {
            if ((mask & SidePanelFacetBit(choice.facet)) != 0)
            {
                if (!out.empty())
                {
                    out += L' ';
                }
                out += choice.token;
            }
        }
        return out;
    }

    // Read a stored section list back. Tokens are separated by spaces, commas or semicolons and compared without case; an
    // unknown token (a newer build's section, a hand edit) is skipped, so a damaged value can only fold a section.
    //   text    - the stored value.
    //   returns - the section mask (0 = every section folded, for an empty or unreadable value).
    //   throws  - nothing.
    [[nodiscard]] inline uint32_t ParseSidePanelFilterSectionTokens(std::wstring_view text) noexcept
    {
        const auto isSeparator = [](wchar_t c) { return c == L' ' || c == L',' || c == L';' || c == L'\t'; };
        uint32_t mask = 0;
        size_t i = 0;
        while (i < text.size())
        {
            while (i < text.size() && isSeparator(text[i]))
            {
                ++i;
            }
            const size_t start = i;
            while (i < text.size() && !isSeparator(text[i]))
            {
                ++i;
            }
            const std::wstring_view token = text.substr(start, i - start);
            for (const auto& choice : kSidePanelFilterSectionChoices)
            {
                const std::wstring_view known{ choice.token };
                if (!token.empty() && known.size() == token.size() &&
                    std::equal(known.begin(), known.end(), token.begin(), [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); }))
                {
                    mask |= SidePanelFacetBit(choice.facet);
                    break;
                }
            }
        }
        return mask;
    }

    // ===== The states (By State) ========================================================================================

    // One session state the By State section offers (Closed, its seventh row, is no session state: kSidePanelClosedStateBit): the
    // session state, its bit in SidePanelFilters::states, the words the panel and the chip show, and the token the window
    // record stores (never the words: a renamed label must not lose a saved filter).
    struct SidePanelStateChoice
    {
        SessionState state; // the session state this entry matches
        uint32_t bit; // its bit in SidePanelFilters::states
        const wchar_t* label; // the panel's and the chip's words ("Waiting for you")
        const wchar_t* token; // the window record's stable token ("waiting")
    };
    // The six SESSION states, in the board's column order (Running · Waiting-for-you · Needs-approval · Error · Idle · Done), the
    // order the panel lists them and the chip names them in. ⚠ Closed is not an entry (kSidePanelClosedStateBit): this table is
    // searched by session state, and a closed session carries one (its record's last, Idle in the facts), so an entry for
    // Closed would have to claim some state's value and be counted as it.
    inline constexpr SidePanelStateChoice kSidePanelStateChoices[] = {
        { SessionState::Running, 1u << 0, L"Running", L"running" },
        { SessionState::WaitingForInput, 1u << 1, L"Waiting for you", L"waiting" },
        { SessionState::NeedsApproval, 1u << 2, L"Needs approval", L"approval" },
        { SessionState::Error, 1u << 3, L"Error", L"error" },
        { SessionState::Idle, 1u << 4, L"Idle", L"idle" },
        { SessionState::Done, 1u << 5, L"Done", L"done" },
    };
    // The six session states' bits at once: what the record's "states" / "notStates" lists hold (SidePanelFiltersToJson). Read
    // from the table itself, so an entry added there can never be missing here.
    inline constexpr uint32_t kSidePanelSessionStateBits = []() noexcept {
        uint32_t bits = 0;
        for (const auto& choice : kSidePanelStateChoices)
        {
            bits |= choice.bit;
        }
        return bits;
    }();
    // CLOSED — By State's seventh value (SIDE_PANEL.md §2l "Closed tabs"; the user's request of 2026-12-24): the session has no
    // open tab, so the header's Closed toggle lists it below the open cards. A bit of the same masks as the states
    // (SidePanelFilters::states / notStates), so every rule of a state pick — ✓ or ⊘ never both, the chip and its switch, the
    // pause, "a pick resumes" — holds for it with no rule of its own.
    // ⚠ A session state added to the table takes ANOTHER bit than this one: the static_assert refuses a shared one, which would
    // list that state's sessions as closed.
    inline constexpr uint32_t kSidePanelClosedStateBit = 1u << 6;
    static_assert((kSidePanelSessionStateBits & kSidePanelClosedStateBit) == 0, "Closed's bit must be no session state's");
    inline constexpr const wchar_t* kSidePanelClosedRowLabel = L"Closed tabs"; // the funnel row's words (the user's own)
    inline constexpr const wchar_t* kSidePanelClosedLabel = L"Closed"; // its words beside the states': the chip's ("Idle or Closed"), the stats circle's
    // Its word in every id (am.side.filter.state.closed, am.side.stats.closed) AND its key in the window record. ⚠ Saved
    // records hold it: renaming it loses their pick.
    inline constexpr const wchar_t* kSidePanelClosedToken = L"closed";
    inline constexpr const wchar_t* kSidePanelNotClosedKey = L"notClosed"; // ⊘ Closed's key in the window record (the same warning)
    // Every value By State offers, Closed included: a stored mask is cut to it on load (a bit no value owns can never hide a card).
    inline constexpr uint32_t kSidePanelAllStateBits = kSidePanelSessionStateBits | kSidePanelClosedStateBit;

    // The bit of a session state in SidePanelFilters::states. ⚠ Of an OPEN session: a closed one carries a state too, but is
    // judged as Closed — SidePanelStateBitOf asks the facts and never confuses the two.
    //   state   - the session's state.
    //   returns - its bit; 0 for a value no entry owns (none today — a future state would match no pick, never every pick).
    //   throws  - nothing.
    [[nodiscard]] constexpr uint32_t SidePanelStateBit(SessionState state) noexcept
    {
        for (const auto& choice : kSidePanelStateChoices)
        {
            if (choice.state == state)
            {
                return choice.bit;
            }
        }
        return 0;
    }

    // The words of a set of By State values, as a chip names them: "Running or Waiting for you", "Idle or Closed" — the six
    // states in the board's order, Closed last (its row's place in the panel, and its cards' in the list).
    //   bits    - SidePanelFilters::states or notStates; a bit no value owns adds nothing.
    //   returns - the words, joined by " or "; "" when no value is in the set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelStateWords(uint32_t bits)
    {
        std::wstring words;
        const auto add = [&](const wchar_t* label) { words += (words.empty() ? L"" : L" or ") + std::wstring{ label }; };
        for (const auto& choice : kSidePanelStateChoices)
        {
            if ((bits & choice.bit) != 0)
            {
                add(choice.label);
            }
        }
        if ((bits & kSidePanelClosedStateBit) != 0)
        {
            add(kSidePanelClosedLabel);
        }
        return words;
    }

    // ===== Active within ================================================================================================

    // One window the Active within section offers: its length, the panel's words and the chip's words.
    struct SidePanelActiveChoice
    {
        uint32_t minutes; // the window, in minutes (SidePanelFilters::activeWithinMinutes)
        const wchar_t* label; // the panel's words ("1 hour")
        const wchar_t* chipText; // the chip's words ("active in 1 h")
    };
    // The four windows, shortest first. "Any time" (0) is the panel's own first entry, not one of these.
    inline constexpr SidePanelActiveChoice kSidePanelActiveChoices[] = {
        { 15u, L"15 minutes", L"active in 15 min" },
        { 60u, L"1 hour", L"active in 1 h" },
        { 1440u, L"24 hours", L"active in 24 h" },
        { 10080u, L"7 days", L"active in 7 days" },
    };
    // The longest window a stored record may hold (a year): a hand-edited value past it, or a negative one, reads as "any
    // time", so a corrupt number can never hide every card.
    inline constexpr uint32_t kSidePanelActiveMaxMinutes = 366u * 24u * 60u;

    // Is a session's last activity inside an "active within" window?
    //   lastActivityMs - the session's last activity, Unix ms (the card's "active … ago": the transcript's last line, else the
    //                    hook anchor); 0 or less = unknown, which is never "within" a window.
    //   nowMs          - the clock, Unix ms.
    //   minutes        - the window; 0 = any time (always true).
    //   returns        - true when the activity is at most `minutes` old. A stamp in the future (clock skew) counts as now.
    //   throws         - nothing.
    [[nodiscard]] constexpr bool SidePanelActiveWithin(int64_t lastActivityMs, int64_t nowMs, uint32_t minutes) noexcept
    {
        if (minutes == 0)
        {
            return true;
        }
        if (lastActivityMs <= 0)
        {
            return false;
        }
        return nowMs - lastActivityMs <= static_cast<int64_t>(minutes) * 60'000;
    }

    // The chip's words for a window: the offered entry's, else "active in N min" for a hand-edited value.
    //   minutes - SidePanelFilters::activeWithinMinutes (non-zero).
    //   returns - the words.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelActiveChipText(uint32_t minutes)
    {
        for (const auto& choice : kSidePanelActiveChoices)
        {
            if (choice.minutes == minutes)
            {
                return choice.chipText;
            }
        }
        return L"active in " + std::to_wstring(minutes) + L" min";
    }

    // ===== Branch and fork family (the two facets only a card's Filter menu sets) =======================================
    // (SIDE_PANEL.md §2l "The card's Filter menu"; the user's pick "Branch and fork family", 2026-11-12.)

    // The longest branch name and session id a record may hold. A git ref component is at most 255 bytes and a session id
    // is a 36-character GUID; anything longer in a stored record is not one of them, and reads as "not set".
    inline constexpr size_t kSidePanelBranchMaxChars = 255;
    inline constexpr size_t kSidePanelSessionIdMaxChars = 128;

    // A stored single-line value made safe to keep and to show: blanks cut at both ends; a value that is empty, holds a
    // control character (a line break above all) or is longer than `maxChars` reads as "" — "not set", never a chip the row
    // cannot draw on one line.
    //   text     - the value as picked or as read from a record.
    //   maxChars - the longest value accepted.
    //   returns  - the trimmed value, or "".
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelOneLineOrEmpty(std::wstring_view text, size_t maxChars)
    {
        const auto blank = [](wchar_t c) { return c == L' ' || c == L'\t'; };
        while (!text.empty() && blank(text.front()))
        {
            text.remove_prefix(1);
        }
        while (!text.empty() && blank(text.back()))
        {
            text.remove_suffix(1);
        }
        if (text.empty() || text.size() > maxChars)
        {
            return {};
        }
        for (const wchar_t c : text)
        {
            if (c < 0x20 || c == 0x7F)
            {
                return {};
            }
        }
        return std::wstring{ text };
    }

    // A session id folded for comparing: ASCII letters lowered, nothing else touched. Session ids are GUIDs, which Claude
    // Code and Agentmaster write in lower case — but a fork link read from a transcript and an id read from the registry
    // must compare equal whatever case a tool wrote them in, or a family silently loses a member.
    //   id      - the id.
    //   returns - the folded id.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFoldId(std::wstring_view id)
    {
        std::wstring folded{ id };
        for (auto& c : folded)
        {
            if (c >= L'A' && c <= L'Z')
            {
                c = static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        return folded;
    }

    // One fork link: `child` was forked from `parent`. Gathered by the caller from wherever it knows them — the session
    // index's transcript facts (TranscriptStats::forkedFromId, every session on disk) and the registry's link of a fork
    // that has no transcript yet (SessionInfo::forkParentId).
    struct SidePanelForkLink
    {
        std::wstring child; // the fork's session id
        std::wstring parent; // the session it was forked from
    };

    // THE FORK FAMILIES of several sessions, as ONE set: each session, the session it was forked from, and their forks —
    // every session reachable from any anchor over the fork links in EITHER direction (the connected components, as the
    // Sessions page's "By Fork Family" computes one), so two forks of one parent are in one family even when the parent is
    // closed. What the Fork family facet lists since it holds several anchors (the user's request of 2026-11-28: a second
    // card's Fork family line ADDS its family): the union of the anchors' families, worked out in ONE walk — the links are
    // read once whatever the number of anchors, so a filter of three families costs what a filter of one did.
    //   anchors - the sessions the families are of (any case; an empty id is skipped; two anchors of one family are
    //             harmless — the family is walked once).
    //   links   - every fork link known (an empty id on either side is skipped; a duplicate or a self-link is harmless).
    //   returns - the members' ids, FOLDED (SidePanelFoldId); always holds every non-empty anchor, also one in no link.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::unordered_set<std::wstring> SidePanelForkFamilies(const std::vector<std::wstring>& anchors, const std::vector<SidePanelForkLink>& links)
    {
        std::unordered_multimap<std::wstring, std::wstring> neighbors;
        neighbors.reserve(links.size() * 2);
        for (const auto& link : links)
        {
            if (link.child.empty() || link.parent.empty())
            {
                continue;
            }
            std::wstring child = SidePanelFoldId(link.child);
            std::wstring parent = SidePanelFoldId(link.parent);
            neighbors.emplace(child, parent);
            neighbors.emplace(std::move(parent), std::move(child));
        }
        std::unordered_set<std::wstring> family;
        std::vector<std::wstring> pending;
        for (const auto& anchor : anchors)
        {
            if (anchor.empty())
            {
                continue;
            }
            // An anchor already reached (a second anchor of a family walked from the first) is not walked again.
            if (std::wstring folded = SidePanelFoldId(anchor); family.insert(folded).second)
            {
                pending.push_back(std::move(folded));
            }
        }
        while (!pending.empty())
        {
            const std::wstring id = std::move(pending.back());
            pending.pop_back();
            const auto range = neighbors.equal_range(id);
            for (auto it = range.first; it != range.second; ++it)
            {
                if (family.insert(it->second).second)
                {
                    pending.push_back(it->second);
                }
            }
        }
        return family;
    }

    // THE FORK FAMILY of one session: SidePanelForkFamilies for that one anchor (the card menu's Fork family line counts
    // ITS card's family with it).
    //   anchor  - the session the family is of.
    //   links   - every fork link known (see SidePanelForkFamilies).
    //   returns - the members' ids, FOLDED (SidePanelFoldId); holds the anchor, also when it is in no link (an empty anchor
    //             names no session: the set is then empty).
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::unordered_set<std::wstring> SidePanelForkFamily(std::wstring_view anchor, const std::vector<SidePanelForkLink>& links)
    {
        return SidePanelForkFamilies(std::vector<std::wstring>{ std::wstring{ anchor } }, links);
    }

    // ===== The filter record ============================================================================================
    // The record itself — SidePanelFolderFilter and SidePanelFilters — is plain data in SessionModels.h, beside the
    // WindowRecord that persists it (WindowRecord::sidePanelFilters); this header holds its rules. The record is kept
    // normalized by every edit below and by the loader: folders absolute and unique by NormDirKey, tags normalized and unique
    // by FoldTagName, states cut to kSidePanelAllStateBits, the window either 0 or in (0, kSidePanelActiveMaxMinutes], the
    // chips' off bits cut to the facets that hold a pick (kSidePanelOffFacetBits).

    // Does the record hold any ⊘ (NOT) pick? (SIDE_PANEL.md §2l "NOT: leave out".)
    //   filters - the record.
    //   returns - true when at least one NOT facet holds a pick.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFiltersHaveNot(const SidePanelFilters& filters) noexcept
    {
        return !filters.notFolders.empty() || filters.notStates != 0 || !filters.notTags.empty() || filters.notUntagged || filters.notDraft ||
               filters.notUnread || filters.notPinned || filters.notFavorite || filters.notActiveWithinMinutes != 0 ||
               !filters.notBranches.empty() || !filters.notForkFamiliesOf.empty() || filters.notQueued != 0 || filters.notQueueStates != 0;
    }

    // Does the record hold any MENU pick? (The typed text is the caller's to add: it is not part of the record.)
    // ⚠ PICKED, not applied: a paused record, or one whose every chip is switched off, still answers true (its chips row
    // shows, its picks are saved). Ask SidePanelFiltersNarrow for "does a menu filter narrow the list now".
    //   filters - the record.
    //   returns - true when at least one facet other than Text holds a pick — a ✓ pick or a ⊘ one.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFiltersActive(const SidePanelFilters& filters) noexcept
    {
        return !filters.folders.empty() || filters.states != 0 || !filters.tags.empty() || filters.untagged || filters.draft ||
               filters.unread || filters.pinned || filters.favorite || filters.activeWithinMinutes != 0 || !filters.branches.empty() ||
               !filters.forkFamiliesOf.empty() || filters.queued != 0 || filters.queueStates != 0 || SidePanelFiltersHaveNot(filters);
    }

    // The mask of the facets that hold a pick (a facet with none is left out). ⚠ PICKED, not applied — see
    // SidePanelFiltersActive; SidePanelFacetsInEffect is the mask of what narrows the list now.
    //   filters    - the record.
    //   textActive - the filter box holds a query (the caller's ParseSessionQuery found at least one term).
    //   returns    - the facet bits.
    //   throws     - nothing.
    [[nodiscard]] inline uint32_t SidePanelActiveFacets(const SidePanelFilters& filters, bool textActive) noexcept
    {
        uint32_t mask = 0;
        mask |= filters.folders.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::Folder);
        mask |= filters.states == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::State);
        mask |= (filters.tags.empty() && !filters.untagged) ? 0u : SidePanelFacetBit(SidePanelFacet::Tag);
        mask |= filters.draft ? SidePanelFacetBit(SidePanelFacet::Draft) : 0u;
        mask |= filters.unread ? SidePanelFacetBit(SidePanelFacet::Unread) : 0u;
        mask |= filters.pinned ? SidePanelFacetBit(SidePanelFacet::Pinned) : 0u;
        mask |= filters.favorite ? SidePanelFacetBit(SidePanelFacet::Favorite) : 0u;
        mask |= filters.activeWithinMinutes == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::Active);
        mask |= textActive ? SidePanelFacetBit(SidePanelFacet::Text) : 0u;
        mask |= filters.branches.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::Branch);
        mask |= filters.forkFamiliesOf.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::ForkFamily);
        // The ⊘ twins: each a facet of its own (SIDE_PANEL.md §2l "NOT: leave out").
        mask |= filters.notFolders.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::NotFolder);
        mask |= (filters.notStates & kSidePanelAllStateBits) == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::NotState);
        mask |= (filters.notTags.empty() && !filters.notUntagged) ? 0u : SidePanelFacetBit(SidePanelFacet::NotTag);
        mask |= filters.notDraft ? SidePanelFacetBit(SidePanelFacet::NotDraft) : 0u;
        mask |= filters.notUnread ? SidePanelFacetBit(SidePanelFacet::NotUnread) : 0u;
        mask |= filters.notPinned ? SidePanelFacetBit(SidePanelFacet::NotPinned) : 0u;
        mask |= filters.notFavorite ? SidePanelFacetBit(SidePanelFacet::NotFavorite) : 0u;
        mask |= filters.notActiveWithinMinutes == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::NotActive);
        mask |= filters.notBranches.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::NotBranch);
        mask |= filters.notForkFamiliesOf.empty() ? 0u : SidePanelFacetBit(SidePanelFacet::NotForkFamily);
        // By Queue's two facets and their twins. A bit no row owns is no pick (a record is cut to the known ones on load).
        mask |= (filters.queued & kSidePanelAllQueuedBits) == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::Queued);
        mask |= (filters.queueStates & kSidePanelAllQueueStateBits) == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::QueueState);
        mask |= (filters.notQueued & kSidePanelAllQueuedBits) == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::NotQueued);
        mask |= (filters.notQueueStates & kSidePanelAllQueueStateBits) == 0 ? 0u : SidePanelFacetBit(SidePanelFacet::NotQueueState);
        return mask;
    }

    // ===== Picked vs applied (SIDE_PANEL.md §2l "Pause filter, Resume filter and a chip's click") ========================
    // The user's request of 2026-11-12: "Next to the clear button add clickable 'pause filter' and 'resume filter' which
    // disables toggles the filter"; their picks the same day (design-ask with mockups): the pause covers "Everything in the
    // row" (the typed text too), "and clicking each filter item with x toggle it", "Dimmed chips", "A pick resumes".
    // So a pick has three states: not picked · picked and APPLIED · picked and OFF (its chip dimmed). A pick is off when
    // the whole row is paused (SidePanelFilters::paused) or when its own chip was switched off by a click
    // (SidePanelFilters::offFacets; SidePanelFolderFilter::off for a folder). The two are kept apart on purpose: "Pause
    // filter" leaves every chip's own switch as it is, so "Resume filter" brings back exactly what applied before.

    // The facets whose ONE chip a click switches off through SidePanelFilters::offFacets. By Folder is not among them: it
    // has a chip per folder (SidePanelFolderFilter::off). Nor is Text: the typed text is not part of the record (its switch
    // is the caller's). A stored mask is cut to these bits, and to the facets that hold a pick, on normalizing.
    // The ⊘ twins switch the same way (each its own chip, its own bit), but NotFolder: like By Folder, a chip per ⊘ folder.
    inline constexpr uint32_t kSidePanelOffFacetBits = SidePanelFacetBit(SidePanelFacet::State) | SidePanelFacetBit(SidePanelFacet::Tag) |
                                                       SidePanelFacetBit(SidePanelFacet::Draft) | SidePanelFacetBit(SidePanelFacet::Unread) |
                                                       SidePanelFacetBit(SidePanelFacet::Pinned) | SidePanelFacetBit(SidePanelFacet::Favorite) |
                                                       SidePanelFacetBit(SidePanelFacet::Active) | SidePanelFacetBit(SidePanelFacet::Branch) |
                                                       SidePanelFacetBit(SidePanelFacet::ForkFamily) | SidePanelFacetBit(SidePanelFacet::NotState) |
                                                       SidePanelFacetBit(SidePanelFacet::NotTag) | SidePanelFacetBit(SidePanelFacet::NotDraft) |
                                                       SidePanelFacetBit(SidePanelFacet::NotUnread) | SidePanelFacetBit(SidePanelFacet::NotPinned) |
                                                       SidePanelFacetBit(SidePanelFacet::NotFavorite) | SidePanelFacetBit(SidePanelFacet::NotActive) |
                                                       SidePanelFacetBit(SidePanelFacet::NotBranch) | SidePanelFacetBit(SidePanelFacet::NotForkFamily) |
                                                       SidePanelFacetBit(SidePanelFacet::Queued) | SidePanelFacetBit(SidePanelFacet::QueueState) |
                                                       SidePanelFacetBit(SidePanelFacet::NotQueued) | SidePanelFacetBit(SidePanelFacet::NotQueueState);

    // One facet of kSidePanelOffFacetBits and the token the window record stores for it in "off" (never a bit number: the
    // enum may grow, a saved switch must keep its meaning). The tokens are the chips' own id words (am.side.chip.<token>).
    struct SidePanelOffFacetToken
    {
        SidePanelFacet facet; // the facet whose chip is switched off
        const wchar_t* token; // the window record's stable token ("state")
    };
    // Every ✓ facet of kSidePanelOffFacetBits but By Queue's (kSidePanelQueueOffFacetTokens), in the enum's order (the order the
    // "off" array is written in).
    inline constexpr SidePanelOffFacetToken kSidePanelOffFacetTokens[] = {
        { SidePanelFacet::State, L"state" },
        { SidePanelFacet::Tag, L"tag" },
        { SidePanelFacet::Draft, L"draft" },
        { SidePanelFacet::Unread, L"unread" },
        { SidePanelFacet::Pinned, L"pinned" },
        { SidePanelFacet::Favorite, L"favorite" },
        { SidePanelFacet::Active, L"active" },
        { SidePanelFacet::Branch, L"branch" },
        { SidePanelFacet::ForkFamily, L"family" },
    };
    // Every ⊘ facet of kSidePanelOffFacetBits but By Queue's, in the enum's order: the tokens of the record's "notOff" array (the NOT chips
    // switched off), which are also the NOT chips' id words (am.side.chip.<token>). A key of their OWN, never more tokens in
    // "off": an older build rewrites "off" from the tokens it knows at every save (it would drop these), but keeps a key it
    // never reads as residue (StateCompat.h) — so a NOT chip switched off stays off across a run of an older build.
    inline constexpr SidePanelOffFacetToken kSidePanelNotOffFacetTokens[] = {
        { SidePanelFacet::NotState, L"notState" },
        { SidePanelFacet::NotTag, L"notTag" },
        { SidePanelFacet::NotDraft, L"notDraft" },
        { SidePanelFacet::NotUnread, L"notUnread" },
        { SidePanelFacet::NotPinned, L"notPinned" },
        { SidePanelFacet::NotFavorite, L"notFavorite" },
        { SidePanelFacet::NotActive, L"notActive" },
        { SidePanelFacet::NotBranch, L"notBranch" },
        { SidePanelFacet::NotForkFamily, L"notFamily" },
    };
    // By Queue's four facets: the tokens of the record's "queueOff" array (its chips switched off), which are also those chips' id
    // words (am.side.chip.<token>). A key of their own, ✓ and ⊘ together, for the reason "notOff" has one: a build from before By
    // Queue knows "off" and "notOff", and writes both again without a word it does not know.
    inline constexpr SidePanelOffFacetToken kSidePanelQueueOffFacetTokens[] = {
        { SidePanelFacet::Queued, L"queued" },
        { SidePanelFacet::QueueState, L"queue" },
        { SidePanelFacet::NotQueued, L"notQueued" },
        { SidePanelFacet::NotQueueState, L"notQueue" },
    };

    // Does the record hold a pick in one facet? (Picked, whether or not it applies.)
    //   filters - the record.
    //   facet   - the facet asked about; Text is never part of the record and answers false.
    //   returns - true when the facet holds at least one pick.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFacetPicked(const SidePanelFilters& filters, SidePanelFacet facet) noexcept
    {
        return (SidePanelActiveFacets(filters, false) & SidePanelFacetBit(facet)) != 0;
    }

    // Does one facet NARROW THE LIST NOW: it holds a pick, the row is not paused, and its chip is on — for By Folder, at
    // least one of its folders' chips. What decides a live belt that follows one facet (the Unread census hop, the
    // Favorite epoch check): a facet that is off must not re-filter the list for facts it does not read.
    //   filters - the record.
    //   facet   - the facet asked about; Text answers false (SidePanelTextInEffect is the typed text's).
    //   returns - true when the facet constrains the list.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFacetInEffect(const SidePanelFilters& filters, SidePanelFacet facet) noexcept
    {
        if (filters.paused || !SidePanelFacetPicked(filters, facet))
        {
            return false;
        }
        if (facet == SidePanelFacet::Folder || facet == SidePanelFacet::NotFolder)
        {
            // One chip per folder: the facet applies while any of them is on (the folders combine with OR; the ⊘ folders each
            // hide theirs).
            for (const auto& folder : facet == SidePanelFacet::Folder ? filters.folders : filters.notFolders)
            {
                if (!folder.off)
                {
                    return true;
                }
            }
            return false;
        }
        return (filters.offFacets & SidePanelFacetBit(facet)) == 0;
    }

    // The mask of the menu facets that narrow the list now (SidePanelFacetInEffect for each). Never the Text bit.
    //   filters - the record.
    //   returns - the facet bits; 0 while the row is paused or every chip is off.
    //   throws  - nothing.
    [[nodiscard]] inline uint32_t SidePanelFacetsInEffect(const SidePanelFilters& filters) noexcept
    {
        uint32_t mask = 0;
        for (uint32_t i = 0; i < kSidePanelFacetCount; ++i)
        {
            const auto facet = static_cast<SidePanelFacet>(i);
            mask |= SidePanelFacetInEffect(filters, facet) ? SidePanelFacetBit(facet) : 0u;
        }
        return mask;
    }

    // Does any MENU filter narrow the list now? What lights the funnel, and what decides whether a list update builds a
    // matcher at all (a paused window updates like an unfiltered one).
    //   filters - the record.
    //   returns - true when at least one facet is in effect.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFiltersNarrow(const SidePanelFilters& filters) noexcept
    {
        return SidePanelFacetsInEffect(filters) != 0;
    }

    // Do By State and its ⊘, as they apply now, let CLOSED sessions through (SIDE_PANEL.md §2l "Closed tabs")? Every closed
    // session is in the one value Closed, so the two facets give all of them this one answer: the card list asks it once and
    // shows every closed row its query found, or none, the moment a state is clicked, without waiting for the next query (which
    // is built without the two facets: SidePanelHistory.h's SidePanelHistoryQueryFilters). It is SidePanelFilterMatcher's own
    // verdict on them, read without a session at hand; TestSidePanelFilters holds the two equal.
    // ⚠ Not "are closed sessions listed": the header's Closed toggle decides whether the list has any (the user's "it stays
    // working as today while filter is ontop of it filtering it"), and the other facets judge each of them.
    //   filters - the record as it is (its pause and its chips' switches count: a pick that is off hides nothing).
    //   returns - false while ✓ By State applies without Closed, or ⊘ By State applies with it; true otherwise.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelStatesKeepClosed(const SidePanelFilters& filters) noexcept
    {
        const bool otherStatesOnly = SidePanelFacetInEffect(filters, SidePanelFacet::State) && (filters.states & kSidePanelClosedStateBit) == 0;
        const bool closedLeftOut = SidePanelFacetInEffect(filters, SidePanelFacet::NotState) && (filters.notStates & kSidePanelClosedStateBit) != 0;
        return !otherStatesOnly && !closedLeftOut;
    }

    // Does the typed text narrow the list now: the box holds a query, the row is not paused, and the text's own chip is on.
    //   filters    - the record (its pause covers the typed text: the user's "Everything in the row").
    //   textActive - the filter box holds a query.
    //   textOff    - the text chip was switched off by a click (the caller's flag).
    //   returns    - true when the list must be narrowed by the text.
    //   throws     - nothing.
    [[nodiscard]] inline bool SidePanelTextInEffect(const SidePanelFilters& filters, bool textActive, bool textOff) noexcept
    {
        return textActive && !filters.paused && !textOff;
    }

    // Is at least one chip of the row on — a menu filter or the typed text? What the link beside Clear reads from: "Pause
    // filter" while this is true (something narrows the list, or would with sessions to hide), "Resume filter" while not.
    //   filters, textActive, textOff - as for SidePanelTextInEffect.
    //   returns - true when something in the row applies.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelAnyChipOn(const SidePanelFilters& filters, bool textActive, bool textOff) noexcept
    {
        return SidePanelTextInEffect(filters, textActive, textOff) || SidePanelFiltersNarrow(filters);
    }

    // The record REDUCED TO WHAT APPLIES: every pick that is off — its chip switched off, or the whole row paused — left out.
    // The result carries no switch of its own (paused false, offFacets 0, every folder on), so it can be judged like a
    // record that was never paused. What the card list is narrowed by; SidePanelFilterMatcher takes any record through it.
    //   filters - the record.
    //   returns - the applied picks; an empty record while the row is paused.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersInEffect(const SidePanelFilters& filters)
    {
        SidePanelFilters out;
        if (filters.paused)
        {
            return out; // "Pause filter": nothing in the row applies
        }
        for (const auto& folder : filters.folders)
        {
            if (!folder.off)
            {
                out.folders.push_back(SidePanelFolderFilter{ folder.path, folder.includeSubfolders });
            }
        }
        const auto on = [&](SidePanelFacet facet) { return (filters.offFacets & SidePanelFacetBit(facet)) == 0; };
        out.states = on(SidePanelFacet::State) ? filters.states : 0u;
        if (on(SidePanelFacet::Tag))
        {
            out.tags = filters.tags;
            out.untagged = filters.untagged;
        }
        out.draft = filters.draft && on(SidePanelFacet::Draft);
        out.unread = filters.unread && on(SidePanelFacet::Unread);
        out.pinned = filters.pinned && on(SidePanelFacet::Pinned);
        out.favorite = filters.favorite && on(SidePanelFacet::Favorite);
        out.activeWithinMinutes = on(SidePanelFacet::Active) ? filters.activeWithinMinutes : 0u;
        if (on(SidePanelFacet::Branch))
        {
            out.branches = filters.branches;
        }
        if (on(SidePanelFacet::ForkFamily))
        {
            out.forkFamiliesOf = filters.forkFamiliesOf;
        }
        // The ⊘ twins, by the same switches (a ⊘ folder by its own).
        for (const auto& folder : filters.notFolders)
        {
            if (!folder.off)
            {
                out.notFolders.push_back(SidePanelFolderFilter{ folder.path, folder.includeSubfolders });
            }
        }
        out.notStates = on(SidePanelFacet::NotState) ? filters.notStates : 0u;
        if (on(SidePanelFacet::NotTag))
        {
            out.notTags = filters.notTags;
            out.notUntagged = filters.notUntagged;
        }
        out.notDraft = filters.notDraft && on(SidePanelFacet::NotDraft);
        out.notUnread = filters.notUnread && on(SidePanelFacet::NotUnread);
        out.notPinned = filters.notPinned && on(SidePanelFacet::NotPinned);
        out.notFavorite = filters.notFavorite && on(SidePanelFacet::NotFavorite);
        out.notActiveWithinMinutes = on(SidePanelFacet::NotActive) ? filters.notActiveWithinMinutes : 0u;
        if (on(SidePanelFacet::NotBranch))
        {
            out.notBranches = filters.notBranches;
        }
        if (on(SidePanelFacet::NotForkFamily))
        {
            out.notForkFamiliesOf = filters.notForkFamiliesOf;
        }
        out.queued = on(SidePanelFacet::Queued) ? filters.queued : 0u;
        out.queueStates = on(SidePanelFacet::QueueState) ? filters.queueStates : 0u;
        out.notQueued = on(SidePanelFacet::NotQueued) ? filters.notQueued : 0u;
        out.notQueueStates = on(SidePanelFacet::NotQueueState) ? filters.notQueueStates : 0u;
        return out;
    }

    // The record as the funnel's COUNTS judge it: what would apply right after a pick. A pick that adds a filter resumes a
    // paused row (the user's "A pick resumes"), so the pause is ignored here; a chip switched off by a click stays off
    // after a pick in another facet, so it is left out. The counts beside the panel's rows, the folder card's "N sessions"
    // and the submenu's line counts all say what a pick would list — never what a paused row lists (everything).
    //   filters - the record.
    //   returns - SidePanelFiltersInEffect of the record with its pause lifted.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersForCounts(SidePanelFilters filters)
    {
        filters.paused = false;
        return SidePanelFiltersInEffect(filters);
    }

    // How many filters are on and how many are paused, in words: the funnel's UI Automation ItemStatus (its accent is
    // pixels only) and the tail of every "[nav] sidepanel filter ..." line. Counted per FACET, as before the pause: several
    // folders are one filter, which is "on" while any of them is.
    //   filters - the record.
    //   returns - "" with no pick; "N filter(s) on"; "N filter(s) paused" when none applies; "N filter(s) on, M paused".
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFiltersStatusText(const SidePanelFilters& filters)
    {
        const auto count = [](uint32_t mask) {
            uint32_t n = 0;
            for (; mask != 0; mask &= mask - 1) // clears the lowest set bit: one pass per facet set
            {
                ++n;
            }
            return n;
        };
        const auto words = [](uint32_t n, const wchar_t* tail) { return std::to_wstring(n) + (n == 1 ? L" filter " : L" filters ") + tail; };
        const uint32_t picked = count(SidePanelActiveFacets(filters, false));
        const uint32_t on = count(SidePanelFacetsInEffect(filters));
        if (picked == 0)
        {
            return {};
        }
        if (on == picked)
        {
            return words(on, L"on");
        }
        if (on == 0)
        {
            return words(picked, L"paused");
        }
        return words(on, L"on") + L", " + std::to_wstring(picked - on) + L" paused";
    }

    // ===== Edits (each keeps the record normalized; each returns whether it changed anything) ==========================
    // A VALUE IS ✓ OR ⊘, NEVER BOTH (SIDE_PANEL.md §2l "NOT: leave out"): every edit that PICKS a value — ✓ or ⊘ — takes the
    // value's twin out in the same edit, so the newest pick wins. (The normalizer's own tie-break, the ✓ kept, is only for a
    // hand-edited record: an edit must never leave both, or a ⊘ click on a ✓ row would be undone by the normalizer.)

    // Take a folder out of a folder list by its key (any spelling, any case on Windows).
    //   folders - By Folder's picks or its ⊘ picks.
    //   key     - NormDirKey of the folder.
    //   returns - true when an entry was taken out.
    //   throws  - std::bad_alloc (a key of a held folder).
    inline bool SidePanelEraseFolderKey(std::vector<SidePanelFolderFilter>& folders, const std::wstring& key)
    {
        const auto before = folders.size();
        std::erase_if(folders, [&](const SidePanelFolderFilter& folder) {
            const std::wstring own = TrimFolderPath(folder.path);
            return !own.empty() && NormDirKey(own) == key;
        });
        return folders.size() != before;
    }

    // Add a folder to By Folder — the folder card's Filter. A folder already picked (the same NormDirKey, whatever its
    // spelling or case) keeps its place and takes the new Include-subfolders choice, so picking it again with the box
    // unchecked turns it into "exactly".
    // A PICK APPLIES (the user's "A pick resumes", 2026-11-12): the folder picked — new, or picked again — is switched ON,
    // and a paused row is resumed, so the pick always shows its effect. Picking again a folder whose chip was dimmed, or
    // any folder while the row is paused, therefore changes the record even when the folder and its choice are the same.
    // A folder that was ⊘ (left out) stops being so: a value is ✓ or ⊘, never both.
    //   filters           - the record to edit.
    //   rawPath           - the folder as typed or picked; trimmed here (TrimFolderPath).
    //   includeSubfolders - the card's check box.
    //   returns           - true when the record changed; false for a path that is not an absolute folder (nothing added)
    //                       or a pick identical to one already there and applied.
    //   throws            - std::bad_alloc.
    inline bool SidePanelAddFolderFilter(SidePanelFilters& filters, std::wstring_view rawPath, bool includeSubfolders)
    {
        std::wstring path = TrimFolderPath(rawPath);
        if (path.empty() || !IsAbsoluteFolderPath(path))
        {
            return false;
        }
        const std::wstring key = NormDirKey(path);
        // The folder's ⊘ goes first (a normalized record never holds both, so this is a no-op whenever the ✓ is already there).
        const bool notTakenOut = SidePanelEraseFolderKey(filters.notFolders, key);
        for (auto& existing : filters.folders)
        {
            if (NormDirKey(existing.path) == key)
            {
                if (existing.includeSubfolders == includeSubfolders && !existing.off && !filters.paused)
                {
                    return notTakenOut;
                }
                existing.includeSubfolders = includeSubfolders;
                existing.off = false; // picked again: its chip is on
                filters.paused = false; // ...and the row applies (a pick resumes)
                return true;
            }
        }
        filters.folders.push_back(SidePanelFolderFilter{ std::move(path), includeSubfolders });
        filters.paused = false; // a pick resumes a paused row
        return true;
    }

    // Add a folder to ⊘ By Folder — leave out the sessions it covers (By Folder's submenu's ⊘, a card's "Not in <folder>").
    // The twin of SidePanelAddFolderFilter, by the same rules: a ⊘ folder already there keeps its place and takes the new
    // choice; the pick is switched on and resumes a paused row; the folder's ✓ goes (a value is ✓ or ⊘, never both).
    //   filters           - the record to edit.
    //   rawPath           - the folder; trimmed here (TrimFolderPath).
    //   includeSubfolders - true: the folder and everything under it; false: exactly that folder.
    //   returns           - true when the record changed; false for a path that is not an absolute folder, or a ⊘ pick
    //                       identical to one already there and applied.
    //   throws            - std::bad_alloc.
    inline bool SidePanelAddNotFolderFilter(SidePanelFilters& filters, std::wstring_view rawPath, bool includeSubfolders)
    {
        std::wstring path = TrimFolderPath(rawPath);
        if (path.empty() || !IsAbsoluteFolderPath(path))
        {
            return false;
        }
        const std::wstring key = NormDirKey(path);
        const bool pickTakenOut = SidePanelEraseFolderKey(filters.folders, key);
        for (auto& existing : filters.notFolders)
        {
            if (NormDirKey(TrimFolderPath(existing.path)) == key)
            {
                if (existing.includeSubfolders == includeSubfolders && !existing.off && !filters.paused)
                {
                    return pickTakenOut;
                }
                existing.includeSubfolders = includeSubfolders;
                existing.off = false; // picked again: its chip is on
                filters.paused = false; // ...and the row applies (a pick resumes)
                return true;
            }
        }
        filters.notFolders.push_back(SidePanelFolderFilter{ std::move(path), includeSubfolders });
        filters.paused = false; // a pick resumes a paused row
        return true;
    }

    // Toggle one state of By State. A state turned ON stops being ⊘ (a value is ✓ or ⊘, never both). ⚠ Closed is toggled in
    // the FILTER alone: whether closed sessions are in the list at all stays the header's Closed toggle's.
    //   filters - the record to edit.
    //   bit     - a SidePanelStateChoice::bit or kSidePanelClosedStateBit; a value outside kSidePanelAllStateBits changes nothing.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleState(SidePanelFilters& filters, uint32_t bit) noexcept
    {
        bit &= kSidePanelAllStateBits;
        if (bit == 0)
        {
            return false;
        }
        filters.states ^= bit;
        if ((filters.states & bit) != 0)
        {
            filters.notStates &= ~bit; // picked now: its ⊘ goes
        }
        return true;
    }

    // Toggle one state of ⊘ By State (the state row's ⊘, a stats circle's right-click, a card's "Not <state>"): left out ->
    // back, else left out. A state turned ⊘ stops being ✓. ⊘ Closed hides the closed sessions the header's Closed toggle
    // lists; the toggle itself stays as it is.
    //   filters - the record to edit.
    //   bit     - a SidePanelStateChoice::bit or kSidePanelClosedStateBit; a value outside kSidePanelAllStateBits changes nothing.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleNotState(SidePanelFilters& filters, uint32_t bit) noexcept
    {
        bit &= kSidePanelAllStateBits;
        if (bit == 0)
        {
            return false;
        }
        filters.notStates ^= bit;
        if ((filters.notStates & bit) != 0)
        {
            filters.states &= ~bit; // left out now: its ✓ goes
        }
        return true;
    }

    // Toggle SEVERAL values of a mask as ONE row — By Queue's edits, whose Queued row stands for three numbers: with every one of
    // them in, they all go; else the missing ones come in, and all of them leave the twin (a value is ✓ or ⊘, never both). So a
    // click on a half-picked Queued completes it, and the next one empties it.
    //   picks   - the mask the click edits (the ✓ picks, or the ⊘ ones).
    //   twins   - its twin's mask.
    //   bits    - the row's values, cut to the mask's own by the caller.
    //   returns - true when a value moved; false for a row of no values.
    //   throws  - nothing.
    inline bool SidePanelToggleBits(uint32_t& picks, uint32_t& twins, uint32_t bits) noexcept
    {
        if (bits == 0)
        {
            return false;
        }
        if ((picks & bits) == bits)
        {
            picks &= ~bits;
        }
        else
        {
            picks |= bits;
            twins &= ~bits;
        }
        return true;
    }

    // Toggle a row of By Queue's HOW MANY: one number, or Queued (every number but 0, at once).
    //   filters - the record to edit.
    //   bits    - one SidePanelQueuedChoice::bit, or kSidePanelSomeQueuedBits for the Queued row; an unknown bit is ignored.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleQueued(SidePanelFilters& filters, uint32_t bits) noexcept
    {
        return SidePanelToggleBits(filters.queued, filters.notQueued, bits & kSidePanelAllQueuedBits);
    }

    // Toggle the ⊘ of a row of HOW MANY (the row's ⊘, a right-click on the counts line's ⏳): leave its sessions out, or bring them
    // back. ⊘ Queued keeps the sessions with nothing queued.
    //   filters, bits - as for SidePanelToggleQueued.
    //   returns       - true when the record changed.
    //   throws        - nothing.
    inline bool SidePanelToggleNotQueued(SidePanelFilters& filters, uint32_t bits) noexcept
    {
        return SidePanelToggleBits(filters.notQueued, filters.queued, bits & kSidePanelAllQueuedBits);
    }

    // Toggle one status of By Queue's HOW IT GOES.
    //   filters - the record to edit.
    //   bit     - a SidePanelQueueStateChoice::bit; an unknown one is ignored.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleQueueState(SidePanelFilters& filters, uint32_t bit) noexcept
    {
        return SidePanelToggleBits(filters.queueStates, filters.notQueueStates, bit & kSidePanelAllQueueStateBits);
    }

    // Toggle the ⊘ of one status: leave out the sessions in it, whatever else they are in, or bring them back.
    //   filters, bit - as for SidePanelToggleQueueState.
    //   returns      - true when the record changed.
    //   throws       - nothing.
    inline bool SidePanelToggleNotQueueState(SidePanelFilters& filters, uint32_t bit) noexcept
    {
        return SidePanelToggleBits(filters.notQueueStates, filters.queueStates, bit & kSidePanelAllQueueStateBits);
    }

    // Take one tag out of a tag list by its folded name.
    //   tags    - By Tag's picks or its ⊘ picks.
    //   folded  - FoldTagName of the tag.
    //   returns - true when an entry was taken out.
    //   throws  - std::bad_alloc (a fold).
    inline bool SidePanelEraseTag(std::vector<std::wstring>& tags, const std::wstring& folded)
    {
        const auto before = tags.size();
        std::erase_if(tags, [&](const std::wstring& t) { return FoldTagName(t) == folded; });
        return tags.size() != before;
    }

    // Toggle one tag of By Tag: picked -> dropped, else added (in the spelling given, normalized). A tag added stops being ⊘.
    //   filters - the record to edit.
    //   tag     - the tag's display name; matched to a picked one case-insensitively (FoldTagName).
    //   returns - true when the record changed; false for a name that normalizes to nothing.
    //   throws  - std::bad_alloc.
    inline bool SidePanelToggleTag(SidePanelFilters& filters, const std::wstring& tag)
    {
        const std::wstring name = NormalizeTagName(tag);
        if (name.empty())
        {
            return false;
        }
        const std::wstring folded = FoldTagName(name);
        const auto it = std::find_if(filters.tags.begin(), filters.tags.end(), [&](const std::wstring& t) { return FoldTagName(t) == folded; });
        if (it != filters.tags.end())
        {
            filters.tags.erase(it);
        }
        else
        {
            filters.tags.push_back(name);
            (void)SidePanelEraseTag(filters.notTags, folded); // picked now: its ⊘ goes
        }
        return true;
    }

    // Toggle one tag of ⊘ By Tag (the tag row's ⊘, a card's "Not tagged <tag>"): left out -> back, else left out. A tag left
    // out stops being ✓.
    //   filters - the record to edit.
    //   tag     - the tag's display name; matched case-insensitively (FoldTagName).
    //   returns - true when the record changed; false for a name that normalizes to nothing.
    //   throws  - std::bad_alloc.
    inline bool SidePanelToggleNotTag(SidePanelFilters& filters, const std::wstring& tag)
    {
        const std::wstring name = NormalizeTagName(tag);
        if (name.empty())
        {
            return false;
        }
        const std::wstring folded = FoldTagName(name);
        if (!SidePanelEraseTag(filters.notTags, folded))
        {
            filters.notTags.push_back(name);
            (void)SidePanelEraseTag(filters.tags, folded); // left out now: its ✓ goes
        }
        return true;
    }

    // Toggle By Tag's "Untagged". Turned on, it stops being ⊘.
    //   filters - the record to edit.
    //   returns - true (the switch always moves).
    //   throws  - nothing.
    inline bool SidePanelToggleUntagged(SidePanelFilters& filters) noexcept
    {
        filters.untagged = !filters.untagged;
        if (filters.untagged)
        {
            filters.notUntagged = false;
        }
        return true;
    }

    // Toggle ⊘ Untagged — leave out the sessions that carry no tag. Turned on, it stops being ✓.
    //   filters - the record to edit.
    //   returns - true (the switch always moves).
    //   throws  - nothing.
    inline bool SidePanelToggleNotUntagged(SidePanelFilters& filters) noexcept
    {
        filters.notUntagged = !filters.notUntagged;
        if (filters.notUntagged)
        {
            filters.untagged = false;
        }
        return true;
    }

    // The ✓ member and the ⊘ member of one of the four flags.
    //   filters - the record.
    //   facet   - Draft, Unread, Pinned or Favorite (either twin of them is accepted and answers the same pair).
    //   returns - { the ✓ bool, the ⊘ bool }; { null, null } for any other facet.
    //   throws  - nothing.
    [[nodiscard]] inline std::pair<bool*, bool*> SidePanelFlagMembers(SidePanelFilters& filters, SidePanelFacet facet) noexcept
    {
        const SidePanelFacet plain = SidePanelIsNotFacet(facet) ? SidePanelFacetTwin(facet) : facet;
        switch (plain)
        {
        case SidePanelFacet::Draft:
            return { &filters.draft, &filters.notDraft };
        case SidePanelFacet::Unread:
            return { &filters.unread, &filters.notUnread };
        case SidePanelFacet::Pinned:
            return { &filters.pinned, &filters.notPinned };
        case SidePanelFacet::Favorite:
            return { &filters.favorite, &filters.notFavorite };
        default:
            return { nullptr, nullptr };
        }
    }

    // Toggle one of the four flags (the funnel's flag row): on -> off, else on — and then its ⊘ goes.
    //   filters - the record to edit.
    //   facet   - Draft, Unread, Pinned or Favorite; any other facet changes nothing.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleFlag(SidePanelFilters& filters, SidePanelFacet facet) noexcept
    {
        const auto [on, not_] = SidePanelFlagMembers(filters, facet);
        if (!on)
        {
            return false;
        }
        *on = !*on;
        if (*on)
        {
            *not_ = false;
        }
        return true;
    }

    // Toggle the ⊘ of one of the four flags (the flag row's ⊘): leave out the sessions with that flag, or stop. Turned on,
    // the flag's ✓ goes.
    //   filters - the record to edit.
    //   facet   - Draft, Unread, Pinned or Favorite (or a NOT twin of them); any other facet changes nothing.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelToggleNotFlag(SidePanelFilters& filters, SidePanelFacet facet) noexcept
    {
        const auto [on, not_] = SidePanelFlagMembers(filters, facet);
        if (!not_)
        {
            return false;
        }
        *not_ = !*not_;
        if (*not_)
        {
            *on = false;
        }
        return true;
    }

    // Put "Active within" on a window. With a ⊘ window that is NOT SHORTER than it (✓ 1 h with ⊘ 24 h would list nothing),
    // the ⊘ goes: the newer pick wins — and so does a ✓ of the very window that was ⊘.
    //   filters - the record to edit.
    //   minutes - the window (0 = any time); a value past kSidePanelActiveMaxMinutes reads as 0.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelSetActiveWithin(SidePanelFilters& filters, uint32_t minutes) noexcept
    {
        const uint32_t value = minutes > kSidePanelActiveMaxMinutes ? 0u : minutes;
        const bool notGoes = value != 0 && filters.notActiveWithinMinutes >= value;
        if (filters.activeWithinMinutes == value && !notGoes)
        {
            return false;
        }
        filters.activeWithinMinutes = value;
        if (notGoes)
        {
            filters.notActiveWithinMinutes = 0;
        }
        return true;
    }

    // Put ⊘ "Active within" on a window — the user's "NOT active": leave out the sessions active in the last `minutes`, so the
    // list keeps the ones quiet longer. With a ✓ window that is NOT LONGER than it (✓ 1 h with ⊘ 24 h would list nothing),
    // the ✓ goes: the newer pick wins.
    //   filters - the record to edit.
    //   minutes - the ⊘ window (0 = none); a value past kSidePanelActiveMaxMinutes reads as 0.
    //   returns - true when the record changed.
    //   throws  - nothing.
    inline bool SidePanelSetNotActiveWithin(SidePanelFilters& filters, uint32_t minutes) noexcept
    {
        const uint32_t value = minutes > kSidePanelActiveMaxMinutes ? 0u : minutes;
        const bool pickGoes = value != 0 && filters.activeWithinMinutes != 0 && value >= filters.activeWithinMinutes;
        if (filters.notActiveWithinMinutes == value && !pickGoes)
        {
            return false;
        }
        filters.notActiveWithinMinutes = value;
        if (pickGoes)
        {
            filters.activeWithinMinutes = 0;
        }
        return true;
    }

    // ===== The facts of one session, and the matcher ====================================================================

    // What the predicate reads about one session. The caller fills only what the active facets need (the matcher says which:
    // NeedsTags / NeedsFavorite); a fact a facet does not read may stay at its default.
    struct SidePanelFilterFacts
    {
        std::wstring launchKey; // NormDirKey of the session's working folder (SessionInfo::workingDir); "" = none
        std::wstring inferredKey; // NormDirKey of its inferred folder (SessionInfo::inferredWorkingDir); "" = none or the same folder
        SessionState state{ SessionState::Idle }; // the state the card shows
        const std::vector<std::wstring>* tags{ nullptr }; // the session's tags (display spellings), or null = none; read only by the Tag facet
        bool draft{ false }; // the input box holds an unsent draft (SessionInfo::pendingInput)
        bool unread{ false }; // the session is in the unread census (CurrentUnreadSessionIds)
        bool pinned{ false }; // the card is pinned to the top (IsSidePanelPinStamp)
        bool favorite{ false }; // the session carries the ★ (IsSessionFavorite)
        int64_t lastActivityMs{ 0 }; // the card's "active … ago" source (Unix ms; 0 = unknown)
        std::wstring branch; // the session's git branch (SessionInfo::branch); "" = unknown, which matches no picked branch; read only by the Branch facet
        // The session belongs to one of the fork families the record names (SidePanelFilters::forkFamiliesOf): the caller
        // looks its id up in SidePanelForkFamilies' set, the union of those families (the links are the caller's to gather).
        // Read only by the ForkFamily facet.
        bool inForkFamily{ false };
        // The session belongs to one of the ⊘ fork families (SidePanelFilters::notForkFamiliesOf): the caller's lookup in the
        // union of THOSE families, gathered like `inForkFamily`'s. Read only by the NotForkFamily facet.
        bool inNotForkFamily{ false };
        // The session has NO open tab: a row of the "Sess" history below the open cards (SIDE_PANEL.md §2r,
        // SidePanelHistoryFactsOf). The State facet and its ⊘ read it INSTEAD of `state` (SidePanelStateBitOf): a closed
        // session is in Closed and in no session state, so a pick of session states alone hides it. False for every open card
        // (the default), which keeps their verdicts exactly as they were.
        bool closed{ false };
        // The session's queue (SidePanelQueueFactsOf): how many prompts wait and the statuses it is in. Read by By Queue's facets
        // alone; cheap enough to fill always (its card's mark needs it anyway). The default is a session nobody ever queued for.
        SidePanelQueueFacts queue;
    };

    // The ONE By State value a session is in — what the State facet and its ⊘ judge: Closed for a session with no open tab,
    // else its state's own bit.
    //   facts   - the session's facts (`closed` and `state` are read).
    //   returns - the bit; 0 for an open session whose state no entry owns (none today), which then matches no pick, ✓ or ⊘.
    //   throws  - nothing.
    [[nodiscard]] inline uint32_t SidePanelStateBitOf(const SidePanelFilterFacts& facts) noexcept
    {
        return facts.closed ? kSidePanelClosedStateBit : SidePanelStateBit(facts.state);
    }

    // A filter record COMPILED for one list update: the picked folders' keys and the picked tags' folded names computed once,
    // so judging a session costs a few comparisons per facet. Build one per update (it holds the clock of that update).
    // ONLY WHAT APPLIES IS COMPILED: the record goes through SidePanelFiltersInEffect first, so a paused row and a chip
    // switched off constrain nothing — a matcher built from the window's record can never hide a card for a filter the
    // chips row shows dimmed. To judge "what a pick would list" (the funnel's counts) pass SidePanelFiltersForCounts(record).
    class SidePanelFilterMatcher
    {
        // Picks the private constructor that takes a record ALREADY reduced to what applies (the public one reduces it).
        struct AppliedRecord
        {
        };

    public:
        // Compile what applies of `filters`.
        //   filters - the window's record (normalized or not: a folder that is not absolute and an empty tag are skipped);
        //             its paused row and its switched-off chips are left out (SidePanelFiltersInEffect).
        //   nowMs   - the clock the Active facet judges against (Unix ms).
        //   throws  - std::bad_alloc.
        SidePanelFilterMatcher(const SidePanelFilters& filters, int64_t nowMs) :
            SidePanelFilterMatcher{ AppliedRecord{}, SidePanelFiltersInEffect(filters), nowMs }
        {
        }

        // Does the Tag facet — or its ⊘ twin — read the session's tags? (The caller then reads them for every session it judges.)
        //   returns - true while By Tag or ⊘ By Tag has a pick that applies (a tag or Untagged; false while its chip is off).
        //   throws  - nothing.
        [[nodiscard]] bool NeedsTags() const noexcept { return !_tags.empty() || _untagged || !_notTags.empty() || _notUntagged; }
        // Does the Favorite flag — or its ⊘ — read the session's ★? (The caller then reads it for every session it judges.)
        //   returns - true while the flag (or its ⊘) is checked and applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsFavorite() const noexcept { return _favorite || _notFavorite; }
        // Does the Unread flag — or its ⊘ — read the unread census?
        //   returns - true while the flag (or its ⊘) is checked and applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsUnread() const noexcept { return _unread || _notUnread; }
        // Does the Branch facet — or its ⊘ — read the session's branch? (The caller then copies it into the facts.)
        //   returns - true while at least one branch is picked (✓ or ⊘) and the facet applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsBranch() const noexcept { return !_branches.empty() || !_notBranches.empty(); }
        // Does the ForkFamily facet read the session's membership? (The caller then looks every judged session up in the
        // families' set — which it must have gathered the fork links for.)
        //   returns - true while at least one fork family is picked and the facet applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsForkFamily() const noexcept { return _family; }
        // Does the ⊘ Fork family facet read the session's membership of the ⊘ families (SidePanelFilterFacts::inNotForkFamily)?
        //   returns - true while at least one ⊘ fork family is picked and the facet applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsNotForkFamily() const noexcept { return _notFamily; }
        // Does By Folder — or its ⊘ — read the session's folder keys (SidePanelFilterFacts::launchKey / inferredKey)?
        //   returns - true while a folder or a ⊘ folder applies.
        //   throws  - nothing.
        [[nodiscard]] bool NeedsFolderKeys() const noexcept { return !_folders.empty() || !_notFolders.empty(); }

        // For By Tag's per-tag COUNTS (SIDE_PANEL.md §2l "NOT: leave out"): does the session carry a ⊘ tag OTHER than
        // `foldedTag`? A tag row's ✓ click lifts that tag's own ⊘ but no other: a session carrying another ⊘ tag stays hidden
        // after the click, so the row must not count it.
        //   facts     - the session's facts (its tags).
        //   foldedTag - FoldTagName of the row's tag.
        //   returns   - true when one of its tags is ⊘ and is not `foldedTag`.
        //   throws    - std::bad_alloc (a fold).
        [[nodiscard]] bool CarriesOtherNotTag(const SidePanelFilterFacts& facts, const std::wstring& foldedTag) const
        {
            if (_notTags.empty() || !facts.tags)
            {
                return false;
            }
            for (const auto& tag : *facts.tags)
            {
                const std::wstring folded = FoldTagName(tag);
                if (folded != foldedTag && std::find(_notTags.begin(), _notTags.end(), folded) != _notTags.end())
                {
                    return true;
                }
            }
            return false;
        }

        // For By Folder's per-folder COUNTS (its submenu's lines, the folder card's choices): does a ⊘ folder OTHER than the
        // one of `key` cover the session? Turning a folder on lifts that folder's own ⊘ but no other.
        //   facts   - the session's facts; BOTH folder keys must be filled.
        //   key     - NormDirKey of the line's folder ("" = none: every ⊘ folder counts).
        //   returns - true when another ⊘ folder covers the session's working or inferred folder.
        //   throws  - nothing.
        [[nodiscard]] bool OtherNotFolderCovers(const SidePanelFilterFacts& facts, const std::wstring& key) const noexcept
        {
            return std::any_of(_notFolders.begin(), _notFolders.end(), [&](const Folder& f) {
                return f.key != key && (FolderKeyCovers(f.key, facts.launchKey, f.includeSubfolders) || FolderKeyCovers(f.key, facts.inferredKey, f.includeSubfolders));
            });
        }

        // For By Queue's per-status COUNTS: does a ⊘ status OTHER than `bit` hide the session? A status row's ✓ click lifts that
        // status's own ⊘ but no other, and a session can be in several: one that is on hold AND has a failed prompt stays hidden
        // by ⊘ Failed prompt whatever On hold's row does, so that row must not count it. (The numbers need no such question: a
        // queue is in one number alone.)
        //   facts   - the session's facts (its queue).
        //   bit     - the row's status.
        //   returns - true when another ⊘ status holds the session.
        //   throws  - nothing.
        [[nodiscard]] bool OtherNotQueueStateHides(const SidePanelFilterFacts& facts, uint32_t bit) const noexcept
        {
            return (_notQueueStates & facts.queue.states & ~bit) != 0;
        }

        // The mask of the facets a session passes (an inactive facet always passes).
        //   facts  - the session's facts (see SidePanelFilterFacts for what each facet reads).
        //   textOk - the typed text's verdict for this session (true when the box is empty).
        //   returns - the facet bits passed; kSidePanelAllFacets = listed.
        //   throws  - std::bad_alloc (a tag fold).
        [[nodiscard]] uint32_t Passed(const SidePanelFilterFacts& facts, bool textOk) const
        {
            uint32_t passed = 0;
            passed |= _FolderOk(facts) ? SidePanelFacetBit(SidePanelFacet::Folder) : 0u;
            // The one By State value the session is in, read by the State facet here and by its ⊘ below. A CLOSED session
            // (SIDE_PANEL.md §2r, the "Sess" history below the open cards) has no live state: its value is Closed, so a pick of
            // session states alone hides it and ✓ Closed keeps it; with no pick it passes like every session.
            const uint32_t stateBit = SidePanelStateBitOf(facts);
            passed |= (_states == 0 || (_states & stateBit) != 0) ? SidePanelFacetBit(SidePanelFacet::State) : 0u;
            passed |= _TagOk(facts) ? SidePanelFacetBit(SidePanelFacet::Tag) : 0u;
            passed |= (!_draft || facts.draft) ? SidePanelFacetBit(SidePanelFacet::Draft) : 0u;
            passed |= (!_unread || facts.unread) ? SidePanelFacetBit(SidePanelFacet::Unread) : 0u;
            passed |= (!_pinned || facts.pinned) ? SidePanelFacetBit(SidePanelFacet::Pinned) : 0u;
            passed |= (!_favorite || facts.favorite) ? SidePanelFacetBit(SidePanelFacet::Favorite) : 0u;
            passed |= SidePanelActiveWithin(facts.lastActivityMs, _nowMs, _activeMinutes) ? SidePanelFacetBit(SidePanelFacet::Active) : 0u;
            passed |= textOk ? SidePanelFacetBit(SidePanelFacet::Text) : 0u;
            // Branch: ANY picked branch (OR), each compared exactly (git refs are case-sensitive); a session whose branch is
            // unknown ("") matches no picked branch — the record never holds an empty one (NormalizeSidePanelFilters).
            passed |= (_branches.empty() || std::find(_branches.begin(), _branches.end(), facts.branch) != _branches.end()) ? SidePanelFacetBit(SidePanelFacet::Branch) : 0u;
            passed |= (!_family || facts.inForkFamily) ? SidePanelFacetBit(SidePanelFacet::ForkFamily) : 0u;
            // THE ⊘ TWINS (SIDE_PANEL.md §2l "NOT: leave out"): each passes a session that matches NONE of its picks — the very
            // test its ✓ twin keeps a session by, turned around. So a closed session (in Closed alone) is hidden by ⊘ Closed and
            // never by a ⊘ session state, an unknown activity never by ⊘ Active within, an unknown branch never by ⊘ By Branch.
            passed |= _NotFolderOk(facts) ? SidePanelFacetBit(SidePanelFacet::NotFolder) : 0u;
            passed |= (_notStates & stateBit) == 0 ? SidePanelFacetBit(SidePanelFacet::NotState) : 0u;
            passed |= _NotTagOk(facts) ? SidePanelFacetBit(SidePanelFacet::NotTag) : 0u;
            passed |= (!_notDraft || !facts.draft) ? SidePanelFacetBit(SidePanelFacet::NotDraft) : 0u;
            passed |= (!_notUnread || !facts.unread) ? SidePanelFacetBit(SidePanelFacet::NotUnread) : 0u;
            passed |= (!_notPinned || !facts.pinned) ? SidePanelFacetBit(SidePanelFacet::NotPinned) : 0u;
            passed |= (!_notFavorite || !facts.favorite) ? SidePanelFacetBit(SidePanelFacet::NotFavorite) : 0u;
            passed |= (_notActiveMinutes == 0 || !SidePanelActiveWithin(facts.lastActivityMs, _nowMs, _notActiveMinutes)) ? SidePanelFacetBit(SidePanelFacet::NotActive) : 0u;
            passed |= (_notBranches.empty() || std::find(_notBranches.begin(), _notBranches.end(), facts.branch) == _notBranches.end()) ? SidePanelFacetBit(SidePanelFacet::NotBranch) : 0u;
            passed |= (!_notFamily || !facts.inNotForkFamily) ? SidePanelFacetBit(SidePanelFacet::NotForkFamily) : 0u;
            // BY QUEUE: the one number the queue is in, and the statuses the session is in (several, or none — a session with no
            // status matches no status pick, ✓ or ⊘).
            const uint32_t queuedBit = SidePanelQueuedBit(facts.queue.waiting);
            passed |= (_queued == 0 || (_queued & queuedBit) != 0) ? SidePanelFacetBit(SidePanelFacet::Queued) : 0u;
            passed |= (_queueStates == 0 || (_queueStates & facts.queue.states) != 0) ? SidePanelFacetBit(SidePanelFacet::QueueState) : 0u;
            passed |= (_notQueued & queuedBit) == 0 ? SidePanelFacetBit(SidePanelFacet::NotQueued) : 0u;
            passed |= (_notQueueStates & facts.queue.states) == 0 ? SidePanelFacetBit(SidePanelFacet::NotQueueState) : 0u;
            return passed;
        }

        // Is the session listed? (Every facet passes.)
        //   facts, textOk - as for Passed.
        //   returns       - true when listed.
        //   throws        - std::bad_alloc (a tag fold).
        [[nodiscard]] bool Matches(const SidePanelFilterFacts& facts, bool textOk) const
        {
            return Passed(facts, textOk) == kSidePanelAllFacets;
        }

        // Does the session carry the (already folded) tag? The funnel panel counts each tag with it.
        //   facts       - the session's facts (its tags).
        //   foldedTag   - FoldTagName of the tag.
        //   returns     - true when one of the session's tags folds to it.
        //   throws      - std::bad_alloc.
        [[nodiscard]] static bool HasTag(const SidePanelFilterFacts& facts, const std::wstring& foldedTag)
        {
            if (!facts.tags)
            {
                return false;
            }
            return std::any_of(facts.tags->begin(), facts.tags->end(), [&](const std::wstring& t) { return FoldTagName(t) == foldedTag; });
        }

    private:
        // One picked folder, compiled.
        struct Folder
        {
            std::wstring key; // NormDirKey of the picked folder
            bool includeSubfolders{ true }; // the pick's own choice
        };

        // Compile a record that holds ONLY what applies (SidePanelFiltersInEffect's result: no pause, no switched-off
        // chip) — every pick in it constrains. Private, so no caller can compile a raw record past the reduction.
        //   (tag)   - AppliedRecord: selects this constructor.
        //   filters - the applied picks (a folder that is not absolute and an empty tag are skipped).
        //   nowMs   - the clock the Active facet judges against (Unix ms).
        //   throws  - std::bad_alloc.
        SidePanelFilterMatcher(AppliedRecord, const SidePanelFilters& filters, int64_t nowMs) :
            _states{ filters.states & kSidePanelAllStateBits },
            _untagged{ filters.untagged },
            _draft{ filters.draft },
            _unread{ filters.unread },
            _pinned{ filters.pinned },
            _favorite{ filters.favorite },
            _activeMinutes{ filters.activeWithinMinutes > kSidePanelActiveMaxMinutes ? 0u : filters.activeWithinMinutes },
            _nowMs{ nowMs },
            _branches{ filters.branches },
            _family{ !filters.forkFamiliesOf.empty() },
            _notStates{ filters.notStates & kSidePanelAllStateBits },
            _notUntagged{ filters.notUntagged },
            _notDraft{ filters.notDraft },
            _notUnread{ filters.notUnread },
            _notPinned{ filters.notPinned },
            _notFavorite{ filters.notFavorite },
            _notActiveMinutes{ filters.notActiveWithinMinutes > kSidePanelActiveMaxMinutes ? 0u : filters.notActiveWithinMinutes },
            _notBranches{ filters.notBranches },
            _notFamily{ !filters.notForkFamiliesOf.empty() },
            _queued{ filters.queued & kSidePanelAllQueuedBits },
            _queueStates{ filters.queueStates & kSidePanelAllQueueStateBits },
            _notQueued{ filters.notQueued & kSidePanelAllQueuedBits },
            _notQueueStates{ filters.notQueueStates & kSidePanelAllQueueStateBits }
        {
            // A folder list compiled: each folder's key and its choice (a folder that is not absolute is skipped).
            const auto compileFolders = [](const std::vector<SidePanelFolderFilter>& from, std::vector<Folder>& to) {
                for (const auto& folder : from)
                {
                    const std::wstring path = TrimFolderPath(folder.path);
                    if (!path.empty() && IsAbsoluteFolderPath(path))
                    {
                        to.push_back(Folder{ NormDirKey(path), folder.includeSubfolders });
                    }
                }
            };
            // A tag list compiled: each name folded (a name that normalizes to nothing is skipped).
            const auto compileTags = [](const std::vector<std::wstring>& from, std::vector<std::wstring>& to) {
                for (const auto& tag : from)
                {
                    const std::wstring name = NormalizeTagName(tag);
                    if (!name.empty())
                    {
                        to.push_back(FoldTagName(name));
                    }
                }
            };
            compileFolders(filters.folders, _folders);
            compileTags(filters.tags, _tags);
            compileFolders(filters.notFolders, _notFolders);
            compileTags(filters.notTags, _notTags);
        }

        // By Folder: no pick passes; else ANY pick covers the session's working or inferred folder (OR).
        bool _FolderOk(const SidePanelFilterFacts& facts) const noexcept
        {
            if (_folders.empty())
            {
                return true;
            }
            return std::any_of(_folders.begin(), _folders.end(), [&](const Folder& f) {
                return FolderKeyCovers(f.key, facts.launchKey, f.includeSubfolders) || FolderKeyCovers(f.key, facts.inferredKey, f.includeSubfolders);
            });
        }

        // By Tag: no pick passes; else a picked tag on the session, or no tag at all while Untagged is picked (OR).
        bool _TagOk(const SidePanelFilterFacts& facts) const
        {
            if (_tags.empty() && !_untagged)
            {
                return true;
            }
            const bool hasNone = !facts.tags || facts.tags->empty();
            if (_untagged && hasNone)
            {
                return true;
            }
            return std::any_of(_tags.begin(), _tags.end(), [&](const std::wstring& folded) { return HasTag(facts, folded); });
        }

        // ⊘ By Folder: no ⊘ folder covers the session's working or inferred folder (with no ⊘ folder, everything passes).
        bool _NotFolderOk(const SidePanelFilterFacts& facts) const noexcept
        {
            return std::none_of(_notFolders.begin(), _notFolders.end(), [&](const Folder& f) {
                return FolderKeyCovers(f.key, facts.launchKey, f.includeSubfolders) || FolderKeyCovers(f.key, facts.inferredKey, f.includeSubfolders);
            });
        }

        // ⊘ By Tag: the session carries none of the ⊘ tags, and — while ⊘ Untagged is picked — carries at least one tag.
        bool _NotTagOk(const SidePanelFilterFacts& facts) const
        {
            if (_notTags.empty() && !_notUntagged)
            {
                return true;
            }
            const bool hasNone = !facts.tags || facts.tags->empty();
            if (_notUntagged && hasNone)
            {
                return false;
            }
            return std::none_of(_notTags.begin(), _notTags.end(), [&](const std::wstring& folded) { return HasTag(facts, folded); });
        }

        std::vector<Folder> _folders; // By Folder's picks, compiled
        std::vector<std::wstring> _tags; // By Tag's picks, folded
        uint32_t _states{ 0 }; // By State's bits
        bool _untagged{ false }; // By Tag's Untagged
        bool _draft{ false }; // the four flags
        bool _unread{ false };
        bool _pinned{ false };
        bool _favorite{ false };
        uint32_t _activeMinutes{ 0 }; // Active within (0 = any time)
        int64_t _nowMs{ 0 }; // the update's clock
        std::vector<std::wstring> _branches; // By Branch's picks, OR between them (empty = no constraint)
        bool _family{ false }; // at least one fork family is picked: only their members pass (the facts say who is one)
        // The ⊘ twins (SIDE_PANEL.md §2l "NOT: leave out"): each hides what it matches.
        std::vector<Folder> _notFolders; // ⊘ By Folder, compiled
        std::vector<std::wstring> _notTags; // ⊘ By Tag, folded
        uint32_t _notStates{ 0 }; // ⊘ By State's bits
        bool _notUntagged{ false }; // ⊘ Untagged
        bool _notDraft{ false }; // the four flags' ⊘
        bool _notUnread{ false };
        bool _notPinned{ false };
        bool _notFavorite{ false };
        uint32_t _notActiveMinutes{ 0 }; // ⊘ Active within (0 = none)
        std::vector<std::wstring> _notBranches; // ⊘ By Branch
        bool _notFamily{ false }; // at least one ⊘ fork family: its members are hidden (the facts say who is one)
        uint32_t _queued{ 0 }; // By Queue's numbers
        uint32_t _queueStates{ 0 }; // By Queue's statuses
        uint32_t _notQueued{ 0 }; // ⊘ the numbers
        uint32_t _notQueueStates{ 0 }; // ⊘ the statuses
    };

    // ===== The chips row ================================================================================================

    // What one chip of the row stands for — and so what its ✕ drops (SidePanelFiltersWithoutChip).
    enum class SidePanelChipKind : uint8_t
    {
        Folder, // one picked folder (its index in SidePanelFilters::folders)
        State, // the whole By State facet
        Tag, // the whole By Tag facet (tags and Untagged)
        Draft, // the Unsent draft flag
        Unread, // the Unread flag
        Pinned, // the Pinned to top flag
        Favorite, // the Favorite flag
        Active, // the Active within window
        Text, // the typed text (its ✕ empties the filter box — the caller's)
        Branch, // the picked git branch (after the folders in the row; at the enum's end so no value moved)
        ForkFamily, // the picked fork family (after the branch in the row)
        // The ⊘ chips (SIDE_PANEL.md §2l "NOT: leave out"): each in the row RIGHT AFTER its ✓ twin's place, read "not" + the
        // words its twin would show (SidePanelChipWords). At the enum's end, so no value moved.
        NotFolder, // one ⊘ folder (its index in SidePanelFilters::notFolders)
        NotState, // the whole ⊘ By State facet
        NotTag, // the whole ⊘ By Tag facet (⊘ tags and ⊘ Untagged)
        NotDraft, // the ⊘ Unsent draft flag
        NotUnread, // the ⊘ Unread flag
        NotPinned, // the ⊘ Pinned to top flag
        NotFavorite, // the ⊘ Favorite flag
        NotActive, // the ⊘ Active within window (the user's "not active in 1 h")
        NotBranch, // the ⊘ git branches
        NotForkFamily, // the ⊘ fork families
        // By Queue (after the states in the row; at the enum's end so no value moved).
        Queued, // the numbers ("queued", "1 or 2 queued")
        QueueState, // the statuses ("on hold or failed prompt")
        NotQueued, // the ⊘ numbers
        NotQueueState, // the ⊘ statuses
    };

    // One chip of the row: its kind, the folder it stands for, its words, its tooltip and whether it applies. The glyph and
    // the color are the UI's (a folder icon, the first picked state's dot, the first picked tag's ribbon…).
    struct SidePanelFilterChip
    {
        SidePanelChipKind kind{ SidePanelChipKind::Text };
        size_t folderIndex{ 0 }; // Folder chips: the index in SidePanelFilters::folders; NotFolder chips: in notFolders (0 for every other kind)
        // The chip's words ("Agentmaster", "Running or Waiting for you", "“login”"). A ⊘ chip's words are its ✓ TWIN'S ("wip",
        // "active in 1 h"): the "not" in front is drawn apart, in the NOT color (the user's pick "“not” + red edge") — read
        // the whole words through SidePanelChipWords.
        std::wstring text;
        std::wstring tip; // the full words, for the chip's tooltip ("Folder K:\x and every folder under it")
        // true: the chip is drawn DIMMED (the user's pick "Dimmed chips") — its filter is picked but does not apply, because
        // the chip was switched off by a click or the whole row is paused. The two read alike on purpose: what is dim is off.
        bool off{ false };
    };

    // The facet a chip stands for (a Folder chip: By Folder, of which it is one folder). The two enums list the same things in the
    // same order; this spells the pairing out, so a reorder of either cannot silently cross them.
    //   kind    - the chip's kind.
    //   returns - its facet.
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelFacet SidePanelChipFacet(SidePanelChipKind kind) noexcept
    {
        switch (kind)
        {
        case SidePanelChipKind::Folder:
            return SidePanelFacet::Folder;
        case SidePanelChipKind::State:
            return SidePanelFacet::State;
        case SidePanelChipKind::Tag:
            return SidePanelFacet::Tag;
        case SidePanelChipKind::Draft:
            return SidePanelFacet::Draft;
        case SidePanelChipKind::Unread:
            return SidePanelFacet::Unread;
        case SidePanelChipKind::Pinned:
            return SidePanelFacet::Pinned;
        case SidePanelChipKind::Favorite:
            return SidePanelFacet::Favorite;
        case SidePanelChipKind::Active:
            return SidePanelFacet::Active;
        case SidePanelChipKind::Branch:
            return SidePanelFacet::Branch;
        case SidePanelChipKind::ForkFamily:
            return SidePanelFacet::ForkFamily;
        case SidePanelChipKind::NotFolder:
            return SidePanelFacet::NotFolder;
        case SidePanelChipKind::NotState:
            return SidePanelFacet::NotState;
        case SidePanelChipKind::NotTag:
            return SidePanelFacet::NotTag;
        case SidePanelChipKind::NotDraft:
            return SidePanelFacet::NotDraft;
        case SidePanelChipKind::NotUnread:
            return SidePanelFacet::NotUnread;
        case SidePanelChipKind::NotPinned:
            return SidePanelFacet::NotPinned;
        case SidePanelChipKind::NotFavorite:
            return SidePanelFacet::NotFavorite;
        case SidePanelChipKind::NotActive:
            return SidePanelFacet::NotActive;
        case SidePanelChipKind::NotBranch:
            return SidePanelFacet::NotBranch;
        case SidePanelChipKind::NotForkFamily:
            return SidePanelFacet::NotForkFamily;
        case SidePanelChipKind::Queued:
            return SidePanelFacet::Queued;
        case SidePanelChipKind::QueueState:
            return SidePanelFacet::QueueState;
        case SidePanelChipKind::NotQueued:
            return SidePanelFacet::NotQueued;
        case SidePanelChipKind::NotQueueState:
            return SidePanelFacet::NotQueueState;
        case SidePanelChipKind::Text:
        default:
            return SidePanelFacet::Text;
        }
    }

    // Is a chip a ⊘ (NOT) chip — drawn with "not" in front and the NOT edge (the user's pick "“not” + red edge")?
    //   kind    - the chip's kind.
    //   returns - true for the chip of a NOT facet (SidePanelIsNotFacet).
    //   throws  - nothing.
    [[nodiscard]] constexpr bool SidePanelChipIsNot(SidePanelChipKind kind) noexcept
    {
        return SidePanelIsNotFacet(SidePanelChipFacet(kind));
    }

    // A chip's WHOLE words: "not " + its words for a ⊘ chip ("not wip", "not active in 1 h" — the user's pick of the Active
    // NOT's words), its words for any other. What an accessible name, a tooltip and a nav-free label read; the chip itself
    // draws the "not" apart, in the NOT color.
    //   chip    - the chip.
    //   returns - the words.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelChipWords(const SidePanelFilterChip& chip)
    {
        return SidePanelChipIsNot(chip.kind) ? L"not " + chip.text : chip.text;
    }

    // The last component of a folder path, for a folder chip (a drive root names itself: "K:\").
    //   path    - a display spelling (TrimFolderPath's form).
    //   returns - the leaf; the whole path when it has no separator past a drive root.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFolderLeaf(const std::wstring& path)
    {
        std::wstring trimmed = path;
        while (trimmed.size() > 3 && (trimmed.back() == L'\\' || trimmed.back() == L'/'))
        {
            trimmed.pop_back();
        }
        const auto sep = trimmed.find_last_of(L"\\/");
        if (sep == std::wstring::npos || sep + 1 >= trimmed.size())
        {
            return trimmed; // "K:\" or a bare name
        }
        return trimmed.substr(sep + 1);
    }

    // The words a folder chip shows for one folder (By Folder's, or ⊘ By Folder's without its "not"): its leaf, then
    // " (exactly)" when its subfolders are not included. What a folder chip's click and ✕ compare the record with, so they
    // drop nothing when the record moved since the row was drawn.
    //   folder  - the folder pick.
    //   returns - the words.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFolderChipText(const SidePanelFolderFilter& folder)
    {
        return SidePanelFolderLeaf(folder.path) + (folder.includeSubfolders ? L"" : L" (exactly)");
    }

    // The words and the "whose" phrase of a ⊘ fork family chip: the families named like the ✓ chip names its own (a title; for
    // one unknown family the bare "fork family"; among several, an unknown one by its id's first 8 characters).
    //   anchors - SidePanelFilters::notForkFamiliesOf.
    //   names   - names[i] is the title of the session anchors[i] is ("" or no entry = unknown).
    //   returns - { the chip's words (without "not"), its tooltip }.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::pair<std::wstring, std::wstring> SidePanelNotForkFamilyChipWords(const std::vector<std::wstring>& anchors, const std::vector<std::wstring>& names)
    {
        const auto nameOf = [&](size_t i) { return i < names.size() ? names[i] : std::wstring{}; };
        if (anchors.size() == 1)
        {
            const std::wstring name = nameOf(0);
            return { name.empty() ? std::wstring{ L"fork family" } : L"fork family: " + name,
                     name.empty() ? std::wstring{ L"Leaves out one session, the session it was forked from, and their forks." } :
                                    L"Leaves out the session \x201C" + name + L"\x201D, the session it was forked from, and their forks." };
        }
        std::wstring words;
        std::wstring sessions;
        for (size_t i = 0; i < anchors.size(); ++i)
        {
            const std::wstring name = nameOf(i);
            const std::wstring shown = name.empty() ? anchors[i].substr(0, 8) : name;
            const bool last = i + 1 == anchors.size();
            words += (i == 0 ? L"" : L" or ") + shown;
            sessions += (i == 0 ? L"" : (last ? L" and " : L", ")) + (name.empty() ? shown : L"\x201C" + name + L"\x201D");
        }
        return { L"fork family: " + words, L"Leaves out the sessions " + sessions + L", the sessions they were forked from, and their forks." };
    }

    // The chips the row shows, in the row's order: one per folder, one for the branches, one for the fork families, one for
    // the states, two for By Queue (its numbers, its statuses), one for the tags, one per flag, one for the window, one for the
    // typed text — each ✓ chip followed by its
    // ⊘ twin's (one per ⊘ folder; SIDE_PANEL.md §2l "NOT: leave out"), so a pick and its NOT sit side by side. A pick that
    // is OFF keeps its chip (SidePanelFilterChip::off): the row shows what is picked, dimmed where it does not apply — so a
    // paused row is still the row, and never hides. A facet that holds several picks is ONE chip naming them all ("Running
    // or Waiting for you", "main or dev"), whose ✕ drops them all — a card's Filter line takes out one of them
    // (SidePanelApplyCardPick).
    //   filters        - the window's record.
    //   typedText      - the filter box's text, trimmed by the caller ("" = no text chip).
    //   textOff        - the text chip was switched off by a click (the caller's flag; the record's pause dims it as well).
    //   familyNames    - the fork family chip's names: familyNames[i] is the title of the session forkFamiliesOf[i] is
    //                    (SidePanelFilters::forkFamiliesOf), looked up by the caller at draw time so a rename shows; "" (or
    //                    no entry) = unknown. One family with no known name reads "fork family"; among several, an unknown
    //                    one is named by its id's first 8 characters, so the chip still tells the families apart.
    //   notFamilyNames - the same for the ⊘ fork family chip (notFamilyNames[i] names notForkFamiliesOf[i]).
    //   returns        - the chips (empty = the row hides).
    //   throws         - std::bad_alloc.
    [[nodiscard]] inline std::vector<SidePanelFilterChip> SidePanelFilterChips(const SidePanelFilters& filters,
                                                                              std::wstring_view typedText,
                                                                              bool textOff = false,
                                                                              const std::vector<std::wstring>& familyNames = {},
                                                                              const std::vector<std::wstring>& notFamilyNames = {})
    {
        std::vector<SidePanelFilterChip> chips;
        for (size_t i = 0; i < filters.folders.size(); ++i)
        {
            const auto& folder = filters.folders[i];
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::Folder;
            chip.folderIndex = i;
            chip.text = SidePanelFolderLeaf(folder.path) + (folder.includeSubfolders ? L"" : L" (exactly)");
            chip.tip = folder.includeSubfolders ? (L"Folder " + folder.path + L" and every folder under it.") :
                                                  (L"Exactly the folder " + folder.path + L" (its subfolders are not included).");
            chips.push_back(std::move(chip));
        }
        // ⊘ By Folder: one chip per ⊘ folder, right after the folders (its words are the ✓ chip's; "not" is drawn apart).
        for (size_t i = 0; i < filters.notFolders.size(); ++i)
        {
            const auto& folder = filters.notFolders[i];
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotFolder;
            chip.folderIndex = i;
            chip.text = SidePanelFolderChipText(folder);
            chip.tip = folder.includeSubfolders ? (L"Leaves out the sessions that work in " + folder.path + L" or in any folder under it.") :
                                                  (L"Leaves out the sessions that work in exactly the folder " + folder.path + L" (its subfolders stay).");
            chips.push_back(std::move(chip));
        }
        // The two facets a card's Filter menu sets (SIDE_PANEL.md §2l "The card's Filter menu"): right after the folders,
        // the other "where the session works" picks.
        if (!filters.branches.empty())
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::Branch;
            for (const auto& branch : filters.branches)
            {
                chip.text += (chip.text.empty() ? L"" : L" or ") + branch;
            }
            chip.tip = (filters.branches.size() == 1 ? L"Sessions on the git branch " : L"Sessions on any of the git branches ") + chip.text + L" (in any repository).";
            chips.push_back(std::move(chip));
        }
        if (!filters.notBranches.empty())
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotBranch;
            for (const auto& branch : filters.notBranches)
            {
                chip.text += (chip.text.empty() ? L"" : L" or ") + branch;
            }
            chip.tip = (filters.notBranches.size() == 1 ? L"Leaves out the sessions on the git branch " : L"Leaves out the sessions on any of the git branches ") + chip.text +
                       L" (in any repository).";
            chips.push_back(std::move(chip));
        }
        if (!filters.forkFamiliesOf.empty())
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::ForkFamily;
            const auto nameOf = [&](size_t i) { return i < familyNames.size() ? familyNames[i] : std::wstring{}; };
            if (filters.forkFamiliesOf.size() == 1)
            {
                // One family: its session's title, else the bare "fork family" (as before several families existed).
                const std::wstring name = nameOf(0);
                chip.text = name.empty() ? std::wstring{ L"fork family" } : L"fork family: " + name;
                chip.tip = name.empty() ? std::wstring{ L"One session, the session it was forked from, and their forks." } :
                                          L"The session \x201C" + name + L"\x201D, the session it was forked from, and their forks.";
            }
            else
            {
                // Several: every family named — a title, or (unknown to the registry) the id's first 8 characters, which
                // still tells two unnamed families apart where a common "fork family" would not.
                std::wstring words;
                std::wstring sessions;
                for (size_t i = 0; i < filters.forkFamiliesOf.size(); ++i)
                {
                    const std::wstring name = nameOf(i);
                    const std::wstring shown = name.empty() ? filters.forkFamiliesOf[i].substr(0, 8) : name;
                    const bool last = i + 1 == filters.forkFamiliesOf.size();
                    words += (i == 0 ? L"" : L" or ") + shown;
                    sessions += (i == 0 ? L"" : (last ? L" and " : L", ")) + (name.empty() ? shown : L"\x201C" + name + L"\x201D");
                }
                chip.text = L"fork family: " + words;
                chip.tip = L"The sessions " + sessions + L", the sessions they were forked from, and their forks.";
            }
            chips.push_back(std::move(chip));
        }
        if (!filters.notForkFamiliesOf.empty())
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotForkFamily;
            auto [words, tip] = SidePanelNotForkFamilyChipWords(filters.notForkFamiliesOf, notFamilyNames);
            chip.text = std::move(words);
            chip.tip = std::move(tip);
            chips.push_back(std::move(chip));
        }
        // The states, Closed among them (SIDE_PANEL.md §2l "Closed tabs"): one chip, one ⊘ chip. Their tooltips name the closed
        // tabs apart ("are Closed now" would say nothing of what a closed tab is, or of the header's Closed that lists them).
        const std::wstring closedMeans = L"the sessions open in no tab, which Closed in the header lists below the cards";
        if ((filters.states & kSidePanelAllStateBits) != 0)
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::State;
            chip.text = SidePanelStateWords(filters.states);
            const std::wstring sessionStates = SidePanelStateWords(filters.states & kSidePanelSessionStateBits);
            const bool closed = (filters.states & kSidePanelClosedStateBit) != 0;
            chip.tip = !closed               ? L"Sessions that are " + sessionStates + L" now." :
                       sessionStates.empty() ? L"Closed tabs: " + closedMeans + L"." :
                                               L"Sessions that are " + sessionStates + L" now, and closed tabs: " + closedMeans + L".";
            chips.push_back(std::move(chip));
        }
        if ((filters.notStates & kSidePanelAllStateBits) != 0)
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotState;
            chip.text = SidePanelStateWords(filters.notStates);
            const std::wstring sessionStates = SidePanelStateWords(filters.notStates & kSidePanelSessionStateBits);
            const bool closed = (filters.notStates & kSidePanelClosedStateBit) != 0;
            chip.tip = !closed               ? L"Leaves out the sessions that are " + sessionStates + L" now." :
                       sessionStates.empty() ? L"Leaves out the closed tabs: " + closedMeans + L"." :
                                               L"Leaves out the sessions that are " + sessionStates + L" now, and the closed tabs: " + closedMeans + L".";
            chips.push_back(std::move(chip));
        }
        // By Queue: its numbers, then its statuses, each followed by its ⊘ — where the panel has its section, after the states.
        const auto queueChip = [&](SidePanelChipKind kind, std::wstring words, std::wstring tip) {
            if (!words.empty()) // "" = nothing picked in it (the words name at least one value of every pick)
            {
                SidePanelFilterChip chip;
                chip.kind = kind;
                chip.text = std::move(words);
                chip.tip = std::move(tip);
                chips.push_back(std::move(chip));
            }
        };
        queueChip(SidePanelChipKind::Queued, SidePanelQueuedWords(filters.queued),
                  L"Sessions with " + SidePanelQueuedMeaning(filters.queued) + L" waiting in their Prompt Queue.");
        queueChip(SidePanelChipKind::NotQueued, SidePanelQueuedWords(filters.notQueued),
                  L"Leaves out the sessions with " + SidePanelQueuedMeaning(filters.notQueued) + L" waiting in their Prompt Queue.");
        queueChip(SidePanelChipKind::QueueState, SidePanelQueueStateWords(filters.queueStates),
                  L"Sessions " + SidePanelQueueStateMeaning(filters.queueStates) + L".");
        queueChip(SidePanelChipKind::NotQueueState, SidePanelQueueStateWords(filters.notQueueStates),
                  L"Leaves out the sessions " + SidePanelQueueStateMeaning(filters.notQueueStates) + L".");
        if (!filters.tags.empty() || filters.untagged)
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::Tag;
            for (const auto& tag : filters.tags)
            {
                chip.text += (chip.text.empty() ? L"" : L" or ") + tag;
            }
            if (filters.untagged)
            {
                chip.text += chip.text.empty() ? L"untagged" : L" or untagged";
            }
            chip.tip = L"Sessions tagged " + chip.text + L".";
            chips.push_back(std::move(chip));
        }
        if (!filters.notTags.empty() || filters.notUntagged)
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotTag;
            for (const auto& tag : filters.notTags)
            {
                chip.text += (chip.text.empty() ? L"" : L" or ") + tag;
            }
            if (filters.notUntagged)
            {
                chip.text += chip.text.empty() ? L"untagged" : L" or untagged";
            }
            // In words a reader can follow: the tags, then the untagged sessions.
            const std::wstring tagged = [&] {
                std::wstring list;
                for (const auto& tag : filters.notTags)
                {
                    list += (list.empty() ? L"" : L" or ") + tag;
                }
                return list;
            }();
            chip.tip = tagged.empty()          ? std::wstring{ L"Leaves out the sessions that carry no tag." } :
                       filters.notUntagged     ? L"Leaves out the sessions tagged " + tagged + L", and the ones that carry no tag." :
                                                 L"Leaves out the sessions tagged " + tagged + L".";
            chips.push_back(std::move(chip));
        }
        const auto flag = [&](bool on, SidePanelChipKind kind, const wchar_t* text, const wchar_t* tip) {
            if (on)
            {
                chips.push_back(SidePanelFilterChip{ kind, 0, text, tip });
            }
        };
        // Each flag, then its ⊘ (the two never both: a flag is ✓ or ⊘). A ⊘ flag's words are its ✓ twin's, lower-cased as
        // they read after "not" ("not unread", "not pinned to top").
        flag(filters.draft, SidePanelChipKind::Draft, L"Unsent draft", L"Sessions whose input box holds a draft you have not sent (the 3 dots).");
        flag(filters.notDraft, SidePanelChipKind::NotDraft, L"unsent draft", L"Leaves out the sessions whose input box holds a draft you have not sent (the 3 dots).");
        flag(filters.unread, SidePanelChipKind::Unread, L"Unread", L"Sessions with news you have not looked at (the red ring on their tab).");
        flag(filters.notUnread, SidePanelChipKind::NotUnread, L"unread", L"Leaves out the sessions with news you have not looked at (the red ring on their tab).");
        flag(filters.pinned, SidePanelChipKind::Pinned, L"Pinned to top", L"Cards you pinned to the top of this list.");
        flag(filters.notPinned, SidePanelChipKind::NotPinned, L"pinned to top", L"Leaves out the cards you pinned to the top of this list.");
        flag(filters.favorite, SidePanelChipKind::Favorite, L"Favorite", L"Sessions you marked with the \x2605.");
        flag(filters.notFavorite, SidePanelChipKind::NotFavorite, L"favorite", L"Leaves out the sessions you marked with the \x2605.");
        if (filters.activeWithinMinutes != 0)
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::Active;
            chip.text = SidePanelActiveChipText(filters.activeWithinMinutes);
            chip.tip = L"Sessions whose last activity is at most that old.";
            chips.push_back(std::move(chip));
        }
        if (filters.notActiveWithinMinutes != 0)
        {
            // The user's pick of the Active NOT's words: "not active in 1 h" — the ✓ chip's words with "not" in front.
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::NotActive;
            chip.text = SidePanelActiveChipText(filters.notActiveWithinMinutes);
            chip.tip = filters.activeWithinMinutes != 0 ?
                           std::wstring{ L"Leaves out the sessions active more recently than that: with the Active within window, the sessions active in that window but quiet since." } :
                           std::wstring{ L"Leaves out the sessions active more recently than that: the list keeps the ones quiet longer." };
            chips.push_back(std::move(chip));
        }
        if (!typedText.empty())
        {
            SidePanelFilterChip chip;
            chip.kind = SidePanelChipKind::Text;
            chip.text = L"\x201C" + std::wstring{ typedText } + L"\x201D";
            chip.tip = L"The text typed in the filter box. \x2715 empties the box.";
            chips.push_back(std::move(chip));
        }
        // Which chips are off (dimmed): all of them while the row is paused; else each by its own switch.
        for (auto& chip : chips)
        {
            if (filters.paused)
            {
                chip.off = true;
            }
            else if (chip.kind == SidePanelChipKind::Folder)
            {
                chip.off = chip.folderIndex < filters.folders.size() && filters.folders[chip.folderIndex].off;
            }
            else if (chip.kind == SidePanelChipKind::NotFolder)
            {
                chip.off = chip.folderIndex < filters.notFolders.size() && filters.notFolders[chip.folderIndex].off;
            }
            else if (chip.kind == SidePanelChipKind::Text)
            {
                chip.off = textOff;
            }
            else
            {
                chip.off = (filters.offFacets & SidePanelFacetBit(SidePanelChipFacet(chip.kind))) != 0;
            }
        }
        return chips;
    }

    // The record without what one chip stands for: its ✕. A Text chip leaves the record as it is (the caller empties the box).
    //   filters - the record.
    //   chip    - the chip clicked (a Folder chip whose index is out of range — the record changed since the row was drawn —
    //             drops nothing).
    //   returns - the edited copy.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersWithoutChip(SidePanelFilters filters, const SidePanelFilterChip& chip)
    {
        switch (chip.kind)
        {
        case SidePanelChipKind::Folder:
            if (chip.folderIndex < filters.folders.size())
            {
                filters.folders.erase(filters.folders.begin() + static_cast<std::ptrdiff_t>(chip.folderIndex));
            }
            break;
        case SidePanelChipKind::State:
            filters.states = 0;
            break;
        case SidePanelChipKind::Tag:
            filters.tags.clear();
            filters.untagged = false;
            break;
        case SidePanelChipKind::Draft:
            filters.draft = false;
            break;
        case SidePanelChipKind::Unread:
            filters.unread = false;
            break;
        case SidePanelChipKind::Pinned:
            filters.pinned = false;
            break;
        case SidePanelChipKind::Favorite:
            filters.favorite = false;
            break;
        case SidePanelChipKind::Active:
            filters.activeWithinMinutes = 0;
            break;
        case SidePanelChipKind::Branch:
            filters.branches.clear(); // the chip names every picked branch: its ✕ drops them all, like the State chip's
            break;
        case SidePanelChipKind::ForkFamily:
            filters.forkFamiliesOf.clear(); // every picked family, likewise
            break;
        // The ⊘ chips drop their own picks alone; the ✓ twin's stay.
        case SidePanelChipKind::NotFolder:
            if (chip.folderIndex < filters.notFolders.size())
            {
                filters.notFolders.erase(filters.notFolders.begin() + static_cast<std::ptrdiff_t>(chip.folderIndex));
            }
            break;
        case SidePanelChipKind::NotState:
            filters.notStates = 0;
            break;
        case SidePanelChipKind::NotTag:
            filters.notTags.clear();
            filters.notUntagged = false;
            break;
        case SidePanelChipKind::NotDraft:
            filters.notDraft = false;
            break;
        case SidePanelChipKind::NotUnread:
            filters.notUnread = false;
            break;
        case SidePanelChipKind::NotPinned:
            filters.notPinned = false;
            break;
        case SidePanelChipKind::NotFavorite:
            filters.notFavorite = false;
            break;
        case SidePanelChipKind::NotActive:
            filters.notActiveWithinMinutes = 0;
            break;
        case SidePanelChipKind::NotBranch:
            filters.notBranches.clear();
            break;
        case SidePanelChipKind::NotForkFamily:
            filters.notForkFamiliesOf.clear();
            break;
        case SidePanelChipKind::Queued:
            filters.queued = 0;
            break;
        case SidePanelChipKind::QueueState:
            filters.queueStates = 0;
            break;
        case SidePanelChipKind::NotQueued:
            filters.notQueued = 0;
            break;
        case SidePanelChipKind::NotQueueState:
            filters.notQueueStates = 0;
            break;
        case SidePanelChipKind::Text:
        default:
            break;
        }
        return filters;
    }

    // ===== Pause filter, Resume filter and a chip's click: the edits ====================================================
    // (SIDE_PANEL.md §2l "Pause filter, Resume filter and a chip's click"; the states are "Picked vs applied" above.)
    // Each takes the typed text's two facts beside the record, because the text is a chip of the row but no part of the
    // record: `textActive` (the box holds a query) and `textOff` (its chip was switched off — the caller's flag, in / out).

    // "Pause filter": switch the whole row off. Every pick and every chip's own switch stay as they are, so
    // SidePanelResumeAll brings back exactly what applied before.
    //   filters - the record to edit.
    //   returns - true when the record changed (false when it was paused already).
    //   throws  - nothing.
    inline bool SidePanelPauseAll(SidePanelFilters& filters) noexcept
    {
        if (filters.paused)
        {
            return false;
        }
        filters.paused = true;
        return true;
    }

    // "Resume filter": lift the pause, so the chips that were on before it apply again. When NOTHING would apply then —
    // every chip was switched off one by one, with or without a pause on top — every chip is switched on instead: a click
    // on Resume filter always leaves something applied, never a row that still reads "Resume filter".
    //   filters    - the record to edit.
    //   textActive - the filter box holds a query.
    //   textOff    - the text chip's switch; cleared when every chip is switched on.
    //   returns    - true when anything changed (the record or the text chip's switch).
    //   throws     - nothing.
    inline bool SidePanelResumeAll(SidePanelFilters& filters, bool textActive, bool& textOff) noexcept
    {
        bool changed = filters.paused;
        filters.paused = false;
        if (!SidePanelAnyChipOn(filters, textActive, textOff))
        {
            for (auto& folder : filters.folders)
            {
                changed = changed || folder.off;
                folder.off = false;
            }
            for (auto& folder : filters.notFolders)
            {
                changed = changed || folder.off;
                folder.off = false;
            }
            changed = changed || filters.offFacets != 0 || (textActive && textOff);
            filters.offFacets = 0;
            textOff = false;
        }
        return changed;
    }

    // A click on a CHIP (the user's "clicking each filter item with x toggle it"): switch that one filter off, or on again.
    // While the row is PAUSED every chip is dim, and the click means "this one": the pause is lifted and the clicked chip
    // ALONE applies — every other chip is switched off (still picked, still in the row, a click away).
    //   filters    - the record to edit.
    //   chip       - the chip clicked (its kind; a Folder chip's index). A chip the row no longer holds — a folder index
    //                past the record, a facet with no pick, the text chip with an empty box — changes nothing.
    //   textActive - the filter box holds a query.
    //   textOff    - the text chip's switch (in / out).
    //   returns    - true when anything changed.
    //   throws     - nothing.
    inline bool SidePanelToggleChip(SidePanelFilters& filters, const SidePanelFilterChip& chip, bool textActive, bool& textOff) noexcept
    {
        const SidePanelFacet facet = SidePanelChipFacet(chip.kind);
        const bool inRow = chip.kind == SidePanelChipKind::Text      ? textActive :
                           chip.kind == SidePanelChipKind::Folder    ? chip.folderIndex < filters.folders.size() :
                           chip.kind == SidePanelChipKind::NotFolder ? chip.folderIndex < filters.notFolders.size() :
                                                                       SidePanelFacetPicked(filters, facet);
        if (!inRow)
        {
            return false;
        }
        if (filters.paused)
        {
            // Everything is off: the clicked chip alone comes back. The other chips keep their picks, switched off.
            filters.paused = false;
            for (size_t i = 0; i < filters.folders.size(); ++i)
            {
                filters.folders[i].off = !(chip.kind == SidePanelChipKind::Folder && i == chip.folderIndex);
            }
            for (size_t i = 0; i < filters.notFolders.size(); ++i)
            {
                filters.notFolders[i].off = !(chip.kind == SidePanelChipKind::NotFolder && i == chip.folderIndex);
            }
            // Folder, NotFolder and Text have no bit in kSidePanelOffFacetBits, so clearing "the clicked facet's bit" is a
            // no-op for them.
            filters.offFacets = SidePanelActiveFacets(filters, false) & kSidePanelOffFacetBits & ~SidePanelFacetBit(facet);
            textOff = textActive && chip.kind != SidePanelChipKind::Text;
            return true;
        }
        switch (chip.kind)
        {
        case SidePanelChipKind::Folder:
            filters.folders[chip.folderIndex].off = !filters.folders[chip.folderIndex].off;
            break;
        case SidePanelChipKind::NotFolder:
            filters.notFolders[chip.folderIndex].off = !filters.notFolders[chip.folderIndex].off;
            break;
        case SidePanelChipKind::Text:
            textOff = !textOff;
            break;
        default:
            filters.offFacets ^= SidePanelFacetBit(facet);
            break;
        }
        return true;
    }

    // THE "A PICK RESUMES" RULE (the user's pick of 2026-11-12), applied to every change of the record: where `after` ADDS
    // a filter to `before` — a folder picked (or picked again with another choice), a state, a tag or Untagged, a flag
    // turned on, an Active window set or moved, a branch or a fork family added — that facet's chip is switched on and a
    // paused row is resumed, so a pick always shows its effect. Whatever only REMOVES (an unchecked row, a chip's ✕, a window set back to "Any time") leaves
    // the switches and the pause as they are. A change that touches only the switches themselves (Pause, Resume, a chip's
    // click) adds nothing, so it passes through unchanged. Judged on the picks, never on which button was used: every
    // caller that edits the record gets it by going through the one writer (TerminalPage::_SidePanelSetFilters).
    //   before  - the record as it is.
    //   after   - the record wanted.
    //   returns - `after`, with the switches the rule moved (not normalized: the caller normalizes).
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersAfterPick(const SidePanelFilters& before, SidePanelFilters after)
    {
        bool added = false;
        const auto switchOn = [&](SidePanelFacet facet) {
            after.offFacets &= ~SidePanelFacetBit(facet);
            added = true;
        };
        for (auto& folder : after.folders)
        {
            const std::wstring path = TrimFolderPath(folder.path);
            if (path.empty())
            {
                continue;
            }
            const std::wstring key = NormDirKey(path);
            const auto was = std::find_if(before.folders.begin(), before.folders.end(), [&](const SidePanelFolderFilter& held) {
                const std::wstring own = TrimFolderPath(held.path);
                return !own.empty() && NormDirKey(own) == key;
            });
            if (was == before.folders.end() || was->includeSubfolders != folder.includeSubfolders)
            {
                folder.off = false; // picked now, or picked again with another choice: its chip is on
                added = true;
            }
            else if (was->off && !folder.off)
            {
                added = true; // a dimmed folder switched back on (picked again as it was): the row applies with it
            }
        }
        if ((after.states & ~before.states & kSidePanelAllStateBits) != 0)
        {
            switchOn(SidePanelFacet::State);
        }
        const auto heldTag = [&](const std::wstring& tag) {
            const std::wstring folded = FoldTagName(tag);
            return std::any_of(before.tags.begin(), before.tags.end(), [&](const std::wstring& t) { return FoldTagName(t) == folded; });
        };
        if ((after.untagged && !before.untagged) || std::any_of(after.tags.begin(), after.tags.end(), [&](const std::wstring& t) { return !heldTag(t); }))
        {
            switchOn(SidePanelFacet::Tag);
        }
        if (after.draft && !before.draft)
        {
            switchOn(SidePanelFacet::Draft);
        }
        if (after.unread && !before.unread)
        {
            switchOn(SidePanelFacet::Unread);
        }
        if (after.pinned && !before.pinned)
        {
            switchOn(SidePanelFacet::Pinned);
        }
        if (after.favorite && !before.favorite)
        {
            switchOn(SidePanelFacet::Favorite);
        }
        if (after.activeWithinMinutes != 0 && after.activeWithinMinutes != before.activeWithinMinutes)
        {
            switchOn(SidePanelFacet::Active);
        }
        // A branch the record did not hold (compared exactly, as the matcher compares them), and a fork family's anchor it
        // did not hold (by its folded id, as every session id is compared).
        if (std::any_of(after.branches.begin(), after.branches.end(), [&](const std::wstring& b) {
                return std::find(before.branches.begin(), before.branches.end(), b) == before.branches.end();
            }))
        {
            switchOn(SidePanelFacet::Branch);
        }
        if (std::any_of(after.forkFamiliesOf.begin(), after.forkFamiliesOf.end(), [&](const std::wstring& anchor) {
                const std::wstring folded = SidePanelFoldId(anchor);
                return std::none_of(before.forkFamiliesOf.begin(), before.forkFamiliesOf.end(), [&](const std::wstring& held) { return SidePanelFoldId(held) == folded; });
            }))
        {
            switchOn(SidePanelFacet::ForkFamily);
        }
        // THE ⊘ TWINS (SIDE_PANEL.md §2l "NOT: leave out"): a ⊘ pick is a pick, so it resumes the row the same way — a ⊘
        // folder new (or with another choice, or switched back on), a ⊘ state, tag or Untagged, a ⊘ flag, a ⊘ window set or
        // moved, a ⊘ branch or fork family.
        for (auto& folder : after.notFolders)
        {
            const std::wstring path = TrimFolderPath(folder.path);
            if (path.empty())
            {
                continue;
            }
            const std::wstring key = NormDirKey(path);
            const auto was = std::find_if(before.notFolders.begin(), before.notFolders.end(), [&](const SidePanelFolderFilter& held) {
                const std::wstring own = TrimFolderPath(held.path);
                return !own.empty() && NormDirKey(own) == key;
            });
            if (was == before.notFolders.end() || was->includeSubfolders != folder.includeSubfolders)
            {
                folder.off = false; // left out now, or with another choice: its chip is on
                added = true;
            }
            else if (was->off && !folder.off)
            {
                added = true; // a dimmed ⊘ folder switched back on: the row applies with it
            }
        }
        if ((after.notStates & ~before.notStates & kSidePanelAllStateBits) != 0)
        {
            switchOn(SidePanelFacet::NotState);
        }
        const auto heldNotTag = [&](const std::wstring& tag) {
            const std::wstring folded = FoldTagName(tag);
            return std::any_of(before.notTags.begin(), before.notTags.end(), [&](const std::wstring& t) { return FoldTagName(t) == folded; });
        };
        if ((after.notUntagged && !before.notUntagged) || std::any_of(after.notTags.begin(), after.notTags.end(), [&](const std::wstring& t) { return !heldNotTag(t); }))
        {
            switchOn(SidePanelFacet::NotTag);
        }
        if (after.notDraft && !before.notDraft)
        {
            switchOn(SidePanelFacet::NotDraft);
        }
        if (after.notUnread && !before.notUnread)
        {
            switchOn(SidePanelFacet::NotUnread);
        }
        if (after.notPinned && !before.notPinned)
        {
            switchOn(SidePanelFacet::NotPinned);
        }
        if (after.notFavorite && !before.notFavorite)
        {
            switchOn(SidePanelFacet::NotFavorite);
        }
        if (after.notActiveWithinMinutes != 0 && after.notActiveWithinMinutes != before.notActiveWithinMinutes)
        {
            switchOn(SidePanelFacet::NotActive);
        }
        if (std::any_of(after.notBranches.begin(), after.notBranches.end(), [&](const std::wstring& b) {
                return std::find(before.notBranches.begin(), before.notBranches.end(), b) == before.notBranches.end();
            }))
        {
            switchOn(SidePanelFacet::NotBranch);
        }
        if (std::any_of(after.notForkFamiliesOf.begin(), after.notForkFamiliesOf.end(), [&](const std::wstring& anchor) {
                const std::wstring folded = SidePanelFoldId(anchor);
                return std::none_of(before.notForkFamiliesOf.begin(), before.notForkFamiliesOf.end(), [&](const std::wstring& held) { return SidePanelFoldId(held) == folded; });
            }))
        {
            switchOn(SidePanelFacet::NotForkFamily);
        }
        // By Queue: a number or a status that was not in its mask before, ✓ or ⊘.
        if ((after.queued & ~before.queued & kSidePanelAllQueuedBits) != 0)
        {
            switchOn(SidePanelFacet::Queued);
        }
        if ((after.queueStates & ~before.queueStates & kSidePanelAllQueueStateBits) != 0)
        {
            switchOn(SidePanelFacet::QueueState);
        }
        if ((after.notQueued & ~before.notQueued & kSidePanelAllQueuedBits) != 0)
        {
            switchOn(SidePanelFacet::NotQueued);
        }
        if ((after.notQueueStates & ~before.notQueueStates & kSidePanelAllQueueStateBits) != 0)
        {
            switchOn(SidePanelFacet::NotQueueState);
        }
        if (added)
        {
            after.paused = false;
        }
        return after;
    }

    // Drop a pause that has nothing left to cover: no pick in the record and no text in the box (the last chip was dropped
    // while the row was paused). Otherwise the NEXT chip would be born dimmed for a pause the user can no longer see.
    //   filters    - the record to edit.
    //   textActive - the filter box holds a query.
    //   returns    - true when the pause was dropped.
    //   throws     - nothing.
    inline bool SidePanelSettlePause(SidePanelFilters& filters, bool textActive) noexcept
    {
        if (!filters.paused || textActive || SidePanelFiltersActive(filters))
        {
            return false;
        }
        filters.paused = false;
        return true;
    }

    // The record after the text in the filter box changed. TYPING RESUMES (the user's pick "Everything in the row": the
    // pause covers the typed text, "typing in the box again resumes the filter"): a box that now holds a query lifts the
    // pause, so what is typed always filters. A box that was EMPTIED resumes nothing — that is a removal, like a chip's ✕ —
    // but drops a pause with nothing left to cover (SidePanelSettlePause). The text chip's own switch is the caller's: a
    // changed text is a new filter, on.
    //   filters    - the record as it is.
    //   textActive - the filter box holds a query now.
    //   returns    - the record to take (equal to `filters` when the pause stays as it is).
    //   throws     - nothing (the copy was made by the caller).
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersAfterTextChange(SidePanelFilters filters, bool textActive) noexcept
    {
        if (textActive)
        {
            filters.paused = false;
        }
        (void)SidePanelSettlePause(filters, textActive);
        return filters;
    }

    // ===== The window record's JSON =====================================================================================

    // The record normalized: folders trimmed, absolute only and unique by NormDirKey (the first spelling, its choice and its
    // switch kept); tags normalized and unique by FoldTagName (the first spelling kept); states cut to kSidePanelAllStateBits;
    // a window past kSidePanelActiveMaxMinutes read as 0; each branch and each fork family's anchor id one trimmed line
    // (SidePanelOneLineOrEmpty; a value that is not one is dropped), unique — a branch exactly, an id folded — in the order
    // picked; the chips' off bits cut to kSidePanelOffFacetBits AND to the facets
    // that hold a pick (a switch with no chip is dropped, so a pick made later in that facet starts on). What the loader
    // returns, so a hand-edited record can never carry a filter the row cannot show or the panel cannot uncheck.
    // The PAUSE is kept as given, on an empty record too: at run time it may cover the typed text alone, which this
    // function cannot see (SidePanelSettlePause drops it once nothing is left; the loader drops it — no text is saved).
    //   filters - the record as read or edited.
    //   returns - the normalized copy.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters NormalizeSidePanelFilters(const SidePanelFilters& filters)
    {
        SidePanelFilters out;
        std::vector<std::wstring> keys;
        for (const auto& folder : filters.folders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            std::wstring key = NormDirKey(path);
            if (std::find(keys.begin(), keys.end(), key) != keys.end())
            {
                continue;
            }
            keys.push_back(std::move(key));
            out.folders.push_back(SidePanelFolderFilter{ std::move(path), folder.includeSubfolders, folder.off });
        }
        std::vector<std::wstring> folded;
        for (const auto& tag : filters.tags)
        {
            std::wstring name = NormalizeTagName(tag);
            if (name.empty())
            {
                continue;
            }
            std::wstring f = FoldTagName(name);
            if (std::find(folded.begin(), folded.end(), f) != folded.end())
            {
                continue;
            }
            folded.push_back(std::move(f));
            out.tags.push_back(std::move(name));
        }
        out.states = filters.states & kSidePanelAllStateBits;
        out.untagged = filters.untagged;
        out.draft = filters.draft;
        out.unread = filters.unread;
        out.pinned = filters.pinned;
        out.favorite = filters.favorite;
        out.activeWithinMinutes = filters.activeWithinMinutes > kSidePanelActiveMaxMinutes ? 0u : filters.activeWithinMinutes;
        // A branch and a fork family's anchor id are single lines of text: surrounding blanks cut, and a value with a line
        // break or past a sane length (a corrupt record) read as "not set" — the row could not show it — and is dropped.
        // Each kept once, in the order picked: a branch by its exact name (git refs are case-sensitive: "Main" and "main"
        // are two branches), an anchor by its folded id (one session whatever case a tool wrote it in); the first spelling
        // stays.
        for (const auto& branch : filters.branches)
        {
            std::wstring b = SidePanelOneLineOrEmpty(branch, kSidePanelBranchMaxChars);
            if (!b.empty() && std::find(out.branches.begin(), out.branches.end(), b) == out.branches.end())
            {
                out.branches.push_back(std::move(b));
            }
        }
        std::vector<std::wstring> foldedAnchors;
        for (const auto& anchor : filters.forkFamiliesOf)
        {
            std::wstring id = SidePanelOneLineOrEmpty(anchor, kSidePanelSessionIdMaxChars);
            if (id.empty())
            {
                continue;
            }
            std::wstring f = SidePanelFoldId(id);
            if (std::find(foldedAnchors.begin(), foldedAnchors.end(), f) != foldedAnchors.end())
            {
                continue;
            }
            foldedAnchors.push_back(std::move(f));
            out.forkFamiliesOf.push_back(std::move(id));
        }
        // THE ⊘ TWINS (SIDE_PANEL.md §2l "NOT: leave out"), by the same rules as their ✓ twins — and A VALUE IS ✓ OR ⊘, NEVER
        // BOTH: a ⊘ of a value the record also picks ✓ is dropped (the ✓ kept: the record as an older build would read it).
        // Only a hand-edited record holds both — every edit takes the twin out itself (the newest pick wins).
        std::vector<std::wstring> notKeys;
        for (const auto& folder : filters.notFolders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            std::wstring key = NormDirKey(path);
            if (std::find(keys.begin(), keys.end(), key) != keys.end() || std::find(notKeys.begin(), notKeys.end(), key) != notKeys.end())
            {
                continue; // picked ✓ (it wins), or a duplicate ⊘
            }
            notKeys.push_back(std::move(key));
            out.notFolders.push_back(SidePanelFolderFilter{ std::move(path), folder.includeSubfolders, folder.off });
        }
        out.notStates = filters.notStates & kSidePanelAllStateBits & ~out.states;
        std::vector<std::wstring> notFolded;
        for (const auto& tag : filters.notTags)
        {
            std::wstring name = NormalizeTagName(tag);
            if (name.empty())
            {
                continue;
            }
            std::wstring f = FoldTagName(name);
            if (std::find(folded.begin(), folded.end(), f) != folded.end() || std::find(notFolded.begin(), notFolded.end(), f) != notFolded.end())
            {
                continue; // picked ✓ (it wins), or a duplicate ⊘
            }
            notFolded.push_back(std::move(f));
            out.notTags.push_back(std::move(name));
        }
        out.notUntagged = filters.notUntagged && !out.untagged;
        out.notDraft = filters.notDraft && !out.draft;
        out.notUnread = filters.notUnread && !out.unread;
        out.notPinned = filters.notPinned && !out.pinned;
        out.notFavorite = filters.notFavorite && !out.favorite;
        // The ⊘ window: past the year it reads as none, and it must be SHORTER than a ✓ window (✓ 1 h + ⊘ 24 h, or the same
        // window both ways, lists nothing — the ✓ is kept).
        {
            const uint32_t n = filters.notActiveWithinMinutes > kSidePanelActiveMaxMinutes ? 0u : filters.notActiveWithinMinutes;
            out.notActiveWithinMinutes = (out.activeWithinMinutes != 0 && n >= out.activeWithinMinutes) ? 0u : n;
        }
        for (const auto& branch : filters.notBranches)
        {
            std::wstring b = SidePanelOneLineOrEmpty(branch, kSidePanelBranchMaxChars);
            if (!b.empty() && std::find(out.branches.begin(), out.branches.end(), b) == out.branches.end() &&
                std::find(out.notBranches.begin(), out.notBranches.end(), b) == out.notBranches.end())
            {
                out.notBranches.push_back(std::move(b));
            }
        }
        std::vector<std::wstring> notFoldedAnchors;
        for (const auto& anchor : filters.notForkFamiliesOf)
        {
            std::wstring id = SidePanelOneLineOrEmpty(anchor, kSidePanelSessionIdMaxChars);
            if (id.empty())
            {
                continue;
            }
            std::wstring f = SidePanelFoldId(id);
            if (std::find(foldedAnchors.begin(), foldedAnchors.end(), f) != foldedAnchors.end() || std::find(notFoldedAnchors.begin(), notFoldedAnchors.end(), f) != notFoldedAnchors.end())
            {
                continue; // the same session's family picked ✓ (it wins), or a duplicate ⊘
            }
            notFoldedAnchors.push_back(std::move(f));
            out.notForkFamiliesOf.push_back(std::move(id));
        }
        // By Queue: cut to the values its rows own, and a ⊘ of a value also picked ✓ goes (the ✓ wins, as for every kind).
        out.queued = filters.queued & kSidePanelAllQueuedBits;
        out.queueStates = filters.queueStates & kSidePanelAllQueueStateBits;
        out.notQueued = filters.notQueued & kSidePanelAllQueuedBits & ~out.queued;
        out.notQueueStates = filters.notQueueStates & kSidePanelAllQueueStateBits & ~out.queueStates;
        // After the picks: only a facet that holds one can have its chip switched off.
        out.offFacets = filters.offFacets & kSidePanelOffFacetBits & SidePanelActiveFacets(out, false);
        out.paused = filters.paused;
        return out;
    }

    // The record as the window record's "sidePanelFilters" object. Only what is set is written (an absent member reads as
    // unset), so a window with one filter writes one member. The switches ride with the picks: a folder object's "off",
    // the record's "off" (the tokens of the facets whose chip is switched off, kSidePanelOffFacetTokens) and "paused" —
    // each written only while true, and only on a record that holds a pick, so a window that never paused anything writes
    // the object exactly as before the feature. A build that predates them ignores all three and applies every pick.
    //   filters - the record (written as given: normalize first when it may be raw).
    //   returns - the object; with no filter picked, an empty object (the caller then omits the key altogether) — a pause
    //             that covers only the typed text is not saved.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline json::Value SidePanelFiltersToJson(const SidePanelFilters& filters)
    {
        json::Value o = json::Value::MkObj();
        if (!filters.folders.empty())
        {
            json::Value arr = json::Value::MkArr();
            for (const auto& folder : filters.folders)
            {
                json::Value f = json::Value::MkObj();
                f.Set(L"path", json::Value::MkStr(folder.path));
                f.Set(L"subfolders", json::Value::MkBool(folder.includeSubfolders));
                if (folder.off)
                {
                    f.Set(L"off", json::Value::MkBool(true)); // this folder's chip is switched off (absent = on)
                }
                arr.Push(std::move(f));
            }
            o.Set(L"folders", std::move(arr));
        }
        // The SESSION states alone: Closed goes to a key of its own ("closed", below), so the list is written only when it holds a
        // word — a record whose one state pick is Closed writes no empty list.
        if ((filters.states & kSidePanelSessionStateBits) != 0)
        {
            json::Value arr = json::Value::MkArr();
            for (const auto& choice : kSidePanelStateChoices)
            {
                if ((filters.states & choice.bit) != 0)
                {
                    arr.Push(json::Value::MkStr(choice.token)); // tokens, never the words: a relabeled state keeps its saved pick
                }
            }
            o.Set(L"states", std::move(arr));
        }
        if (!filters.tags.empty())
        {
            json::Value arr = json::Value::MkArr();
            for (const auto& tag : filters.tags)
            {
                arr.Push(json::Value::MkStr(tag));
            }
            o.Set(L"tags", std::move(arr));
        }
        const auto flag = [&](const wchar_t* key, bool on) {
            if (on)
            {
                o.Set(key, json::Value::MkBool(true));
            }
        };
        // ✓ Closed (SIDE_PANEL.md §2l "Closed tabs") under a NEW key, never as a word in "states": an older build asks for
        // "states", skips a word it does not know and writes the list again from the ones it does, so the pick would be gone
        // after one save there — a key it never asks for rides along as residue (StateCompat.h). That build applies the
        // record without it: By State then narrows to the session states beside it, or not at all. ⚠ As for the ⊘ keys below, a
        // record that holds NOTHING an older build knows is "no filter" to it, and its save drops the whole object.
        flag(kSidePanelClosedToken, (filters.states & kSidePanelClosedStateBit) != 0);
        flag(L"untagged", filters.untagged);
        flag(L"draft", filters.draft);
        flag(L"unread", filters.unread);
        flag(L"pinned", filters.pinned);
        flag(L"favorite", filters.favorite);
        if (filters.activeWithinMinutes != 0)
        {
            o.Set(L"activeWithinMinutes", json::Value::MkNum(static_cast<double>(filters.activeWithinMinutes)));
        }
        // The two facets a card's Filter menu sets: the branches' names, and the ids of the sessions the fork families are
        // of. ONE value is written as it always was ("branch": "<name>", "forkFamilyOf": "<id>"), so a window that filters
        // by one branch writes exactly what a build of the one-value record wrote, and such a build reads it. SEVERAL
        // (since the user's request of 2026-11-28) also write the whole list ("branches", "forkFamiliesOf") beside the
        // first value: a build that knows only the one-value key still reads — and filters by — the first, and keeps the
        // list it does not understand as residue (StateCompat.h). ⚠ Never the list alone, and never "branch" retyped into
        // an array: an older build would then read no branch at all (PERSISTENCE.md §17: "a newer build adds a key, never
        // retypes one"). How a list left stale by an older build is recognized: SidePanelFiltersFromJson.
        const auto writeMulti = [&](const wchar_t* oneKey, const wchar_t* listKey, const std::vector<std::wstring>& values) {
            if (values.empty())
            {
                return;
            }
            o.Set(oneKey, json::Value::MkStr(values.front()));
            if (values.size() >= 2)
            {
                json::Value arr = json::Value::MkArr();
                for (const auto& value : values)
                {
                    arr.Push(json::Value::MkStr(value));
                }
                o.Set(listKey, std::move(arr));
            }
        };
        writeMulti(L"branch", L"branches", filters.branches);
        writeMulti(L"forkFamilyOf", L"forkFamiliesOf", filters.forkFamiliesOf);
        // THE ⊘ TWINS (SIDE_PANEL.md §2l "NOT: leave out"): every one under a key of its own, never added to a ✓ key — an
        // older build keeps a key it never reads as residue (StateCompat.h) and applies none of it, and a record with no ⊘
        // writes none of these, exactly as before the feature. All of them are NEW keys, so a list is a list from the start
        // (no one-value key to stay readable for).
        if (!filters.notFolders.empty())
        {
            json::Value arr = json::Value::MkArr();
            for (const auto& folder : filters.notFolders)
            {
                json::Value f = json::Value::MkObj();
                f.Set(L"path", json::Value::MkStr(folder.path));
                f.Set(L"subfolders", json::Value::MkBool(folder.includeSubfolders));
                if (folder.off)
                {
                    f.Set(L"off", json::Value::MkBool(true)); // this ⊘ folder's chip is switched off (absent = on)
                }
                arr.Push(std::move(f));
            }
            o.Set(L"notFolders", std::move(arr));
        }
        if ((filters.notStates & kSidePanelSessionStateBits) != 0)
        {
            json::Value arr = json::Value::MkArr();
            for (const auto& choice : kSidePanelStateChoices)
            {
                if ((filters.notStates & choice.bit) != 0)
                {
                    arr.Push(json::Value::MkStr(choice.token)); // the states' own tokens, as "states" writes them
                }
            }
            o.Set(L"notStates", std::move(arr));
        }
        flag(kSidePanelNotClosedKey, (filters.notStates & kSidePanelClosedStateBit) != 0); // ⊘ Closed: its own key too, for the reason "closed" has one
        const auto writeList = [&](const wchar_t* key, const std::vector<std::wstring>& values) {
            if (values.empty())
            {
                return;
            }
            json::Value arr = json::Value::MkArr();
            for (const auto& value : values)
            {
                arr.Push(json::Value::MkStr(value));
            }
            o.Set(key, std::move(arr));
        };
        writeList(L"notTags", filters.notTags);
        flag(L"notUntagged", filters.notUntagged);
        flag(L"notDraft", filters.notDraft);
        flag(L"notUnread", filters.notUnread);
        flag(L"notPinned", filters.notPinned);
        flag(L"notFavorite", filters.notFavorite);
        if (filters.notActiveWithinMinutes != 0)
        {
            o.Set(L"notActiveWithinMinutes", json::Value::MkNum(static_cast<double>(filters.notActiveWithinMinutes)));
        }
        writeList(L"notBranches", filters.notBranches);
        writeList(L"notForkFamiliesOf", filters.notForkFamiliesOf);
        // BY QUEUE (SIDE_PANEL.md §2l "By Queue"): each mask as the list of its values' tokens, under four NEW keys. ⚠ As for the
        // ⊘ keys: a build from before By Queue applies none of them and keeps them as residue — but a record that holds nothing
        // else is "no filter" to it, and its save drops the whole object.
        const auto writeBits = [&](const wchar_t* key, uint32_t bits, const auto& choices) {
            json::Value arr = json::Value::MkArr();
            for (const auto& choice : choices)
            {
                if ((bits & choice.bit) != 0)
                {
                    arr.Push(json::Value::MkStr(choice.token)); // tokens, never bit numbers: a value may join the table later
                }
            }
            if (!arr.arr.empty())
            {
                o.Set(key, std::move(arr));
            }
        };
        writeBits(L"queued", filters.queued, kSidePanelQueuedChoices);
        writeBits(L"queue", filters.queueStates, kSidePanelQueueStateChoices);
        writeBits(L"notQueued", filters.notQueued, kSidePanelQueuedChoices);
        writeBits(L"notQueue", filters.notQueueStates, kSidePanelQueueStateChoices);
        // The switches, only beside a pick (see the contract above: no pick = an empty object).
        if (SidePanelFiltersActive(filters))
        {
            // Cut to the facets that hold a pick, as normalizing does: a raw record never writes a switch with no chip.
            const uint32_t off = filters.offFacets & kSidePanelOffFacetBits & SidePanelActiveFacets(filters, false);
            if (off != 0)
            {
                // The ✓ chips' switches in "off", the ⊘ chips' in "notOff" (kSidePanelNotOffFacetTokens says why apart), By
                // Queue's in "queueOff"; each array written only when it holds a token.
                const auto writeOff = [&](const wchar_t* key, const auto& tokens) {
                    json::Value arr = json::Value::MkArr();
                    for (const auto& entry : tokens)
                    {
                        if ((off & SidePanelFacetBit(entry.facet)) != 0)
                        {
                            arr.Push(json::Value::MkStr(entry.token)); // tokens, never bit numbers: the enum may grow
                        }
                    }
                    if (!arr.arr.empty())
                    {
                        o.Set(key, std::move(arr));
                    }
                };
                writeOff(L"off", kSidePanelOffFacetTokens);
                writeOff(L"notOff", kSidePanelNotOffFacetTokens);
                writeOff(L"queueOff", kSidePanelQueueOffFacetTokens);
            }
            if (filters.paused)
            {
                o.Set(L"paused", json::Value::MkBool(true));
            }
        }
        return o;
    }

    // The record from the window record's "sidePanelFilters" object, normalized. Tolerant: a value of the wrong type, an
    // unknown state token, a folder that is not absolute, a negative or fractional window — each reads as "not set" for that
    // one part, never as a filter the panel cannot show. The switches read the same way: a non-bool "off" / "paused", an
    // unknown facet token and a switch for a facet with no pick read as ON (a corrupt value can only apply more of what the
    // row shows, never dim a chip that is not there), and a pause on a record with no pick is dropped — the typed text it
    // could have covered is not saved. The branches and the fork families are their one-value key ("branch",
    // "forkFamilyOf"), extended by its list ("branches", "forkFamiliesOf") only while the list's first entry is that value.
    //   v       - the object (anything else — absent, null, an array — reads as no filter).
    //   returns - the record.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersFromJson(const json::Value& v)
    {
        SidePanelFilters raw;
        if (v.type != json::Value::Type::Obj)
        {
            return raw;
        }
        if (const auto* folders = v.Find(L"folders"); folders && folders->type == json::Value::Type::Arr)
        {
            for (const auto& f : folders->arr)
            {
                if (f.type != json::Value::Type::Obj)
                {
                    continue;
                }
                SidePanelFolderFilter folder;
                folder.path = f.StrAt(L"path");
                // Absent or not a bool = the default (subfolders included): the user's pick for every folder.
                folder.includeSubfolders = f.BoolAt(L"subfolders", true);
                folder.off = f.BoolAt(L"off", false); // absent or not a bool = on
                raw.folders.push_back(std::move(folder));
            }
        }
        if (const auto* states = v.Find(L"states"); states && states->type == json::Value::Type::Arr)
        {
            for (const auto& s : states->arr)
            {
                const std::wstring token = s.AsStr();
                for (const auto& choice : kSidePanelStateChoices)
                {
                    if (token == choice.token)
                    {
                        raw.states |= choice.bit;
                    }
                }
            }
        }
        if (const auto* tags = v.Find(L"tags"); tags && tags->type == json::Value::Type::Arr)
        {
            for (const auto& t : tags->arr)
            {
                if (t.type == json::Value::Type::Str)
                {
                    raw.tags.push_back(t.str);
                }
            }
        }
        // ✓ Closed: a key of its own beside the list (SidePanelFiltersToJson says why); anything but `true` reads as not picked.
        raw.states |= v.BoolAt(kSidePanelClosedToken, false) ? kSidePanelClosedStateBit : 0u;
        raw.untagged = v.BoolAt(L"untagged", false);
        raw.draft = v.BoolAt(L"draft", false);
        raw.unread = v.BoolAt(L"unread", false);
        raw.pinned = v.BoolAt(L"pinned", false);
        raw.favorite = v.BoolAt(L"favorite", false);
        {
            // A whole, positive number of minutes up to a year; anything else (negative, fractional, huge, a string) is 0.
            const double minutes = v.NumAt(L"activeWithinMinutes", 0.0);
            raw.activeWithinMinutes = (minutes >= 1.0 && minutes <= static_cast<double>(kSidePanelActiveMaxMinutes) && minutes == static_cast<double>(static_cast<uint32_t>(minutes))) ?
                                          static_cast<uint32_t>(minutes) :
                                          0u;
        }
        // The two facets a card's Filter menu sets (a non-string reads as "" = not set; normalizing cuts blanks and drops a
        // value that is not one line). The one-value key is the AUTHORITY, the list only its extension (see
        // SidePanelFiltersToJson): the list is taken while its first string IS the one-value key's value — the same branch
        // exactly, the same id folded —, else the one value alone. Why: a build that knows only the one-value key keeps the
        // list as residue untouched while it edits that key, so a list whose head no longer matches was left behind by such
        // an edit (another branch picked there), and a list with no one-value key beside it by its drop (the facet cleared
        // there). ⚠ The list key is ASKED FOR in every case, before anything else: a key this loader asks for is one this
        // build understands (StateCompat.h's LookedKeys), so a stale list is never kept as residue — it would otherwise ride
        // every later save and come back the day its head matched again. (Not caught: an older build that dropped the
        // facet and then picked the list's first value again — the list's other values come back as picks, each a chip
        // the user can see and drop.)
        const auto readMulti = [&](const wchar_t* oneKey, const wchar_t* listKey, size_t maxChars, bool foldIds) {
            const json::Value* list = v.Find(listKey); // asked first, unconditionally (see above)
            std::vector<std::wstring> values;
            const std::wstring first = SidePanelOneLineOrEmpty(v.StrAt(oneKey), maxChars);
            if (first.empty())
            {
                return values; // no facet (or an older build cleared it): any list beside it is stale
            }
            const auto same = [&](const std::wstring& a, const std::wstring& b) { return foldIds ? SidePanelFoldId(a) == SidePanelFoldId(b) : a == b; };
            if (list && list->type == json::Value::Type::Arr)
            {
                for (const auto& item : list->arr)
                {
                    if (item.type == json::Value::Type::Str)
                    {
                        values.push_back(item.str); // normalizing trims each, drops what is not one line, and dedupes
                    }
                }
                if (!values.empty() && same(SidePanelOneLineOrEmpty(values.front(), maxChars), first))
                {
                    return values;
                }
                values.clear(); // the head does not match: the list is stale — the one value alone
            }
            values.push_back(first);
            return values;
        };
        raw.branches = readMulti(L"branch", L"branches", kSidePanelBranchMaxChars, /*foldIds*/ false);
        raw.forkFamiliesOf = readMulti(L"forkFamilyOf", L"forkFamiliesOf", kSidePanelSessionIdMaxChars, /*foldIds*/ true);
        // THE ⊘ TWINS (SIDE_PANEL.md §2l "NOT: leave out"), read as tolerantly as their ✓ twins: a value of the wrong type
        // reads as "not set" for that one part; normalizing then drops a ⊘ of a value also picked ✓ (the ✓ wins).
        if (const auto* folders = v.Find(L"notFolders"); folders && folders->type == json::Value::Type::Arr)
        {
            for (const auto& f : folders->arr)
            {
                if (f.type != json::Value::Type::Obj)
                {
                    continue;
                }
                SidePanelFolderFilter folder;
                folder.path = f.StrAt(L"path");
                folder.includeSubfolders = f.BoolAt(L"subfolders", true); // absent or not a bool = with its subfolders
                folder.off = f.BoolAt(L"off", false); // absent or not a bool = on
                raw.notFolders.push_back(std::move(folder));
            }
        }
        if (const auto* states = v.Find(L"notStates"); states && states->type == json::Value::Type::Arr)
        {
            for (const auto& s : states->arr)
            {
                const std::wstring token = s.AsStr();
                for (const auto& choice : kSidePanelStateChoices)
                {
                    if (token == choice.token)
                    {
                        raw.notStates |= choice.bit;
                    }
                }
            }
        }
        // A list of strings: anything but a string entry is skipped (normalizing trims, drops what is not one line, dedupes).
        const auto readList = [&](const wchar_t* key) {
            std::vector<std::wstring> values;
            if (const auto* list = v.Find(key); list && list->type == json::Value::Type::Arr)
            {
                for (const auto& item : list->arr)
                {
                    if (item.type == json::Value::Type::Str)
                    {
                        values.push_back(item.str);
                    }
                }
            }
            return values;
        };
        raw.notStates |= v.BoolAt(kSidePanelNotClosedKey, false) ? kSidePanelClosedStateBit : 0u; // ⊘ Closed, beside its list as "closed" is
        raw.notTags = readList(L"notTags");
        raw.notUntagged = v.BoolAt(L"notUntagged", false);
        raw.notDraft = v.BoolAt(L"notDraft", false);
        raw.notUnread = v.BoolAt(L"notUnread", false);
        raw.notPinned = v.BoolAt(L"notPinned", false);
        raw.notFavorite = v.BoolAt(L"notFavorite", false);
        {
            // As "activeWithinMinutes": a whole, positive number of minutes up to a year; anything else is 0 (none).
            const double minutes = v.NumAt(L"notActiveWithinMinutes", 0.0);
            raw.notActiveWithinMinutes = (minutes >= 1.0 && minutes <= static_cast<double>(kSidePanelActiveMaxMinutes) && minutes == static_cast<double>(static_cast<uint32_t>(minutes))) ?
                                             static_cast<uint32_t>(minutes) :
                                             0u;
        }
        raw.notBranches = readList(L"notBranches");
        raw.notForkFamiliesOf = readList(L"notForkFamiliesOf");
        // BY QUEUE: each list's known tokens (an unknown one — a newer build's value, a hand edit — picks nothing).
        const auto readBits = [&](const wchar_t* key, const auto& choices) {
            uint32_t bits = 0;
            for (const auto& token : readList(key))
            {
                for (const auto& choice : choices)
                {
                    if (token == choice.token)
                    {
                        bits |= choice.bit;
                    }
                }
            }
            return bits;
        };
        raw.queued = readBits(L"queued", kSidePanelQueuedChoices);
        raw.queueStates = readBits(L"queue", kSidePanelQueueStateChoices);
        raw.notQueued = readBits(L"notQueued", kSidePanelQueuedChoices);
        raw.notQueueStates = readBits(L"notQueue", kSidePanelQueueStateChoices);
        // The chips switched off one by one: the tokens of their facets (normalizing drops a switch whose facet has no pick).
        if (const auto* off = v.Find(L"off"); off && off->type == json::Value::Type::Arr)
        {
            for (const auto& s : off->arr)
            {
                const std::wstring token = s.AsStr();
                for (const auto& entry : kSidePanelOffFacetTokens)
                {
                    if (token == entry.token)
                    {
                        raw.offFacets |= SidePanelFacetBit(entry.facet);
                    }
                }
            }
        }
        // ...and the ⊘ chips switched off, from their own key (an unknown token reads as on, like "off"'s).
        if (const auto* off = v.Find(L"notOff"); off && off->type == json::Value::Type::Arr)
        {
            for (const auto& s : off->arr)
            {
                const std::wstring token = s.AsStr();
                for (const auto& entry : kSidePanelNotOffFacetTokens)
                {
                    if (token == entry.token)
                    {
                        raw.offFacets |= SidePanelFacetBit(entry.facet);
                    }
                }
            }
        }
        // ...and By Queue's, ✓ and ⊘ together, from theirs.
        for (const auto& token : readList(L"queueOff"))
        {
            for (const auto& entry : kSidePanelQueueOffFacetTokens)
            {
                if (token == entry.token)
                {
                    raw.offFacets |= SidePanelFacetBit(entry.facet);
                }
            }
        }
        raw.paused = v.BoolAt(L"paused", false);
        SidePanelFilters out = NormalizeSidePanelFilters(raw);
        // A pause with no pick could only have covered the typed text, which is not saved: nothing is left to pause.
        (void)SidePanelSettlePause(out, /*textActive*/ false);
        return out;
    }

    // ===== The card's Filter menu (SIDE_PANEL.md §2l "The card's Filter menu") ==========================================
    // The user's request of 2026-11-12: "Now add filters to right-click menu on cards. You need to suggest me what we can
    // put there". Their picks the same day (design-ask with mockups, six suggestions):
    //   - what goes in: "Folder, state, tags" (the funnel's three "By ..." filters with THIS card's own values), "Parent
    //     folders too" (the card's folder and each folder above it, and "exactly"), "Branch and fork family" (the two new
    //     facets above) and "Pause / Resume and Clear" — not the card's flags, not "hide sessions like this";
    //   - where: "Under Tags" — one "Filter" line with a submenu in the menu's second group.
    // WHAT A PICK DOES changed on 2026-11-28. It was "Start over" (their pick of 11-12, over "narrow that kind to this card's
    // value" and over "add, like the funnel": the whole filter replaced by that one thing, the typed text emptied). The user
    // then asked: "When I right click a card in sidemenu and pick filter, ALL those filters there should not be replacing
    // but appending themselves to existing filter", and "Also tab menu context filter should be fixed" for a tab's Filter,
    // which shares these rules. So a pick now ADDS, like a funnel pick:
    //   - a line stands for ONE pick (SidePanelCardPick), and its click puts that pick into the filter beside whatever is
    //     there — every other pick, every other chip's switch and the typed text stay; a second pick of one kind widens the
    //     filter (OR: "Running or Waiting for you", two folders, two branches), a pick of another kind narrows it (AND);
    //   - a line whose pick is IN EFFECT (in the filter, its chip on, the row not paused) shows a check, and its click takes
    //     that one pick out — the app's other filter menus toggle the same way, and a pick that changed nothing would read
    //     as a dead line;
    //   - a line whose pick is in the filter but OFF (its chip dimmed, or the row paused) switches it on: a pick always
    //     shows its effect (the user's "A pick resumes", 2026-11-12).
    // The menu still closes at each pick: it is the shared right-click menu (a MenuFlyout), which closes at every click.

    // How many levels the menu's Folder submenu lists at most: the card's folder and up to seven folders above it. A
    // deeper path is rare, and a menu taller than this hides the "exactly" line under it.
    inline constexpr size_t kSidePanelFolderLevelsMax = 8;

    // The folder a card works in and each folder above it, NEAREST FIRST — the Folder submenu's lines (the user's "Parent
    // folders too": choose how wide). The drive's or the share's ROOT is left out: a filter on "K:\" lists nearly every
    // session, so the line would only be a way to see everything by mistake. A card whose own folder IS a root still gets
    // that one line (its folder is always offered).
    //   folder    - the card's folder, in any spelling (trimmed here: TrimFolderPath).
    //   maxLevels - the most levels listed (kSidePanelFolderLevelsMax by default; 0 lists none).
    //   returns   - the folders in their display spelling: [the folder, its parent, its grandparent, ...]; empty for a path
    //               that is not an absolute folder.
    //   throws    - std::bad_alloc.
    [[nodiscard]] inline std::vector<std::wstring> SidePanelFolderLevels(std::wstring_view folder, size_t maxLevels = kSidePanelFolderLevelsMax)
    {
        std::vector<std::wstring> levels;
        std::wstring path = TrimFolderPath(folder);
        if (maxLevels == 0 || path.empty() || !IsAbsoluteFolderPath(path))
        {
            return levels;
        }
        // "\\server" or "\\server\share": the top of a UNC path (TrimFolderPath turned every '/' into '\').
        const auto isShareRoot = [](const std::wstring& p) {
            if (p.rfind(L"\\\\", 0) != 0)
            {
                return false;
            }
            const auto afterServer = p.find(L'\\', 2);
            return afterServer == std::wstring::npos || p.find(L'\\', afterServer + 1) == std::wstring::npos;
        };
        levels.push_back(path);
        while (levels.size() < maxLevels)
        {
            const auto sep = path.find_last_of(L'\\');
            if (sep == std::wstring::npos)
            {
                break;
            }
            std::wstring parent = path.substr(0, sep);
            // "K:\x" -> "K:": the parent is the drive's root ("K:\" keeps its separator, so cutting at it leaves the bare
            // drive). "\\server\share\x" -> "\\server\share": the share's root. Neither is listed.
            if ((parent.size() == 2 && parent[1] == L':') || isShareRoot(parent) || !IsAbsoluteFolderPath(parent))
            {
                break;
            }
            levels.push_back(parent);
            path = std::move(parent);
        }
        return levels;
    }

    // The longest hint a Folder line of the card's Filter menu shows (characters). A menu is at most 456 DIPs wide, and a
    // menu line gives its hint column the width of the hint's text FIRST: what is left over is the folder's own name,
    // which is then what gets cut. 32 characters of the hint's 12-DIP text are about 200 DIPs, which leaves a name of
    // some 24 characters whole. ⚠ Reckoned from the menu's template, not measured on a build.
    inline constexpr size_t kSidePanelFolderHintMaxChars = 32;

    // The dim hint beside a Folder line of the card's Filter menu: WHERE that folder is. The whole path while it is short;
    // a longer one keeps its two ends around an ellipsis — the root with the first folder under it ("K:\source\"), then
    // as many whole trailing folders as fit ("\cascadia\TerminalApp") — so a deep path never takes the line's room from
    // the folder's name. Display only: the line's pick and its tooltip carry the whole path.
    //   path     - the folder in its display spelling (a line of SidePanelFolderLevels: '\' separators, no trailing one).
    //   maxChars - the longest hint returned (kSidePanelFolderHintMaxChars by default). Under 8 there is no room for two
    //              ends, and the path is returned whole.
    //   returns  - the path, or "<head>…<tail>" of at most maxChars characters, always shorter than the path.
    //   throws   - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFolderHint(std::wstring_view path, size_t maxChars = kSidePanelFolderHintMaxChars)
    {
        if (path.size() <= maxChars || maxChars < 8)
        {
            return std::wstring{ path };
        }
        const size_t room = maxChars - 1; // one character is the ellipsis
        // THE HEAD: the root and the first folder under it, with the separator after it ("K:\source\"; of a share, its
        // server: "\\server\"). Kept only while it leaves the tail at least half the room — a long first folder would
        // otherwise push the folder's own end, the part that tells the lines apart, out of the hint.
        size_t headEnd = 0;
        {
            size_t from = 0;
            if (path.size() >= 3 && path[1] == L':' && path[2] == L'\\')
            {
                from = 3; // past "K:\"
            }
            else if (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\')
            {
                from = 2; // past the "\\" of a share
            }
            const auto sep = path.find(L'\\', from);
            headEnd = sep == std::wstring_view::npos ? 0 : sep + 1;
            if (headEnd > room / 2)
            {
                headEnd = 0;
            }
        }
        // THE TAIL: the path's end. Its earliest start is the point from which the rest fills the room exactly; the first
        // separator at or after that point makes it start at a whole folder. With none (the folder's own name is longer
        // than the room) the tail is cut inside the name. path.size() > room + 1, so the tail starts at least two
        // characters after the head ends: something is always left out, and the hint is shorter than the path.
        const size_t tailRoom = room - headEnd;
        size_t tailStart = path.size() - tailRoom;
        if (const auto sep = path.find(L'\\', tailStart); sep != std::wstring_view::npos && sep + 1 < path.size())
        {
            tailStart = sep;
        }
        std::wstring hint{ path.substr(0, headEnd) };
        hint.push_back(L'\x2026');
        hint.append(path.substr(tailStart));
        return hint;
    }

    // What ONE line of the card's Filter menu filters by.
    enum class SidePanelCardPickKind : uint8_t
    {
        Folder, // a folder (the card's own, or one above it), with or without its subfolders
        State, // the card's state
        Tag, // one of the card's tags
        Untagged, // "Untagged": offered by a card that carries no tag
        Branch, // the card's git branch
        ForkFamily, // the card's fork family
        QueueState, // the most telling status of the card's Prompt Queue ("Queue: on hold"; SidePanelQueueMenuState)
    };

    // One line of the card's Filter menu: the one pick its click adds to the filter (or takes out). Plain values, so the
    // menu item can capture it and act a tick later without holding anything of the card.
    struct SidePanelCardPick
    {
        SidePanelCardPickKind kind{ SidePanelCardPickKind::State };
        // Folder: the folder's path. Tag: the tag's name. Branch: the branch's name. ForkFamily: the id of the session the
        // family is of — the card's own id, the anchor a click ADDS. Unused by State, Untagged and QueueState.
        std::wstring value;
        bool includeSubfolders{ true }; // Folder only: the folder and everything under it (false = exactly that folder)
        uint32_t stateBit{ 0 }; // State: the state's SidePanelStateChoice::bit; QueueState: the status's SidePanelQueueStateChoice::bit; 0 for every other kind
        // ForkFamily only: the ids the window's record ALREADY names this card's family by — every anchor of
        // SidePanelFilters::forkFamiliesOf whose family holds the card, worked out by the menu builder from the card's
        // family (a family is one, whichever of its sessions names it: picked from one fork, it is the family of every other
        // member too). The line stands for these as well as for `value`: it reads checked while the facet applies and one
        // of them is in the record, and its click then takes them ALL out — so a family named by two anchors (two picks that
        // turned out to be one family once the session index read the link between them) goes in one click, never two.
        // Empty = the record names no family this card is in; a click then adds `value`.
        // For a NEGATED Fork family line: the anchors of SidePanelFilters::notForkFamiliesOf whose family holds the card.
        std::vector<std::wstring> familyAnchors;
        // ForkFamily only: the anchors of the OTHER list — notForkFamiliesOf for a ✓ line, forkFamiliesOf for a negated one —
        // whose family holds the card, worked out by the menu builder like `familyAnchors`. A pick that adds the family
        // takes these out of that list (a family is ✓ or ⊘, never both), with the card's own id; empty = none names it.
        std::vector<std::wstring> twinFamilyAnchors;
        // true: a line of the menu's LEAVE OUT group (SIDE_PANEL.md §2l "NOT: leave out"; the user's pick "+ menu + stats
        // circles", 2026-12-05) — "Not in <folder>", "Not <state>", "Not on hold", "Not tagged <tag>", "Not untagged", "Not on
        // branch <branch>", "Not this fork family": the same value as its ✓ line, put into (or taken out of) the record's ⊘ twin.
        bool negated{ false };
    };

    // The facet a line's pick lands in (Untagged is By Tag's, like the tags).
    //   kind    - the line's kind.
    //   returns - its facet.
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelFacet SidePanelCardPickFacet(SidePanelCardPickKind kind) noexcept
    {
        switch (kind)
        {
        case SidePanelCardPickKind::Folder:
            return SidePanelFacet::Folder;
        case SidePanelCardPickKind::Tag:
        case SidePanelCardPickKind::Untagged:
            return SidePanelFacet::Tag;
        case SidePanelCardPickKind::Branch:
            return SidePanelFacet::Branch;
        case SidePanelCardPickKind::ForkFamily:
            return SidePanelFacet::ForkFamily;
        case SidePanelCardPickKind::QueueState:
            return SidePanelFacet::QueueState;
        case SidePanelCardPickKind::State:
        default:
            return SidePanelFacet::State;
        }
    }

    // The facet a LINE's pick lands in: its kind's facet, or that facet's ⊘ twin for a line of the LEAVE OUT group.
    //   pick    - the line.
    //   returns - the facet.
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelFacet SidePanelCardPickFacetOf(const SidePanelCardPick& pick) noexcept
    {
        const SidePanelFacet facet = SidePanelCardPickFacet(pick.kind);
        return pick.negated ? SidePanelFacetTwin(facet) : facet;
    }

    // The record that holds EXACTLY one pick: what a line names, normalized — the value its click adds (a tag in its
    // normalized spelling, a folder trimmed, a branch on one line), and the test of whether it names anything at all. A
    // NEGATED line's pick sits in the ⊘ twin's member (notFolders, notStates, notTags, notUntagged, notBranches,
    // notForkFamiliesOf).
    //   pick    - the line.
    //   returns - the normalized record; EMPTY when the pick names nothing a filter can hold (a folder that is not an
    //             absolute path, a blank tag, branch or id, a state bit no state owns) — the caller must not apply that.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline SidePanelFilters SidePanelFiltersForCardPick(const SidePanelCardPick& pick)
    {
        SidePanelFilters only;
        if (pick.negated)
        {
            switch (pick.kind)
            {
            case SidePanelCardPickKind::Folder:
                (void)SidePanelAddNotFolderFilter(only, pick.value, pick.includeSubfolders);
                break;
            case SidePanelCardPickKind::State:
                (void)SidePanelToggleNotState(only, pick.stateBit); // from no state: the bit is left out
                break;
            case SidePanelCardPickKind::Tag:
                (void)SidePanelToggleNotTag(only, pick.value); // from no tag: the tag is left out
                break;
            case SidePanelCardPickKind::Untagged:
                only.notUntagged = true;
                break;
            case SidePanelCardPickKind::Branch:
                only.notBranches.push_back(pick.value); // normalizing drops it when it is not one line
                break;
            case SidePanelCardPickKind::ForkFamily:
                only.notForkFamiliesOf.push_back(pick.value);
                break;
            case SidePanelCardPickKind::QueueState:
                (void)SidePanelToggleNotQueueState(only, pick.stateBit); // from no status: the bit is left out
                break;
            default:
                break;
            }
            return NormalizeSidePanelFilters(only);
        }
        switch (pick.kind)
        {
        case SidePanelCardPickKind::Folder:
            (void)SidePanelAddFolderFilter(only, pick.value, pick.includeSubfolders);
            break;
        case SidePanelCardPickKind::State:
            (void)SidePanelToggleState(only, pick.stateBit); // from no state: the bit is switched on
            break;
        case SidePanelCardPickKind::Tag:
            (void)SidePanelToggleTag(only, pick.value); // from no tag: the tag is added
            break;
        case SidePanelCardPickKind::Untagged:
            only.untagged = true;
            break;
        case SidePanelCardPickKind::Branch:
            only.branches.push_back(pick.value); // normalizing drops it when it is not one line
            break;
        case SidePanelCardPickKind::ForkFamily:
            only.forkFamiliesOf.push_back(pick.value);
            break;
        case SidePanelCardPickKind::QueueState:
            (void)SidePanelToggleQueueState(only, pick.stateBit); // from no status: the bit is switched on
            break;
        default:
            break;
        }
        return NormalizeSidePanelFilters(only);
    }

    // The ids a Fork family line goes by, FOLDED: its own `value` and every anchor the record already names its family by
    // (SidePanelCardPick::familyAnchors). Empty ids are left out.
    //   pick    - the line (any kind: only a ForkFamily line has names).
    //   returns - the folded ids.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::vector<std::wstring> SidePanelCardPickFamilyIds(const SidePanelCardPick& pick)
    {
        std::vector<std::wstring> ids;
        if (pick.kind != SidePanelCardPickKind::ForkFamily)
        {
            return ids;
        }
        if (!pick.value.empty())
        {
            ids.push_back(SidePanelFoldId(pick.value));
        }
        for (const auto& anchor : pick.familyAnchors)
        {
            if (!anchor.empty())
            {
                ids.push_back(SidePanelFoldId(anchor));
            }
        }
        return ids;
    }

    // Where the record holds a Folder line's pick: the folder by its key (any spelling, any case on Windows) AND with the
    // line's choice — the folder "exactly" is another pick of the same folder, as the menu's two lines for it say.
    //   filters - the window's record.
    //   only    - SidePanelFiltersForCardPick of the line (one folder).
    //   returns - the index in filters.folders; SIZE_MAX when the record holds no such pick.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline size_t SidePanelCardPickFolderIndex(const SidePanelFilters& filters, const SidePanelFilters& only)
    {
        if (only.folders.empty())
        {
            return SIZE_MAX;
        }
        const SidePanelFolderFilter& want = only.folders.front();
        const std::wstring key = NormDirKey(want.path);
        for (size_t i = 0; i < filters.folders.size(); ++i)
        {
            const auto& held = filters.folders[i];
            if (held.includeSubfolders == want.includeSubfolders && NormDirKey(TrimFolderPath(held.path)) == key)
            {
                return i;
            }
        }
        return SIZE_MAX;
    }

    // SidePanelCardPickFolderIndex for a NEGATED Folder line: where ⊘ By Folder holds its pick (the folder by its key AND
    // with the line's choice).
    //   filters - the window's record.
    //   only    - SidePanelFiltersForCardPick of the negated line (one ⊘ folder).
    //   returns - the index in filters.notFolders; SIZE_MAX when the record holds no such ⊘ pick.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline size_t SidePanelCardPickNotFolderIndex(const SidePanelFilters& filters, const SidePanelFilters& only)
    {
        if (only.notFolders.empty())
        {
            return SIZE_MAX;
        }
        const SidePanelFolderFilter& want = only.notFolders.front();
        const std::wstring key = NormDirKey(want.path);
        for (size_t i = 0; i < filters.notFolders.size(); ++i)
        {
            const auto& held = filters.notFolders[i];
            if (held.includeSubfolders == want.includeSubfolders && NormDirKey(TrimFolderPath(held.path)) == key)
            {
                return i;
            }
        }
        return SIZE_MAX;
    }

    // Is a line's pick IN the record — picked, whether or not it applies? Judged by identity, never by spelling: a folder by
    // its key and its choice, a state by its bit, a tag by its folded name, a branch exactly (git refs are case-sensitive),
    // a fork family by any id it goes by (SidePanelCardPickFamilyIds).
    //   filters - the window's record.
    //   pick    - the line.
    //   returns - true when the record holds that pick; false for a line that names nothing.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline bool SidePanelCardPickPicked(const SidePanelFilters& filters, const SidePanelCardPick& pick)
    {
        const SidePanelFilters only = SidePanelFiltersForCardPick(pick);
        if (!SidePanelFiltersActive(only))
        {
            return false; // the line names nothing: no record can hold it
        }
        if (pick.negated)
        {
            // A LEAVE OUT line: is its value in the record's ⊘ twin? By the same identities as below.
            switch (pick.kind)
            {
            case SidePanelCardPickKind::Folder:
                return SidePanelCardPickNotFolderIndex(filters, only) != SIZE_MAX;
            case SidePanelCardPickKind::Tag:
            {
                const std::wstring folded = FoldTagName(only.notTags.front());
                return std::any_of(filters.notTags.begin(), filters.notTags.end(), [&](const std::wstring& t) { return FoldTagName(t) == folded; });
            }
            case SidePanelCardPickKind::Untagged:
                return filters.notUntagged;
            case SidePanelCardPickKind::Branch:
                return std::find(filters.notBranches.begin(), filters.notBranches.end(), only.notBranches.front()) != filters.notBranches.end();
            case SidePanelCardPickKind::ForkFamily:
            {
                const std::vector<std::wstring> ids = SidePanelCardPickFamilyIds(pick);
                return std::any_of(filters.notForkFamiliesOf.begin(), filters.notForkFamiliesOf.end(), [&](const std::wstring& anchor) {
                    return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end();
                });
            }
            case SidePanelCardPickKind::QueueState:
                return (filters.notQueueStates & only.notQueueStates) != 0;
            case SidePanelCardPickKind::State:
            default:
                return (filters.notStates & only.notStates) != 0;
            }
        }
        switch (pick.kind)
        {
        case SidePanelCardPickKind::Folder:
            return SidePanelCardPickFolderIndex(filters, only) != SIZE_MAX;
        case SidePanelCardPickKind::Tag:
        {
            const std::wstring folded = FoldTagName(only.tags.front());
            return std::any_of(filters.tags.begin(), filters.tags.end(), [&](const std::wstring& t) { return FoldTagName(t) == folded; });
        }
        case SidePanelCardPickKind::Untagged:
            return filters.untagged;
        case SidePanelCardPickKind::Branch:
            return std::find(filters.branches.begin(), filters.branches.end(), only.branches.front()) != filters.branches.end();
        case SidePanelCardPickKind::ForkFamily:
        {
            const std::vector<std::wstring> ids = SidePanelCardPickFamilyIds(pick);
            return std::any_of(filters.forkFamiliesOf.begin(), filters.forkFamiliesOf.end(), [&](const std::wstring& anchor) {
                return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end();
            });
        }
        case SidePanelCardPickKind::QueueState:
            return (filters.queueStates & only.queueStates) != 0;
        case SidePanelCardPickKind::State:
        default:
            return (filters.states & only.states) != 0;
        }
    }

    // Is a line's pick IN EFFECT: in the record, the row not paused, and its own chip on (for a folder, that folder's chip;
    // else its facet's)? What puts the check on a line of the card's or the tab's Filter menu, and makes its click take the
    // pick out instead of adding it. A pick that is picked but off reads unchecked: its click switches it on.
    //   filters - the window's record.
    //   pick    - the line.
    //   returns - true when the pick narrows the list now (or would, with sessions to hide).
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline bool SidePanelCardPickApplies(const SidePanelFilters& filters, const SidePanelCardPick& pick)
    {
        if (filters.paused || !SidePanelCardPickPicked(filters, pick))
        {
            return false;
        }
        if (pick.kind == SidePanelCardPickKind::Folder)
        {
            if (pick.negated)
            {
                const size_t at = SidePanelCardPickNotFolderIndex(filters, SidePanelFiltersForCardPick(pick));
                return at != SIZE_MAX && !filters.notFolders[at].off;
            }
            const size_t at = SidePanelCardPickFolderIndex(filters, SidePanelFiltersForCardPick(pick));
            return at != SIZE_MAX && !filters.folders[at].off;
        }
        // The line's own facet: its kind's, or that facet's ⊘ twin for a LEAVE OUT line.
        return (filters.offFacets & SidePanelFacetBit(SidePanelCardPickFacetOf(pick))) == 0;
    }

    // The ids a Fork family line's pick takes out of the OTHER list when it adds its family (a family is ✓ or ⊘, never both),
    // FOLDED: the card's own id and every anchor the menu builder found naming the card's family there
    // (SidePanelCardPick::twinFamilyAnchors). Empty ids are left out.
    //   pick    - the line (any kind: only a ForkFamily line has names).
    //   returns - the folded ids.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::vector<std::wstring> SidePanelCardPickTwinFamilyIds(const SidePanelCardPick& pick)
    {
        std::vector<std::wstring> ids;
        if (pick.kind != SidePanelCardPickKind::ForkFamily)
        {
            return ids;
        }
        if (!pick.value.empty())
        {
            ids.push_back(SidePanelFoldId(pick.value));
        }
        for (const auto& anchor : pick.twinFamilyAnchors)
        {
            if (!anchor.empty())
            {
                ids.push_back(SidePanelFoldId(anchor));
            }
        }
        return ids;
    }

    // What a click on a line of the card's (or the tab's) Filter menu did to the record.
    enum class SidePanelCardPickOutcome : uint8_t
    {
        Nothing, // the line names nothing a filter can hold: the record is untouched
        Added, // the pick was not in the filter: it is now, and applies (a folder picked again with its other choice counts)
        SwitchedOn, // the pick was in the filter but off (its chip dimmed, or the row paused): it applies now
        Removed, // the pick applied: the click took it out — that one pick; every other pick stays
    };

    // A click on a line of the card's or the tab's Filter menu — the user's "appending themselves to existing filter"
    // (2026-11-28): the line's pick JOINS the filter, whatever it holds; every other pick, every other chip's switch and the
    // typed text (not part of the record) stay. A pick in effect is taken out instead, and a pick that is in the filter but
    // off is switched on. Whatever it adds or switches on is switched on and resumes a paused row (the user's "A pick
    // resumes"): done here, because a re-pick of a dimmed pick adds nothing that SidePanelFiltersAfterPick could see.
    //   filters - the record to edit (left normalized).
    //   pick    - the line clicked.
    //   returns - what happened; on Nothing the record is untouched.
    //   throws  - std::bad_alloc (the record may then be part-edited: the caller edits a copy and keeps the old one on a
    //             throw, as TerminalPage::_SidePanelApplyCardFilterPick does).
    [[nodiscard]] inline SidePanelCardPickOutcome SidePanelApplyCardPick(SidePanelFilters& filters, const SidePanelCardPick& pick)
    {
        const SidePanelFilters only = SidePanelFiltersForCardPick(pick);
        if (!SidePanelFiltersActive(only))
        {
            return SidePanelCardPickOutcome::Nothing;
        }
        if (pick.negated)
        {
            // A LEAVE OUT line (SIDE_PANEL.md §2l "NOT: leave out"): the same three states and the same rules as a ✓ line,
            // on the record's ⊘ twin — in effect: taken out; picked but off: switched on; not picked: added, and its ✓ twin
            // taken out (a value is ✓ or ⊘, never both). Every other pick, switch and the typed text stay.
            if (SidePanelCardPickApplies(filters, pick))
            {
                switch (pick.kind)
                {
                case SidePanelCardPickKind::Folder:
                {
                    const size_t at = SidePanelCardPickNotFolderIndex(filters, only);
                    filters.notFolders.erase(filters.notFolders.begin() + static_cast<std::ptrdiff_t>(at)); // Applies found it
                    break;
                }
                case SidePanelCardPickKind::Tag:
                    (void)SidePanelEraseTag(filters.notTags, FoldTagName(only.notTags.front()));
                    break;
                case SidePanelCardPickKind::Untagged:
                    filters.notUntagged = false;
                    break;
                case SidePanelCardPickKind::Branch:
                    std::erase(filters.notBranches, only.notBranches.front());
                    break;
                case SidePanelCardPickKind::ForkFamily:
                {
                    const std::vector<std::wstring> ids = SidePanelCardPickFamilyIds(pick);
                    std::erase_if(filters.notForkFamiliesOf, [&](const std::wstring& anchor) { return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end(); });
                    break;
                }
                case SidePanelCardPickKind::QueueState:
                    filters.notQueueStates &= ~only.notQueueStates;
                    break;
                case SidePanelCardPickKind::State:
                default:
                    filters.notStates &= ~only.notStates;
                    break;
                }
                filters = NormalizeSidePanelFilters(filters);
                return SidePanelCardPickOutcome::Removed;
            }
            const bool notPicked = SidePanelCardPickPicked(filters, pick);
            if (!notPicked)
            {
                switch (pick.kind)
                {
                case SidePanelCardPickKind::Folder:
                    // A ⊘ folder held with its OTHER choice takes this one in its place, and the folder's ✓ goes (by key).
                    (void)SidePanelAddNotFolderFilter(filters, only.notFolders.front().path, only.notFolders.front().includeSubfolders);
                    break;
                case SidePanelCardPickKind::Tag:
                    filters.notTags.push_back(only.notTags.front());
                    (void)SidePanelEraseTag(filters.tags, FoldTagName(only.notTags.front()));
                    break;
                case SidePanelCardPickKind::Untagged:
                    filters.notUntagged = true;
                    filters.untagged = false;
                    break;
                case SidePanelCardPickKind::Branch:
                    filters.notBranches.push_back(only.notBranches.front());
                    std::erase(filters.branches, only.notBranches.front());
                    break;
                case SidePanelCardPickKind::ForkFamily:
                {
                    filters.notForkFamiliesOf.push_back(only.notForkFamiliesOf.front()); // the card's own id
                    // The family's ✓ anchors go: the card's id and every ✓ anchor the builder found naming its family.
                    const std::vector<std::wstring> ids = SidePanelCardPickTwinFamilyIds(pick);
                    std::erase_if(filters.forkFamiliesOf, [&](const std::wstring& anchor) { return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end(); });
                    break;
                }
                case SidePanelCardPickKind::QueueState:
                    filters.notQueueStates |= only.notQueueStates;
                    filters.queueStates &= ~only.notQueueStates;
                    break;
                case SidePanelCardPickKind::State:
                default:
                    filters.notStates |= only.notStates;
                    filters.states &= ~only.notStates;
                    break;
                }
            }
            // A PICK APPLIES: its own chip on — a ⊘ folder's own switch, else its facet's — and a paused row resumed.
            if (pick.kind == SidePanelCardPickKind::Folder)
            {
                if (const size_t at = SidePanelCardPickNotFolderIndex(filters, only); at != SIZE_MAX)
                {
                    filters.notFolders[at].off = false;
                }
            }
            else
            {
                filters.offFacets &= ~SidePanelFacetBit(SidePanelCardPickFacetOf(pick));
            }
            filters.paused = false;
            filters = NormalizeSidePanelFilters(filters);
            return notPicked ? SidePanelCardPickOutcome::SwitchedOn : SidePanelCardPickOutcome::Added;
        }
        if (SidePanelCardPickApplies(filters, pick))
        {
            // TAKE IT OUT: this one pick alone. The facet's other picks keep their chip and its switch; a facet left with no
            // pick loses its switch when the record is normalized (a pick made there later starts on).
            switch (pick.kind)
            {
            case SidePanelCardPickKind::Folder:
            {
                const size_t at = SidePanelCardPickFolderIndex(filters, only);
                filters.folders.erase(filters.folders.begin() + static_cast<std::ptrdiff_t>(at)); // Applies found it
                break;
            }
            case SidePanelCardPickKind::Tag:
            {
                const std::wstring folded = FoldTagName(only.tags.front());
                std::erase_if(filters.tags, [&](const std::wstring& t) { return FoldTagName(t) == folded; });
                break;
            }
            case SidePanelCardPickKind::Untagged:
                filters.untagged = false;
                break;
            case SidePanelCardPickKind::Branch:
                std::erase(filters.branches, only.branches.front());
                break;
            case SidePanelCardPickKind::ForkFamily:
            {
                // Every id the family goes by: a family named twice goes in one click (SidePanelCardPick::familyAnchors).
                const std::vector<std::wstring> ids = SidePanelCardPickFamilyIds(pick);
                std::erase_if(filters.forkFamiliesOf, [&](const std::wstring& anchor) { return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end(); });
                break;
            }
            case SidePanelCardPickKind::QueueState:
                filters.queueStates &= ~only.queueStates;
                break;
            case SidePanelCardPickKind::State:
            default:
                filters.states &= ~only.states;
                break;
            }
            filters = NormalizeSidePanelFilters(filters);
            return SidePanelCardPickOutcome::Removed;
        }
        const bool picked = SidePanelCardPickPicked(filters, pick);
        if (!picked)
        {
            // ADD the pick beside what is there — in the facet's OR (a second state, folder, tag, branch or family widens it).
            // Its ⊘ twin goes with it (SIDE_PANEL.md §2l "NOT: leave out": a value is ✓ or ⊘, never both).
            switch (pick.kind)
            {
            case SidePanelCardPickKind::Folder:
                // A folder held with its OTHER choice takes this one in its place (one folder is one pick: the record keeps
                // each folder once), as the funnel's folder card does; the call also switches its chip on and resumes, and
                // takes the folder's ⊘ out.
                (void)SidePanelAddFolderFilter(filters, only.folders.front().path, only.folders.front().includeSubfolders);
                break;
            case SidePanelCardPickKind::Tag:
                filters.tags.push_back(only.tags.front());
                (void)SidePanelEraseTag(filters.notTags, FoldTagName(only.tags.front()));
                break;
            case SidePanelCardPickKind::Untagged:
                filters.untagged = true;
                filters.notUntagged = false;
                break;
            case SidePanelCardPickKind::Branch:
                filters.branches.push_back(only.branches.front());
                std::erase(filters.notBranches, only.branches.front());
                break;
            case SidePanelCardPickKind::ForkFamily:
            {
                filters.forkFamiliesOf.push_back(only.forkFamiliesOf.front()); // the card's own id
                // The family's ⊘ anchors go: the card's id and every ⊘ anchor the builder found naming its family.
                const std::vector<std::wstring> ids = SidePanelCardPickTwinFamilyIds(pick);
                std::erase_if(filters.notForkFamiliesOf, [&](const std::wstring& anchor) { return std::find(ids.begin(), ids.end(), SidePanelFoldId(anchor)) != ids.end(); });
                break;
            }
            case SidePanelCardPickKind::QueueState:
                filters.queueStates |= only.queueStates;
                filters.notQueueStates &= ~only.queueStates;
                break;
            case SidePanelCardPickKind::State:
            default:
                filters.states |= only.states;
                filters.notStates &= ~only.states;
                break;
            }
        }
        // A PICK APPLIES: its own chip on — a folder's own switch, else its facet's — and a paused row resumed, whether it
        // was just added or was there, dimmed.
        if (pick.kind == SidePanelCardPickKind::Folder)
        {
            if (const size_t at = SidePanelCardPickFolderIndex(filters, only); at != SIZE_MAX)
            {
                filters.folders[at].off = false;
            }
        }
        else
        {
            filters.offFacets &= ~SidePanelFacetBit(SidePanelCardPickFacetOf(pick));
        }
        filters.paused = false;
        filters = NormalizeSidePanelFilters(filters);
        return picked ? SidePanelCardPickOutcome::SwitchedOn : SidePanelCardPickOutcome::Added;
    }

    // The pick a click on the FOLDER LINE ITSELF makes — the line that opens the Folder submenu (the user's request of
    // 2026-11-14: "If i click Folder -> then i should get the full working dir opened, i dont have to go to -> items", and
    // their pick the same day, from mockups: "Folder + subfolders"). The card's OWN folder — the first level, its full
    // working folder — WITH every folder under it: the very pick of the submenu's first line, so the Folder line and that
    // first line are checked together (SidePanelCardPickApplies), and a click on either takes that folder out of the filter
    // (since 2026-11-28 the click ADDS the folder beside the other filters: SidePanelApplyCardPick). Resting on the line
    // still opens the submenu, for the folders above it and "exactly".
    //   levels  - the Folder submenu's lines (SidePanelFolderLevels), nearest first.
    //   returns - the pick; with no level, a Folder pick that names nothing (SidePanelApplyCardPick then changes nothing).
    //   throws  - std::bad_alloc (the path's copy).
    [[nodiscard]] inline SidePanelCardPick SidePanelFolderLinePick(const std::vector<std::wstring>& levels)
    {
        SidePanelCardPick pick;
        pick.kind = SidePanelCardPickKind::Folder;
        pick.includeSubfolders = true; // the user's pick, and the folder filter's default everywhere (the folder card's check box)
        if (!levels.empty())
        {
            pick.value = levels.front(); // the card's own folder: SidePanelFolderLevels lists it first
        }
        return pick;
    }

    // ===== The TAB menu's Filter (SIDE_PANEL.md §2l "The tab menu's Filter") ============================================
    // The user's request of 2026-11-14: "The filter, support that for the top tabs bar right click menu context, place below
    // Tags. The filter from top bar works exactly like filter in card sidemenu menu items." So a tab's right-click menu holds
    // the same Filter line, under Tags, with the same lines and the same rules, for the session of the right-clicked tab.
    // Their pick the same day (mockups) for a panel that cannot show its cards when the line is picked — collapsed, or
    // covered by the AI search view: "Show the result" — the pick expands the panel and switches the AI view back to the
    // cards, unless the AI box holds a request the user has not sent (the view then stays: switching it off would turn that
    // text into the filter box's text — the box keeps its text both ways —, so the cards would be filtered by the words of
    // a request nobody sent, and the request would be gone from the AI line. Under the 11-14 "start over" the pick also
    // emptied the box; since 2026-11-28 a pick ADDS and keeps the typed text, which is exactly why that text must not
    // become a filter by accident). And on 2026-11-28 "Also tab menu context filter should be fixed": a tab menu's line
    // adds its pick to the filter as a card menu's does (SidePanelApplyCardPick, shared).

    // Which menu a line of the Filter menu sits in. Plain data: a line captures it by value and hands it to the page with its
    // pick, so the page names the menu in the nav trail and knows whether to bring the cards on screen.
    enum class SidePanelFilterMenu : uint8_t
    {
        Card, // a side panel SESSION card's right-click menu (the shared session menu's afterTags hook)
        Tab, // a tab's right-click menu in the tab strip (Tab::AgentFilterSubMenu, filled at every open)
    };

    // The menu's name in the [nav] trail and in a failure's log line: "card menu" or "tab menu" (a card menu's line reads
    // "sidepanel filter card menu: add ..." — "card menu" is the name its lines carried before this enum existed).
    //   menu    - the menu.
    //   returns - a static string (never empty).
    //   throws  - nothing.
    [[nodiscard]] constexpr std::wstring_view SidePanelFilterMenuName(SidePanelFilterMenu menu) noexcept
    {
        return menu == SidePanelFilterMenu::Tab ? std::wstring_view{ L"tab menu" } : std::wstring_view{ L"card menu" };
    }

    // The UI Automation id of the menu's Filter line, which is also the STEM of its lines' ids ("<stem>.folder",
    // "<stem>.folder.<N>", "<stem>.folder.exact", "<stem>.state", "<stem>.queue", "<stem>.tag.<folded name>", "<stem>.untagged",
    // "<stem>.branch", "<stem>.family", "<stem>.pause", "<stem>.clear"; E2E_TESTING.md §6.3). A card's menu keeps the ids it
    // had ("am.side.cardFilter"); a tab's is "am.tabmenu.filter". ⚠ The e2e driver finds the lines by these ids: add a stem,
    // never rename one.
    //   menu    - the menu.
    //   returns - a static string (never empty).
    //   throws  - nothing.
    [[nodiscard]] constexpr std::wstring_view SidePanelFilterMenuAutomationStem(SidePanelFilterMenu menu) noexcept
    {
        return menu == SidePanelFilterMenu::Tab ? std::wstring_view{ L"am.tabmenu.filter" } : std::wstring_view{ L"am.side.cardFilter" };
    }

    // What the side panel must do so that a Filter line picked from a TAB's menu shows its result (the user's "Show the
    // result"). The caller applies the pick FIRST, then this — so a list update the pick owes is paid once, by the expand or
    // the AI view's close, on the list as it then is.
    struct SidePanelTabMenuReveal
    {
        bool leaveAiView{ false }; // switch the AI search view back to the session cards (the AI mode off, as its toggle would)
        bool aiViewKept{ false }; // the AI view stays: its box holds a request the user has not sent (the caller logs why)
        bool expand{ false }; // expand the collapsed panel (as its strip's chevron would) — also when the AI view stays
    };

    // Decide SidePanelTabMenuReveal for the panel as it is when the pick runs.
    //   collapsed - the panel is collapsed to its strip.
    //   aiMode    - the AI search view covers the card list.
    //   aiBoxText - the filter box's text, which in AI mode is the request line; read only when aiMode is true. Blanks alone
    //               are no request: switching the view off keeps them in the box, where they filter nothing.
    //   returns   - what to do: never leaveAiView and aiViewKept together; both false out of AI mode; expand == collapsed.
    //   throws    - nothing.
    [[nodiscard]] inline SidePanelTabMenuReveal SidePanelRevealForTabMenuPick(bool collapsed, bool aiMode, std::wstring_view aiBoxText) noexcept
    {
        SidePanelTabMenuReveal reveal;
        reveal.expand = collapsed;
        if (aiMode)
        {
            const bool holdsRequest = std::any_of(aiBoxText.begin(), aiBoxText.end(), [](wchar_t c) { return !std::iswspace(static_cast<wint_t>(c)); });
            reveal.leaveAiView = !holdsRequest;
            reveal.aiViewKept = holdsRequest;
        }
        return reveal;
    }

    // ===== By Folder's PICK HISTORY and its hover SUBMENU (SIDE_PANEL.md §2l "The By Folder submenu") =====================
    // The user's request of 2026-11-10: "keep By Folder AS IS, clickable, but when hovered have a submenu with / Pick / --- /
    // <each line is an item we picked, repicking moves to top>". Their picks the same day (design-ask with mockups):
    //   - a folder line TOGGLES: ✓ marks a folder that filters this window now; a click on an unchecked line turns it on, a
    //     click on a ✓ line turns it off; the submenu stays open, and its lines keep their place while it is open;
    //   - ONE LIST FOR THE APP: every window's submenu shows the same folders, the last picked anywhere on top, kept across
    //     restarts (the profile's filter-folders.json, Persistence.h RememberFilterFolderPicks); each window still filters on
    //     its own — the ✓ marks follow the window's record, never the history.
    // A history entry is a pick as it was made: the folder and its Include-subfolders choice (the record's own folder type).

    // How many picks the history keeps; the oldest falls off past it. Ten folder lines keep the submenu a glance, and the
    // folder card's FOLDERS YOUR SESSIONS WORK IN still lists every folder of the fleet.
    inline constexpr size_t kSidePanelFolderHistoryMax = 10;

    // The pick history normalized: each path trimmed (TrimFolderPath), only absolute folders, unique by NormDirKey (the first
    // entry — the most recent pick — and its spelling and choice kept), at most `cap` entries. What the loader returns, so a
    // hand-edited file can never list a line the submenu could not turn on.
    //   history - the entries, most recent first (as read or edited).
    //   cap     - the most entries kept (kSidePanelFolderHistoryMax by default; 0 keeps none, SIZE_MAX keeps all).
    //   returns - the normalized copy.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::vector<SidePanelFolderFilter> NormalizeSidePanelFolderHistory(const std::vector<SidePanelFolderFilter>& history, size_t cap = kSidePanelFolderHistoryMax)
    {
        std::vector<SidePanelFolderFilter> out;
        std::vector<std::wstring> keys;
        for (const auto& entry : history)
        {
            if (out.size() >= cap)
            {
                break;
            }
            std::wstring path = TrimFolderPath(entry.path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            std::wstring key = NormDirKey(path);
            if (std::find(keys.begin(), keys.end(), key) != keys.end())
            {
                continue; // an older entry of a folder already listed: the newer pick stands for it
            }
            keys.push_back(std::move(key));
            out.push_back(SidePanelFolderFilter{ std::move(path), entry.includeSubfolders });
        }
        return out;
    }

    // The history after `picks`: each pick goes to the TOP in its own spelling and with its own choice — a folder already
    // listed, in any spelling, moves up (the user's "repicking moves to top") — and the first pick ends first. With
    // `onlyMissing`, a pick whose folder the history already lists changes nothing: the seeding of a window's own filters
    // (they filter now, so the submenu must list them, but opening it must not reorder the list every time). Normalized
    // and cut to `cap` afterwards, so the oldest picks fall off.
    //   history     - the current history, most recent first (normalized here too: the caller may pass what it read).
    //   picks       - the folders picked, most recent first (a path that is not an absolute folder is skipped).
    //   onlyMissing - add only the folders the history does not list yet, leaving every listed one where it is.
    //   cap         - as NormalizeSidePanelFolderHistory.
    //   returns     - the new history.
    //   throws      - std::bad_alloc.
    [[nodiscard]] inline std::vector<SidePanelFolderFilter> SidePanelFolderHistoryAfterPicks(const std::vector<SidePanelFolderFilter>& history,
                                                                                            const std::vector<SidePanelFolderFilter>& picks,
                                                                                            bool onlyMissing,
                                                                                            size_t cap = kSidePanelFolderHistoryMax)
    {
        // Uncapped while the picks go in: a pick of the 11th folder must find (and move) it, never add a second copy.
        std::vector<SidePanelFolderFilter> out = NormalizeSidePanelFolderHistory(history, SIZE_MAX);
        // "Already listed" for onlyMissing is judged against the history as it CAME, so two picks of one folder in one call
        // resolve like any other repick (the first pick wins) instead of the second being skipped as "listed".
        std::vector<std::wstring> listedBefore;
        listedBefore.reserve(out.size());
        for (const auto& entry : out)
        {
            listedBefore.push_back(NormDirKey(entry.path));
        }
        // From the last pick to the first, each put on top: the first pick ends first.
        for (auto it = picks.rbegin(); it != picks.rend(); ++it)
        {
            std::wstring path = TrimFolderPath(it->path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            const std::wstring key = NormDirKey(path);
            if (onlyMissing && std::find(listedBefore.begin(), listedBefore.end(), key) != listedBefore.end())
            {
                continue;
            }
            const auto found = std::find_if(out.begin(), out.end(), [&](const SidePanelFolderFilter& entry) { return NormDirKey(entry.path) == key; });
            if (found != out.end())
            {
                out.erase(found);
            }
            out.insert(out.begin(), SidePanelFolderFilter{ std::move(path), it->includeSubfolders });
        }
        return NormalizeSidePanelFolderHistory(out, cap);
    }

    // The history as filter-folders.json's "folders" array — [{"path":…,"subfolders":…}, …], most recent first: the window
    // record's own folder objects (SidePanelFiltersToJson), so one shape describes a picked folder in every file.
    //   history - the history (written as given: normalize first when it may be raw).
    //   returns - the array.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline json::Value SidePanelFolderHistoryToJson(const std::vector<SidePanelFolderFilter>& history)
    {
        json::Value arr = json::Value::MkArr();
        for (const auto& entry : history)
        {
            json::Value f = json::Value::MkObj();
            f.Set(L"path", json::Value::MkStr(entry.path));
            f.Set(L"subfolders", json::Value::MkBool(entry.includeSubfolders));
            arr.Push(std::move(f));
        }
        return arr;
    }

    // The history from filter-folders.json's "folders" array, normalized (NormalizeSidePanelFolderHistory). Tolerant: a
    // non-object entry, a missing or relative path and a duplicate are dropped; a non-bool "subfolders" reads as the default
    // (included, the user's pick for every folder); anything but an array reads as an empty history.
    //   arr     - the array.
    //   returns - the history, most recent first.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::vector<SidePanelFolderFilter> SidePanelFolderHistoryFromJson(const json::Value& arr)
    {
        std::vector<SidePanelFolderFilter> raw;
        if (arr.type != json::Value::Type::Arr)
        {
            return raw;
        }
        for (const auto& f : arr.arr)
        {
            if (f.type != json::Value::Type::Obj)
            {
                continue;
            }
            raw.push_back(SidePanelFolderFilter{ f.StrAt(L"path"), f.BoolAt(L"subfolders", true) });
        }
        return NormalizeSidePanelFolderHistory(raw);
    }

    // One FOLDER LINE of By Folder's submenu: a folder of the history (or of the window's record), as THIS window shows it.
    struct SidePanelFolderMenuLine
    {
        std::wstring path; // the folder: the record's spelling while checked, else the history's
        std::wstring key; // NormDirKey(path): what the record, the history and the sessions are matched by
        bool includeSubfolders{ true }; // the choice the line shows and a click on it adds: the window's own while checked (or ⊘), else the last pick's
        bool checked{ false }; // the window's record filters by this folder now (the line's ✓)
        // The window's record LEAVES THIS FOLDER OUT now (⊘ By Folder — SIDE_PANEL.md §2l "NOT: leave out"): the line's check
        // column shows ⊘ and its ⊘ button is lit. Never together with `checked` (a folder is ✓ or ⊘, never both).
        bool negated{ false };
        bool operator==(const SidePanelFolderMenuLine&) const = default;
    };

    // Bring one line up to date with the window's record: checked while the record holds its folder (by key), and then in
    // the record's spelling and choice; an unchecked line keeps the spelling and choice it had, so a folder turned off from
    // the submenu turns back on exactly as it was (the lines keep their place while the submenu is open, and are rebuilt
    // from the history only at the next open).
    //   line    - the line to update (its key must be NormDirKey of its path).
    //   filters - the window's record.
    //   returns - true when the line's WORDS change (its spelling or its choice moved): the caller rewrites its label. A
    //             check that merely flips returns false (the check column is rewritten by the caller anyway).
    //   throws  - std::bad_alloc.
    inline bool SidePanelSyncFolderMenuLine(SidePanelFolderMenuLine& line, const SidePanelFilters& filters)
    {
        for (const auto& folder : filters.folders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || NormDirKey(path) != line.key)
            {
                continue;
            }
            const bool wordsMoved = path != line.path || folder.includeSubfolders != line.includeSubfolders;
            line.checked = true;
            line.negated = false;
            line.path = std::move(path);
            line.includeSubfolders = folder.includeSubfolders;
            return wordsMoved;
        }
        // ⊘ By Folder (SIDE_PANEL.md §2l "NOT: leave out"): a folder the record leaves out shows ⊘, in the ⊘ pick's spelling
        // and choice — so its ⊘ click takes out exactly that pick, and a ✓ click picks the folder as it was left out.
        for (const auto& folder : filters.notFolders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || NormDirKey(path) != line.key)
            {
                continue;
            }
            const bool wordsMoved = path != line.path || folder.includeSubfolders != line.includeSubfolders;
            line.checked = false;
            line.negated = true;
            line.path = std::move(path);
            line.includeSubfolders = folder.includeSubfolders;
            return wordsMoved;
        }
        line.checked = false;
        line.negated = false;
        return false;
    }

    // The submenu's folder lines, top to bottom: first every folder of the window's record that the history does not list (a
    // pick an older build made, or one the cap pushed out — it filters now, so it is listed, checked, on top, in the record's
    // order), then the history in its order (most recent pick first), each brought up to date with the record
    // (SidePanelSyncFolderMenuLine: checked, in the record's spelling and choice, while the record holds it).
    //   history - the pick history, most recent first (normalized here: a relative path or a duplicate is skipped).
    //   filters - the window's record.
    //   returns - the lines (empty when nothing was ever picked and nothing filters).
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::vector<SidePanelFolderMenuLine> SidePanelFolderMenuLines(const std::vector<SidePanelFolderFilter>& history, const SidePanelFilters& filters)
    {
        const std::vector<SidePanelFolderFilter> listed = NormalizeSidePanelFolderHistory(history, SIZE_MAX);
        std::vector<std::wstring> listedKeys;
        listedKeys.reserve(listed.size());
        for (const auto& entry : listed)
        {
            listedKeys.push_back(NormDirKey(entry.path));
        }
        std::vector<SidePanelFolderMenuLine> lines;
        std::vector<std::wstring> shownKeys; // every key a line already stands for (the record is unique by key once normalized; a raw one may not be)
        for (const auto& folder : filters.folders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            std::wstring key = NormDirKey(path);
            if (std::find(listedKeys.begin(), listedKeys.end(), key) != listedKeys.end() || std::find(shownKeys.begin(), shownKeys.end(), key) != shownKeys.end())
            {
                continue; // the history's line stands for it (checked below), or a duplicate of the record
            }
            shownKeys.push_back(key);
            lines.push_back(SidePanelFolderMenuLine{ std::move(path), std::move(key), folder.includeSubfolders, true });
        }
        // Then every folder the record LEAVES OUT that the history does not list (a ⊘ made from a card's menu — "Not in
        // <folder>" — is no pick of the history): it narrows the list now, so it is listed too, ⊘, under the checked ones.
        for (const auto& folder : filters.notFolders)
        {
            std::wstring path = TrimFolderPath(folder.path);
            if (path.empty() || !IsAbsoluteFolderPath(path))
            {
                continue;
            }
            std::wstring key = NormDirKey(path);
            if (std::find(listedKeys.begin(), listedKeys.end(), key) != listedKeys.end() || std::find(shownKeys.begin(), shownKeys.end(), key) != shownKeys.end())
            {
                continue; // the history's line stands for it (marked ⊘ below), or a duplicate of the record
            }
            shownKeys.push_back(key);
            SidePanelFolderMenuLine line{ std::move(path), std::move(key), folder.includeSubfolders, false };
            line.negated = true;
            lines.push_back(std::move(line));
        }
        for (size_t i = 0; i < listed.size(); ++i)
        {
            SidePanelFolderMenuLine line{ listed[i].path, listedKeys[i], listed[i].includeSubfolders, false };
            (void)SidePanelSyncFolderMenuLine(line, filters); // the words are new anyway: nothing to rewrite yet
            lines.push_back(std::move(line));
        }
        return lines;
    }

    // The words of a folder line: the folder's leaf, then " (exactly)" when its subfolders are not included — what a folder
    // chip of the chips row says for the same pick (SidePanelFilterChips), so the line and the chip read alike.
    //   path              - the folder (a display spelling).
    //   includeSubfolders - the line's choice.
    //   returns           - the words.
    //   throws            - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelFolderLineName(const std::wstring& path, bool includeSubfolders)
    {
        return SidePanelFolderLeaf(path) + (includeSubfolders ? L"" : L" (exactly)");
    }

    // Does a folder line keep a session? The matcher's own rule for one picked folder (SidePanelFilterMatcher::_FolderOk): the
    // folder covers the session's working folder or its inferred one, with or without its subfolders by the line's choice —
    // so a line's count is exactly what turning it on would add.
    //   line    - the line (its key and choice).
    //   facts   - the session's facts; BOTH folder keys must be filled, whatever the record holds (the panel fills them only
    //             while By Folder has a pick, so the submenu's census fills them itself).
    //   returns - true when the line's folder keeps the session.
    //   throws  - nothing.
    [[nodiscard]] inline bool SidePanelFolderLineCovers(const SidePanelFolderMenuLine& line, const SidePanelFilterFacts& facts) noexcept
    {
        return FolderKeyCovers(line.key, facts.launchKey, line.includeSubfolders) || FolderKeyCovers(line.key, facts.inferredKey, line.includeSubfolders);
    }

    // Drop a folder from By Folder by its key — a ✓ line's click in the submenu (a chip's ✕ drops by index instead).
    //   filters - the record to edit.
    //   rawPath - the folder, in any spelling (trimmed and matched by NormDirKey).
    //   returns - true when a folder was dropped; false when the record does not hold it.
    //   throws  - std::bad_alloc.
    inline bool SidePanelRemoveFolderFilter(SidePanelFilters& filters, std::wstring_view rawPath)
    {
        const std::wstring path = TrimFolderPath(rawPath);
        if (path.empty())
        {
            return false;
        }
        const std::wstring key = NormDirKey(path);
        const auto it = std::find_if(filters.folders.begin(), filters.folders.end(), [&](const SidePanelFolderFilter& folder) {
            const std::wstring own = TrimFolderPath(folder.path);
            return !own.empty() && NormDirKey(own) == key;
        });
        if (it == filters.folders.end())
        {
            return false;
        }
        filters.folders.erase(it);
        return true;
    }

    // A click on a folder line of the submenu: judged against the record AS IT IS NOW (by the line's folder), never against
    // the check drawn when the line was built — a held folder leaves the record, a missing one joins it with the line's choice.
    //   filters  - the record to edit.
    //   line     - the line clicked.
    //   turnedOn - receives true when the folder joined the record (the caller then records the pick in the history: the
    //              user's "repicking moves to top"); false for a folder turned off or nothing changed.
    //   returns  - true when the record changed.
    //   throws   - std::bad_alloc.
    inline bool SidePanelToggleFolderLine(SidePanelFilters& filters, const SidePanelFolderMenuLine& line, bool& turnedOn)
    {
        turnedOn = false;
        // The line's key when it has one (SidePanelFolderMenuLines fills it), else its path's: a line made by hand still toggles.
        const std::wstring key = line.key.empty() ? NormDirKey(TrimFolderPath(line.path)) : line.key;
        const bool held = std::any_of(filters.folders.begin(), filters.folders.end(), [&](const SidePanelFolderFilter& folder) {
            const std::wstring own = TrimFolderPath(folder.path);
            return !own.empty() && NormDirKey(own) == key;
        });
        if (held)
        {
            return SidePanelRemoveFolderFilter(filters, line.path);
        }
        // A folder that is ⊘ joins too: the add takes its ⊘ out (a folder is ✓ or ⊘, never both).
        if (!SidePanelAddFolderFilter(filters, line.path, line.includeSubfolders))
        {
            return false; // not an absolute folder: nothing to add
        }
        turnedOn = true;
        return true;
    }

    // A click on a folder line's ⊘ in the submenu (SIDE_PANEL.md §2l "NOT: leave out"): judged against the record AS IT IS
    // NOW, like the line's own click — a folder left out comes back (its ⊘ dropped), any other is left out with the line's
    // choice (its ✓ dropped, if it had one).
    //   filters - the record to edit.
    //   line    - the line whose ⊘ was clicked.
    //   leftOut - receives true when the folder was left out now; false when its ⊘ was dropped or nothing changed.
    //   returns - true when the record changed.
    //   throws  - std::bad_alloc.
    inline bool SidePanelToggleNotFolderLine(SidePanelFilters& filters, const SidePanelFolderMenuLine& line, bool& leftOut)
    {
        leftOut = false;
        const std::wstring key = line.key.empty() ? NormDirKey(TrimFolderPath(line.path)) : line.key;
        if (key.empty())
        {
            return false;
        }
        if (SidePanelEraseFolderKey(filters.notFolders, key))
        {
            return true; // it was left out: back in the list
        }
        if (!SidePanelAddNotFolderFilter(filters, line.path, line.includeSubfolders))
        {
            return false; // not an absolute folder: nothing to leave out
        }
        leftOut = true;
        return true;
    }
}
