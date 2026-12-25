// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — a session's Prompt Queue AT A GLANCE (SIDE_PANEL.md §2l "By Queue"): how many prompts wait, how the last one
// fared, and whether the queue goes on by itself — with the reason, in words, when it does not.
//
// WHO needs it: the lists. The side panel shows a queue's number on every card and filters a thousand sessions by it, at every
// refresh; the queue itself holds up to two hundred prompts per session with their whole texts, which no list may copy or walk
// that often. So the registry works the glance out once per write of a record (QueueGlanceOf) and hands it out in place of the
// queue (SessionInfo::queueGlance); a list reads it through QueueGlanceFor.
//
// THE VERDICT (WhyQueueHolds) is the TWIN of the scheduler's DecideAdvance (Scheduler.h), read for a person instead of a send:
// DecideAdvance answers "may the next prompt be typed right now?", which is "no" for a dozen passing reasons (a turn runs, the
// 40 s settle, a delivery in flight). Here the question is "does it go by itself, or does somebody have to do something?":
//   - whatever passes by itself is NOT a hold: the running turn, the settle and spacing waits, a prompt just picked up, a voice
//     note still being transcribed;
//   - whatever stays until someone acts IS one: the runner Paused, a question open, the tab not started, an error …
// ⚠ A new hold in DecideAdvance needs its place here, or a queue that stands still would read "on its way". TestSidePanelQueue
// (tests_sidepanel.cpp) runs both over one table of sessions and fails when they part.
//
// Pure: no WinRT, no XAML, no IO, no clock. Nothing here changes a session.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Scheduler.h" // kAnswersQuestionOk — the prompt that may answer an open question (DecideAdvance's question guard)
#include "SessionModels.h" // SessionInfo, QueuedPrompt, QueueGlance, IsFreshRemotePrompt, WhyRunnerPaused

namespace Agentmaster
{
    // ===== The glance ===================================================================================================

    // The last message that WENT to a session: sent, or tried and failed. By the time it was sent, not by its place in the queue: Send
    // now can send the third prompt first, and the first one, tried later, still stands above it. Two with one stamp (or none: a
    // hand-made record) go by their place, the later one last.
    //   queue      - the session's whole queue, history included.
    //   queuedOnly - true: only prompts of the QUEUE (PromptOrigin::Autorun); false: also what was typed into the terminal.
    //   returns    - that prompt, pointing into `queue` (valid while it lives unchanged); null when nothing ever went out.
    //   throws     - nothing.
    [[nodiscard]] inline const QueuedPrompt* LastMessageSent(const std::vector<QueuedPrompt>& queue, bool queuedOnly) noexcept
    {
        const QueuedPrompt* last = nullptr;
        for (const auto& prompt : queue)
        {
            // Skipped (legacy) never went out: the user declined it.
            const bool went = prompt.status == PromptStatus::Sent || prompt.status == PromptStatus::Failed;
            if (went && (!queuedOnly || prompt.origin == PromptOrigin::Autorun) && (!last || prompt.sentAtUnixMs >= last->sentAtUnixMs))
            {
                last = &prompt;
            }
        }
        return last;
    }

    // A queue in a few numbers and flags; no text is copied.
    // "Next" is the first prompt that waits, in queue order: the one the scheduler sends next (a legacy Held prompt goes back to
    // Pending in its place, so it counts as waiting there too).
    //   queue   - the session's whole queue, history included (SessionInfo::queue of a full record; a scan copy holds a part of
    //             it, which would lose how the last prompt fared).
    //   returns - the glance; all zero for an empty queue.
    //   throws  - nothing.
    [[nodiscard]] inline QueueGlance QueueGlanceOf(const std::vector<QueuedPrompt>& queue) noexcept
    {
        QueueGlance glance;
        for (const auto& prompt : queue)
        {
            if (prompt.status != PromptStatus::Pending && prompt.status != PromptStatus::Held)
            {
                continue;
            }
            if (glance.waiting++ == 0)
            {
                glance.nextFromPhone = IsFreshRemotePrompt(prompt);
                glance.nextSendNowOnly = prompt.gate == PromptGate::Manual;
                // A left-over phone message keeps its pattern but lost the pass (DecideAdvance's question guard).
                glance.nextAnswersQuestion = prompt.guardPattern == kAnswersQuestionOk && !prompt.remoteLeftOver;
                glance.nextTranscribing = prompt.remoteTranscribing;
            }
        }
        // A failure stands until the session gets its next message, a typed one included: whoever wrote that saw the session, and a
        // failure nobody can clear would keep the card in "Failed prompt" for good.
        const QueuedPrompt* const last = LastMessageSent(queue, /*queuedOnly*/ false);
        glance.lastFailed = last && last->origin == PromptOrigin::Autorun && last->status == PromptStatus::Failed;
        const QueuedPrompt* const lastQueued = LastMessageSent(queue, /*queuedOnly*/ true);
        glance.lastSent = lastQueued && lastQueued->status == PromptStatus::Sent;
        return glance;
    }

