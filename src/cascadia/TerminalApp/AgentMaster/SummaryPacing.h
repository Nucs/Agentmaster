// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (UI_THREAD.md §20i item 6, the owner's pick "A + incremental analysis"): the summary panel's PACING and its
// SLEEP — pure rules, std-only, harness-tested (TestSummaryPacing, tests/tests_summary_pacing.cpp).
//
// The summary panel (AgentTabOverlay: a tab badge's pencil panel, and the side panel's summary area, one per window) re-reads
// its session's transcript on every registry notify of that session and on its own 5-s timer. Before these rules every such
// request whose transcript had grown started an analysis — in every window and for every panel made this run, seen or not —
// so a running 458-MB session kept a worker core busy per panel. The incremental analysis (ProcessInspect.h,
// IncrementalTranscriptAnalysis) made an update cost its new lines; these rules bound what is left (a start-over's whole pass,
// a background window, a panel nobody can see):
//   - THE VIEW: the page tells each panel how much of the user's view it has (SummaryView). An Unseen panel SLEEPS: its
//     timer stops and no request loads anything; coming back into view catches up at once (one load, no pacing).
//   - THE PACING: a GROWN transcript is analyzed again only once the gap after the last analysis has passed: max(the view's
//     floor — 5 s in the foreground window, 30 s in a background one —, 4 × the last analysis's duration), counted from that
//     analysis's END. An analysis therefore keeps at most ~20 % of a core busy whatever the transcript's size (a 20-s
//     start-over waits 80 s before the next), and a small transcript keeps its 5-s refresh. A FORCED render — the
//     session's first load, a wrap / truncate / whole-conversation flag change, the ↻ button, a rebind to another session
//     (each resets the panel's mtime gate to 0) — never waits.
//   - THE SPLIT: the UI thread decides whether a request starts a load at all (DecideSummaryRefresh — a growth already seen
//     and still inside its gap starts none, so a burst of notifies during a turn costs nothing); the worker, after its
//     stat, decides whether that load analyzes or defers (DecideSummaryLoad), because only the stat tells growth.
// ⚠ The ticks are GetTickCount64 values (ms since boot, monotonic): the panel stores the END of its last analysis and
// compares "now" with it — never a wall clock, which can jump.

#pragma once

#include <cstdint>

namespace Agentmaster
{
    // How much of the user's view a summary panel has right now — the page's call (it knows the tab, the side panel and the
    // window), told to each panel by AgentTabOverlay::SetSummaryView.
    // ⚠ TerminalPage.h includes this header for its members' signatures: keep it std-only and tiny.
    enum class SummaryView : uint8_t
    {
        // Nobody can see it: its tab is not the selected one (or the Agent Manager page covers the window), the side panel is
        // collapsed or under the Sessions page, or the window is minimized. The panel sleeps (no timer, no load).
        Unseen,
        // On screen in a window that is not the foreground one: a grown transcript is analyzed again at most every
        // max(kSummaryBackgroundGapMs, kSummaryPassGapFactor × the last analysis).
        Background,
        // On screen in the foreground window: at most every max(kSummaryForegroundGapMs, kSummaryPassGapFactor × the last
        // analysis).
        Foreground,
    };

    // The Foreground floor between the end of one analysis of a grown transcript and the start of the next (ms). Equal to the
    // panel's own timer interval, so a small running transcript keeps refreshing on every tick.
    inline constexpr uint64_t kSummaryForegroundGapMs = 5'000;
    // The Background floor (ms): "a background window refreshes at most every 30 s" (the owner's pick).
    inline constexpr uint64_t kSummaryBackgroundGapMs = 30'000;
    // The gap is at least this many times the last analysis's duration: with the gap counted from the analysis's end, one
    // analysis in every (1 + 4) of its lengths keeps a core at most 1/5 = 20 % busy.
    inline constexpr uint64_t kSummaryPassGapFactor = 4;
    // An analysis at least this long writes one "[summary] … analysis took" line in hooks.log (with the incremental analysis
    // that is a start-over of a big transcript: rare, and the reason its panel then refreshes more slowly).
    inline constexpr uint64_t kSummarySlowPassLogMs = 1'000;

    // The pacing gap after an analysis, for a panel in `view`: max(the view's floor, kSummaryPassGapFactor × lastPassMs).
    // Unseen answers the Background floor — an Unseen panel starts no load, so the value only bounds a load already running
    // when the panel went out of view.
    //   view       — the panel's view now (a Background -> Foreground move shortens the gap at once).
    //   lastPassMs — how long the panel's last analysis took on the worker, in ms (0 before the first).
    // Returns the gap in ms (saturating: a pass so long its product overflows answers UINT64_MAX). Never throws.
    constexpr uint64_t SummaryAnalysisGapMs(SummaryView view, uint64_t lastPassMs) noexcept
    {
        const uint64_t floor = (view == SummaryView::Foreground) ? kSummaryForegroundGapMs : kSummaryBackgroundGapMs;
        // The product cannot overflow for any real duration (ms), but the guard keeps the function total for every input.
        const uint64_t byPass = (lastPassMs > UINT64_MAX / kSummaryPassGapFactor) ? UINT64_MAX : lastPassMs * kSummaryPassGapFactor;
        return byPass > floor ? byPass : floor;
    }

