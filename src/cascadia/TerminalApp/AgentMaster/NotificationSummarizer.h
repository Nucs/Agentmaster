// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — NotificationSummarizer: the OS half of the NOTIFICATION SUMMARY (doc/agentmaster/NOTIFICATIONS.md §11.4; the
// pure half, with every decision, is NotificationSummary.h). A window about to notify asks for a summary of the session's turn
// that just ended; a thread of the summarizer's own renders that turn from the transcript (TranscriptTurns at Compact, the newest
// turn only), runs a hidden `claude -p` (Haiku 5.5 by default) with AI titles' clean recipe, cleans the answer and calls back.
// The window waits for the callback at most kNotifySummaryWaitMs and notifies without a summary after that, so a slow or
// failed call only costs the summary line, never the notification.

#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "NotificationSummary.h"

namespace Agentmaster
{
    /// <summary>How one summary request ended (RequestNotificationSummary's callback).</summary>
    struct NotifySummaryOutcome
    {
        bool ok{ false }; // `summary` holds the cleaned summary
        std::wstring summary; // the cleaned summary (CleanNotifySummary); "" unless ok
        // Why there is none, as a plain sentence for hooks.log ("the session has no conversation yet", "the model did not answer
        // within 18 s"); "" when ok.
        std::wstring why;
        std::wstring model; // the model asked ("" when the request ended before the call)
        int64_t tookMs{ 0 }; // the call's time (0 = no call)
    };

    /// <summary>
    /// Called ONCE when a summary request ends, on the summarizer's thread. Must not throw (a throw is caught and logged, Rule
    /// #18) and should return quickly — typically it posts the result to the asking window's dispatcher.
    /// </summary>
    using NotifySummaryDone = std::function<void(const NotifySummaryOutcome&)>;

    /// <summary>What a summary request needs; copied by RequestNotificationSummary, so the caller's strings may go.</summary>
    struct NotifySummaryRequest
    {
        std::wstring sessionId; // the session whose ended turn is summarized
        std::wstring forkParentId; // its fork source (a fork with no message of its own reads its source's transcript)
        std::wstring model; // AppSettings::notifySummaryModel as the cog left it (NotifySummaryModelOrDefault picks the default)
        NotifySummaryFacts facts; // the title, the folder, the state, the span, what it waits on
    };

    /// <summary>
    /// Starts a summary of a session's newest turn on a thread of its own and returns at once. At most
    /// kNotifySummaryMaxConcurrent calls run at the same time: one more is refused (false) — its notification then goes out
    /// without a summary, as with the feature off. Claude Code must be found (the engine's claude.exe); without it the request
    /// is refused too.
    /// </summary>
    /// <param name="request">What to summarize (copied).</param>
    /// <param name="done">Called once when the summary is ready or failed — only when the result is true.</param>
    /// <returns>True when the request runs (then `done` will be called exactly once); false when it was refused.</returns>
    bool RequestNotificationSummary(const NotifySummaryRequest& request, NotifySummaryDone done) noexcept;
}
