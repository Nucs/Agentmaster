// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the side panel's BY QUEUE filters and the queue's MARK on a card (SIDE_PANEL.md §2l "By Queue"): what the
// filters judge a session's Prompt Queue by, the words and signs every surface shows it with, and the mark's tooltip.
//
// The user's request of 2026-12-25: "I want filters about queue, suggest via html questions". Their picks the same day, from
// live mockups:
//   - WHICH: "Queued", "On hold", "Failed prompt", "On its way", "All sent", "Runner paused", and in their own words "Add 0/1/2
//     queued items ... sub to Queued i guess" — then "A line per number" under Queued (0 · 1 · 2 · 3 or more);
//   - WHERE: "A By Queue section" of the funnel's panel, right under By State;
//   - ON A CARD: "A mark and a number";
//   - ELSEWHERE: "Counts line + right-click menus": a circle for the queued sessions on the counts line, and a Queue line in a
//     card's and a tab's Filter menu.
//
// TWO FILTERS IN ONE SECTION, because they answer two questions:
//   - HOW MANY prompts wait (SidePanelQueuedChoice): every session is in exactly one of 0 · 1 · 2 · 3 or more. "Queued" is no
//     value of its own: it is the three that are not 0, picked and dropped together;
//   - HOW IT GOES (SidePanelQueueStateChoice): on hold · on its way · failed prompt · all sent · runner paused. A session can be
//     in SEVERAL (its last prompt failed, two more are on hold behind it, and that failure paused its runner) or in none.
// Picks of one question widen the list (OR); the two questions narrow it together (AND), as every two filters do: "on hold" and
// "2" list the sessions with two prompts waiting that nobody sends. Each has its ⊘, its chip and its switch
// (SidePanelFacet::Queued / QueueState and their Not twins, SidePanelFilters.h).
//
// What is ON HOLD and what is ON ITS WAY is WhyQueueHolds' verdict (QueueGlance.h): whatever goes on by itself is on its way.
//
// Pure: no WinRT, no XAML, no IO. The app draws it (TerminalPage.AgentSidePanel.cpp); TestSidePanelQueue pins it.

#pragma once

#include <bit> // std::popcount — how many numbers are picked
#include <cstddef>
#include <cstdint>
#include <iterator> // std::size — the two tables
#include <string>
#include <string_view>

#include "QueueGlance.h" // QueueGlanceFor, WhyQueueHolds and its words

namespace Agentmaster
{
    // ===== HOW MANY prompts wait ========================================================================================

    // One number the By Queue section offers.
    struct SidePanelQueuedChoice
    {
        uint32_t bit; // its bit in SidePanelFilters::queued / notQueued
        uint32_t from; // the number of waiting prompts it stands for; the last entry stands for that many OR MORE
        const wchar_t* label; // the row's words ("1", "3 or more")
        const wchar_t* token; // its word in every id (am.side.filter.queued.<token>) and in the window record. ⚠ Saved records hold it
    };
    // The numbers, smallest first. The last one is open-ended: a queue of seven is one of "3 or more", so a long queue never falls
    // out of every row.
    inline constexpr SidePanelQueuedChoice kSidePanelQueuedChoices[] = {
        { 1u << 0, 0u, L"0", L"0" },
        { 1u << 1, 1u, L"1", L"1" },
        { 1u << 2, 2u, L"2", L"2" },
        { 1u << 3, 3u, L"3 or more", L"3+" },
    };
    // Nothing waits: the one number that Queued leaves out.
    inline constexpr uint32_t kSidePanelQueuedZeroBit = 1u << 0;
    // Every number's bit: a stored mask is cut to it on load, so a bit no row owns can never hide a card. Read from the table, so
    // a number added there cannot be missing here.
    inline constexpr uint32_t kSidePanelAllQueuedBits = []() noexcept {
        uint32_t bits = 0;
        for (const auto& choice : kSidePanelQueuedChoices)
        {
            bits |= choice.bit;
        }
        return bits;
    }();
    // QUEUED — something waits, however much: the row over the numbers, the counts line's circle. Not a value: the three numbers
    // that are not 0, which its click picks or drops together.
    inline constexpr uint32_t kSidePanelSomeQueuedBits = kSidePanelAllQueuedBits & ~kSidePanelQueuedZeroBit;
    static_assert(kSidePanelQueuedChoices[0].from == 0 && kSidePanelQueuedChoices[0].bit == kSidePanelQueuedZeroBit,
                  "the first number must be 0: Queued is every number after it");
    inline constexpr const wchar_t* kSidePanelQueuedLabel = L"Queued"; // the row's words, and the circle's
    inline constexpr const wchar_t* kSidePanelQueuedToken = L"queued"; // its word in every id (am.side.filter.queued, am.side.stats.queued)
    // The app's sign for a queued prompt, as the tab badge shows it (⏳). An emoji: draw it with an emoji font.
    inline constexpr const wchar_t* kSidePanelQueuedGlyph = L"\x23F3";