    // The GetTickCount64 instant before which a GROWN transcript is not analyzed again: the end of the last analysis plus
    // SummaryAnalysisGapMs. 0 when there was no analysis yet for this session (nothing to wait for).
    //   view           — the panel's view now.
    //   analyzedAtTick — the tick at the END of the panel's last analysis (0 = none yet).
    //   lastPassMs     — that analysis's duration in ms.
    // Returns the tick (saturating at UINT64_MAX), or 0. Never throws.
    constexpr uint64_t SummaryNextAnalysisTick(SummaryView view, uint64_t analyzedAtTick, uint64_t lastPassMs) noexcept
    {
        if (analyzedAtTick == 0)
        {
            return 0;
        }
        const uint64_t gap = SummaryAnalysisGapMs(view, lastPassMs);
        return (analyzedAtTick > UINT64_MAX - gap) ? UINT64_MAX : analyzedAtTick + gap;
    }

    // What a refresh request does on the UI thread (DecideSummaryRefresh's answer).
    enum class SummaryRefreshStep : uint8_t
    {
        // The panel is Unseen: start nothing and skip even the registry copy and the title sync — the move back into view
        // catches up (a catch-up load).
        Sleep,
        // A load is already in flight: mark the request (and whether it is a catch-up) so that load's completion runs it —
        // the transcript may have grown after that load read it.
        AfterLoad,
        // A growth is already known (the last load deferred its analysis) and the gap has not passed: start nothing — the
        // timer's first tick past the gap starts the analysis. A burst of notifies during a turn costs no load.
        WaitForGap,
        // Start a load: the worker stats the transcript, then analyzes or defers (DecideSummaryLoad).
        Load,
    };

    // The UI thread's decision for one refresh request of a panel whose summary is enabled.
    //   view             — the panel's view now.
    //   loading          — a load of this panel is in flight.
    //   growthDeferred   — the last completed load saw the transcript grow but deferred its analysis (pacing).
    //   catchUp          — the request is a catch-up (the panel just came back into view): never paced.
    //   nowTick          — GetTickCount64 now.
    //   nextAnalysisTick — SummaryNextAnalysisTick for the panel (0 = no analysis to wait for).
    // Returns the step. Never throws. ⚠ Unseen wins over everything, a catch-up included: a request that reaches an Unseen
    // panel is never lost, because the move back into view always runs a catch-up load.
    constexpr SummaryRefreshStep DecideSummaryRefresh(SummaryView view, bool loading, bool growthDeferred, bool catchUp, uint64_t nowTick, uint64_t nextAnalysisTick) noexcept
    {
        if (view == SummaryView::Unseen)
        {
            return SummaryRefreshStep::Sleep;
        }
        if (loading)
        {
            return SummaryRefreshStep::AfterLoad;
        }
        // Only a growth ALREADY SEEN waits here. Without one the load still starts: its stat is how growth is discovered (a
        // quiet transcript costs that one stat), and the worker defers the analysis itself if the gap has not passed.
        if (!catchUp && growthDeferred && nextAnalysisTick != 0 && nowTick < nextAnalysisTick)
        {
            return SummaryRefreshStep::WaitForGap;
        }
        return SummaryRefreshStep::Load;
    }

    // What a load does after its stat on the worker (DecideSummaryLoad's answer).
    enum class SummaryLoadStep : uint8_t
    {
        // The transcript's write time is the one the panel already rendered: nothing to analyze (the stat was the load).
        Unchanged,
        // Analyze and render now.
        Analyze,
        // It grew, but the gap after the last analysis has not passed: keep the rendered content AND the rendered write time
        // (so the next check sees the growth again), and report the deferral so the UI thread waits for the gap.
        Defer,
    };

    // The worker's decision after it stat'ed the transcript.
    //   renderedMtime — the write time the panel's content was rendered from (0 = never, or a forced render: a flag change,
    //                   the ↻ button, a rebind).
    //   mtime         — the write time the stat just read (unchanged from renderedMtime when the stat failed).
    //   notBeforeTick — the tick before which a grown transcript is not analyzed (SummaryNextAnalysisTick; 0 for a catch-up
    //                   or before the first analysis).
    //   nowTick       — GetTickCount64 on the worker.
    // Returns the step. Never throws. A forced render (renderedMtime == 0) always analyzes, whatever the gap.
    constexpr SummaryLoadStep DecideSummaryLoad(int64_t renderedMtime, int64_t mtime, uint64_t notBeforeTick, uint64_t nowTick) noexcept
    {
        if (renderedMtime == 0)
        {
            return SummaryLoadStep::Analyze;
        }
        if (mtime == renderedMtime)
        {
            return SummaryLoadStep::Unchanged;
        }
        if (notBeforeTick != 0 && nowTick < notBeforeTick)
        {
            return SummaryLoadStep::Defer;
        }
        return SummaryLoadStep::Analyze;
    }
}
