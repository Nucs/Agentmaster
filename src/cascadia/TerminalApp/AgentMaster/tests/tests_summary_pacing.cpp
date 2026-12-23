// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — UI_THREAD.md §20i item 6 (the owner's pick "A + incremental analysis"), the summary panel's pacing and sleep,
// the pure half (SummaryPacing.h):
//   1. the gap after an analysis: each view's floor (5 s Foreground, 30 s Background, Unseen = Background), 4x the last
//      analysis once that is longer, the saturation at UINT64_MAX;
//   2. the next analysis's tick: none before the first analysis, end + gap, saturation, a view change moving it;
//   3. the UI thread's step for a request (DecideSummaryRefresh): Unseen sleeps over everything (a load in flight, a catch-up),
//      a load in flight takes the request, only a growth ALREADY SEEN waits for its gap, a catch-up never waits;
//   4. the worker's step after its stat (DecideSummaryLoad): a forced render always analyzes, an unchanged write time is
//      nothing, growth inside the gap defers, at or past it analyzes, no wait without a "not before";
//   5. a simulated panel (the overlay's state machine over a fake clock, ticks every 5 s, notifies every second, a transcript
//      growing every second, analyses of a fixed length): the analysis count and the busy share in each view — the ~20 %
//      bound for a slow analysis, the 5-s cadence for a fast one, nothing while Unseen, the catch-up on the wake.
// The overlay's XAML side (the timer, the rebind, the page's views) is checked live after the build.

#include "m5_tests.h"

#include <cstdint>
#include <string>

#include "../SummaryPacing.h"

namespace
{
    using Agentmaster::DecideSummaryLoad;
    using Agentmaster::DecideSummaryRefresh;
    using Agentmaster::kSummaryBackgroundGapMs;
    using Agentmaster::kSummaryForegroundGapMs;
    using Agentmaster::SummaryAnalysisGapMs;
    using Agentmaster::SummaryLoadStep;
    using Agentmaster::SummaryNextAnalysisTick;
    using Agentmaster::SummaryRefreshStep;
    using Agentmaster::SummaryView;

    /// <summary>
    /// A summary panel reduced to its pacing state, driven exactly as AgentTabOverlay drives it: a request goes through
    /// DecideSummaryRefresh on the "UI thread", a started load through DecideSummaryLoad on the "worker" (the stat reads the
    /// fake transcript's write time), and the "completion" records a deferral or the analysis's end and length. A load runs
    /// for the analysis's length when it analyzes and finishes at once otherwise; requests during a load mark it pending and
    /// its completion re-runs one (inheriting a catch-up), as the overlay's completion does.
    /// </summary>
    struct SimPanel
    {
        SummaryView view{ SummaryView::Foreground }; ///< The panel's view (SetSummaryView).
        int64_t renderedMtime{ 0 }; ///< The write time the content was rendered from (0 = never: the first load is forced).
        bool loading{ false }; ///< A load is in flight.
        uint64_t loadEndsAt{ 0 }; ///< When the in-flight load completes (its analysis's end, or its start for a stat-only load).
        bool loadAnalyzes{ false }; ///< The in-flight load analyzes (its completion records an analysis).
        bool loadDefers{ false }; ///< The in-flight load deferred a grown transcript's analysis.
        int64_t loadMtime{ 0 }; ///< The write time the in-flight load's completion stores.
        uint64_t loadStartedAt{ 0 }; ///< When the in-flight load's analysis began.
        bool growthDeferred{ false }; ///< The last completed load deferred (_summaryGrowthDeferred).
        bool reloadPending{ false }; ///< A request arrived during the load (_summaryReloadPending).
        bool catchUpPending{ false }; ///< That request was a catch-up (_summaryCatchUpPending).
        uint64_t analyzedAtTick{ 0 }; ///< The end of the last analysis (_summaryAnalyzedAtTick).
        uint64_t lastPassMs{ 0 }; ///< The last analysis's length (_summaryLastPassMs).
        int analyses{ 0 }; ///< How many analyses ran.
        uint64_t busyMs{ 0 }; ///< The total analysis time.
        uint64_t passLengthMs{ 30 }; ///< How long every analysis takes in this simulation.