    // Which number a queue is in.
    //   waiting - how many prompts wait (QueueGlance::waiting).
    //   returns - that number's bit; never 0 (every queue is in exactly one).
    //   throws  - nothing.
    [[nodiscard]] constexpr uint32_t SidePanelQueuedBit(uint32_t waiting) noexcept
    {
        uint32_t bit = kSidePanelQueuedZeroBit;
        for (const auto& choice : kSidePanelQueuedChoices)
        {
            if (waiting >= choice.from)
            {
                bit = choice.bit; // smallest first: the last one reached is the one it is in
            }
        }
        return bit;
    }

    // How the Queued row stands over its numbers: its check column says ✓, – or nothing.
    enum class SidePanelQueuedRowPick : uint8_t
    {
        None, // none of the numbers but 0 is in the set
        Some, // one or two of them: a click on Queued picks the rest
        All, // every one: a click on Queued drops them all
    };

    // How the Queued row stands for a set of numbers.
    //   bits    - SidePanelFilters::queued, or notQueued for its ⊘.
    //   returns - None, Some or All (0's own bit is not read: it is not one of Queued's).
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelQueuedRowPick SidePanelQueuedRowPickOf(uint32_t bits) noexcept
    {
        const uint32_t held = bits & kSidePanelSomeQueuedBits;
        return held == 0 ? SidePanelQueuedRowPick::None : (held == kSidePanelSomeQueuedBits ? SidePanelQueuedRowPick::All : SidePanelQueuedRowPick::Some);
    }

    // How many picks a set of numbers is, for the section's "2 on": Queued picked whole is ONE pick, as it was one click.
    //   bits    - SidePanelFilters::queued or notQueued.
    //   returns - the count.
    //   throws  - nothing.
    [[nodiscard]] constexpr size_t SidePanelQueuedPickCount(uint32_t bits) noexcept
    {
        const bool whole = SidePanelQueuedRowPickOf(bits) == SidePanelQueuedRowPick::All;
        const uint32_t counted = whole ? (bits & kSidePanelQueuedZeroBit) : (bits & kSidePanelAllQueuedBits);
        return static_cast<size_t>(std::popcount(counted)) + (whole ? 1u : 0u);
    }

    // A set of numbers in words: "1", "1 or 2", "2 or more", "0 or 2 or more". A run that reaches the open end reads as one: "2 or
    // 3 or more" would make the reader work out what "2 or more" says.
    //   bits    - the set; a bit no number owns adds nothing.
    //   returns - the words; "" for an empty set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueuedNumbers(uint32_t bits)
    {
        constexpr size_t choices = std::size(kSidePanelQueuedChoices);
        std::wstring parts[choices];
        size_t count = 0;
        for (size_t i = 0; i < choices; ++i)
        {
            const auto& choice = kSidePanelQueuedChoices[i];
            if ((bits & choice.bit) == 0)
            {
                continue;
            }
            const uint32_t upward = kSidePanelAllQueuedBits & ~(choice.bit - 1u); // this number and every one after it
            if (i + 1 < choices && (bits & upward) == upward)
            {
                parts[count++] = std::to_wstring(choice.from) + L" or more";
                break; // it covers all the rest
            }
            parts[count++] = choice.label;
        }
        std::wstring words;
        for (size_t i = 0; i < count; ++i)
        {
            words += i == 0 ? L"" : (i + 1 == count ? L" or " : L", ");
            words += parts[i];
        }
        return words;
    }

    // What a chip calls a set of numbers: "queued" for Queued, else "1 or 2 queued", "2 or more queued", "0 queued".
    //   bits    - SidePanelFilters::queued or notQueued.
    //   returns - the words; "" for an empty set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueuedWords(uint32_t bits)
    {
        bits &= kSidePanelAllQueuedBits;
        if (bits == 0)
        {
            return {};
        }
        if (bits == kSidePanelSomeQueuedBits)
        {
            return kSidePanelQueuedToken;
        }
        return (bits == kSidePanelAllQueuedBits ? std::wstring{ L"any number" } : SidePanelQueuedNumbers(bits)) + L" queued";
    }

