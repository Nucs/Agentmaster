// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — WHAT A NEW SESSION OPENS WITH (AI_TITLES.md §14, TAB_STRIP.md "The + button: the launcher", HOOKS.md "Interrupted
// turns"): the title and the first message the user gave it in the new-session card or the fork dialog, on their way from the
// dialog to the launch — through the launch seams, and across to another window when the new tab belongs beside a tab that window
// hosts.
//
// Four decisions live here, each a small pure function:
//   1. NormalizeOpeningMessage: the message as it is sent, named from and stored (a TextBox spells a line break as a lone CR).
//   2. OpeningMessageRidesCommandLine: a message goes to Claude Code as the launch's prompt when that is safe — it is there before
//      the session's first screen, with nothing to type and nothing to verify — and through the session's prompt queue otherwise.
//   3. OpeningMessageMustWait: a fork that goes on with its source's unfinished turn gets the message only once that turn ended.
//   4. EncodeDialogLaunch / DecodeDialogLaunch: a dialog's whole answer as one string, because the windows hand each other work as
//      (action word, one string) pairs (Engine.h RequestSessionActionInWindows).
//
// Plain C++ over Json.h: no WinRT, no Win32; the m5 harness tests it (TestSessionOpening, tests_title_suggest.cpp).

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "Json.h" // the hand-over string between two windows
#include "SessionTitleEdit.h" // TrimEditedSessionTitle: the blanks every typed text loses at its ends

namespace Agentmaster
{
    /// <summary>
    /// How the title a launch opens with stands to the first-prompt naming (AiSessionTitle.h): whether the session's first real
    /// prompt may still name it.
    /// </summary>
    enum class LaunchTitleMark : uint8_t
    {
        ByRule, // the launch decides as it always did (AiTitleWantedAtLaunch): only a title derived from the folder is open
        Open, // nobody chose the title: the first real prompt names the session, a fork too, whatever title it opened with
        Settled, // the title was typed, picked, or written from the first message: nothing renames it
    };

    /// <summary>The mark's word, for the logs and the hand-over string.</summary>
    /// <param name="mark">The mark.</param>
    /// <returns>"by-rule", "open" or "settled".</returns>
    inline const wchar_t* LaunchTitleMarkName(LaunchTitleMark mark) noexcept
    {
        switch (mark)
        {
        case LaunchTitleMark::Open:
            return L"open";
        case LaunchTitleMark::Settled:
            return L"settled";
        case LaunchTitleMark::ByRule:
        default:
            return L"by-rule";
        }
    }

    /// <summary>
    /// What the user gave a session before it started. A default one ("nothing given") changes nothing about a launch: every caller
    /// that has no dialog passes it, and the launch behaves exactly as without it.
    /// </summary>
    struct SessionOpening
    {
        std::wstring title; // the title to open with ("" = the launch names it: the folder's name, or the source's with "(fork)")
        LaunchTitleMark mark{ LaunchTitleMark::ByRule };
        std::wstring message; // the first message, normalized ("" = none: the session opens and waits)
        // A fork that goes on with its source's unfinished turn: the message waits until that turn ended, or was stopped
        // (OpeningMessageMustWait). It then never rides the command line.
        bool messageAfterTurn{ false };
        // Titles still being written when the user launched (SessionTitler.h RequestTitleSuggestions' ticket; 0 = none): the best one
        // lands on the open tab. The ticket names a request of THIS process, so it is good in every window and nowhere else.
        uint64_t titleTicket{ 0 };
        // The titles on their way are a guess made without a message: the one that lands stays open, so the first prompt still
        // names the session.
        bool titleTicketIsGuess{ false };

        /// <summary>Did the user give anything at all?</summary>
        /// <returns>True for a default SessionOpening.</returns>
        bool Empty() const noexcept
        {
            return title.empty() && message.empty() && titleTicket == 0 && mark == LaunchTitleMark::ByRule;
        }
    };