        /// <summary>One refresh request on the "UI thread" (a notify, the timer's tick, a page kick, a catch-up).</summary>
        /// <param name="now">The fake GetTickCount64.</param>
        /// <param name="transcriptMtime">The fake transcript's write time now.</param>
        /// <param name="catchUp">Whether the request is a catch-up (a wake from Unseen).</param>
        void Request(uint64_t now, int64_t transcriptMtime, bool catchUp = false)
        {
            const uint64_t next = catchUp ? 0 : SummaryNextAnalysisTick(view, analyzedAtTick, lastPassMs);
            const auto step = DecideSummaryRefresh(view, loading, growthDeferred, catchUp, now, next);
            if (step == SummaryRefreshStep::Sleep || step == SummaryRefreshStep::WaitForGap)
            {
                return;
            }
            if (step == SummaryRefreshStep::AfterLoad)
            {
                reloadPending = true;
                catchUpPending = catchUpPending || catchUp;
                return;
            }
            // Load: the worker's stat and decision.
            loading = true;
            loadDefers = false;
            loadAnalyzes = false;
            loadMtime = transcriptMtime;
            switch (DecideSummaryLoad(renderedMtime, transcriptMtime, next, now))
            {
            case SummaryLoadStep::Defer:
                loadDefers = true;
                loadMtime = renderedMtime; // the deferral keeps the rendered write time
                loadEndsAt = now;
                break;
            case SummaryLoadStep::Analyze:
                loadAnalyzes = true;
                loadStartedAt = now;
                loadEndsAt = now + passLengthMs;
                break;
            case SummaryLoadStep::Unchanged:
                loadEndsAt = now;
                break;
            }
        }

        /// <summary>Complete the in-flight load if it ended by `now` (the overlay's publish), and run a pending re-run.</summary>
        /// <param name="now">The fake GetTickCount64.</param>
        /// <param name="transcriptMtime">The fake transcript's write time now (for the re-run's stat).</param>
        void Complete(uint64_t now, int64_t transcriptMtime)
        {
            if (!loading || now < loadEndsAt)
            {
                return;
            }
            loading = false;
            if (loadDefers)
            {
                growthDeferred = true;
            }
            if (loadAnalyzes)
            {
                growthDeferred = false;
                analyzedAtTick = loadEndsAt;
                lastPassMs = loadEndsAt - loadStartedAt;
                ++analyses;
                busyMs += lastPassMs;
            }
            renderedMtime = loadMtime;
            if (reloadPending)
            {
                reloadPending = false;
                const bool catchUp = catchUpPending;
                catchUpPending = false;
                Request(now, transcriptMtime, catchUp);
            }
        }
    };

    /// <summary>
    /// Run a simulated panel for `seconds` of fake time at a 1-ms resolution: the transcript grows (its write time moves)
    /// every 1000 ms, a registry notify arrives every 1000 ms (offset by 500 ms), and the panel's own timer ticks every 5 s.
    /// </summary>
    /// <param name="panel">The panel to drive (its state carries over between runs).</param>
    /// <param name="startMs">The fake clock at the run's start.</param>
    /// <param name="seconds">How long to run.</param>
    /// <param name="mtime">The fake transcript's write time, advanced in place.</param>
    /// <returns>The fake clock at the run's end.</returns>
    uint64_t RunPanel(SimPanel& panel, uint64_t startMs, int seconds, int64_t& mtime)
    {
        const uint64_t endMs = startMs + static_cast<uint64_t>(seconds) * 1000;
        for (uint64_t now = startMs; now < endMs; ++now)
        {
            if (now % 1000 == 0)
            {
                ++mtime; // the session writes a line
            }
            panel.Complete(now, mtime);
            if (now % 1000 == 500)
            {
                panel.Request(now, mtime); // a registry notify of the session
            }
            if (now % 5000 == 250 && panel.view != SummaryView::Unseen)
            {
                panel.Request(now, mtime); // the panel's 5-s timer (it runs only while the panel is seen)
            }
        }
        return endMs;
    }
}

