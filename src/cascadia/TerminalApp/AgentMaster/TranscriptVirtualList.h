// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (TRANSCRIPT_PERF.md "The design of the picks", P1 - the transcript overlay VIRTUALIZED): which items of a
// long list of items of DIFFERENT heights get their real elements, where any item sits, and how tall the two stand-ins for
// all the others are.
//
// WHY: the transcript overlay built every block of a view as live XAML, and XAML's frame costs O(every live element): a
// 73-turn session's Diff tab took 192-224 s to load (2.1 GB), scrolled at ~5 frames a second, froze every window 7-25 s
// on its close and 4.4 minutes on a wrap toggle (TRANSCRIPT_PERF.md, measured on worker2). Only the items near the
// viewport need to exist.
//
// HOW: unlike the side panel's cards (VirtualListWindow.h: one stride for every row), a transcript's items range from one
// line to a 300-line diff card, so every item has its OWN height: MEASURED once it has been laid out, else ESTIMATED
// (the Estimate* functions below). The heights live in a Fenwick tree (ItemHeights): the offset of any item and the item
// at any offset in O(log n), one height changed in O(log n). The content is a top spacer (the items above the realized
// range), the realized items, and a bottom spacer (the items below it); the plan keeps ONE contiguous range realized with
// VirtualListWindow.h's two margins, in DIPs:
//   NEAR - the viewport widened by max(half a viewport, kTranscriptNearMinDip) on each side: the items that must exist.
//          While the realized range covers them, nothing changes.
//   FAR  - the viewport widened by max(one viewport, kTranscriptFarMinDip) on each side: the range realized when NEAR is
//          no longer covered. A realized range spanning more than kTranscriptTrimFactor times FAR's span is trimmed to FAR.
// A measured height that differs from the estimate it replaces moves everything below it; when the item lies ABOVE the
// reader's anchor the caller moves the scroll offset by the same amount (AnchorShift), so the page does not jump.
//
// Pure, header-only, pure-ASCII source (the KeyedListDiff.h idiom): no Windows, no WinRT, so the m5 harness tests it
// without a build of the app. Every std::min / std::max is written (std::min)(...): the harness includes <windows.h>
// without NOMINMAX, whose min / max macros would otherwise eat the calls (C2589).
// Unit-tested: tests_turns.cpp (TestTranscriptVirtualList), beside the overlay's other pure halves (its box tabs, its Diff
// tab, its level guide).

#pragma once