    /// <summary>
    /// A typed message as it is sent: every line break one "\n" (XAML's TextBox writes a lone CR; text pasted from a word
    /// processor may carry a vertical tab, a form feed or Unicode's own line and paragraph separators), without the blanks and
    /// line breaks at its two ends, and without any other control character: those are never words, and one inside the launch's
    /// script or a paste would garble it. The breaks, tabs and blanks inside the message are the user's.
    /// </summary>
    /// <param name="typed">The message box's text.</param>
    /// <returns>The message ("" when nothing but blanks was typed).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring NormalizeOpeningMessage(std::wstring_view typed)
    {
        std::wstring out;
        out.reserve(typed.size());
        for (size_t i = 0; i < typed.size(); ++i)
        {
            const wchar_t c = typed[i];
            if (c == L'\r')
            {
                out += L'\n';
                if (i + 1 < typed.size() && typed[i + 1] == L'\n')
                {
                    ++i; // CR LF is one break
                }
            }
            else if (c == L'\v' || c == L'\f' || c == 0x0085 || c == 0x2028 || c == 0x2029)
            {
                out += L'\n';
            }
            else if (c == L'\n' || c == L'\t' || (c >= 0x20 && c != 0x7F))
            {
                out += c;
            }
        }
        return TrimEditedSessionTitle(out); // the same four characters every typed text loses at its ends
    }

    /// <summary>
    /// May a first message go to Claude Code as the prompt on its command line? Three things forbid it:
    ///   - it is too long for the line (the escaped length counts: PsEscapedCost against kHandoverPromptEscapedBudget);
    ///   - it starts with '-': Claude Code would read it as an option and refuse to start ("- fix a", the start of a list);
    ///   - it is a single word: Claude Code reads "update", "doctor" or "mcp" there as one of its own commands and runs that
    ///     command instead of starting a session. A slash command is a single word too, and goes the same safe way.
    /// Such a message waits in the session's prompt queue and is typed into its input box once the session is up, which every
    /// message survives.
    /// </summary>
    /// <param name="message">The message (NormalizeOpeningMessage's text).</param>
    /// <param name="escapedCost">Its length once quoted for the launch's script (PsEscapedCost).</param>
    /// <param name="budget">The most characters the line has for it (kHandoverPromptEscapedBudget).</param>
    /// <returns>True when it may; false for an empty message (there is nothing to pass).</returns>
    inline bool OpeningMessageRidesCommandLine(std::wstring_view message, size_t escapedCost, size_t budget) noexcept
    {
        return !message.empty() && message.front() != L'-' && escapedCost <= budget && message.find_first_of(L" \t\n") != std::wstring_view::npos;
    }

    // How long a message waits for a fork's continued turn to begin when nothing shows it running. It matches the fork stop
    // watch's own patience (InterruptedTurns.h kForkTurnStopStartCapMs): a turn that has not begun by then is not coming, and a
    // message must not wait for it forever.
    inline constexpr int64_t kOpeningTurnStartCapMs = 45000;

    /// <summary>What decides whether a fork's first message goes now (OpeningMessageMustWait).</summary>
    struct OpeningHoldFacts
    {
        bool stopWatchWorks{ false }; // "Fork interrupted": Agentmaster still waits to press Esc in the fork (its tab is locked)
        bool turnRuns{ false }; // a turn runs in the fork now, or waits for an approval
        bool turnSeen{ false }; // a turn ran in the fork since it started (or the stop watch finished its work)
        int64_t upForMs{ 0 }; // how long the fork's claude has been up
    };

    /// <summary>
    /// Must the first message of a fork that goes on with its source's turn still wait? The turn comes first, whichever answer the
    /// user gave: a message typed into a running turn would be read as part of it, and one typed while the stop watch works would
    /// be cut off by its Esc. So the message waits for the watch, then for the running turn, and — when no turn has shown yet —
    /// kOpeningTurnStartCapMs for one to begin.
    /// </summary>
    /// <param name="f">The facts.</param>
    /// <returns>True to wait, false to send.</returns>
    inline bool OpeningMessageMustWait(const OpeningHoldFacts& f) noexcept
    {
        if (f.stopWatchWorks || f.turnRuns)
        {
            return true;
        }
        return !f.turnSeen && f.upForMs < kOpeningTurnStartCapMs;
    }

