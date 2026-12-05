// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (TRANSCRIPT_PERF.md "The design of the picks", P1 with P3): a VIRTUALIZED vertical list of items of different
// heights inside a ScrollViewer - the transcript overlay's views. Only the items near the viewport have elements; a spacer
// above and one below stand for all the others, so the scroll extent is the whole list's height whatever is built.
//
// WHY: the overlay kept every block of a view as live XAML, and XAML's frame costs O(every live element): a 73-turn
// session's Diff tab took 192-224 s to load (2.1 GB), scrolled at ~5 frames a second, froze every window 7-25 s on close
// and 4.4 minutes on a wrap toggle (TRANSCRIPT_PERF.md). With this list a view holds a few screens of elements whatever
// the session's size.
//
// HOW (the arithmetic is AgentMaster/TranscriptVirtualList.h's, pure and harness-tested):
//   - every item's height lives in a Fenwick tree (ItemHeights): ESTIMATED by the owner until the item's element was laid
//     out, MEASURED after (a synchronous Measure right after the element is inserted, when the column's width is known, and
//     every later change through the element's SizeChanged);
//   - the content is [top spacer][realized items][bottom spacer]; the spacers are OffsetOf(first) and
//     Total - OffsetOf(last) tall, so the realized items sit exactly where the tree says;
//   - a TICK (the owner's low-priority dispatcher item) plans which items to realize (PlanRealizedItems: NEAR / FAR margins
//     in DIPs), keeps what the plan holds while it is on screen (KeptRealizedItems), releases the rest, and grows the
//     range ONE ITEM AT A TIME, nearest the viewport first (NextRealizeStep), until a time or work budget is spent (P3):
//     the screen fills in the first tick and the margins in the next ones;
//   - the READER'S PLACE is kept by XAML's own scroll anchoring: every realized element is a CanBeScrollAnchor candidate,
//     and the ScrollViewer shifts its offset inside its own ArrangeOverride whenever a layout change moves the anchor (an
//     item measured at another height than its estimate, a spacer that changed, a fold opened above) - the same pass, so
//     nothing jumps for a frame, and it cooperates with touch and wheel inertia, which an offset set from here would cut
//     off. While a JUMP lands (an outline entry, a chain link, a turn kept across a box click) the jump's target is the
//     anchor (AnchorRequested); after the target's first layout its real place is read and the offset corrected - "jump
//     by the estimate, then correct to the measured place". The END-FOLLOW (the ↓ button, End) pins the real end the same
//     way until the last items are measured.
//
// Ownership and threads: one per view, owned by the overlay's LevelView, UI thread only. The XAML handlers it registers
// (each element's SizeChanged, the scroll view's AnchorRequested) hold only a weak_ptr to its state and capture no
// element (CLAUDE.md "A handler that captures its own element"), so they are harmless after it dies. Its destructor
// touches no XAML (the CLAUDE.md "fire_and_forget last reference" gotcha: a page can die off the UI thread).

#pragma once

#include "AgentCatchLog.h" // AgentLogCaughtException - Rule #18 for a contained build or layout failure
#include "AgentMaster/TranscriptVirtualList.h" // ItemHeights, PlanRealizedItems, KeptRealizedItems, NextRealizeStep

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Automation.Peers.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Media.h>

#include <chrono>
#include <cmath>
#include <functional>
#include <limits>
#include <memory>
#include <utility>
#include <vector>

namespace winrt::TerminalApp::implementation
{
    // What a virtualized list asks of its owner, per item. Every function is called on the UI thread, during a tick or a
    // call into the list; none may call back into the list.
    struct AgentVirtualItemsSource
    {
        // How many items the list has (fixed between two Reset calls).
        std::function<size_t()> count;
        // Whether item i takes room (false: a block of a closed fold - height 0, no element).
        std::function<bool(size_t)> shown;
        // Item i's estimated height as shown (DIPs, its gap included); only asked while it is shown.
        std::function<double(size_t)> estimate;
        // Item i's element. May throw (a XAML failure): the list then shows a one-line note in its place, logged.
        std::function<winrt::Windows::UI::Xaml::FrameworkElement(size_t)> build;
        // Item i's work units for a tick's budget (P3): a diff card's lines, else 1. Optional (1 when empty).
        std::function<size_t(size_t)> cost;
        // Item i's element left the list: forget every reference to its XAML (a diff card's parts). Optional.
        std::function<void(size_t)> released;
        // The list wants a tick (a measured height changed): the owner queues one. Optional.
        std::function<void()> wake;
    };

