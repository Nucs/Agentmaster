// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — UI_THREAD.md §20j item 4 (the Agent Manager page, virtualized and edited in place), the pure half
// (BoardVirtualList.h):
//   1. CardKeyBuilder: FNV-1a 64 from the documented offset basis; deterministic; every field framed, so moving a
//      boundary ("ab"+"c" vs "a"+"bc"), an empty text vs the integer 0 vs a false flag, and the order of two fields
//      all change the key; a single changed fact changes it;
//   2. the defaults the page plans with before a card or row was measured: the Error column's stride is the larger
//      (two more lines), every stride is positive, and kNoAnchorRow is no real row.
// The page's realize passes (AgentManagerContent.Board.cpp / .Tree.cpp) reuse VirtualListWindow.h and KeyedListDiff.h,
// which TestVirtualListWindow / TestKeyedListDiff cover; the passes themselves are checked live after the build.

#include "m5_tests.h"

#include <cstdint>
#include <string>

#include "../BoardVirtualList.h"

void TestBoardVirtualList()
{
    using Agentmaster::CardKeyBuilder;

    // 1. The key.
    {
        CHECK(CardKeyBuilder{}.Value() == 14695981039346656037ull, "card key: an empty key is FNV-1a 64's offset basis");
        const auto make = [] {
            CardKeyBuilder k;
            k.Add(L"session-1").Add(L"My title").AddInt(3).AddFlag(true);
            return k.Value();
        };
        CHECK(make() == make(), "card key: the same fields give the same key");
    }
    {
        CardKeyBuilder a;
        a.Add(L"ab").Add(L"c");
        CardKeyBuilder b;
        b.Add(L"a").Add(L"bc");
        CHECK(a.Value() != b.Value(), "card key: a moved field boundary changes the key (\"ab\"+\"c\" vs \"a\"+\"bc\")");
    }
    {
        CardKeyBuilder text;
        text.Add(L"");
        CardKeyBuilder zero;
        zero.AddInt(0);
        CardKeyBuilder no;
        no.AddFlag(false);
        CHECK(text.Value() != zero.Value() && zero.Value() != no.Value() && text.Value() != no.Value(),
              "card key: an empty text, the integer 0 and a false flag are three different fields");
        CHECK(text.Value() != CardKeyBuilder{}.Value(), "card key: an empty text still counts as a field");
    }
    {
        CardKeyBuilder ab;
        ab.Add(L"title").AddInt(7);
        CardKeyBuilder ba;
        ba.AddInt(7).Add(L"title");
        CHECK(ab.Value() != ba.Value(), "card key: the order of the fields matters");
    }
    {
        const auto keyOf = [](const wchar_t* title, int64_t ctx, bool selected) {
            CardKeyBuilder k;
            k.Add(L"id").Add(title).AddInt(ctx).AddFlag(selected);
            return k.Value();
        };
        const auto base = keyOf(L"Release", 120000, false);
        CHECK(base != keyOf(L"Release!", 120000, false), "card key: a renamed title changes the key");
        CHECK(base != keyOf(L"Release", 120001, false), "card key: one more context token changes the key");
        CHECK(base != keyOf(L"Release", 120000, true), "card key: the selection changes the key");
        CHECK(base == keyOf(L"Release", 120000, false), "card key: nothing changed, the same key");
    }
    {
        // Every UTF-16 unit counts, high byte included: two titles that differ only above 0xFF.
        CardKeyBuilder a;
        a.Add(L"\x05D0");
        CardKeyBuilder b;
        b.Add(L"\x06D0");
        CHECK(a.Value() != b.Value(), "card key: a character's high byte counts (U+05D0 vs U+06D0)");
    }
    {
        CardKeyBuilder big;
        big.AddInt(INT64_MAX);
        CardKeyBuilder neg;
        neg.AddInt(-1);
        CHECK(big.Value() != neg.Value(), "card key: all 8 bytes of an integer count");
    }

    // 2. The defaults.
    CHECK(Agentmaster::kBoardErrorCardDefaultStride > Agentmaster::kBoardCardDefaultStride,
          "board strides: the Error column's default stride is the larger (two more lines)");
    CHECK(Agentmaster::kBoardCardDefaultStride > Agentmaster::kBoardCardMarginBottom && Agentmaster::kTreeRowDefaultStride > 0.0,
          "board strides: every default stride is positive and holds the card's margin");
    CHECK(Agentmaster::kNoAnchorRow == static_cast<size_t>(-1), "board: kNoAnchorRow is no real row");
}