#include "VirtualListWindow.h" // RowRange: the half-open realized range, shared with the side panel's list

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace Agentmaster
{
    // The viewport height used while a view has none yet (DIPs): its first plan runs before its first layout pass, and a
    // guess of a tall viewport realizes enough items for whatever the real one is.
    inline constexpr double kTranscriptFallbackViewportDip = 900.0;
    // The NEAR margin on each side of the viewport: max(this many viewports, kTranscriptNearMinDip).
    inline constexpr double kTranscriptNearViewports = 0.5;
    inline constexpr double kTranscriptNearMinDip = 300.0;
    // The FAR margin: max(this many viewports, kTranscriptFarMinDip) - twice NEAR, so a fresh range leaves half a
    // viewport of scrolling before the next re-realization.
    inline constexpr double kTranscriptFarViewports = 1.0;
    inline constexpr double kTranscriptFarMinDip = 600.0;
    // A realized range spanning more DIPs than this many times the FAR span is trimmed back to FAR (a jump or a viewport
    // that shrank must not keep a far-off range alive).
    inline constexpr double kTranscriptTrimFactor = 2.0;
    // Two heights closer than this (DIPs) are the same height: layout rounding makes a re-measure differ in the last
    // digits, and such a "change" must not move the page or re-lay the spacers.
    inline constexpr double kTranscriptHeightEpsilonDip = 0.05;

    namespace detail
    {
        // A usable height: finite and >= 0, else 0 (an item never gets a negative or NaN height from a caller's bad value).
        //   h       - a height (DIPs).
        //   returns - the height to store. Never throws.
        inline double SaneHeight(double h) noexcept
        {
            return (std::isfinite(h) && h > 0.0) ? h : 0.0;
        }

        // A usable viewport height: finite and > 0, else kTranscriptFallbackViewportDip.
        //   h       - the viewport height (DIPs).
        //   returns - the height to plan with. Never throws.
        inline double SaneTranscriptViewport(double h) noexcept
        {
            return (std::isfinite(h) && h > 0.0) ? h : kTranscriptFallbackViewportDip;
        }
    }

    // Every item's height - measured or estimated - with the prefix sums a virtualized view needs, in a Fenwick tree.
    // An empty list is valid (every query answers 0 / an empty range). Not thread-safe: the overlay owns one per view on
    // its UI thread.
    class ItemHeights
    {
    public:
        // Replace the whole list: every item gets its estimate and counts as NOT measured. O(n).
        //   estimates - one height per item (DIPs); a negative or non-finite value counts as 0.
        //   Throws std::bad_alloc only.
        void Assign(const std::vector<double>& estimates)
        {
            const size_t n = estimates.size();
            _height.assign(n, 0.0);
            _measured.assign(n, false);
            _tree.assign(n + 1, 0.0);
            for (size_t i = 0; i < n; ++i)
            {
                _height[i] = detail::SaneHeight(estimates[i]);
                _tree[i + 1] = _height[i];
            }
            // The O(n) build: each node passes its sum up to its parent once.
            for (size_t i = 1; i <= n; ++i)
            {
                const size_t parent = i + (i & (~i + 1));
                if (parent <= n)
                {
                    _tree[parent] += _tree[i];
                }
            }
            _total = 0.0;
            for (const double h : _height)
            {
                _total += h;
            }
        }

        // The number of items. Never throws.
        size_t Count() const noexcept
        {
            return _height.size();
        }

        // The height of every item together (the content's height without the realized items' own deviations). Never throws.
        double Total() const noexcept
        {
            return _total;
        }

        // Item i's height (DIPs); 0 for an index out of range. Never throws.
        double Height(size_t i) const noexcept
        {
            return i < _height.size() ? _height[i] : 0.0;
        }

        // Whether item i's height was measured (laid out) rather than estimated; false out of range. Never throws.
        bool Measured(size_t i) const noexcept
        {
            return i < _measured.size() && _measured[i];
        }

        // Where item i starts: the heights of items [0, i) summed. i >= Count() gives Total(). O(log n). Never throws.
        double OffsetOf(size_t i) const noexcept
        {
            if (i >= _height.size())
            {
                return _total;
            }
            double sum = 0.0;
            for (size_t k = i; k > 0; k -= (k & (~k + 1)))
            {
                sum += _tree[k];
            }
            return sum;
        }

        // The item whose span [OffsetOf(i), OffsetOf(i) + Height(i)) holds `offset`. A zero-height item (a block of a closed
        // fold) is never returned when a taller one starts at the same offset - offset 0 included, so a list that opens with
        // a closed fold answers its first VISIBLE item. Edges: an offset above the content gives the first item, one at or
        // past its end the last (a list whose every item is zero-height answers the first). O(log n). An empty list answers
        // 0 (the caller checks Count() first). Never throws (a NaN or infinite offset reads as the first item).
        //   offset  - DIPs from the top of the content.
        //   returns - the item's index.
        size_t ItemAt(double offset) const noexcept
        {
            const size_t n = _height.size();
            if (n == 0 || !std::isfinite(offset) || offset < 0.0)
            {
                return 0;
            }
            if (offset >= _total)
            {
                // Past the end: the last item - unless nothing has a height, where every item sits at 0 and the first one
                // is as good an answer as any (and the one a reader at the top expects).
                return _total > 0.0 ? n - 1 : 0;
            }
            // The Fenwick descent: the largest prefix whose sum is <= offset; the item AFTER it holds the offset. Heights are
            // never negative (SaneHeight), so the prefix sums never fall and the descent's greedy steps are exact; a run of
            // zero-height items adds 0 and is stepped over, which is what keeps a hidden item from being answered.
            size_t position = 0;
            double remaining = offset;
            size_t step = 1;
            while ((step << 1) <= n)
            {
                step <<= 1;
            }
            for (; step > 0; step >>= 1)
            {
                const size_t next = position + step;
                if (next <= n && _tree[next] <= remaining)
                {
                    position = next;
                    remaining -= _tree[next];
                }
            }
            return (std::min)(position, n - 1);
        }

        // Set item i's height. A measured height replaces anything; an ESTIMATE never replaces a measured height unless
        // `force` (a change of width makes every measurement stale). A change within kTranscriptHeightEpsilonDip is no
        // change. O(log n).
        //   i        - the item (out of range: nothing happens).
        //   height   - DIPs (negative / non-finite = 0).
        //   measured - the height comes from a layout (true) or an estimate (false).
        //   force    - an estimate replaces a measured height too (and the item counts as not measured again).
        //   returns  - how much the item's height changed (new - old; 0 when nothing changed). Never throws.
        double Set(size_t i, double height, bool measured, bool force = false) noexcept
        {
            if (i >= _height.size())
            {
                return 0.0;
            }
            if (!measured && _measured[i] && !force)
            {
                return 0.0;
            }
            const double h = detail::SaneHeight(height);
            const double delta = h - _height[i];
            _measured[i] = measured;
            if (std::fabs(delta) < kTranscriptHeightEpsilonDip)
            {
                return 0.0;
            }
            _height[i] = h;
            _total += delta;
            for (size_t k = i + 1; k < _tree.size(); k += (k & (~k + 1)))
            {
                _tree[k] += delta;
            }
            return delta;
        }

    private:
        std::vector<double> _height; // each item's current height
        std::vector<bool> _measured; // whether that height came from a layout
        std::vector<double> _tree; // the Fenwick tree, 1-based (_tree[0] unused)
        double _total{ 0.0 }; // the sum of _height
    };

    // The scroll offset clamped to what the content allows: [0, max(0, Total() - viewHeight)].
    //   heights    - the items.
    //   viewTop    - the ScrollViewer's vertical offset (DIPs).
    //   viewHeight - the viewport height (DIPs; 0 / non-finite = the fallback height).
    //   returns    - the clamped offset. Never throws (a non-finite offset reads as 0).
    inline double ClampTranscriptViewTop(const ItemHeights& heights, double viewTop, double viewHeight) noexcept
    {
        const double h = detail::SaneTranscriptViewport(viewHeight);
        const double maxTop = (std::max)(0.0, heights.Total() - h);
        if (!std::isfinite(viewTop) || viewTop <= 0.0)
        {
            return 0.0;
        }
        return (std::min)(viewTop, maxTop);
    }

    // The items that have any part inside the content span [top, bottom), clamped to the list. Unlike the side panel's
    // RowsInSpan, a span that misses the content entirely still gives its nearest item (the first or the last): a plan
    // must always have something to build, and the clamped viewports this is called with never miss it anyway. Zero-height
    // items between two items of the range are part of it (the range is contiguous); the view skips them when it builds.
    //   heights - the items.
    //   top     - the span's top (DIPs from the content's top; may be negative).
    //   bottom  - the span's bottom (exclusive); bottom <= top holds no item.
    //   returns - the range: empty for an empty list or an empty / inverted / non-finite span; one item for a span above
    //             or below the content. Never throws.
    inline RowRange ItemsInSpan(const ItemHeights& heights, double top, double bottom) noexcept
    {
        const size_t n = heights.Count();
        if (n == 0 || !std::isfinite(top) || !std::isfinite(bottom) || bottom <= top)
        {
            return {};
        }
        if (bottom <= 0.0 || top >= heights.Total())
        {
            // Entirely above or below the content: the nearest item, so a plan always has something to show.
            const size_t edge = bottom <= 0.0 ? 0 : n - 1;
            return RowRange{ edge, edge + 1 };
        }
        const size_t first = heights.ItemAt(top);
        // The last item STARTING before `bottom` (ItemAt of the span's last DIP), one past it.
        const size_t last = heights.ItemAt(std::nextafter(bottom, top)) + 1;
        return RowRange{ first, (std::max)(first + 1, (std::min)(last, n)) };
    }

    // The items of the viewport widened by `viewports` viewport heights or `minDip` (whichever is larger) on each side.
    //   heights            - the items.
    //   viewTop, viewHeight - the viewport (clamped / defaulted like ClampTranscriptViewTop).
    //   viewports, minDip   - the margin on each side.
    //   returns             - the range. Never throws.
    inline RowRange WidenedViewportItems(const ItemHeights& heights, double viewTop, double viewHeight, double viewports, double minDip) noexcept
    {
        const double h = detail::SaneTranscriptViewport(viewHeight);
        const double top = ClampTranscriptViewTop(heights, viewTop, h);
        const double margin = (std::max)(viewports * h, minDip);
        return ItemsInSpan(heights, top - margin, top + h + margin);
    }

    // The DIPs a range of items spans (0 for an empty range).
    //   heights - the items; range - the range (clamped to the list).
    //   returns - OffsetOf(last) - OffsetOf(first). Never throws.
    inline double SpanOf(const ItemHeights& heights, RowRange range) noexcept
    {
        const size_t n = heights.Count();
        const RowRange r{ (std::min)(range.first, n), (std::min)(range.last, n) };
        return r.Empty() ? 0.0 : heights.OffsetOf(r.last) - heights.OffsetOf(r.first);
    }

    // Decide which items a view realizes for this viewport (the policy in the header comment): keep `current` while it
    // covers the NEAR items and spans no more than kTranscriptTrimFactor times the FAR span; otherwise the FAR range.
    //   heights    - the items.
    //   viewTop    - the ScrollViewer's vertical offset (DIPs).
    //   viewHeight - the viewport height (DIPs; 0 / non-finite = kTranscriptFallbackViewportDip).
    //   current    - the items realized now.
    //   returns    - the items to realize: `current` (clamped) when nothing has to change. Never throws.
    inline RowRange PlanRealizedItems(const ItemHeights& heights, double viewTop, double viewHeight, RowRange current) noexcept
    {
        const size_t n = heights.Count();
        if (n == 0)
        {
            return {};
        }
        const RowRange clamped{ (std::min)(current.first, n), (std::min)(current.last, n) };
        const RowRange nearItems = WidenedViewportItems(heights, viewTop, viewHeight, kTranscriptNearViewports, kTranscriptNearMinDip);
        const RowRange farItems = WidenedViewportItems(heights, viewTop, viewHeight, kTranscriptFarViewports, kTranscriptFarMinDip);
        const bool coversNear = clamped.Covers(nearItems);
        const bool tooLarge = SpanOf(heights, clamped) > kTranscriptTrimFactor * (std::max)(SpanOf(heights, farItems), 1.0);
        if (coversNear && !tooLarge)
        {
            return clamped;
        }
        return farItems;
    }

    // The items to realize so that `item` can be shown at the TOP of the viewport (a jump: an outline entry, a chain link,
    // a turn kept across a box click): the viewport placed at the item's top, widened by the FAR margin. A jump to an item
    // near the end, whose top cannot reach the viewport's top, still realizes the end of the list.
    //   heights    - the items.
    //   item       - the target; >= Count() gives an empty range.
    //   viewHeight - the viewport height (DIPs; 0 / non-finite = the fallback height).
    //   returns    - the range; it always contains `item` when item < Count(). Never throws.
    inline RowRange ItemsAroundItem(const ItemHeights& heights, size_t item, double viewHeight) noexcept
    {
        if (item >= heights.Count())
        {
            return {};
        }
        const double h = detail::SaneTranscriptViewport(viewHeight);
        RowRange range = WidenedViewportItems(heights, heights.OffsetOf(item), h, kTranscriptFarViewports, kTranscriptFarMinDip);
        // Belt: floating-point rounding must never leave the asked-for item outside its own range.
        range.first = (std::min)(range.first, item);
        range.last = (std::max)(range.last, item + 1);
        return range;
    }

    // The heights of the two stand-ins for the items outside `realized` (reuses the side panel's SpacerHeights shape).
    //   heights  - the items; realized - the realized range (clamped to the list).
    //   returns  - top = the items above the range, bottom = the items below it; each >= 0. Never throws.
    inline SpacerHeights TranscriptSpacersFor(const ItemHeights& heights, RowRange realized) noexcept
    {
        const size_t n = heights.Count();
        const RowRange r{ (std::min)(realized.first, n), (std::min)(realized.last, n) };
        if (r.Empty())
        {
            return SpacerHeights{ heights.Total(), 0.0 };
        }
        const double top = heights.OffsetOf(r.first);
        const double bottom = heights.Total() - heights.OffsetOf(r.last);
        return SpacerHeights{ (std::max)(0.0, top), (std::max)(0.0, bottom) };
    }

    // How far the scroll offset must move when item `changed` got `delta` DIPs taller (negative: shorter) so the reader's
    // ANCHOR item - the one at the viewport's top - stays where it is on screen: the whole delta when the changed item lies
    // above the anchor, nothing when it is the anchor itself or below it (its growth happens under the reader's eye).
    //   changed - the item whose height changed; anchor - the item at the viewport's top; delta - the change (DIPs).
    //   returns - the offset change (DIPs). Never throws.
    inline double AnchorShift(size_t changed, size_t anchor, double delta) noexcept
    {
        return (changed < anchor && std::isfinite(delta)) ? delta : 0.0;
    }

    // ---- building a plan a little at a time (P3: a tick builds what its budget allows) ------------------------------
    // A plan can hold more than one tick may build (a jump realizes a whole FAR range; a card counts its lines), so the
    // view grows its realized range ONE ITEM AT A TIME at either end, nearest to the viewport first: the screen fills in
    // the first tick and the margins in the next ones. The realized range stays CONTIGUOUS throughout, so the two spacers
    // always stand for everything else and the content is always Total() tall.

    // The overlap of two ranges - what of the realized items a new plan keeps.
    //   a, b    - the ranges.
    //   returns - their intersection; an empty range (first == last, placed at the larger first) when they do not meet.
    //             Never throws.
    inline RowRange IntersectItemRanges(RowRange a, RowRange b) noexcept
    {
        const size_t first = (std::max)(a.first, b.first);
        const size_t last = (std::min)(a.last, b.last);
        return last > first ? RowRange{ first, last } : RowRange{ first, first };
    }

    // Where an EMPTY realized range starts growing inside `target` (a first open, a jump, a plan that kept nothing): the
    // item at the viewport's top edge, moved into the target when it lies outside it.
    //   heights    - the items.
    //   target     - the plan (non-empty; an empty one answers its first).
    //   viewTop    - the ScrollViewer's vertical offset (DIPs; clamped like ClampTranscriptViewTop).
    //   viewHeight - the viewport height (DIPs; 0 / non-finite = the fallback height).
    //   returns    - the item index in [target.first, target.last), or target.first for an empty target. Never throws.
    inline size_t RealizeStartItem(const ItemHeights& heights, RowRange target, double viewTop, double viewHeight) noexcept
    {
        if (target.Empty())
        {
            return target.first;
        }
        const size_t atTop = heights.ItemAt(ClampTranscriptViewTop(heights, viewTop, viewHeight));
        return (std::min)((std::max)(atTop, target.first), target.last - 1);
    }

    // What of the realized items a new plan KEEPS before it grows (the first step of every realization): their overlap with
    // the plan - while that overlap still holds an item on screen. When it holds none (a jump, a scroll faster than the
    // margins, a plan that kept nothing), every realized item goes and the range starts again, empty, at the viewport
    // (RealizeStartItem): growing toward the screen through a margin's worth of items nobody sees would only delay the
    // first lines the reader does see. The answer always lies inside `target`, and growing it with NextRealizeStep then
    // builds every item by its distance to the viewport, nearest first (the visible ones before any margin item).
    //   heights    - the items.
    //   realized   - the items built now.
    //   target     - the new plan (PlanRealizedItems).
    //   viewTop, viewHeight - the viewport.
    //   returns    - the range to keep (possibly empty, placed where growing starts). Never throws.
    inline RowRange KeptRealizedItems(const ItemHeights& heights, RowRange realized, RowRange target, double viewTop, double viewHeight) noexcept
    {
        const RowRange kept = IntersectItemRanges(realized, target);
        const double h = detail::SaneTranscriptViewport(viewHeight);
        const double top = ClampTranscriptViewTop(heights, viewTop, h);
        const RowRange visible = ItemsInSpan(heights, top, top + h);
        if (!kept.Empty() && !IntersectItemRanges(kept, visible).Empty())
        {
            return kept;
        }
        const size_t start = RealizeStartItem(heights, target, viewTop, viewHeight);
        return RowRange{ start, start };
    }

    // How far item i lies from the viewport, in DIPs: 0 when any part of it is inside, else the gap between the item's
    // edge and the viewport's nearer edge.
    //   heights - the items; i - an item (out of range: the gap to the content's end).
    //   viewTop, viewHeight - the viewport (clamped / defaulted like ClampTranscriptViewTop).
    //   returns - the gap (>= 0). Never throws.
    inline double ItemGapToViewport(const ItemHeights& heights, size_t i, double viewTop, double viewHeight) noexcept
    {
        const double h = detail::SaneTranscriptViewport(viewHeight);
        const double top = ClampTranscriptViewTop(heights, viewTop, h);
        const double itemTop = heights.OffsetOf(i);
        const double itemBottom = itemTop + heights.Height(i);
        if (itemBottom <= top)
        {
            return top - itemBottom; // above the viewport (a zero-height item AT the top edge counts as touching it: 0)
        }
        if (itemTop >= top + h)
        {
            return itemTop - (top + h); // below it
        }
        return 0.0;
    }

    // Which end of the realized range grows next.
    enum class RealizeStep : unsigned char
    {
        None, // the realized range is the target: nothing left to build
        Down, // build item realized.last (the next one below)
        Up, // build item realized.first - 1 (the next one above)
    };

    // The next item to build while `realized` grows toward `target`: the one of the two candidates (just below the range,
    // just above it) that lies nearer the viewport; on a tie the one BELOW (the reading direction, and an item above would
    // push the reader's place down until its height is measured). Precondition: realized lies inside target (the caller
    // trims first with IntersectItemRanges); anything else answers None for the side that sticks out.
    //   heights    - the items; target - the plan; realized - what is built now (may be empty, placed by RealizeStartItem).
    //   viewTop, viewHeight - the viewport.
    //   returns    - the step. Never throws.
    inline RealizeStep NextRealizeStep(const ItemHeights& heights, RowRange target, RowRange realized, double viewTop, double viewHeight) noexcept
    {
        const bool canDown = realized.last < target.last && realized.last < heights.Count();
        const bool canUp = realized.first > target.first && realized.first > 0;
        if (canDown && canUp)
        {
            const double below = ItemGapToViewport(heights, realized.last, viewTop, viewHeight);
            const double above = ItemGapToViewport(heights, realized.first - 1, viewTop, viewHeight);
            return below <= above ? RealizeStep::Down : RealizeStep::Up;
        }
        if (canDown)
        {
            return RealizeStep::Down;
        }
        return canUp ? RealizeStep::Up : RealizeStep::None;
    }

    // ---- estimates --------------------------------------------------------------------------------------------------
    // Heights for items never laid out: rough on purpose (a measured height replaces each one the moment its item is
    // realized), but proportional to what the item holds, so the scroll bar, an offset and a jump are near the truth on a
    // page of mostly unrealized items. The numbers are the overlay's own metrics, passed in (TranscriptMetrics).

    // The fonts and widths an estimate needs, in DIPs.
    struct TranscriptMetrics
    {
        double width{ 800.0 }; // the text column's width (the viewport's width less the view's padding)
        double bodyCharWidth{ 7.2 }; // the average advance of a body-font character
        double bodyLineHeight{ 20.0 }; // one body line
        double codeCharWidth{ 7.2 }; // the average advance of a monospace character
        double codeLineHeight{ 18.0 }; // one code line (a code panel; a diff line is diffLineHeight)
        double diffLineHeight{ 19.0 }; // one diff line (the cards' BlockLineHeight)
        bool wrap{ true }; // lines wrap at `width` (the ↵ toggle); off: one visual line per text line
    };

    // How many visual lines a text line of `chars` characters takes at `charWidth` in `width` (at least 1; 1 when not
    // wrapping or when the inputs are unusable).
    //   chars, charWidth, width - the line and the column; wrap - whether lines wrap.
    //   returns - the visual lines. Never throws.
    inline size_t EstimateVisualLines(size_t chars, double charWidth, double width, bool wrap) noexcept
    {
        if (!wrap || chars == 0 || !(charWidth > 0.0) || !(width > 0.0) || !std::isfinite(charWidth) || !std::isfinite(width))
        {
            return 1;
        }
        const double perLine = (std::max)(1.0, std::floor(width / charWidth));
        return static_cast<size_t>(std::ceil(static_cast<double>(chars) / perLine));
    }

    // The height of a block of text given its hard lines' lengths: each line's visual lines times the line height.
    //   lineLengths - the characters of each hard line (an empty vector = one empty line).
    //   charWidth, lineHeight - the font's average advance and line height (DIPs).
    //   metrics     - the column's width and the wrap mode.
    //   returns     - the height (DIPs), at least one line. Never throws.
    inline double EstimateLinesHeight(const std::vector<size_t>& lineLengths, double charWidth, double lineHeight, const TranscriptMetrics& metrics) noexcept
    {
        size_t visual = 0;
        for (const size_t chars : lineLengths)
        {
            visual += EstimateVisualLines(chars, charWidth, metrics.width, metrics.wrap);
        }
        visual = (std::max)(visual, size_t{ 1 });
        return static_cast<double>(visual) * (std::max)(lineHeight, 0.0);
    }
}