void TestSummaryPacing()
{
    // 1. the gap after an analysis.
    {
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, 0) == kSummaryForegroundGapMs, "pacing: the Foreground floor is 5 s before any analysis");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, 30) == 5'000, "pacing: a 30-ms incremental analysis keeps the 5-s Foreground cadence");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, 1'250) == 5'000, "pacing: 4x a 1.25-s analysis is exactly the floor");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, 2'000) == 8'000, "pacing: a 2-s analysis waits 4x its length (8 s) in the foreground");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, 20'300) == 81'200, "pacing: a 20.3-s whole pass (458 MB, the audit's figure) waits 81.2 s");
        CHECK(SummaryAnalysisGapMs(SummaryView::Background, 0) == kSummaryBackgroundGapMs, "pacing: the Background floor is 30 s");
        CHECK(SummaryAnalysisGapMs(SummaryView::Background, 2'000) == 30'000, "pacing: a 2-s analysis keeps the 30-s Background floor");
        CHECK(SummaryAnalysisGapMs(SummaryView::Background, 10'000) == 40'000, "pacing: a 10-s analysis waits 40 s in the background too");
        CHECK(SummaryAnalysisGapMs(SummaryView::Unseen, 0) == kSummaryBackgroundGapMs, "pacing: Unseen answers the Background floor (it only bounds a load already running)");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, UINT64_MAX) == UINT64_MAX, "pacing: an absurd analysis length saturates instead of wrapping");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, UINT64_MAX / 4 + 1) == UINT64_MAX, "pacing: the first length whose 4x overflows saturates");
        CHECK(SummaryAnalysisGapMs(SummaryView::Foreground, UINT64_MAX / 4) == (UINT64_MAX / 4) * 4, "pacing: the last length whose 4x fits is exact");
        // The ~20 % bound: with the gap counted from the analysis's END, an analysis of length p is followed by at least 4p of
        // rest, so it is busy at most p / (p + 4p) of the time, whatever p.
        for (const uint64_t p : { 1'250ull, 2'000ull, 11'400ull, 20'300ull, 600'000ull })
        {
            const uint64_t gap = SummaryAnalysisGapMs(SummaryView::Foreground, p);
            const std::string what = "pacing: the gap is at least 4x the analysis (the ~20 % busy bound), p=" + std::to_string(p);
            CHECK(gap >= 4 * p, what.c_str()); // CHECK prints its message with %S: a narrow C string
        }
    }

    // 2. the next analysis's tick.
    {
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, 0, 0) == 0, "next tick: none before the first analysis (nothing to wait for)");
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, 0, 20'000) == 0, "next tick: a length without an end tick still waits for nothing");
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, 100'000, 30) == 105'000, "next tick: the end + the 5-s Foreground gap");
        CHECK(SummaryNextAnalysisTick(SummaryView::Background, 100'000, 30) == 130'000, "next tick: the end + the 30-s Background gap");
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, 100'000, 20'000) == 180'000, "next tick: the end + 4x a 20-s analysis");
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, UINT64_MAX - 10, 0) == UINT64_MAX, "next tick: saturates near the end of the tick range");
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, UINT64_MAX - 5'000, 0) == UINT64_MAX, "next tick: the exact edge (end + gap = UINT64_MAX) answers UINT64_MAX");
        // A move to the foreground brings the next analysis forward at once (the page's activation re-check relies on it).
        CHECK(SummaryNextAnalysisTick(SummaryView::Foreground, 50'000, 100) < SummaryNextAnalysisTick(SummaryView::Background, 50'000, 100), "next tick: Background -> Foreground shortens the wait");
    }

    // 3. the UI thread's step.
    {
        const uint64_t now = 200'000;
        const uint64_t future = 210'000;
        const uint64_t past = 190'000;
        // Unseen sleeps over everything.
        CHECK(DecideSummaryRefresh(SummaryView::Unseen, false, false, false, now, 0) == SummaryRefreshStep::Sleep, "refresh: Unseen sleeps");
        CHECK(DecideSummaryRefresh(SummaryView::Unseen, true, false, false, now, 0) == SummaryRefreshStep::Sleep, "refresh: Unseen sleeps even with a load in flight");
        CHECK(DecideSummaryRefresh(SummaryView::Unseen, false, true, true, now, future) == SummaryRefreshStep::Sleep, "refresh: Unseen sleeps even for a catch-up (the wake re-runs it)");
        // A load in flight takes every request (Foreground and Background alike).
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, true, false, false, now, 0) == SummaryRefreshStep::AfterLoad, "refresh: a load in flight takes the request");
        CHECK(DecideSummaryRefresh(SummaryView::Background, true, true, false, now, future) == SummaryRefreshStep::AfterLoad, "refresh: a load in flight wins over a known growth");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, true, false, true, now, 0) == SummaryRefreshStep::AfterLoad, "refresh: a catch-up during a load waits for it too (and inherits)");
        // Only a growth ALREADY SEEN waits for its gap.
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, true, false, now, future) == SummaryRefreshStep::WaitForGap, "refresh: a known growth inside its gap starts no load");
        CHECK(DecideSummaryRefresh(SummaryView::Background, false, true, false, now, future) == SummaryRefreshStep::WaitForGap, "refresh: the same in the background");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, true, false, now, past) == SummaryRefreshStep::Load, "refresh: a known growth past its gap loads (analyzes)");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, true, false, now, now) == SummaryRefreshStep::Load, "refresh: exactly at the gap's end loads");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, false, false, now, future) == SummaryRefreshStep::Load, "refresh: without a known growth the load starts (its stat discovers growth)");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, true, false, now, 0) == SummaryRefreshStep::Load, "refresh: no analysis to wait for (next tick 0) loads");
        CHECK(DecideSummaryRefresh(SummaryView::Foreground, false, true, true, now, future) == SummaryRefreshStep::Load, "refresh: a catch-up never waits for the gap");
    }

    // 4. the worker's step.
    {
        const uint64_t now = 200'000;
        CHECK(DecideSummaryLoad(0, 123, 999'999, now) == SummaryLoadStep::Analyze, "load: a forced render (rendered 0) analyzes even inside the gap");
        CHECK(DecideSummaryLoad(0, 0, 0, now) == SummaryLoadStep::Analyze, "load: a forced render whose stat failed still analyzes (the old prevMtime==0 rule)");
        CHECK(DecideSummaryLoad(500, 500, 0, now) == SummaryLoadStep::Unchanged, "load: the rendered write time again is a stat only");
        CHECK(DecideSummaryLoad(500, 500, 999'999, now) == SummaryLoadStep::Unchanged, "load: unchanged inside the gap is a stat only too");
        CHECK(DecideSummaryLoad(500, 501, 210'000, now) == SummaryLoadStep::Defer, "load: growth inside the gap defers");
        CHECK(DecideSummaryLoad(500, 499, 210'000, now) == SummaryLoadStep::Defer, "load: a write time that moved BACK (a replaced file) is a change too: deferred inside the gap");
        CHECK(DecideSummaryLoad(500, 501, 200'000, now) == SummaryLoadStep::Analyze, "load: exactly at the gap's end analyzes");
        CHECK(DecideSummaryLoad(500, 501, 190'000, now) == SummaryLoadStep::Analyze, "load: past the gap analyzes");
        CHECK(DecideSummaryLoad(500, 501, 0, now) == SummaryLoadStep::Analyze, "load: no 'not before' (a catch-up) analyzes");
    }

    // 5. a simulated panel.
    {
        // A fast (incremental) analysis in the foreground: one analysis per ~5 s (the 5-s floor), not one per notify.
        {
            SimPanel panel;
            panel.passLengthMs = 30;
            int64_t mtime = 1;
            RunPanel(panel, 1'000, 60, mtime);
            const std::string what = "sim: a running session in the foreground is analyzed about every 5 s (60 s -> 11..14), got " + std::to_string(panel.analyses);
            CHECK(panel.analyses >= 11 && panel.analyses <= 14, what.c_str());
            CHECK(panel.renderedMtime >= mtime - 6, "sim: the foreground panel is never more than ~5 s behind the transcript");
        }
        // A slow analysis (a start-over of a big transcript) in the foreground: at most ~20 % busy.
        {
            SimPanel panel;
            panel.passLengthMs = 20'000;
            int64_t mtime = 1;
            RunPanel(panel, 1'000, 600, mtime);
            const double busy = static_cast<double>(panel.busyMs) / 600'000.0;
            const std::string whatBusy = "sim: 20-s analyses keep the panel at most ~20 % busy (10 min), got " + std::to_string(busy);
            CHECK(busy <= 0.25, whatBusy.c_str());
            const std::string whatCount = "sim: 20-s analyses run about every 100 s (10 min -> 5..7), got " + std::to_string(panel.analyses);
            CHECK(panel.analyses >= 5 && panel.analyses <= 7, whatCount.c_str());
        }
        // The background: one analysis per ~30 s.
        {
            SimPanel panel;
            panel.view = SummaryView::Background;
            panel.passLengthMs = 30;
            int64_t mtime = 1;
            RunPanel(panel, 1'000, 120, mtime);
            const std::string what = "sim: a background window's panel is analyzed about every 30 s (120 s -> 4..6), got " + std::to_string(panel.analyses);
            CHECK(panel.analyses >= 4 && panel.analyses <= 6, what.c_str());
        }
        // Unseen: nothing at all, then the wake catches up at once, unpaced.
        {
            SimPanel panel;
            panel.passLengthMs = 30;
            int64_t mtime = 1;
            uint64_t now = RunPanel(panel, 1'000, 10, mtime); // seen first: it has an analysis to pace from
            const int before = panel.analyses;
            panel.view = SummaryView::Unseen;
            now = RunPanel(panel, now, 120, mtime);
            CHECK(panel.analyses == before, "sim: an Unseen panel analyzes nothing (2 min of a growing transcript)");
            const int64_t behind = mtime - panel.renderedMtime;
            CHECK(behind > 100, "sim: meanwhile its content fell behind (it slept)");
            // The wake: the page sets the view, the overlay runs one catch-up (not paced: the last analysis was 2 min ago
            // anyway, so also pin the case where it was RECENT below).
            panel.view = SummaryView::Foreground;
            panel.Request(now, mtime, /*catchUp*/ true);
            panel.Complete(now + panel.passLengthMs, mtime);
            CHECK(panel.analyses == before + 1, "sim: the wake runs one catch-up analysis");
            CHECK(panel.renderedMtime == mtime, "sim: after the catch-up the panel shows the transcript as it is now");
        }
        // A catch-up right after an analysis (a quick switch away and back): never held by the gap.
        {
            SimPanel panel;
            panel.passLengthMs = 30;
            int64_t mtime = 1;
            panel.Request(1'000, mtime);
            panel.Complete(1'030, mtime);
            CHECK(panel.analyses == 1, "sim: the first load is a forced analysis");
            ++mtime; // grows
            panel.Request(1'100, mtime); // a notify inside the gap: the stat sees growth and defers
            panel.Complete(1'100, mtime);
            CHECK(panel.growthDeferred, "sim: growth inside the gap is deferred");
            panel.Request(1'200, mtime); // another notify: no load at all (WaitForGap)
            CHECK(!panel.loading, "sim: a known growth inside the gap starts no load");
            panel.Request(1'300, mtime, /*catchUp*/ true); // the wake
            panel.Complete(1'330, mtime);
            CHECK(panel.analyses == 2 && panel.renderedMtime == mtime, "sim: the catch-up analyzes at once, inside the gap");
            CHECK(!panel.growthDeferred, "sim: an analysis clears the deferral");
        }
        // A catch-up that arrives while a load runs re-runs as a catch-up (the completion inherits it).
        {
            SimPanel panel;
            panel.passLengthMs = 30;
            int64_t mtime = 1;
            panel.Request(1'000, mtime);
            panel.Complete(1'030, mtime); // analyzed at 1'030
            ++mtime;
            panel.Request(1'100, mtime); // stat: growth inside the gap -> a deferring load (finishes at once)
            // Simulate the deferring load still in flight when the catch-up lands.
            CHECK(panel.loading, "sim: the deferring load is in flight");
            panel.Request(1'100, mtime, /*catchUp*/ true);
            CHECK(panel.catchUpPending && panel.reloadPending, "sim: the catch-up waits for the load and is remembered as one");
            panel.Complete(1'100, mtime); // the deferral lands; the re-run is a catch-up: analyzes now
            panel.Complete(1'130, mtime);
            CHECK(panel.analyses == 2 && panel.renderedMtime == mtime, "sim: the inherited catch-up analyzed without waiting for the gap");
        }
    }
}