    // What a set of numbers means, between "Sessions with " and " waiting in their Prompt Queue": "no prompt", "at least one
    // prompt", "1 prompt", "1 or 2 prompts".
    //   bits    - the set.
    //   returns - the words; "" for an empty set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueuedMeaning(uint32_t bits)
    {
        bits &= kSidePanelAllQueuedBits;
        if (bits == 0)
        {
            return {};
        }
        if (bits == kSidePanelQueuedZeroBit)
        {
            return L"no prompt";
        }
        if (bits == kSidePanelSomeQueuedBits)
        {
            return L"at least one prompt";
        }
        if (bits == kSidePanelAllQueuedBits)
        {
            return L"any number of prompts";
        }
        const std::wstring numbers = SidePanelQueuedNumbers(bits);
        return numbers + (numbers == L"1" ? L" prompt" : L" prompts");
    }

    // ===== HOW IT GOES ==================================================================================================

    inline constexpr uint32_t kSidePanelQueueHoldBit = 1u << 0; // something waits, and nothing sends it until somebody acts (WhyQueueHolds)
    inline constexpr uint32_t kSidePanelQueueWayBit = 1u << 1; // something waits, and it goes by itself
    inline constexpr uint32_t kSidePanelQueueFailedBit = 1u << 2; // the last message there is a queued prompt that did not arrive
    inline constexpr uint32_t kSidePanelQueueSentBit = 1u << 3; // nothing waits, and the last queued prompt was sent
    inline constexpr uint32_t kSidePanelQueuePausedBit = 1u << 4; // its runner is Paused, whatever paused it (a pause that ends by itself too) and whether or not anything waits

    // One status the By Queue section offers.
    struct SidePanelQueueStateChoice
    {
        uint32_t bit; // its bit in SidePanelFilters::queueStates / notQueueStates
        const wchar_t* label; // the panel row's words ("On hold")
        const wchar_t* words; // the same in the middle of a phrase: a chip ("on hold or failed prompt"), a menu's "Queue: on hold"
        const wchar_t* leaveOut; // the words of its line under a menu's Leave out ("Not on hold")
        const wchar_t* token; // its word in every id (am.side.filter.queue.<token>) and in the window record. ⚠ Saved records hold it
        const wchar_t* glyph; // its sign, in the symbol font (Segoe Fluent Icons)
        uint32_t rgb; // the sign's color, 0xRRGGBB
        const wchar_t* means; // what it says about a session, after "Sessions "
    };
    // The statuses, in the panel's order. On hold and On its way are the two halves of Queued; the other three can stand beside them.
    inline constexpr SidePanelQueueStateChoice kSidePanelQueueStateChoices[] = {
        { kSidePanelQueueHoldBit, L"On hold", L"on hold", L"Not on hold", L"hold", L"\xE769", 0xF0C25Au, L"whose next prompt waits until somebody acts: the runner is Paused, a question is open, the tab has not started" },
        { kSidePanelQueueWayBit, L"On its way", L"on its way", L"Not on its way", L"way", L"\xE768", 0x4AA3FFu, L"whose next prompt goes out by itself, after the running turn or within a minute" },
        { kSidePanelQueueFailedBit, L"Failed prompt", L"failed prompt", L"Not with a failed prompt", L"failed", L"\xE711", 0xFF7B72u, L"whose last prompt did not arrive, with nothing sent since" },
        { kSidePanelQueueSentBit, L"All sent", L"all sent", L"Not all sent", L"sent", L"\xE73E", 0x3CB371u, L"whose queued prompts have gone out, with nothing left waiting" },
        { kSidePanelQueuePausedBit, L"Runner paused", L"runner paused", L"Not with the runner paused", L"paused", L"\xE769", 0xA8A8A8u, L"whose Prompt Queue Runner is Paused, with or without a prompt waiting" },
    };
    // Every status's bit: a stored mask is cut to it on load.
    inline constexpr uint32_t kSidePanelAllQueueStateBits = []() noexcept {
        uint32_t bits = 0;
        for (const auto& choice : kSidePanelQueueStateChoices)
        {
            bits |= choice.bit;
        }
        return bits;
    }();

    // The table's entry of one status.
    //   bit     - one kSidePanelQueue…Bit.
    //   returns - its entry (static), or null for a value no entry owns.
    //   throws  - nothing.
    [[nodiscard]] constexpr const SidePanelQueueStateChoice* SidePanelQueueStateChoiceOf(uint32_t bit) noexcept
    {
        for (const auto& choice : kSidePanelQueueStateChoices)
        {
            if (choice.bit == bit)
            {
                return &choice;
            }
        }
        return nullptr;
    }