    // The glance of a session record, whatever kind of copy it is: a full one has its queue, a copy that leaves the queue out
    // carries the glance the registry worked out (SessionInfo::queueGlance). Always read a queue's glance through this: the
    // member alone is empty in a full record, and would show a queue of three as nothing.
    //   s       - the record. ⚠ Not a scan copy (SnapshotLiveForScan, SharedLiveForScan): it holds only the open prompts.
    //   returns - its glance.
    //   throws  - nothing.
    [[nodiscard]] inline QueueGlance QueueGlanceFor(const SessionInfo& s) noexcept
    {
        return s.queue.empty() ? s.queueGlance : QueueGlanceOf(s.queue);
    }

    // ===== Does it go by itself? ========================================================================================

    // What holds a queue that waits: who has to do something, and what. In DecideAdvance's order, so the reason a card gives is
    // the first one the scheduler meets — the one to solve first.
    enum class QueueHold : uint8_t
    {
        None, // nothing holds it: it goes out by itself (or nothing waits at all)
        PauseAll, // the runner is paused for every session (Scheduler::SetGlobalPause)
        // This session's runner is Paused, by what paused it (WhyRunnerPaused, DELIVERY.md §22): what ends the pause differs, and
        // that is what the user wants to know.
        Interrupted, // the user interrupted a turn (Esc): it goes on after their next message
        StoppedOnError, // the session stopped on an error: it goes on once the session works again
        Undelivered, // a queued prompt did not reach Claude: only the user switches it back
        Paused, // the user's own switch, or a pause nothing recorded
        Closed, // the session has no open tab
        NotStarted, // its tab is there, but its claude was never started (a restored or a deactivated tab)
        NeedsYou, // the session waits for an approval or an answer
        Error, // its last turn ended in an error, and the runner is still on (its stop on errors is switched off)
        Ended, // its claude has ended (Done)
        Limit, // the runner sent as many prompts as one run may (AutorunnerState::maxAutoSends)
        NoInputBox, // its input box is not on the screen: a dialog is open there, or something covers it
        SendNowOnly, // the next prompt goes only when the user sends it (PromptGate::Manual)
        Question, // its last message asks the user something, and the next prompt is no answer to it
    };