    class AgentVirtualItems
    {
    public:
        // Creates the content panels (UI thread). Throws winrt::hresult_error when XAML cannot make them.
        AgentVirtualItems()
        {
            _state = std::make_shared<State>();
            _state->self = _state; // what each element's SizeChanged handler holds: never a strong reference
            auto& s = *_state;
            s.content = winrt::Windows::UI::Xaml::Controls::StackPanel{};
            s.top = winrt::Windows::UI::Xaml::Controls::Border{};
            s.bottom = winrt::Windows::UI::Xaml::Controls::Border{};
            // The realized items' panel is ONE UI Automation node (AccessibilityView Raw, the chunk panels' recipe - its
            // peer is made by FrameworkElementAutomationPeer on demand): a UIA walk sees a few screens of items in one list.
            s.items = winrt::Windows::UI::Xaml::Controls::StackPanel{};
            winrt::Windows::UI::Xaml::Automation::AutomationProperties::SetAccessibilityView(s.items, winrt::Windows::UI::Xaml::Automation::Peers::AccessibilityView::Raw);
            s.top.Height(0.0);
            s.bottom.Height(0.0);
            s.content.Children().Append(s.top);
            s.content.Children().Append(s.items);
            s.content.Children().Append(s.bottom);
        }

        // Never touches XAML (see the file comment): the panels die with their last reference, wherever that is.
        ~AgentVirtualItems() = default;

        AgentVirtualItems(const AgentVirtualItems&) = delete;
        AgentVirtualItems& operator=(const AgentVirtualItems&) = delete;

        // The list's content: put it inside the scroll view's content (the overlay's view.content stack).
        // Returns the [top spacer][items][bottom spacer] stack. Never throws.
        winrt::Windows::UI::Xaml::FrameworkElement Content() const noexcept
        {
            return _state->content;
        }

