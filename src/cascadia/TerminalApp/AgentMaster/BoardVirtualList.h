// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (UI_THREAD.md section 20j item 4 / section 15; the owner's pick "The side panel's full recipe", 2026-12-04): the pure half
// of the Agent Manager page's VIRTUALIZED, edited-in-place lists - the Triage Board's state columns and the Explorer Tree.
//
// WHY: a click on Home rebuilt every board card and every tree row on the one UI thread every window shares - ~70,000 XAML
// objects made and destroyed in production's 960-tab window, a median 1.55-s freeze (up to 8.7 s), most of it XAML's
// event table walking its 32 linked lists for each element that entered, left or died (UI_THREAD.md section 15c). The lists now
// keep only the rows near each viewport (VirtualListWindow.h, the side panel's planner), and a realized card or row
// stays as long as its KEY says nothing it shows has changed: a refresh then touches only what changed.
//
// WHAT IS HERE:
//   CardKeyBuilder - the key: a 64-bit FNV-1a over every fact a card or row draws, each field framed so two different
//                    field lists never hash alike by concatenation ("ab"+"c" vs "a"+"bc"). The page feeds it the
//                    session's fields and the page state that changes what the element shows (the selection, the
//                    resolved colors, the settings it reads); a field the element updates in place on its own (the
//                    30-s "ago" text, the countdown bar's fill) is left out on purpose.
//   the board's default strides - a card's height + its bottom margin before the first card of a column was measured.
//   kNoAnchorRow - "plan from the viewport" (no row to realize around).
//
// Pure, header-only, pure-ASCII source (the VirtualListWindow.h idiom): no Windows, no WinRT, so the m5 harness tests it
// without a build of the app. Unit-tested: tests_board_virtual.cpp (TestBoardVirtualList).

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace Agentmaster
{
    // A board card's bottom margin (DIPs): the gap below each card, part of a row's stride.
    inline constexpr double kBoardCardMarginBottom = 6.0;
    // A state column's stride before its first card was measured: the card's rows as _MakeCard lays them out at 100 %
    // text scale (the title band, the tag strip, the folder, timing, model and queue rows) plus the margin. The first
    // realize pass after a layout measures the real cards and replaces it.
    inline constexpr double kBoardCardDefaultStride = 122.0;
    // The Error column's: two more lines for the clamped error text.
    inline constexpr double kBoardErrorCardDefaultStride = 154.0;
    // The Explorer Tree's row stride before a row was measured: a folder header and a session row are both one 13-pt
    // line in a Button with 2-DIP vertical padding.
    inline constexpr double kTreeRowDefaultStride = 26.0;
    // "No row to realize around": the pass plans from the viewport.
    inline constexpr size_t kNoAnchorRow = static_cast<size_t>(-1);

    // The key of one card or row: a 64-bit FNV-1a over framed fields. Equal keys = the element shows the same thing, so
    // a realized element with the key its row asks for is kept as it is. Cheap: a few dozen bytes per field.
    // Not cryptographic: a collision (2^-64 per pair) would keep one stale element until its next change.
    class CardKeyBuilder
    {
    public:
        // Add a text field: its length first, then its UTF-16 code units - so a field boundary is never ambiguous.
        //   text    - the field (an empty one still counts: it frames as length 0).
        //   returns - this builder, for chaining. Never throws.
        CardKeyBuilder& Add(std::wstring_view text) noexcept
        {
            _Mix64(static_cast<uint64_t>(text.size()));
            for (const wchar_t c : text)
            {
                _Byte(static_cast<uint8_t>(static_cast<uint16_t>(c) & 0xFF));
                _Byte(static_cast<uint8_t>((static_cast<uint16_t>(c) >> 8) & 0xFF));
            }
            return *this;
        }

        // Add an integer field (a state, a count, a timestamp): its 8 bytes, prefixed by a type tag so the integer 0
        // and an empty text can never stand for each other.
        //   value   - the field.
        //   returns - this builder. Never throws.
        CardKeyBuilder& AddInt(int64_t value) noexcept
        {
            _Byte(0xA5); // the integer tag
            _Mix64(static_cast<uint64_t>(value));
            return *this;
        }

        // Add a flag field (selected, dormant, warm, ...): one tagged byte.
        //   value   - the flag.
        //   returns - this builder. Never throws.
        CardKeyBuilder& AddFlag(bool value) noexcept
        {
            _Byte(0x5A); // the flag tag
            _Byte(value ? 1 : 0);
            return *this;
        }

        // The key of everything added so far. Never throws.
        uint64_t Value() const noexcept
        {
            return _hash;
        }

    private:
        // FNV-1a 64: the offset basis and the prime (http://www.isthe.com/chongo/tech/comp/fnv/).
        static constexpr uint64_t kOffsetBasis = 14695981039346656037ull;
        static constexpr uint64_t kPrime = 1099511628211ull;

        void _Byte(uint8_t b) noexcept
        {
            _hash ^= b;
            _hash *= kPrime;
        }

        void _Mix64(uint64_t v) noexcept
        {
            for (int i = 0; i < 8; ++i)
            {
                _Byte(static_cast<uint8_t>((v >> (8 * i)) & 0xFF));
            }
        }

        uint64_t _hash{ kOffsetBasis };
    };
}