    /// <summary>
    /// A dialog's whole answer, for the window that hosts the tab the new one opens beside: the dialog shows in the window the user
    /// clicked in, the tab may live in another.
    /// </summary>
    struct DialogLaunch
    {
        // A new session: what the kind chip starts, as LauncherRules.h FormatLaunchKindToken writes it ("" = Claude). A fork is
        // always its source's kind.
        std::wstring kind;
        std::wstring shellName; // a shell: its profile's name (the log only)
        std::wstring model; // the model or preset picked ("" = Default)
        std::wstring dir; // a new session: the folder, which exists by now ("" = the launch's own default)
        int32_t forkTurn{ 0 }; // a fork: the answer about the source's turn (InterruptedTurns.h ForkTurnChoice, its number)
        SessionOpening opening;
    };

    /// <summary>
    /// A dialog's answer as the one string a window hands another (DecodeDialogLaunch reads it back). A JSON object whose empty
    /// members are left out. It never leaves the process: the ticket in it means nothing elsewhere.
    /// </summary>
    /// <param name="launch">The answer.</param>
    /// <returns>The string.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring EncodeDialogLaunch(const DialogLaunch& launch)
    {
        auto o = json::Value::MkObj();
        const auto text = [&o](const wchar_t* key, const std::wstring& value) {
            if (!value.empty())
            {
                o.Set(key, json::Value::MkStr(value));
            }
        };
        text(L"kind", launch.kind);
        text(L"shellName", launch.shellName);
        text(L"model", launch.model);
        text(L"dir", launch.dir);
        if (launch.forkTurn != 0)
        {
            o.Set(L"forkTurn", json::Value::MkNum(launch.forkTurn));
        }
        text(L"title", launch.opening.title);
        text(L"mark", launch.opening.mark == LaunchTitleMark::ByRule ? std::wstring{} : std::wstring{ LaunchTitleMarkName(launch.opening.mark) });
        text(L"message", launch.opening.message);
        if (launch.opening.messageAfterTurn)
        {
            o.Set(L"afterTurn", json::Value::MkBool(true));
        }
        if (launch.opening.titleTicket != 0)
        {
            // As text: a JSON number is a double, which holds a 64-bit count only up to 2^53.
            o.Set(L"ticket", json::Value::MkStr(std::to_wstring(launch.opening.titleTicket)));
            if (launch.opening.titleTicketIsGuess)
            {
                o.Set(L"ticketIsGuess", json::Value::MkBool(true));
            }
        }
        return json::Dump(o);
    }

    /// <summary>
    /// Reads EncodeDialogLaunch's string. A string that is no JSON object is refused as a whole (nullopt): half an answer must not
    /// start a session with the wrong folder or without the user's message.
    /// </summary>
    /// <param name="text">The string.</param>
    /// <returns>The answer, or nullopt.</returns>
    /// <exception cref="std::bad_alloc">If a member cannot be allocated.</exception>
    inline std::optional<DialogLaunch> DecodeDialogLaunch(std::wstring_view text)
    {
        const auto doc = json::Parse(text);
        if (!doc || doc->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        DialogLaunch out;
        out.kind = doc->StrAt(L"kind");
        out.shellName = doc->StrAt(L"shellName");
        out.model = doc->StrAt(L"model");
        out.dir = doc->StrAt(L"dir");
        out.forkTurn = static_cast<int32_t>(doc->I64At(L"forkTurn", 0));
        out.opening.title = doc->StrAt(L"title");
        const std::wstring mark = doc->StrAt(L"mark");
        out.opening.mark = mark == LaunchTitleMarkName(LaunchTitleMark::Open)    ? LaunchTitleMark::Open :
                           mark == LaunchTitleMarkName(LaunchTitleMark::Settled) ? LaunchTitleMark::Settled :
                                                                                   LaunchTitleMark::ByRule;
        out.opening.message = doc->StrAt(L"message");
        out.opening.messageAfterTurn = doc->BoolAt(L"afterTurn", false);
        // Digits only, and never past what 64 bits hold: a ticket that does not read back names no request.
        const std::wstring ticket = doc->StrAt(L"ticket");
        uint64_t value = 0;
        bool good = !ticket.empty() && ticket.size() <= 19;
        for (size_t i = 0; good && i < ticket.size(); ++i)
        {
            good = ticket[i] >= L'0' && ticket[i] <= L'9';
            value = value * 10 + static_cast<uint64_t>(good ? ticket[i] - L'0' : 0);
        }
        out.opening.titleTicket = good ? value : 0;
        out.opening.titleTicketIsGuess = out.opening.titleTicket != 0 && doc->BoolAt(L"ticketIsGuess", false);
        return out;
    }
}