    // A set of statuses in words, as a chip names them: "on hold or failed prompt".
    //   bits    - SidePanelFilters::queueStates or notQueueStates.
    //   returns - the words, in the panel's order; "" for an empty set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueueStateWords(uint32_t bits)
    {
        std::wstring words;
        for (const auto& choice : kSidePanelQueueStateChoices)
        {
            if ((bits & choice.bit) != 0)
            {
                words += words.empty() ? L"" : L" or ";
                words += choice.words;
            }
        }
        return words;
    }

    // What a set of statuses means, after "Sessions ": "whose last prompt did not arrive, with nothing sent since; or whose …".
    //   bits    - the set.
    //   returns - the words, without a full stop; "" for an empty set.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueueStateMeaning(uint32_t bits)
    {
        std::wstring words;
        for (const auto& choice : kSidePanelQueueStateChoices)
        {
            if ((bits & choice.bit) != 0)
            {
                words += words.empty() ? L"" : L"; or "; // the meanings hold commas of their own
                words += choice.means;
            }
        }
        return words;
    }

    // ===== One session's queue, as the filters and its card see it =======================================================

    // What By Queue judges a session by, and what its card's mark is drawn from.
    struct SidePanelQueueFacts
    {
        uint32_t waiting{ 0 }; // how many prompts wait
        uint32_t states{ 0 }; // the statuses it is in (kSidePanelQueue…Bit); 0 = none: nothing was ever queued there

        // Field by field: a card is drawn again only when these moved.
        bool operator==(const SidePanelQueueFacts&) const = default;
    };

    // A session's queue facts.
    // Runner paused is the session's OWN switch: Pause all does not put every session in it (it puts their waiting prompts on
    // hold). A Codex session has no runner, so it is never in it.
    //   s           - the session, full or a card copy (QueueGlanceFor reads whichever it is).
    //   globalPause - the runner is paused for every session (Scheduler::GlobalPaused). Of a CLOSED session it changes nothing:
    //                 whatever waits there is on hold either way.
    //   returns     - the facts.
    //   throws      - nothing.
    [[nodiscard]] inline SidePanelQueueFacts SidePanelQueueFactsOf(const SessionInfo& s, bool globalPause) noexcept
    {
        const QueueGlance queue = QueueGlanceFor(s);
        SidePanelQueueFacts facts;
        facts.waiting = queue.waiting;
        if (queue.waiting != 0)
        {
            facts.states |= WhyQueueHolds(s, queue, globalPause) == QueueHold::None ? kSidePanelQueueWayBit : kSidePanelQueueHoldBit;
        }
        else if (queue.lastSent)
        {
            facts.states |= kSidePanelQueueSentBit;
        }
        if (queue.lastFailed)
        {
            facts.states |= kSidePanelQueueFailedBit;
        }
        if (s.kind != AgentKind::Codex && s.autorunner.mode == AutorunnerMode::Off)
        {
            facts.states |= kSidePanelQueuePausedBit;
        }
        return facts;
    }

    // The ONE status a card's (or a tab's) Filter menu offers for its session: the most telling one it is in. One line, not up to
    // three: the menu is long, and the funnel has them all. A failure first, for it is the one to act on; then what the waiting
    // prompts do; then the runner's switch, which explains a queue that will stand still.
    //   states  - SidePanelQueueFacts::states.
    //   returns - that status's entry (static); null when the session is in none (the menu then has no Queue line).
    //   throws  - nothing.
    [[nodiscard]] constexpr const SidePanelQueueStateChoice* SidePanelQueueMenuState(uint32_t states) noexcept
    {
        constexpr uint32_t order[] = { kSidePanelQueueFailedBit, kSidePanelQueueHoldBit, kSidePanelQueueWayBit, kSidePanelQueuePausedBit, kSidePanelQueueSentBit };
        for (const uint32_t bit : order)
        {
            if ((states & bit) != 0)
            {
                return SidePanelQueueStateChoiceOf(bit);
            }
        }
        return nullptr;
    }

    // ===== The MARK on a card (the user's "A mark and a number") ==========================================================

    // What the mark at the right end of a card's folder line shows: "✕ failed" when the last prompt did not arrive, then the sign
    // and the number of what waits ("⏳ 2" on its way, "⏸ 2" on hold). Both when both are true, which is the usual case: a failure
    // pauses the runner, and the rest of the queue then waits behind it. A session with neither has no mark at all.
    struct SidePanelQueueMark
    {
        bool failed{ false }; // "✕ failed"
        uint32_t waiting{ 0 }; // the number; 0 = no number
        bool onHold{ false }; // the number's sign: ⏸ (on hold), else ⏳ (on its way)