        // Attach the list to its scroll view and its owner. Call once, before Reset.
        // Parameters: scroll - the view's ScrollViewer (its anchor ratio is set to the top); source - the owner's answers.
        // Throws winrt::hresult_error on a XAML failure (the caller contains it).
        void Bind(const winrt::Windows::UI::Xaml::Controls::ScrollViewer& scroll, AgentVirtualItemsSource source)
        {
            auto& s = *_state;
            s.scroll = scroll;
            s.source = std::move(source);
            // The anchor point at the viewport's top edge (the default, set explicitly): the item the reader reads at the
            // top stays where it is through every layout change.
            scroll.VerticalAnchorRatio(0.0);
            scroll.AnchorRequested([weak = std::weak_ptr<State>{ _state }](const winrt::Windows::UI::Xaml::Controls::ScrollViewer&,
                                                                           const winrt::Windows::UI::Xaml::Controls::AnchorRequestedEventArgs& args) {
                try
                {
                    if (const auto state = weak.lock())
                    {
                        if (const auto anchor = state->PreferredAnchor())
                        {
                            args.Anchor(anchor);
                        }
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the scroll view picks its own anchor this pass.
                    ::Agentmaster::AgentLogCaughtException(L"AgentVirtualItems anchor");
                }
            });
        }

        // A new list (a render landed): every item estimated afresh, nothing realized, the view at its top.
        // Throws winrt::hresult_error / std::bad_alloc (the caller contains them).
        void Reset()
        {
            auto& s = *_state;
            s.ReleaseAll();
            const size_t n = s.source.count ? s.source.count() : 0;
            std::vector<double> estimates(n, 0.0);
            for (size_t i = 0; i < n; ++i)
            {
                estimates[i] = s.ShownEstimate(i);
            }
            s.heights.Assign(estimates);
            s.realized = ::Agentmaster::RowRange{};
            s.jumpItem = kNone;
            s.followEnd = false;
            s.plannedTop = std::numeric_limits<double>::quiet_NaN();
            s.UpdateSpacers();
        }

        // The column's width or the wrap mode changed (a resize, the ↵ toggle, full screen): every item NOT realized gets a
        // fresh estimate (a measurement made at the old width is stale); the realized ones are laid out again by XAML and
        // report their new heights through SizeChanged. The reader's place is kept by the anchoring.
        // Throws winrt::hresult_error (the caller contains it).
        void Reestimate()
        {
            auto& s = *_state;
            const size_t n = s.heights.Count();
            for (size_t i = 0; i < n; ++i)
            {
                if (!s.realized.Contains(i) || !s.ElementAt(i))
                {
                    s.heights.Set(i, s.ShownEstimate(i), false, true);
                }
            }
            s.UpdateSpacers();
        }

        // Items [first, last) changed whether they are shown (a fold opened or closed): each gets 0 (hidden) or its estimate
        // (shown), and the realized range is cut at the first of them, so the next tick builds what is now shown there.
        // Parameters: first, last - the items (clamped to the list).
        // Throws winrt::hresult_error (the caller contains it).
        void SetShown(size_t first, size_t last)
        {
            auto& s = *_state;
            const size_t n = s.heights.Count();
            last = (std::min)(last, n);
            for (size_t i = first; i < last; ++i)
            {
                s.heights.Set(i, s.ShownEstimate(i), false, true);
            }
            // Only a change that reaches the built items rebuilds them; one wholly above them only moves them (the top spacer
            // changes, and the scroll view's anchoring keeps the reader's line in place).
            if (first < last && last > s.realized.first)
            {
                s.CutFrom(first);
            }
            s.UpdateSpacers();
        }

        // Item `item`'s element must be built again (its look changed: a card opened, a fold row's chevron flipped): it and
        // the realized items after it are released, and its height is estimated again; the next tick rebuilds them.
        // Parameters: item - the item.
        // Throws winrt::hresult_error (the caller contains it).
        void Invalidate(size_t item)
        {
            auto& s = *_state;
            if (item >= s.heights.Count())
            {
                return;
            }
            s.heights.Set(item, s.ShownEstimate(item), false, true);
            s.CutFrom(item);
            s.UpdateSpacers();
        }

        // Build what the viewport needs: plan, keep, release, then grow nearest the viewport first until `budget` elapsed or
        // `unitBudget` work units were built (at least one item per tick, so a slow machine still progresses); a pending
        // jump is corrected to its target's measured place, and the end-follow pins the real end.
        // Parameters: budget - the tick's time; unitBudget - its work units (P3: a card counts its lines).
        // Returns true while there is more to do (the owner queues another tick).
        // Throws winrt::hresult_error (the owner's tick contains it; what is built stays).
        bool Tick(std::chrono::steady_clock::duration budget, size_t unitBudget)
        {
            auto& s = *_state;
            if (!s.scroll || s.heights.Count() == 0)
            {
                return false;
            }
            // Once per tick: a ChangeView's offset is dropped once the view reached it (or gave up on it), then the motion
            // corrects itself against the layout the previous tick's elements got.
            s.AdvancePlanned();
            s.CorrectMotion();
            const double viewHeight = s.scroll.ViewportHeight();
            const double top = s.PlanningTop();
            const auto target = ::Agentmaster::PlanRealizedItems(s.heights, top, viewHeight, s.realized);
            s.KeepOnly(::Agentmaster::KeptRealizedItems(s.heights, s.realized, target, top, viewHeight));
            const auto started = std::chrono::steady_clock::now();
            size_t units = 0;
            bool grew = false;
            for (;;)
            {
                const auto step = ::Agentmaster::NextRealizeStep(s.heights, target, s.realized, top, viewHeight);
                if (step == ::Agentmaster::RealizeStep::None)
                {
                    break;
                }
                if (grew && (units >= unitBudget || std::chrono::steady_clock::now() - started >= budget))
                {
                    break; // the budget is spent: the next tick goes on
                }
                const size_t item = step == ::Agentmaster::RealizeStep::Down ? s.realized.last : s.realized.first - 1;
                units += s.source.cost ? (std::max)(s.source.cost(item), size_t{ 1 }) : 1;
                s.Grow(step);
                grew = true;
            }
            s.UpdateSpacers();
            const bool more = ::Agentmaster::NextRealizeStep(s.heights, target, s.realized, top, viewHeight) != ::Agentmaster::RealizeStep::None;
            return more || s.jumpItem != kNone || s.followEnd || std::isfinite(s.plannedTop);
        }

        // Scroll so item `item` sits `gap` DIPs below the top edge: the offset from the tree now (estimates above it),
        // corrected after the target's first layout (Tick), the target anchored meanwhile.
        // Parameters: item - the target; gap - the air above its element's top (the overlay's kSessionJumpGap).
        // Throws winrt::hresult_error (the caller contains it).
        void JumpToItem(size_t item, double gap)
        {
            auto& s = *_state;
            if (item >= s.heights.Count() || !s.scroll)
            {
                return;
            }
            s.followEnd = false;
            s.jumpItem = item;
            s.jumpGap = gap;
            s.jumpTries = 0;
            // The element's own top: past its gap (the margin it carries), like a laid-out element's TransformToVisual.
            s.ChangeViewTo(s.heights.OffsetOf(item) + s.GapOf(item) - gap);
        }

        // Make a change that rebuilds part of the list (a fold opened or closed, every fold flipped) and keep the line the
        // reader reads at the top of the view where it is: the item at the top edge and how far its element's top sits from
        // the edge are read FIRST, `change` runs, then the view jumps to put that item back exactly there (corrected after its
        // layout, like any jump). Needed because the change may release the very element XAML's anchoring would have kept.
        // Parameters: change - the change (it may call SetShown / Invalidate on this list).
        // Throws what `change` throws, and winrt::hresult_error on a XAML failure (the caller contains it).
        template <typename Change>
        void KeepTopThrough(Change&& change)
        {
            auto& s = *_state;
            size_t anchor = kNone;
            double gap = 0.0;
            if (s.scroll && s.heights.Count() > 0)
            {
                anchor = s.heights.ItemAt(s.PlanningTop());
                if (const auto element = s.ElementAt(anchor))
                {
                    gap = element.TransformToVisual(s.content).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f }).Y - s.scroll.VerticalOffset();
                }
            }
            change();
            if (anchor != kNone && anchor < s.heights.Count())
            {
                // `gap` may be negative (the item started above the edge): JumpToItem puts its top that far from the edge.
                JumpToItem(anchor, gap);
            }
        }

