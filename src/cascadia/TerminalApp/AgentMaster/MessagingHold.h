// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — the CONVERSATION HOLD in Telegram (MESSAGING.md §21.60, OBSERVER.md §22; header-only and PURE).
//
// A managed tab's resume waits in its tab while another live claude runs its conversation (ConversationHold.h: the gate keeps a
// HELD file while it waits). The bot reads those files every tick (Messaging.Hold.cpp) and posts ONE notice per hold into the
// session's topic, with a ▶ Start anyway button: a phone user who sent a prompt to such a session would otherwise see nothing
// happen and not know why. The button writes the GO file that starts the waiting gate's claude at once. This header holds the
// words and the button's verb, so the tests pin them and the service only moves files.

#pragma once

#include <string>
#include <string_view>

#include "ConversationHold.h" // ConversationHoldFile (what a HELD file says)
#include "TelegramFormat.h" // TgEscapeHtml, kTgTitleRowMarker (§21.54: the session's title row under the header line)

namespace Agentmaster::Msg
{
    /// <summary>
    /// The card verb of the notice's ▶ Start anyway button ("c:holdgo:&lt;session id&gt;", CardCallbackData): stateless — it acts on
    /// the HELD file as it is when tapped, so a tap after the hold ended only says so (ConversationHoldStartAnywayToast).
    /// </summary>
    inline constexpr std::wstring_view kCardVerbStartAnyway = L"holdgo";

    /// <summary>The button's label.</summary>
    inline constexpr std::wstring_view kHoldStartAnywayLabel = L"\x25B6 Start anyway";

    /// <summary>
    /// PURE: the notice the bot posts once per hold (one waiting gate) in the session's topic — a header line, the §21.54 title row
    /// marker on line 2 (the send layer puts the session's title row there), then which claude holds the conversation and what
    /// happens next: the tab starts by itself when that claude ends, and a prompt sent meanwhile waits in the queue.
    /// </summary>
    /// <param name="file">The HELD file's facts (the holder's pid, start and folder).</param>
    /// <returns>Telegram HTML (escaped), with the title row marker.</returns>
    /// <exception cref="std::bad_alloc">The text could not be built.</exception>
    inline std::wstring ConversationHoldNoticeHtml(const ConversationHoldFile& file)
    {
        std::wstring out = L"\x23F8\xFE0F <b>Waiting: this conversation is already running in another claude</b>\n";
        out += kTgTitleRowMarker;
        out += L"\npid " + std::to_wstring(file.holderPid);
        if (!file.holderStart.empty())
        {
            out += L", started " + TgEscapeHtml(file.holderStart);
        }
        if (!file.holderCwd.empty())
        {
            out += L", in <code>" + TgEscapeHtml(file.holderCwd) + L"</code>";
        }
        out += L". Two agents in one conversation would repeat each other's work, so its tab waits, and starts by itself when that "
               L"claude ends. A prompt sent now waits in the queue until then.";
        return out;
    }

    /// <summary>What a tap on ▶ Start anyway came to (Messaging.Hold.cpp _startHeldAnyway).</summary>
    enum class HoldStartAnywayResult
    {
        /// <summary>The GO file names the waiting gate: its claude starts within a second.</summary>
        Started,
        /// <summary>No gate waits any more (it started — the holder ended, or Enter was pressed — or its tab closed).</summary>
        NotWaiting,
        /// <summary>The GO file could not be written (hooks.log says why).</summary>
        Failed,
    };

    /// <summary>PURE: the tapped button's toast for each outcome.</summary>
    /// <param name="result">The outcome.</param>
    /// <returns>The toast text.</returns>
    /// <exception cref="std::bad_alloc">The text could not be copied.</exception>
    inline std::wstring ConversationHoldStartAnywayToast(HoldStartAnywayResult result)
    {
        switch (result)
        {
        case HoldStartAnywayResult::Started:
            return L"\x25B6 Starting it here anyway: two claudes work in this conversation until one of them ends.";
        case HoldStartAnywayResult::NotWaiting:
            return L"It is not waiting any more: its tab started, or closed.";
        default:
            return L"The tab could not be told to start (hooks.log says why).";
        }
    }
}