        // Is there anything to show?
        //   returns - false = the card has no mark (and makes no element for one).
        //   throws  - nothing.
        [[nodiscard]] constexpr bool Shown() const noexcept { return failed || waiting != 0; }
        // Field by field: the mark is drawn again only when it changed.
        bool operator==(const SidePanelQueueMark&) const = default;
    };

    // A session's mark.
    //   facts   - its queue facts.
    //   returns - the mark.
    //   throws  - nothing.
    [[nodiscard]] constexpr SidePanelQueueMark SidePanelQueueMarkOf(const SidePanelQueueFacts& facts) noexcept
    {
        return SidePanelQueueMark{ (facts.states & kSidePanelQueueFailedBit) != 0, facts.waiting, (facts.states & kSidePanelQueueHoldBit) != 0 };
    }

    inline constexpr const wchar_t* kSidePanelQueueFailedWord = L"failed"; // the mark's word after ✕

    // "1 prompt waits" / "3 prompts wait".
    //   waiting - how many.
    //   returns - the words.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueueWaitingWords(uint32_t waiting)
    {
        return std::to_wstring(waiting) + (waiting == 1 ? L" prompt waits" : L" prompts wait");
    }

    // The mark in words, for a screen reader and the UI Automation tree (its signs and colors say nothing there): "2 prompts wait, on
    // hold", "a prompt failed, 3 prompts wait, on hold". Commas only: a card's item status parts its facts with "; ".
    //   mark    - the mark.
    //   returns - the words; "" for no mark.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueueMarkWords(const SidePanelQueueMark& mark)
    {
        std::wstring words;
        if (mark.failed)
        {
            words += mark.waiting != 0 ? L"a prompt failed, " : L"a prompt failed";
        }
        if (mark.waiting != 0)
        {
            words += SidePanelQueueWaitingWords(mark.waiting) + (mark.onHold ? L", on hold" : L", on its way");
        }
        return words;
    }

    // How many waiting prompts the mark's tooltip lists; the rest are counted ("and 4 more").
    inline constexpr size_t kSidePanelQueueTipPrompts = 8;
    // The longest line of a prompt there, in characters: its first line, cut where the tab badge's preview cuts (PromptPreviewLine).
    inline constexpr size_t kSidePanelQueueTipChars = 90;

    // One prompt in one line of the tooltip.
    //   prompt  - the prompt.
    //   returns - its first line; a voice note still being transcribed has no words yet and shows its label.
    //   throws  - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueuePromptLine(const QueuedPrompt& prompt)
    {
        std::wstring line = PromptPreviewLine(prompt.text, kSidePanelQueueTipChars);
        return line.empty() ? prompt.label : line;
    }

    // The mark's tooltip: the prompt that failed, then how many wait, what holds them (or when they go), and the prompts in their
    // order. Lines, not a table: the shared tooltip shows plain text.
    //   s           - the session's FULL record: the prompts' words are in no card copy.
    //   globalPause - the runner is paused for every session.
    //   returns     - the text, lines parted by '\n'; "" when there is no mark.
    //   throws      - std::bad_alloc.
    [[nodiscard]] inline std::wstring SidePanelQueueTip(const SessionInfo& s, bool globalPause)
    {
        const QueueGlance queue = QueueGlanceFor(s);
        std::wstring tip;
        const auto line = [&tip](std::wstring_view words) {
            tip += tip.empty() ? L"" : L"\n";
            tip += words;
        };
        if (queue.lastFailed)
        {
            line(L"This prompt did not arrive, and nothing was sent after it:");
            if (const QueuedPrompt* failed = LastMessageSent(s.queue, /*queuedOnly*/ false))
            {
                line(SidePanelQueuePromptLine(*failed));
            }
        }
        if (queue.waiting != 0)
        {
            if (!tip.empty())
            {
                tip += L'\n'; // an empty line between the failure and the queue
            }
            line(SidePanelQueueWaitingWords(queue.waiting));
            const QueueHold hold = WhyQueueHolds(s, queue, globalPause);
            line(hold == QueueHold::None ? L"On its way: " + std::wstring{ QueueGoesWords(s, queue) } + L"." :
                                           L"On hold: " + QueueHoldWords(hold, s.autorunner.maxAutoSends) + L".");
            size_t listed = 0;
            for (const auto& prompt : s.queue)
            {
                if (prompt.status != PromptStatus::Pending && prompt.status != PromptStatus::Held)
                {
                    continue;
                }
                if (listed == kSidePanelQueueTipPrompts)
                {
                    line(L"\x2026 and " + std::to_wstring(queue.waiting - listed) + L" more");
                    break;
                }
                ++listed;
                line(std::to_wstring(listed) + L". " + SidePanelQueuePromptLine(prompt));
            }
        }
        return tip;
    }
}
