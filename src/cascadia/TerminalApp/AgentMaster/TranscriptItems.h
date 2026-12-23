// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (TRANSCRIPT_PERF.md "The design of the picks", P1, milestone 2): the transcript overlay's ITEMS - the units
// a VIRTUALIZED view builds and releases - and the estimate of each item's height before it is ever built.
//
// WHY: the overlay built a level's blocks top to bottom, once, and kept every element; several things were carried from
// one block to the next by that sequential walk (AgentTranscriptOverlay::_BuildNext / _BuildBlockContent):
//   - the outermost quote bar's speaker color (`view.speakerBar`: set by a speaker label "**❯ User**" / "**● Claude**" /
//     "**✉ name**", reset by a heading),
//   - which tool area a block sits in (`nextArea` / `areaPanel`: a folded list's blocks went into its fold panel, an
//     empty area became one note and its blocks were skipped),
//   - the Session chain list's rows (their "session N" mentions become links) and each session's heading,
//   - each top-level "### Turn N" heading (the box tabs' keep-the-turn jump, the Diff tab's outline),
//   - on the Diff tab, three special forms (a ```diff block as a card, a Bash row as a chip row, a turn heading with
//     colored counts).
// A virtualized view builds any item alone, in any order, again after releasing it - so all of that is computed ONCE
// per render here, off the UI thread, into per-item facts (BuildTranscriptItems). The overlay builds item i from
// items[i] + blocks[items[i].block] and nothing else.
//
// THE ITEMS of a view, in order:
//   Block       - one block, drawn as the overlay always drew it (quote bars, list markers, the gap above);
//   FoldRow     - a FOLDABLE tool area's summary row ("▸ 4 tool calls: …"); the area's blocks follow as Block items
//                 marked with the fold (`fold`), zero-height while the fold is closed - so an OPEN fold is virtualized
//                 like the rest of the page (one real turn held 243 calls, 1,000+ elements at Max);
//   EmptyNote   - an EMPTY area's one-line note ("no tool calls"); the area's blocks get no items;
//   DiffCard / DiffBashRow / DiffHeading - the Diff tab's three special forms (top-level only, never inside a fold);
//   Closing     - the closing note of a view cut at a cap or whose parse failed part-way.
//
// THE ESTIMATE (EstimateTranscriptItemHeight): a block's text, wrapped at the column's width by the font's average
// advance, times the font's line height, plus its gap and padding - rough on purpose (a measured height replaces each
// estimate the moment its item is built), but proportional, so the scroll bar, an offset and a jump land near the truth.
// The model keeps each item's SHAPE for it (its hard lines' lengths, its indent, its gap), so a change of width
// re-estimates every item with arithmetic only, never another walk over the text.
//
// Pure: no Windows, no WinRT; it calls MarkdownBlocks' pure helpers (MdGapAbove, MdIsLabelParagraph, MdToolAreaFoldable,
// MdSessionHeadingNumber), so the harness tests it where cmark is linked (tests_markdown.cpp, TestTranscriptItems).
// Every std::min / max is written (std::min)(...) for the harness's <windows.h>.

#pragma once