        // Scroll to the top. Throws winrt::hresult_error (the caller contains it).
        void JumpToTop()
        {
            auto& s = *_state;
            s.jumpItem = kNone;
            s.followEnd = false;
            if (s.scroll)
            {
                s.ChangeViewTo(0.0);
            }
        }

        // Scroll to the real end and keep there while the last items are built and measured (the ↓ button, End).
        // Throws winrt::hresult_error (the caller contains it).
        void JumpToEnd()
        {
            auto& s = *_state;
            if (!s.scroll)
            {
                return;
            }
            s.jumpItem = kNone;
            s.followEnd = true;
            s.followTicks = 0;
            s.ChangeViewTo(s.heights.Total());
        }

        // The reader moved the view (a wheel, a press, a key): a jump's correction and the end-follow stop.
        // Never throws.
        void CancelMotion() noexcept
        {
            auto& s = *_state;
            s.jumpItem = kNone;
            s.followEnd = false;
            s.plannedTop = std::numeric_limits<double>::quiet_NaN();
        }

        // Whether the end-follow is on (the jump buttons hide ↓ meanwhile). Never throws.
        bool FollowingEnd() const noexcept
        {
            return _state->followEnd;
        }

        // The item at the viewport's top edge, `slack` DIPs below it (the tree's answer: the realized items sit where the
        // tree says, the others are spacer). kNone for an empty list. Never throws (a failed read answers kNone).
        size_t ItemAtTop(double slack) const noexcept
        {
            try
            {
                // Non-const: the planning offset clears itself once the view reached it (constness does not reach through
                // the shared state).
                auto& s = *_state;
                if (!s.scroll || s.heights.Count() == 0)
                {
                    return kNone;
                }
                return s.heights.ItemAt(s.PlanningTop() + slack);
            }
            catch (...)
            {
                ::Agentmaster::AgentLogCaughtException(L"AgentVirtualItems item at top");
                return kNone;
            }
        }

