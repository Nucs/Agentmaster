// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — /retitle in Telegram (MESSAGING.md §21.63; the naming itself: AI_TITLES.md §12, AiSessionTitle.h + the titler's
// worker, SessionTitler.cpp). The user's request (2026-11-26): "a new Telegram command which is /retitle which can be sent only on
// a thread and not a new thread, and it basically asks AI to change the title and explicitly also include in the prompt which is
// the title right now", and their picks the same day: never the current title nor a default title; the model reads the session's
// Minimal transcript and the titles of the latest active tabs and of the session's folder; words after the command are a wish
// for the new title ("/retitle shorter").
//
// What the topic shows:
//   - the command gets ✍ while the model writes (kRetitleWorkingReaction), then 👌 once the session is renamed
//     (kRetitleDoneReaction) — the topic's usual change line ("“🟦 old” changed the title to “🟦 new”", MESSAGING.md §21.29) is the
//     answer itself, as for /rename, so nothing else is posted;
//   - a title the AI could not change takes the ✍ off and answers with why (RetitleKeptHtml);
//   - a new thread (its wizard, or its session still starting) refuses the command (RetitleNewThreadHtml): there is no
//     conversation to name yet, and a held /retitle would rename a session that has not said a word;
//   - the main view and the 🔎 Search topic refuse it as every session command (kAgentmasterCommands).
//
// This header is the pure half (no Telegram call, no service, no file): the command word, the two reactions and every text. The
// m5 suite pins them (tests_ai_title.cpp). The service's half is in Messaging.Inbound.cpp (_retitleFromTopic, _retitleAnswered).

#pragma once

#include <string>
#include <string_view>

#include "TelegramFormat.h" // TgEscapeHtml

namespace Agentmaster::Msg
{
    /// <summary>
    /// The command word (§21.63): "/retitle", typed in a session's topic; any words after it are the user's wish for the new
    /// title (AiTitle::NormalizeAiRetitleWish). It is in kAgentmasterCommands, so a topic never queues it for Claude Code — Claude
    /// Code 2.1.322 has no /retitle of its own (its /rename is a different word, and Agentmaster's /rename already shadows it).
    /// </summary>
    inline constexpr std::wstring_view kRetitleCommand = L"retitle";

    /// <summary>
    /// The reaction on the /retitle message while the model writes the title: ✍ (U+270D, "writing"; one of the emoji a bot may
    /// set — Telegram's fixed reaction list holds it WITHOUT the variation selector). /steer's "queued" reaction is the same sign.
    /// </summary>
    inline constexpr std::wstring_view kRetitleWorkingReaction = L"\x270D";

    /// <summary>
    /// The reaction on the /retitle message once the session carries the new title: 👌 — the note's "written" sign
    /// (kNoteWrittenReaction): the change line the topic posts for every rename says what the new title is.
    /// </summary>
    inline constexpr std::wstring_view kRetitleDoneReaction = L"\U0001F44C";

    /// <summary>
    /// The refusal in a NEW thread (the user's rule: "only on a thread and not a new thread"). A thread whose session is still
    /// starting (its bind hands its messages over) hears that it works in a moment; a thread whose wizard still asks hears that it
    /// has no session, and how to choose its title meanwhile (renaming the thread is the wizard's own way, §21.25).
    /// </summary>
    /// <param name="sessionStarting">The thread's session is being launched (its bind exists), not yet asked for.</param>
    /// <returns>The reply (HTML).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RetitleNewThreadHtml(bool sessionStarting)
    {
        if (sessionStarting)
        {
            return L"<code>/retitle</code> works once this thread's session is up \x2014 it is starting now: then /retitle asks AI for a new title from the session's conversation.";
        }
        return L"<code>/retitle</code> works in a session's topic: it asks AI for a new title from the session's conversation. This thread has no session yet \x2014 rename the thread to choose its title yourself.";
    }

    /// <summary>The answer to a /retitle while one for the same session still works (one at a time per session).</summary>
    /// <returns>The reply (HTML).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RetitleBusyHtml()
    {
        return L"A new title for this session is being written already \x2014 it comes in a moment.";
    }

    /// <summary>
    /// The answer when the titler did not take the job: too many naming jobs wait (something is stuck), or the titler is not
    /// running (Agentmaster is shutting down, or its engine never started the titler).
    /// </summary>
    /// <param name="queueFull">True: the queue is full; false: the titler is not available.</param>
    /// <returns>The reply (HTML).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RetitleNotTakenHtml(bool queueFull)
    {
        if (queueFull)
        {
            return L"Too many titles are waiting to be written right now; send /retitle again in a minute.";
        }
        return L"<code>/retitle</code> cannot run right now: the AI titles are not available in this Agentmaster (hooks.log says why).";
    }

    /// <summary>The refusal for a Codex session: /retitle reads a Claude Code conversation.</summary>
    /// <returns>The reply (HTML).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RetitleNotClaudeHtml()
    {
        return L"<code>/retitle</code> reads a Claude Code conversation; this session runs Codex. /rename &lt;title&gt; sets its title.";
    }

    /// <summary>
    /// The answer when the title was KEPT (the titler's outcome): why, as the titler put it (a plain sentence: "the model answered
    /// the title it already has", "the session has no conversation yet", "the model did not answer within 2 min"), the AI's
    /// refused answer when it had one, and the two ways on. The topic's title row (§21.54, added by the send layer) names the
    /// session with the title it has.
    /// </summary>
    /// <param name="why">AiRetitleOutcome::why (plain text; escaped here). Blank reads as "it could not be done".</param>
    /// <param name="answer">The AI's refused answer (AiRetitleOutcome::to; plain text, escaped here; "" = none).</param>
    /// <returns>The reply (HTML).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring RetitleKeptHtml(std::wstring_view why, std::wstring_view answer)
    {
        // A why that already ends its sentence (Claude Code's own error text often does) gets no second period.
        const std::wstring_view reason = why.empty() ? std::wstring_view{ L"it could not be done" } : why;
        const bool ended = reason.back() == L'.' || reason.back() == L'!' || reason.back() == L'?' || reason.back() == L'\x2026';
        // Escapes, never a literal emoji: the harness's compiler reads this header too, and the codebase writes non-ASCII as escapes.
        std::wstring html = L"\x270D\xFE0F <b>Title kept:</b> " + TgEscapeHtml(reason) + (ended ? L"" : L".");
        if (!answer.empty())
        {
            html += L"\nThe AI's answer: \x00AB" + TgEscapeHtml(answer) + L"\x00BB";
        }
        html += L"\nSend /retitle again (words after it steer the title: <code>/retitle shorter</code>), or /rename &lt;title&gt; to choose it.";
        return html;
    }
}