#include "MarkdownBlocks.h" // MdBlock / MdToolArea / MdSessionChain and their pure helpers
#include "TranscriptVirtualList.h" // EstimateVisualLines - the wrap arithmetic every estimate shares

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cwctype>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Agentmaster
{
    // ---- the pure block helpers the build and the model share ------------------------------------------------------

    // The speaker glyph a label line starts with: U+276F (❯ the user), U+25CF (● Claude or an agent), U+2709 (✉ a
    // teammate / another session), or 0 for anything else (its first visible character).
    //   block   - a block of the level.
    //   returns - the glyph or 0. Never throws.
    inline wchar_t TranscriptLabelGlyph(const MdBlock& block) noexcept
    {
        for (const auto& run : block.runs)
        {
            for (const wchar_t ch : run.text)
            {
                if (std::iswspace(ch))
                {
                    continue;
                }
                return (ch == L'\x276F' || ch == L'\x25CF' || ch == L'\x2709') ? ch : L'\0';
            }
        }
        return L'\0';
    }

    // The number of a top-level "### Turn N · …" heading (TranscriptTurns writes one per turn, numbered across the whole
    // conversation): what a box click's keep-the-turn jump and the Diff outline look for. A heading inside a quote or a
    // list item (a message that QUOTES such a heading) has containers and never counts; nor does any other heading level,
    // nor "### Work before the first prompt" (no number).
    //   block   - a block of the level.
    //   returns - N (1..), or 0 when the block is no turn heading. Never throws (it only reads the block).
    inline int TranscriptTurnHeadingNumber(const MdBlock& block) noexcept
    {
        if (block.kind != MdBlockKind::Heading || block.headingLevel != 3 || !block.containers.empty())
        {
            return 0;
        }
        // The heading's text starts with "Turn " and its digits; reading the first run's head is enough (the number is
        // plain text right at the start - a bold or code run never opens a turn heading).
        if (block.runs.empty())
        {
            return 0;
        }
        const std::wstring_view text{ block.runs.front().text };
        constexpr std::wstring_view kTurn{ L"Turn " };
        if (text.size() <= kTurn.size() || text.substr(0, kTurn.size()) != kTurn)
        {
            return 0;
        }
        int number = 0;
        for (size_t i = kTurn.size(); i < text.size() && text[i] >= L'0' && text[i] <= L'9'; ++i)
        {
            if (number > 100'000'000)
            {
                return 0; // no real conversation has this many turns: a heading that only looks like one
            }
            number = number * 10 + (text[i] - L'0');
        }
        return number;
    }

    // Whether a block is one of the Diff tab's Bash rows: a top-level list item ("- `$` <reason> ×N") whose first words
    // are the code span "$".
    //   block   - a block of the Diff document.
    //   returns - true for a Bash row. Never throws.
    inline bool IsTranscriptDiffBashRow(const MdBlock& block) noexcept
    {
        if (block.kind != MdBlockKind::Paragraph || block.containers.size() != 1 || block.containers[0].kind != MdContainerKind::Item)
        {
            return false;
        }
        for (const auto& run : block.runs)
        {
            if (run.text.find_first_not_of(L" \t") == std::wstring::npos)
            {
                continue;
            }
            return (run.style & kMdCode) != 0 && run.text == L"$";
        }
        return false;
    }

    // Whether a block is one of the Diff tab's cards: a TOP-LEVEL code block of language "diff" (the same shape quoted
    // inside a message - a user pasting a diff - sits in a quote and stays plain code).
    //   block   - a block of the Diff document.
    //   returns - true for a card. Never throws.
    inline bool IsTranscriptDiffCardBlock(const MdBlock& block) noexcept
    {
        return block.kind == MdBlockKind::Code && block.containers.empty() && block.info == L"diff";
    }

    // A heading's font size (h1..h6, DIPs): a clear hierarchy without letting a transcript's many "### Turn N" headers
    // (h3) shout over the text.
    //   level   - MdBlock::headingLevel.
    //   returns - the size. Never throws.
    inline double TranscriptHeadingFontSize(uint8_t level) noexcept
    {
        switch (level)
        {
        case 1:
            return 22.0;
        case 2:
            return 19.0;
        case 3:
            return 16.5;
        default:
            return 14.5;
        }
    }

    // The air above a fold's FIRST block (DIPs): the old build's fold panel had this top margin, which kept an opened list
    // from touching its summary row; the block, an item of its own now, carries it as its gap (MdGapAbove of "no block
    // above" is 0).
    inline constexpr double kTranscriptFoldFirstGap = 3.0;
    // A bullet list's marker column (DIPs): the bullet and the gap before the text.
    inline constexpr double kTranscriptBulletMarkerWidth = 16.0;
    // A quote's indent (DIPs): its bar and the padding after it (the overlay's kQuoteBarWidth + kQuotePadding).
    inline constexpr double kTranscriptQuoteIndent = 3.0 + 10.0;

    // The hanging-indent width of a list item's marker column: room for the widest marker its list shows
    // (MdContainer::markerChars) plus a gap before the text.
    //   item    - an Item container.
    //   returns - the width (DIPs). Never throws.
    inline double TranscriptMarkerColumnWidth(const MdContainer& item) noexcept
    {
        if (!item.ordered)
        {
            return kTranscriptBulletMarkerWidth;
        }
        return 8.0 + 7.5 * static_cast<double>(item.markerChars);
    }

    // ---- the items ---------------------------------------------------------------------------------------------------

    // The speaker whose color a block's OUTERMOST quote bar wears (their message, their reply): the last speaker label
    // built at or above the block since the last heading - what `view.speakerBar` held when the sequential build reached it.
    enum class TranscriptSpeaker : uint8_t
    {
        None, // the neutral bar (no label since the last heading)
        User, // "❯"
        Claude, // "●" (Claude or an agent)
        Peer, // "✉" (a teammate, another session)
    };

    // What an item draws (see the file comment).
    enum class TranscriptItemKind : uint8_t
    {
        Block,
        FoldRow,
        EmptyNote,
        DiffCard,
        DiffBashRow,
        DiffHeading,
        Closing,
    };

    // "No item": a TranscriptItemModel::sessions entry for a session without a heading item.
    inline constexpr uint32_t kNoTranscriptItem = (std::numeric_limits<uint32_t>::max)();

    // One item and everything its build needs besides the block itself.
    struct TranscriptItem
    {
        TranscriptItemKind kind = TranscriptItemKind::Block;
        // The outermost quote bar's speaker when this item is built (Block items; carried for the rest, unused).
        TranscriptSpeaker speaker = TranscriptSpeaker::None;
        // The first block of a fold's panel: built with no block above it (the fold row took the gap).
        bool firstInFold = false;
        // The block lies in the Session chain list: its "session N" mentions may become links (MdFindSessionRefs at build).
        bool chainRow = false;
        // The block it draws: a Block's / special's own block, a FoldRow's or EmptyNote's area's first block; for Closing,
        // the block count (no block).
        uint32_t block = 0;
        // FoldRow: its own fold; a Block inside a foldable area: that fold; else -1.
        int32_t fold = -1;
        // A top-level "### Turn N" heading's N (Block or DiffHeading), else 0.
        int32_t turn = 0;
        // N when the block is session N's heading in the chain (MdSessionChain::headings[N] == block), else 0.
        uint32_t session = 0;
        // The gap above the item (DIPs): MdGapAbove of the block drawn above it; for the first block of a fold, which has
        // no block above it, kTranscriptFoldFirstGap.
        float gap = 0.0f;
        // The left indent of the item's text (DIPs): its quotes' bars and its list items' marker columns.
        float indent = 0.0f;
        // Its SHAPE: the lengths of its hard lines (a paragraph's or heading's text split at line breaks, a code block's
        // lines, a table's rows as their longest cell, a card's diff lines, a Bash row's reason) are
        // TranscriptItemModel::lineLengths[lineBegin, lineBegin + lineCount).
        uint32_t lineBegin = 0;
        uint32_t lineCount = 0;
    };

    // One foldable tool area as items.
    struct TranscriptFold
    {
        size_t area = 0; // its index in the render's areas (MdFindToolAreas)
        uint32_t row = 0; // its FoldRow item
        uint32_t first = 0; // its first Block item (row + 1)
        uint32_t end = 0; // one past its last Block item
    };

    // A view's items and the lookups its jumps need.
    struct TranscriptItemModel
    {
        std::vector<TranscriptItem> items;
        std::vector<TranscriptFold> folds;
        // (N, item) of every top-level turn heading, in item order (so N rises): the box tabs' keep-the-turn jump, the
        // Diff outline's turn jumps and its highlight.
        std::vector<std::pair<int, uint32_t>> turns;
        // sessions[N] = session N's heading item, kNoTranscriptItem when it has none; index 0 unused; empty without a chain.
        std::vector<uint32_t> sessions;
        // (block, item) of every Diff card, in item order: the outline's file entries jump by block index.
        std::vector<std::pair<size_t, uint32_t>> cards;
        // Every item's hard-line lengths, back to back (TranscriptItem::lineBegin / lineCount).
        std::vector<uint32_t> lineLengths;
    };

    namespace detail
    {
        // The hard-line lengths of a run list: the runs' text joined, split at '\n' (a "\r\n" counts once; a lone '\r' is
        // kept as a character - the TextBlock breaks only on what XAML breaks on, and this is an estimate).
        //   runs - a block's runs; out - receives one length per line (at least one).
        //   Throws std::bad_alloc only.
        inline void AppendRunLineLengths(const std::vector<MdRun>& runs, std::vector<uint32_t>& out)
        {
            uint32_t current = 0;
            for (const auto& run : runs)
            {
                for (const wchar_t ch : run.text)
                {
                    if (ch == L'\n')
                    {
                        out.push_back(current);
                        current = 0;
                    }
                    else if (ch != L'\r')
                    {
                        ++current;
                    }
                }
            }
            out.push_back(current);
        }

        // The hard-line lengths of a plain text (a code block's): split at '\n', a trailing CR dropped.
        //   text - the text; out - receives one length per line (at least one).
        //   Throws std::bad_alloc only.
        inline void AppendTextLineLengths(std::wstring_view text, std::vector<uint32_t>& out)
        {
            uint32_t current = 0;
            for (const wchar_t ch : text)
            {
                if (ch == L'\n')
                {
                    out.push_back(current);
                    current = 0;
                }
                else if (ch != L'\r')
                {
                    ++current;
                }
            }
            out.push_back(current);
        }

        // The longest cell (characters) of each table row: a row is as tall as its tallest cell.
        //   block - a Table block; out - receives one length per row.
        //   Throws std::bad_alloc only.
        inline void AppendTableRowLengths(const MdBlock& block, std::vector<uint32_t>& out)
        {
            for (const auto& row : block.tableRows)
            {
                size_t longest = 0;
                for (const auto& cell : row.cells)
                {
                    size_t chars = 0;
                    for (const auto& run : cell)
                    {
                        chars += run.text.size();
                    }
                    longest = (std::max)(longest, chars);
                }
                out.push_back(static_cast<uint32_t>((std::min)(longest, size_t{ 0xFFFFFFFFu })));
            }
        }

        // The left indent of a block's text: every quote's bar + padding, every list item's marker column.
        //   block   - the block.
        //   returns - DIPs. Never throws.
        inline double BlockIndent(const MdBlock& block) noexcept
        {
            double indent = 0.0;
            for (const auto& container : block.containers)
            {
                indent += container.kind == MdContainerKind::Quote ? kTranscriptQuoteIndent : TranscriptMarkerColumnWidth(container);
            }
            return indent;
        }

        // The speaker a label glyph names.
        //   glyph   - TranscriptLabelGlyph's answer.
        //   returns - the speaker, or None for 0 / anything else. Never throws.
        inline TranscriptSpeaker SpeakerOfGlyph(wchar_t glyph) noexcept
        {
            switch (glyph)
            {
            case L'\x276F':
                return TranscriptSpeaker::User;
            case L'\x25CF':
                return TranscriptSpeaker::Claude;
            case L'\x2709':
                return TranscriptSpeaker::Peer;
            default:
                return TranscriptSpeaker::None;
            }
        }
    }

    // Build a view's items from its render (BuildTranscriptItems' walk is the overlay's old _BuildNext walk, made once):
    //   - a tool area's first block: an EMPTY area becomes one EmptyNote (its blocks get no items), a FOLDABLE one a FoldRow
    //     followed by its blocks as Block items marked with the fold, any other area plain blocks (Compact's own lists);
    //   - on the Diff tab, a top-level block outside a fold becomes a DiffCard (IsTranscriptDiffCardBlock), a DiffBashRow
    //     (IsTranscriptDiffBashRow) or a DiffHeading (a turn heading) - each resetting nothing but the heading the speaker;
    //   - every other block is a Block item;
    //   - the speaker: a Heading (and a DiffHeading) resets it to None; a non-HTML label paragraph (MdIsLabelParagraph)
    //     whose glyph names a speaker sets it, any other glyph leaves it; the item records the speaker AFTER its own block
    //     (a label's own quote bar wears its own color, as the old build's content-then-containers order did). Blocks of a
    //     closed fold count like any other - the old build built them, collapsed, in order;
    //   - a Closing item last when `closingNote`.
    // Parameters:
    //   blocks      - the parsed level (ParseMarkdownBlocks).
    //   areas       - its tool areas (MdFindToolAreas; empty where nothing folds): non-overlapping, ascending.
    //   chain       - its Session chain (MdFindSessionChain).
    //   diffView    - the Diff tab: its three special forms apply.
    //   closingNote - the view was cut at a cap or its parse failed part-way: a closing note follows the last block.
    // Returns the model. Throws std::bad_alloc only (the render's net contains it).
    inline TranscriptItemModel BuildTranscriptItems(const std::vector<MdBlock>& blocks,
                                                    const std::vector<MdToolArea>& areas,
                                                    const MdSessionChain& chain,
                                                    bool diffView,
                                                    bool closingNote)
    {
        TranscriptItemModel model;
        model.items.reserve(blocks.size() + 8);
        if (!chain.headings.empty())
        {
            model.sessions.assign(chain.headings.size(), kNoTranscriptItem);
        }
        TranscriptSpeaker speaker = TranscriptSpeaker::None;
        size_t nextArea = 0;
        int32_t inFold = -1; // the fold whose blocks are being itemized, -1 outside one
        size_t foldEnd = 0; // one past that fold's area's last block
        const auto itemIndex = [&model]() { return static_cast<uint32_t>(model.items.size()); };
        const auto gapAbove = [&blocks](size_t index, bool firstInFold) {
            return static_cast<float>(MdGapAbove((firstInFold || index == 0) ? nullptr : &blocks[index - 1], blocks[index]));
        };
        // Close the fold being itemized: its Block items end here.
        const auto closeFold = [&]() {
            if (inFold >= 0)
            {
                model.folds[static_cast<size_t>(inFold)].end = itemIndex();
                inFold = -1;
            }
        };
        size_t index = 0;
        while (index < blocks.size())
        {
            if (inFold >= 0 && index >= foldEnd)
            {
                closeFold();
            }
            // A belt: skip any area the walk has passed (areas are found on these very blocks, in order and without
            // overlaps, so this never fires - but a stale index must never stall the walk).
            while (nextArea < areas.size() && areas[nextArea].first < index)
            {
                ++nextArea;
            }
            bool firstInFold = false;
            if (inFold < 0 && nextArea < areas.size() && areas[nextArea].first == index)
            {
                const size_t areaIndex = nextArea++;
                const auto& area = areas[areaIndex];
                if (area.empty)
                {
                    // "(no tool calls)": one note, lined up with the fold rows; the area's blocks are not drawn.
                    TranscriptItem note;
                    note.kind = TranscriptItemKind::EmptyNote;
                    note.speaker = speaker;
                    note.block = static_cast<uint32_t>(index);
                    note.gap = gapAbove(index, false);
                    note.lineBegin = static_cast<uint32_t>(model.lineLengths.size());
                    model.lineLengths.push_back(16); // "no tool calls": one short line
                    note.lineCount = 1;
                    model.items.push_back(note);
                    index = (std::max)(area.end, index + 1);
                    continue;
                }
                if (MdToolAreaFoldable(area))
                {
                    TranscriptFold fold;
                    fold.area = areaIndex;
                    fold.row = itemIndex();
                    fold.first = fold.row + 1;
                    fold.end = fold.first;
                    inFold = static_cast<int32_t>(model.folds.size());
                    model.folds.push_back(fold);
                    foldEnd = area.end;
                    TranscriptItem row;
                    row.kind = TranscriptItemKind::FoldRow;
                    row.speaker = speaker;
                    row.block = static_cast<uint32_t>(index);
                    row.fold = inFold;
                    row.gap = gapAbove(index, false);
                    row.lineBegin = static_cast<uint32_t>(model.lineLengths.size());
                    model.lineLengths.push_back(48); // the summary row ("4 tool calls: Bash ×3, Write · 2 remarks"): one line
                    row.lineCount = 1;
                    model.items.push_back(row);
                    firstInFold = true;
                }
                // Otherwise (Compact's own lists: answers, compactions, an agent's messages) the list's blocks are plain
                // Block items, open, exactly as the build drew them before folding existed.
            }
            const auto& block = blocks[index];
            TranscriptItem item;
            item.block = static_cast<uint32_t>(index);
            item.fold = inFold;
            item.firstInFold = firstInFold;
            item.gap = firstInFold ? static_cast<float>(kTranscriptFoldFirstGap) : gapAbove(index, false);
            item.lineBegin = static_cast<uint32_t>(model.lineLengths.size());
            // The Diff tab's special forms: top-level, outside a fold (its Minimal options fold nothing - the belt).
            if (diffView && inFold < 0)
            {
                if (IsTranscriptDiffCardBlock(block))
                {
                    item.kind = TranscriptItemKind::DiffCard;
                    detail::AppendTextLineLengths(block.code, model.lineLengths);
                    model.cards.emplace_back(index, itemIndex());
                }
                else if (IsTranscriptDiffBashRow(block))
                {
                    item.kind = TranscriptItemKind::DiffBashRow;
                    detail::AppendRunLineLengths(block.runs, model.lineLengths);
                }
                else if (const int turn = TranscriptTurnHeadingNumber(block); turn > 0)
                {
                    item.kind = TranscriptItemKind::DiffHeading;
                    item.turn = turn;
                    speaker = TranscriptSpeaker::None; // a heading starts a new turn: no speaker yet (as _BuildDiffHeading)
                    detail::AppendRunLineLengths(block.runs, model.lineLengths);
                    model.turns.emplace_back(turn, itemIndex());
                }
                if (item.kind != TranscriptItemKind::Block)
                {
                    item.speaker = speaker;
                    item.lineCount = static_cast<uint32_t>(model.lineLengths.size()) - item.lineBegin;
                    model.items.push_back(item);
                    ++index;
                    continue;
                }
            }
            // The speaker, as _BuildBlockContent kept it: a heading resets it, a non-HTML label sets it (an unknown glyph
            // leaves it), every other block leaves it. Recorded AFTER the block's own change.
            if (block.kind == MdBlockKind::Heading)
            {
                speaker = TranscriptSpeaker::None;
            }
            else if (block.kind == MdBlockKind::Paragraph && !block.rawHtml && MdIsLabelParagraph(block))
            {
                if (const auto named = detail::SpeakerOfGlyph(TranscriptLabelGlyph(block)); named != TranscriptSpeaker::None)
                {
                    speaker = named;
                }
            }
            item.speaker = speaker;
            item.indent = static_cast<float>(detail::BlockIndent(block));
            item.chainRow = chain.end > chain.first && index >= chain.first && index < chain.end;
            if (const size_t session = MdSessionHeadingNumber(block);
                session > 0 && session < chain.headings.size() && chain.headings[session] == index && session < model.sessions.size())
            {
                item.session = static_cast<uint32_t>(session);
                model.sessions[session] = itemIndex();
            }
            if (const int turn = TranscriptTurnHeadingNumber(block); turn > 0)
            {
                item.turn = turn;
                model.turns.emplace_back(turn, itemIndex());
            }
            switch (block.kind)
            {
            case MdBlockKind::Code:
                detail::AppendTextLineLengths(block.code, model.lineLengths);
                if (block.truncated)
                {
                    model.lineLengths.push_back(64); // the cut note's line
                }
                break;
            case MdBlockKind::Table:
                detail::AppendTableRowLengths(block, model.lineLengths);
                break;
            case MdBlockKind::Rule:
                break; // a hairline: no text
            case MdBlockKind::Heading:
            case MdBlockKind::Paragraph:
            default:
                detail::AppendRunLineLengths(block.runs, model.lineLengths);
                if (block.truncated)
                {
                    model.lineLengths.push_back(64); // the cut note's line
                }
                break;
            }
            item.lineCount = static_cast<uint32_t>(model.lineLengths.size()) - item.lineBegin;
            model.items.push_back(item);
            ++index;
        }
        closeFold();
        if (closingNote)
        {
            TranscriptItem closing;
            closing.kind = TranscriptItemKind::Closing;
            closing.block = static_cast<uint32_t>(blocks.size());
            closing.speaker = speaker;
            closing.lineBegin = static_cast<uint32_t>(model.lineLengths.size());
            model.lineLengths.push_back(120); // "The view stops here - …": a long line, wrapping on a narrow view
            closing.lineCount = 1;
            model.items.push_back(closing);
        }
        return model;
    }

    // ---- the estimates -------------------------------------------------------------------------------------------------

    // The overlay's typography and spacing as the estimates see them (DIPs). The defaults are the overlay's constants and
    // Segoe UI's / Cascadia Mono's metrics; the overlay passes the column's width and the wrap mode.
    struct TranscriptItemMetrics
    {
        double width = 800.0; // the text column (the realized items' panel)
        bool wrap = true; // the ↵ toggle: lines wrap at `width`; off, every hard line is one visual line
        double bodyFontSize = 14.0; // a paragraph's
        double codeFontSize = 12.5; // a code panel's
        double noteFontSize = 13.0; // a fold row's and an empty area's note
        double statusFontSize = 12.0; // the closing note's
        double lineHeightPerEm = 1.33; // Segoe UI's line box: (ascent + descent) / em
        double advancePerEm = 0.5; // Segoe UI's average advance in running text
        double monoLineHeightPerEm = 1.3; // Cascadia Mono's line box
        double monoAdvancePerEm = 0.6; // Cascadia Mono's advance
        double codePaddingY = 16.0; // a code panel's padding (7 + 7) and border (1 + 1)
        double codePaddingX = 22.0; // ... and across (10 + 10, 1 + 1)
        double rule = 9.0; // a rule: 1 DIP and 4 + 4 around it
        double tableCellPadY = 4.0; // a table cell's padding above and below its text
        double tableFrame = 2.0; // the table's hairline frame
        double foldRowPadding = 4.0; // a fold row's padding (2 + 2)
        double closingMargin = 16.0; // the closing note's margin above it
        double diffLineHeight = 19.0; // a diff row (the cards' BlockLineHeight)
        double diffAdvance = 7.3; // a diff row's character advance
        double diffNumbersWidth = 100.0; // a card's numbers column, its paddings and the +/- mark
        double diffCardHeader = 32.0; // a card's header bar, its rule and its frame
        double diffExpandRow = 24.0; // an expand row
        double bashRowFontSize = 12.5; // a Bash row's reason
    };

    namespace detail
    {
        // The visual lines of an item's hard lines at `available` DIPs and `advance` DIPs per character.
        //   model - the model; item - the item; available - the text's width; advance - per character; wrap - the mode.
        //   returns - at least 1. Never throws.
        inline size_t ItemVisualLines(const TranscriptItemModel& model, const TranscriptItem& item, double available, double advance, bool wrap) noexcept
        {
            size_t lines = 0;
            const size_t end = (std::min)(static_cast<size_t>(item.lineBegin) + item.lineCount, model.lineLengths.size());
            for (size_t i = item.lineBegin; i < end; ++i)
            {
                lines += EstimateVisualLines(model.lineLengths[i], advance, available, wrap);
            }
            return (std::max)(lines, size_t{ 1 });
        }
    }

    // The estimated height of item `index` as SHOWN (DIPs, its gap included): the caller passes 0 for an item that is not
    // shown (a block of a closed fold) without asking. Rough on purpose (see the file comment).
    // Parameters:
    //   model   - the view's items.
    //   index   - the item (out of range: 0).
    //   blocks  - the view's blocks (an item's kind-specific facts: a heading's level, a table's columns).
    //   metrics - the typography and the column.
    //   open    - a DiffCard's body shows (a closed card is its header bar alone); ignored for every other kind.
    // Returns the height (> 0 for every kind but a zero-line Rule's gap-only case, which still has the rule's 9 DIPs).
    // Never throws.
    inline double EstimateTranscriptItemHeight(const TranscriptItemModel& model,
                                               size_t index,
                                               const std::vector<MdBlock>& blocks,
                                               const TranscriptItemMetrics& metrics,
                                               bool open) noexcept
    {
        if (index >= model.items.size())
        {
            return 0.0;
        }
        const auto& item = model.items[index];
        const double gap = (std::max)(0.0, static_cast<double>(item.gap));
        const double width = (std::max)(1.0, metrics.width);
        const double bodyLine = metrics.bodyFontSize * metrics.lineHeightPerEm;
        const double bodyAdvance = metrics.bodyFontSize * metrics.advancePerEm;
        const MdBlock* block = item.block < blocks.size() ? &blocks[item.block] : nullptr;
        switch (item.kind)
        {
        case TranscriptItemKind::FoldRow:
        case TranscriptItemKind::EmptyNote:
        {
            const double line = metrics.noteFontSize * metrics.lineHeightPerEm;
            const size_t lines = detail::ItemVisualLines(model, item, width - 20.0, metrics.noteFontSize * metrics.advancePerEm, metrics.wrap);
            return gap + metrics.foldRowPadding + static_cast<double>(lines) * line;
        }
        case TranscriptItemKind::Closing:
        {
            const double line = metrics.statusFontSize * metrics.lineHeightPerEm;
            const size_t lines = detail::ItemVisualLines(model, item, width, metrics.statusFontSize * metrics.advancePerEm, metrics.wrap);
            return metrics.closingMargin + static_cast<double>(lines) * line;
        }
        case TranscriptItemKind::DiffCard:
        {
            if (!open)
            {
                return gap + metrics.diffCardHeader;
            }
            // Count the drawn rows: every diff line but the "---" / "+++" file headers; a hunk header ("@@") is a row too
            // (its band), and each hunk can have an expand row above it, plus one below the last.
            size_t rows = 0;
            size_t hunks = 0;
            if (block)
            {
                size_t lineStart = 0;
                const std::wstring_view code{ block->code };
                while (lineStart <= code.size())
                {
                    size_t lineEnd = code.find(L'\n', lineStart);
                    if (lineEnd == std::wstring_view::npos)
                    {
                        lineEnd = code.size();
                    }
                    const std::wstring_view line = code.substr(lineStart, lineEnd - lineStart);
                    if (line.starts_with(L"@@"))
                    {
                        ++hunks;
                    }
                    if (!line.starts_with(L"---") && !line.starts_with(L"+++") && !line.empty())
                    {
                        rows += metrics.wrap ? EstimateVisualLines(line.size(), metrics.diffAdvance, width - metrics.diffNumbersWidth, true) : 1;
                    }
                    if (lineEnd == code.size())
                    {
                        break;
                    }
                    lineStart = lineEnd + 1;
                }
            }
            const size_t expandRows = hunks > 0 ? hunks + 1 : 0;
            return gap + metrics.diffCardHeader + static_cast<double>(rows) * metrics.diffLineHeight + static_cast<double>(expandRows) * metrics.diffExpandRow;
        }
        case TranscriptItemKind::DiffBashRow:
        {
            const double line = metrics.bashRowFontSize * metrics.lineHeightPerEm;
            const size_t lines = detail::ItemVisualLines(model, item, width - 40.0, metrics.bashRowFontSize * metrics.advancePerEm, metrics.wrap);
            return gap + static_cast<double>(lines) * line;
        }
        case TranscriptItemKind::DiffHeading:
        {
            const double size = TranscriptHeadingFontSize(block ? block->headingLevel : 3);
            const size_t lines = detail::ItemVisualLines(model, item, width, size * metrics.advancePerEm, metrics.wrap);
            return gap + static_cast<double>(lines) * size * metrics.lineHeightPerEm;
        }
        case TranscriptItemKind::Block:
        default:
            break;
        }
        if (!block)
        {
            return gap + bodyLine;
        }
        const double available = (std::max)(1.0, width - static_cast<double>(item.indent));
        switch (block->kind)
        {
        case MdBlockKind::Rule:
            return gap + metrics.rule;
        case MdBlockKind::Code:
        {
            const double line = metrics.codeFontSize * metrics.monoLineHeightPerEm;
            const size_t lines = detail::ItemVisualLines(model, item, available - metrics.codePaddingX, metrics.codeFontSize * metrics.monoAdvancePerEm, metrics.wrap);
            return gap + metrics.codePaddingY + static_cast<double>(lines) * line;
        }
        case MdBlockKind::Table:
        {
            // A row is as tall as its tallest cell; a column gets its share of the width (the real columns are weighted by
            // their natural widths - an estimate need not be).
            const size_t columns = (std::max)(block->tableAlign.size(), size_t{ 1 });
            const double cellWidth = (std::max)(1.0, available / static_cast<double>(columns) - 20.0);
            const double rowPadding = 2.0 * metrics.tableCellPadY;
            double height = metrics.tableFrame;
            const size_t end = (std::min)(static_cast<size_t>(item.lineBegin) + item.lineCount, model.lineLengths.size());
            for (size_t i = item.lineBegin; i < end; ++i)
            {
                height += rowPadding + static_cast<double>(EstimateVisualLines(model.lineLengths[i], bodyAdvance, cellWidth, metrics.wrap)) * bodyLine;
            }
            return gap + height;
        }
        case MdBlockKind::Heading:
        {
            const double size = TranscriptHeadingFontSize(block->headingLevel);
            const size_t lines = detail::ItemVisualLines(model, item, available, size * metrics.advancePerEm, metrics.wrap);
            return gap + static_cast<double>(lines) * size * metrics.lineHeightPerEm;
        }
        case MdBlockKind::Paragraph:
        default:
        {
            // Raw HTML is drawn monospace at the code size (markup reads as markup).
            const double size = block->rawHtml ? metrics.codeFontSize : metrics.bodyFontSize;
            const double perEmAdvance = block->rawHtml ? metrics.monoAdvancePerEm : metrics.advancePerEm;
            const double perEmLine = block->rawHtml ? metrics.monoLineHeightPerEm : metrics.lineHeightPerEm;
            const size_t lines = detail::ItemVisualLines(model, item, available, size * perEmAdvance, metrics.wrap);
            return gap + static_cast<double>(lines) * size * perEmLine;
        }
        }
    }
}