        // Item `item`'s top in the list's own coordinates - the tree's answer (measured heights where built, estimates
        // elsewhere, nothing for a hidden item): the coordinates ItemAtTop and the scroll view's offset speak (the Diff
        // outline's dominant-turn rule measures each turn's span with it). Past the end: the list's whole height.
        // Never throws.
        double ItemOffset(size_t item) const noexcept
        {
            return _state->heights.OffsetOf(item);
        }

        // The items that have their slots realized now, [first, last) (empty when none; a hidden item in it has no element):
        // what a change of look must build again (the code theme's switch rebuilds the code among them). Never throws.
        ::Agentmaster::RowRange RealizedRange() const noexcept
        {
            return _state->realized;
        }

        // Item `item`'s element while it is realized, else null. Never throws.
        winrt::Windows::UI::Xaml::FrameworkElement ElementOf(size_t item) const noexcept
        {
            return _state->ElementAt(item);
        }

        // How many items have an element now (a diagnostic, the [transcript] log line). Never throws.
        size_t RealizedCount() const noexcept
        {
            size_t n = 0;
            for (const auto& element : _state->elements)
            {
                n += element ? 1 : 0;
            }
            return n;
        }

        // The whole list's height (DIPs; the extent the scroll view shows). Never throws.
        double TotalHeight() const noexcept
        {
            return _state->heights.Total();
        }

        // Release every element (the view is being thrown away, or re-rendered). Throws winrt::hresult_error.
        void ReleaseAll()
        {
            _state->ReleaseAll();
        }

        // "No item".
        static constexpr size_t kNone = static_cast<size_t>(-1);