    // Why does a session's waiting queue stand still, if it does? (The head of this file says what counts as a hold and what
    // passes by itself.)
    // Two of DecideAdvance's gates are asked only of a session AT REST: while a turn runs, the last message is the PREVIOUS
    // turn's (the question it asked was answered: that is why a turn runs), and an unreadable box is only claude redrawing it.
    //   s           - the session (any copy: `queue` is never read here).
    //   queue       - its queue at a glance (QueueGlanceFor).
    //   globalPause - the runner is paused for every session (Scheduler::GlobalPaused).
    //   returns     - the first thing that holds the queue; None when it goes by itself, or when nothing waits.
    //   throws      - nothing.
    [[nodiscard]] inline QueueHold WhyQueueHolds(const SessionInfo& s, const QueueGlance& queue, bool globalPause) noexcept
    {
        if (queue.waiting == 0)
        {
            return QueueHold::None;
        }
        // A message from the phone is the user's own: neither pause holds it, nor the budget, nor an Error, which it retries
        // (MESSAGING.md D30, §21.5).
        const bool phone = queue.nextFromPhone;
        if (globalPause && !phone)
        {
            return QueueHold::PauseAll;
        }
        if (s.autorunner.mode == AutorunnerMode::Off && !phone)
        {
            switch (WhyRunnerPaused(s.autorunner))
            {
            case RunnerPauseCause::Interrupted:
                return QueueHold::Interrupted;
            case RunnerPauseCause::Error:
                return QueueHold::StoppedOnError;
            case RunnerPauseCause::Undelivered:
                return QueueHold::Undelivered;
            case RunnerPauseCause::None:
            default:
                return QueueHold::Paused;
            }
        }
        if (!s.live)
        {
            return QueueHold::Closed;
        }
        if (!s.started && !s.external) // an adopted session's claude runs, whatever `started` says (DecideAdvance's carve-out)
        {
            return QueueHold::NotStarted;
        }
        switch (s.state)
        {
        case SessionState::NeedsApproval:
            return QueueHold::NeedsYou;
        case SessionState::Error:
            if (!phone)
            {
                return QueueHold::Error;
            }
            break;
        case SessionState::Done:
            return QueueHold::Ended;
        case SessionState::Running:
        case SessionState::WaitingForInput:
        case SessionState::Idle:
        default:
            break; // ready, or ready once the running turn ends
        }
        if (s.autorunner.autoSendsThisRun >= s.autorunner.maxAutoSends && !phone)
        {
            return QueueHold::Limit;
        }
        const bool atRest = s.state != SessionState::Running;
        if (atRest && (s.pendingBoxState == InputBoxState::MenuOpen || s.pendingBoxState == InputBoxState::NoBox))
        {
            return QueueHold::NoInputBox;
        }
        if (queue.nextTranscribing)
        {
            return QueueHold::None; // its words come by themselves, and then it goes (DecideAdvance holds it only until then)
        }
        if (queue.nextSendNowOnly)
        {
            return QueueHold::SendNowOnly;
        }
        if (atRest && s.lastMessageWasQuestion && !queue.nextAnswersQuestion)
        {
            return QueueHold::Question;
        }
        return QueueHold::None;
    }

    // ===== The words ====================================================================================================

    // What holds the queue, in words that end a sentence: "On hold: " + these + ".". They speak to the user ("you"), unlike the
    // AI search's (DescribeQueueWait), which tell an agent about the user.
    //   hold         - the reason.
    //   maxAutoSends - the session's limit of prompts per run (AutorunnerState::maxAutoSends); read for Limit alone.
    //   returns      - the words; "" for None.
    //   throws       - std::bad_alloc.
    [[nodiscard]] inline std::wstring QueueHoldWords(QueueHold hold, uint32_t maxAutoSends)
    {
        switch (hold)
        {
        case QueueHold::PauseAll:
            return L"the Prompt Queue Runner is paused for every session";
        case QueueHold::Interrupted:
            return L"you pressed Esc; it goes on after your next message";
        case QueueHold::StoppedOnError:
            return L"the session stopped on an error; it goes on once the session works again";
        case QueueHold::Undelivered:
            return L"a prompt did not reach Claude; it goes on once you switch the runner back to Auto";
        case QueueHold::Paused:
            return L"the runner is Paused";
        case QueueHold::Closed:
            return L"its tab is closed";
        case QueueHold::NotStarted:
            return L"its tab has not started";
        case QueueHold::NeedsYou:
            return L"the session waits for your answer";
        case QueueHold::Error:
            return L"the session is in Error";
        case QueueHold::Ended:
            return L"its Claude has ended";
        case QueueHold::Limit:
            return L"the runner sent its limit of " + std::to_wstring(maxAutoSends) + (maxAutoSends == 1 ? L" prompt" : L" prompts");
        case QueueHold::NoInputBox:
            return L"its input box is not on the screen (a dialog may be open)";
        case QueueHold::SendNowOnly:
            return L"the next one goes only with Send now";
        case QueueHold::Question:
            return L"a question is open";
        case QueueHold::None:
        default:
            return {};
        }
    }

    // When a queue that nothing holds goes on, in words that end a sentence: "On its way: " + these + ".".
    //   s       - the session (its state).
    //   queue   - its queue at a glance.
    //   returns - the words (a view of a literal).
    //   throws  - nothing.
    [[nodiscard]] inline std::wstring_view QueueGoesWords(const SessionInfo& s, const QueueGlance& queue) noexcept
    {
        if (queue.nextTranscribing)
        {
            return L"once the voice note is written out";
        }
        // At rest the runner still waits for the session to hold steady (kStateSettleMs): well under a minute.
        return s.state == SessionState::Running ? std::wstring_view{ L"after the running turn" } : std::wstring_view{ L"within a minute" };
    }
}