    private:
        // Everything the handlers reach (weakly): the tree, the realized range and its elements, the panels, the motion.
        struct State
        {
            AgentVirtualItemsSource source;
            ::Agentmaster::ItemHeights heights;
            // The realized range: items [first, last) are BUILT (an element) or HIDDEN (null: a closed fold's block).
            ::Agentmaster::RowRange realized{};
            std::vector<winrt::Windows::UI::Xaml::FrameworkElement> elements; // elements[i - realized.first]
            winrt::Windows::UI::Xaml::Controls::StackPanel content{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border top{ nullptr };
            winrt::Windows::UI::Xaml::Controls::StackPanel items{ nullptr };
            winrt::Windows::UI::Xaml::Controls::Border bottom{ nullptr };
            winrt::Windows::UI::Xaml::Controls::ScrollViewer scroll{ nullptr };
            // A jump in progress: its item (kNone: none), the air above it, and how many corrections it took.
            size_t jumpItem = kNone;
            double jumpGap = 0.0;
            int jumpTries = 0;
            // The end-follow is on, and how many ticks it has run (a cap: an end that never settles - an extent the scroll view
            // keeps a hair off the tree's - must not keep ticks coming forever).
            bool followEnd = false;
            int followTicks = 0;
            // The offset a ChangeView asked for, until the scroll view reports it (NaN: none) - a plan made in the same
            // tick as the jump must be made for where the view is GOING - and how many ticks it has waited.
            double plannedTop = std::numeric_limits<double>::quiet_NaN();
            int plannedTicks = 0;

            // Item i's height as the tree should have it while it is not measured: its estimate when shown, else 0.
            double ShownEstimate(size_t i) const
            {
                if (source.shown && !source.shown(i))
                {
                    return 0.0;
                }
                return source.estimate ? source.estimate(i) : 0.0;
            }

            // Item i's gap (its element's top margin) - the part of its slot above its own box. 0 when not built.
            double GapOf(size_t i) const noexcept
            {
                try
                {
                    if (const auto element = ElementAt(i))
                    {
                        return element.Margin().Top;
                    }
                }
                catch (...)
                {
                    ::Agentmaster::AgentLogCaughtException(L"AgentVirtualItems gap");
                }
                return 0.0;
            }

            // Item i's element, or null (not realized, or hidden). Never throws.
            winrt::Windows::UI::Xaml::FrameworkElement ElementAt(size_t i) const noexcept
            {
                if (!realized.Contains(i) || i - realized.first >= elements.size())
                {
                    return nullptr;
                }
                return elements[i - realized.first];
            }

            // The offset to plan with: where a ChangeView sends the view while it has not got there, else where it is. A read
            // only (the outline's highlight asks it as often as it likes); AdvancePlanned moves the wait on, once per tick.
            double PlanningTop() const
            {
                return std::isfinite(plannedTop) ? plannedTop : scroll.VerticalOffset();
            }

            // Once per tick: drop the planned offset once the view reached it, or after two ticks (a target the extent could
            // not reach is clamped by the view and never reported).
            void AdvancePlanned()
            {
                if (std::isfinite(plannedTop) && (std::fabs(scroll.VerticalOffset() - plannedTop) <= 1.0 || ++plannedTicks > 2))
                {
                    plannedTop = std::numeric_limits<double>::quiet_NaN();
                }
            }

            // A ChangeView to `offset` (clamped to the extent the TREE gives), laid out first so the scroll view clamps to the
            // real extent (the overlay's UpdateLayout-then-ChangeView recipe), remembered as the planning offset.
            void ChangeViewTo(double offset)
            {
                UpdateSpacers();
                scroll.UpdateLayout();
                const double maxTop = (std::max)(0.0, heights.Total() - scroll.ViewportHeight());
                const double target = (std::min)((std::max)(offset, 0.0), maxTop);
                scroll.ChangeView(nullptr, target, nullptr, true /* disableAnimation: a jump, not a glide */);
                plannedTop = target;
                plannedTicks = 0;
            }

            // A jump's correction and the end-follow, run at the start of a tick (after the previous tick's elements were
            // laid out): the target's real place is read and the view moved there; the end is pinned while followed.
            void CorrectMotion()
            {
                if (jumpItem != kNone && source.shown && !source.shown(jumpItem))
                {
                    jumpItem = kNone; // a target that takes no room (a block of a closed fold) has no place to correct to
                }
                if (jumpItem != kNone && !ElementAt(jumpItem) && !std::isfinite(plannedTop) && ++jumpTries > 6)
                {
                    jumpItem = kNone; // its element never came (the plan moved on): the view stays where the estimate put it
                }
                if (jumpItem != kNone)
                {
                    const auto element = ElementAt(jumpItem);
                    if (element && element.ActualHeight() > 0.0)
                    {
                        const double at = element.TransformToVisual(content).TransformPoint(winrt::Windows::Foundation::Point{ 0.0f, 0.0f }).Y;
                        const double want = (std::max)(0.0, at - jumpGap);
                        if (std::fabs(scroll.VerticalOffset() - want) > 1.0 && jumpTries < 6 && !std::isfinite(plannedTop))
                        {
                            ++jumpTries;
                            scroll.ChangeView(nullptr, want, nullptr, true);
                            plannedTop = want;
                            plannedTicks = 0;
                        }
                        else if (!std::isfinite(plannedTop))
                        {
                            jumpItem = kNone; // landed (or gave up after six corrections)
                        }
                    }
                }
                if (followEnd && ++followTicks > 240)
                {
                    followEnd = false; // ~3 s of ticks without the end settling: the view stays where it got to
                }
                if (followEnd)
                {
                    const double end = scroll.ScrollableHeight();
                    const bool built = realized.last >= heights.Count() && realized.last > realized.first;
                    if (scroll.VerticalOffset() < end - 1.0 && !std::isfinite(plannedTop))
                    {
                        scroll.ChangeView(nullptr, end, nullptr, true);
                        plannedTop = end;
                        plannedTicks = 0;
                    }
                    else if (built && !std::isfinite(plannedTop) && std::fabs(end - (std::max)(0.0, heights.Total() - scroll.ViewportHeight())) <= 1.0)
                    {
                        // The last items are built, the scroll view's extent is the tree's (every height in), and the view
                        // sits on that end: settled. (A list shorter than its viewport settles at once: both ends are 0.)
                        followEnd = false;
                    }
                }
            }

            // The element the scroll view should keep in place this pass: a landing jump's target, the followed end's last
            // element, else none (the scroll view picks the candidate nearest the top edge).
            winrt::Windows::UI::Xaml::UIElement PreferredAnchor() const
            {
                if (jumpItem != kNone)
                {
                    if (const auto element = ElementAt(jumpItem))
                    {
                        return element;
                    }
                }
                if (followEnd && realized.last >= heights.Count())
                {
                    for (size_t k = elements.size(); k-- > 0;)
                    {
                        if (elements[k])
                        {
                            return elements[k];
                        }
                    }
                }
                return nullptr;
            }

            // The spacers for the realized range: the items above it and the items below it. Set only on a change (each
            // set re-lays the content out).
            void UpdateSpacers()
            {
                const double above = heights.OffsetOf(realized.first);
                const double below = (std::max)(0.0, heights.Total() - heights.OffsetOf((std::max)(realized.first, realized.last)));
                if (std::fabs(top.Height() - above) > ::Agentmaster::kTranscriptHeightEpsilonDip)
                {
                    top.Height(above);
                }
                if (std::fabs(bottom.Height() - below) > ::Agentmaster::kTranscriptHeightEpsilonDip)
                {
                    bottom.Height(below);
                }
            }

            // Build item i's element (null when hidden): the owner's build, a scroll-anchor candidate, its height reported on
            // every size change. A build that throws becomes a one-line note (logged), so the list never stalls on one item.
            winrt::Windows::UI::Xaml::FrameworkElement Build(size_t i, const std::weak_ptr<State>& weak)
            {
                if (source.shown && !source.shown(i))
                {
                    return nullptr;
                }
                winrt::Windows::UI::Xaml::FrameworkElement element{ nullptr };
                try
                {
                    element = source.build(i);
                }
                catch (...)
                {
                    // Rule #18. Recovery: a note in the item's place; the rest of the view still builds.
                    ::Agentmaster::AgentLogCaughtException(L"AgentVirtualItems build");
                }
                if (!element)
                {
                    winrt::Windows::UI::Xaml::Controls::TextBlock note;
                    note.Text(L"This part of the transcript could not be drawn (the details are in hooks.log).");
                    note.Opacity(0.6);
                    note.TextWrapping(winrt::Windows::UI::Xaml::TextWrapping::Wrap);
                    element = note;
                }
                element.CanBeScrollAnchor(true);
                // The measured height, from every layout of the element (a resize, a wrap toggle, a card's expansion): the
                // tree follows, the spacers too, and the owner is asked for a tick (the plan may need more items now).
                element.SizeChanged([weak, i](const winrt::Windows::Foundation::IInspectable& sender, const winrt::Windows::UI::Xaml::SizeChangedEventArgs&) {
                    try
                    {
                        const auto state = weak.lock();
                        const auto self = sender.try_as<winrt::Windows::UI::Xaml::FrameworkElement>();
                        if (!state || !self || state->ElementAt(i) != self)
                        {
                            return; // released since (or the list is gone)
                        }
                        if (state->heights.Set(i, self.DesiredSize().Height, true) != 0.0)
                        {
                            state->UpdateSpacers();
                            if (state->source.wake)
                            {
                                state->source.wake();
                            }
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the item keeps its last height until its next size change.
                        ::Agentmaster::AgentLogCaughtException(L"AgentVirtualItems size changed");
                    }
                });
                return element;
            }

            // Measure a just-inserted element NOW, so the tick's budget pays its text layout (the next layout pass reuses the
            // result) and the tree has its real height at once. Skipped before the column has a width (the first layout of
            // a new view): its SizeChanged reports it then.
            void MeasureNow(size_t i, const winrt::Windows::UI::Xaml::FrameworkElement& element)
            {
                // The width the items' panel hands its children under wrap: the scroll view's viewport (the content takes it
                // whole; no panel between pads it). Read off the scroll view, never the panel - right after a wrap toggle the
                // panel still has the width of the other mode's last layout.
                const double width = scroll.ViewportWidth();
                if (!(width > 0.0))
                {
                    return;
                }
                // Line wrap ON hands the content the viewport's width (HorizontalScrollBarVisibility Disabled); OFF measures
                // it at infinite width (Hidden) - the overlay's ApplyWrapMode.
                const bool wrap = scroll.HorizontalScrollBarVisibility() == winrt::Windows::UI::Xaml::Controls::ScrollBarVisibility::Disabled;
                const float infinite = std::numeric_limits<float>::infinity();
                element.Measure(winrt::Windows::Foundation::Size{ wrap ? static_cast<float>(width) : infinite, infinite });
                heights.Set(i, element.DesiredSize().Height, true);
            }

            // Grow the realized range by one item at `step`'s end: build it, insert it in order, measure it.
            void Grow(::Agentmaster::RealizeStep step);

            // Release every realized item outside `keep` (a sub-range of the realized range, or an empty range placed where
            // growing starts).
            void KeepOnly(::Agentmaster::RowRange keep)
            {
                if (keep.Empty())
                {
                    ReleaseAll();
                    realized = keep;
                    return;
                }
                while (realized.last > keep.last && !elements.empty())
                {
                    ReleaseLast();
                }
                while (realized.first < keep.first && !elements.empty())
                {
                    ReleaseFirst();
                }
            }

            // Cut the realized range at item `item`: every realized item from it on goes (a fold toggled at it, its own look
            // changed; the range stays contiguous, so the items after it go too and the next tick rebuilds what is near the
            // viewport). An item past the range changes nothing built; one above the range releases everything (its change
            // moves every built item - the anchoring and the caller's KeepTopThrough keep the reader's line).
            void CutFrom(size_t item)
            {
                if (item >= realized.last)
                {
                    return;
                }
                const size_t from = (std::max)(item, realized.first);
                if (from == realized.first)
                {
                    ReleaseAll(); // keeps the range's position, empty
                    return;
                }
                while (realized.last > from && !elements.empty())
                {
                    ReleaseLast();
                }
            }

            // Release the last realized item.
            void ReleaseLast()
            {
                const size_t i = realized.last - 1;
                if (elements.back())
                {
                    items.Children().RemoveAtEnd();
                    if (source.released)
                    {
                        source.released(i);
                    }
                }
                elements.pop_back();
                --realized.last;
            }

            // Release the first realized item.
            void ReleaseFirst()
            {
                const size_t i = realized.first;
                if (elements.front())
                {
                    items.Children().RemoveAt(0);
                    if (source.released)
                    {
                        source.released(i);
                    }
                }
                elements.erase(elements.begin());
                ++realized.first;
            }

            // Release every element (the range keeps its position, empty).
            void ReleaseAll()
            {
                if (items)
                {
                    items.Children().Clear();
                }
                if (source.released)
                {
                    for (size_t k = 0; k < elements.size(); ++k)
                    {
                        if (elements[k])
                        {
                            source.released(realized.first + k);
                        }
                    }
                }
                elements.clear();
                realized.last = realized.first;
            }

            std::weak_ptr<State> self; // this state, weakly - what each element's handler holds
        };

        std::shared_ptr<State> _state;
    };

    // Grow the realized range by one item at `step`'s end. Defined out of the class: it needs the State's weak self, which
    // the list sets at construction.
    inline void AgentVirtualItems::State::Grow(::Agentmaster::RealizeStep step)
    {
        const bool down = step == ::Agentmaster::RealizeStep::Down;
        const size_t i = down ? realized.last : realized.first - 1;
        const auto element = Build(i, self);
        if (down)
        {
            elements.push_back(element);
            ++realized.last;
            if (element)
            {
                items.Children().Append(element);
            }
        }
        else
        {
            elements.insert(elements.begin(), element);
            --realized.first;
            if (element)
            {
                items.Children().InsertAt(0, element);
            }
        }
        if (element)
        {
            MeasureNow(i, element);
        }
    }
}
