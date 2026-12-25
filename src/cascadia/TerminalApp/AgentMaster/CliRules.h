// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the pure rules of agentmaster-cli's answers (cli/agentcli.cpp; doc/agentmaster/CLI.md §5-§7): what a value typed
// after `--state` or `--instance` names, how a session reference is read and which of several matching sessions it means, which
// state a session is SHOWN in, and how a `--json` answer is spelled. (Which command lines reach the CLI at all is
// CliDispatch.h; `show --last / --turn / --wait` is CliShowTurns.h.)
//
// Why they are here and not in the CLI: each decides what a script or an agent reads, and each was wrong before 2026-12-25 in a
// way only the real fleet showed — `--state waiting` answered nothing with exit code 0, a session titled exactly "cli" was
// "ambiguous" because another title contained the letters, every session waiting for the user read "Idle", and PowerShell read
// a Hebrew title as garbage. Header-only and free of Win32, so the m5 harness pins them (TestCliRules) without a process, a
// profile or a transcript.
//
// Every function here is total; one that builds a std::wstring throws std::bad_alloc only, the others throw nothing.

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Agentmaster::CliRules
{
    // ===== flag values ========================================================================================================

    // PURE: the letters and digits of a word, in lower case, so `Waiting for you`, `waiting-for-you` and `WaitingForYou` are one.
    //   text — a value as typed.
    // Returns the folded word ("" when it holds no ASCII letter or digit). Throws std::bad_alloc only.
    inline std::wstring FoldWord(std::wstring_view text)
    {
        std::wstring out;
        for (const wchar_t c : text)
        {
            if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9'))
            {
                out += c;
            }
            else if (c >= L'A' && c <= L'Z')
            {
                out += static_cast<wchar_t>(c - L'A' + L'a');
            }
        }
        return out;
    }

    // One spelling `--state` takes (folded, FoldWord) and the state it names.
    struct StateSpelling
    {
        const wchar_t* folded; // what the user may type
        const wchar_t* state; // the name the CLI prints: a SessionState's, or "Archived" for a session no claude runs
    };

    // Every state `--state` takes, with the words the app's own board and menus use for it. A state added to SessionState needs a
    // row here, or its filter is refused as unknown.
    inline constexpr StateSpelling kStateSpellings[] = {
        { L"running", L"Running" },
        { L"waitingforinput", L"WaitingForInput" },
        { L"waitingforyou", L"WaitingForInput" }, // the board's column
        { L"waiting", L"WaitingForInput" },
        { L"needsapproval", L"NeedsApproval" },
        { L"approval", L"NeedsApproval" },
        { L"idle", L"Idle" },
        { L"error", L"Error" },
        { L"done", L"Done" },
        { L"archived", L"Archived" },
        { L"closed", L"Archived" },
    };

    // PURE: the state a `--state` value names. An unknown one must be REFUSED by the caller (a usage error): read as "matches
    // nothing" it answered an empty list with exit code 0, which a script takes for "no such session".
    //   text — the value as typed, in any case and with any separators.
    // Returns the state's printed name, or nullopt when the value names none. Throws std::bad_alloc only.
    inline std::optional<std::wstring> ParseState(std::wstring_view text)
    {
        const std::wstring folded = FoldWord(text);
        for (const auto& spelling : kStateSpellings)
        {
            if (folded == spelling.folded)
            {
                return std::wstring{ spelling.state };
            }
        }
        return std::nullopt;
    }

    // PURE: the install an `--instance` value names. An unknown one must be refused too: before 2026-12-25 anything that was not
    // "dev" silently meant the release install, a typo of "dev" included.
    //   text — the value as typed.
    // Returns true for the dev install, false for the release one (also called production), nullopt for anything else. Throws
    // std::bad_alloc only.
    inline std::optional<bool> ParseInstanceIsDev(std::wstring_view text)
    {
        const std::wstring folded = FoldWord(text);
        if (folded == L"dev" || folded == L"development" || folded == L"agentmasterdev")
        {
            return true;
        }
        if (folded == L"release" || folded == L"prod" || folded == L"production" || folded == L"agentmaster")
        {
            return false;
        }
        return std::nullopt;
    }

    // ===== session references =================================================================================================

    // PURE: is this character white space in a title or a reference? Titles hold line breaks (a lone CR among them, which a
    // terminal draws over the line's start), so they count.
    //   c — the character.
    // Returns true for a blank, a tab, a line break and a no-break space. Never throws.
    inline bool IsSpace(wchar_t c) noexcept
    {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00A0;
    }

    // PURE: a text without the white space around it.
    //   text — any text.
    // Returns a view into `text`. Never throws.
    inline std::wstring_view TrimSpace(std::wstring_view text) noexcept
    {
        while (!text.empty() && IsSpace(text.front()))
        {
            text.remove_prefix(1);
        }
        while (!text.empty() && IsSpace(text.back()))
        {
            text.remove_suffix(1);
        }
        return text;
    }

    // PURE: a title as titles are compared: every run of white space is one blank, none around it. The tables print a title on one
    // line, so a title of two lines, copied from there, must find its session.
    //   title — a saved title, or a reference.
    // Returns the title in that form. Throws std::bad_alloc only.
    inline std::wstring NormalizeTitle(std::wstring_view title)
    {
        std::wstring out;
        for (const wchar_t c : TrimSpace(title))
        {
            if (!IsSpace(c))
            {
                out += c;
            }
            else if (!out.empty() && out.back() != L' ')
            {
                out += L' ';
            }
        }
        return out;
    }

    // PURE: the part of a typed reference that names the session. People and agents paste one from somewhere: in quotes, in
    // braces, a title the CLI's own table cut with "…", a transcript's path.
    //   raw — the reference as typed (several words already joined).
    // Returns the title, id or id prefix in it; "" when nothing is left. Throws std::bad_alloc only.
    inline std::wstring CleanReference(std::wstring_view raw)
    {
        std::wstring_view ref = TrimSpace(raw);
        // The last pair is the curly double quotes, by code point so that this file stays plain ASCII where it compares.
        constexpr std::pair<wchar_t, wchar_t> kWrappers[] = { { L'"', L'"' }, { L'\'', L'\'' }, { L'`', L'`' }, { L'{', L'}' }, { L'\x201C', L'\x201D' } };
        for (bool stripped = true; stripped;) // `"{id}"` has two pairs; each turn takes one off or ends the loop
        {
            stripped = false;
            for (const auto& [opening, closing] : kWrappers)
            {
                if (ref.size() >= 2 && ref.front() == opening && ref.back() == closing)
                {
                    ref = TrimSpace(ref.substr(1, ref.size() - 2));
                    stripped = true;
                }
            }
        }
        constexpr std::wstring_view kDots = L"...";
        if (!ref.empty() && ref.back() == 0x2026)
        {
            ref = TrimSpace(ref.substr(0, ref.size() - 1));
        }
        else if (ref.size() > kDots.size() && ref.substr(ref.size() - kDots.size()) == kDots)
        {
            ref = TrimSpace(ref.substr(0, ref.size() - kDots.size()));
        }
        constexpr std::wstring_view kTranscript = L".jsonl"; // Claude Code names the file after the session's id
        if (ref.size() > kTranscript.size() && ref[ref.size() - kTranscript.size()] == L'.' &&
            FoldWord(ref.substr(ref.size() - kTranscript.size())) == L"jsonl")
        {
            ref.remove_suffix(kTranscript.size());
            if (const auto slash = ref.find_last_of(L"\\/"); slash != std::wstring_view::npos)
            {
                ref.remove_prefix(slash + 1);
            }
        }
        return std::wstring{ ref };
    }

    // The shortest text looked up among the transcripts on disk as the start of a session id. Six hex digits name one of a few
    // thousand sessions; a shorter one ("add", "bed") is a word.
    inline constexpr size_t kMinIdPrefix = 6;

    // PURE: can this reference be a session id or the start of one? Asked before the search over every transcript on disk, which a
    // mistyped title must not pay for.
    //   ref — a cleaned reference (CleanReference).
    // Returns true for kMinIdPrefix or more characters that are all hex digits and dashes, the first a digit. Never throws.
    inline bool LooksLikeSessionId(std::wstring_view ref) noexcept
    {
        const auto hex = [](wchar_t c) noexcept { return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f') || (c >= L'A' && c <= L'F'); };
        if (ref.size() < kMinIdPrefix || ref.size() > 36 || !hex(ref.front()))
        {
            return false;
        }
        return std::all_of(ref.begin(), ref.end(), [&hex](wchar_t c) noexcept { return hex(c) || c == L'-'; });
    }

    // How open a session is, from closed to running: what ChooseHit ranks by.
    enum class Openness
    {
        Closed, // no tab in an open window
        Dormant, // a tab in an open window whose claude has not started (after a restart, a Deactivate)
        Running, // a claude runs it
    };

    // One session a reference matched.
    struct RefHit
    {
        size_t index{ 0 }; // the session, in the caller's list
        Openness openness{ Openness::Closed };
        int64_t lastActivityMs{ 0 }; // when something last happened in it (Unix ms; 0 = unknown): the order of a printed list
    };

    // What ChooseHit answers.
    struct RefChoice
    {
        std::optional<size_t> index; // the session meant (RefHit::index); empty: the reference is ambiguous
        bool byOpenness{ false }; // several matched and this is the most open one: the caller says so on stderr
    };

    // PURE: which of the sessions a reference matched is meant. One hit is it. Of several, the one that is more open than all
    // others: a profile keeps every session ever closed (thousands), so a title of an open tab mostly has closed namesakes, and
    // asking for a longer reference then helps nobody. Two equally open ones stay ambiguous.
    // ⚠ For reading only. A verb that CHANGES a session must take nothing but a single hit: "the open one" is a guess.
    //   hits — the matches, in any order.
    // Returns the choice; no index for no hit or an ambiguous one. Never throws.
    inline RefChoice ChooseHit(const std::vector<RefHit>& hits) noexcept
    {
        if (hits.size() == 1)
        {
            return { hits.front().index, false };
        }
        Openness most = Openness::Closed;
        for (const auto& hit : hits)
        {
            most = (std::max)(most, hit.openness); // parentheses: the includer may not have defined NOMINMAX
        }
        if (most == Openness::Closed)
        {
            return {};
        }
        RefChoice choice;
        for (const auto& hit : hits)
        {
            if (hit.openness == most)
            {
                if (choice.index)
                {
                    return {}; // two of them
                }
                choice = { hit.index, true };
            }
        }
        return choice;
    }

    // PURE: puts the matches of an ambiguous reference in the order they are printed in: the most open first, then the most
    // recently active, so the one meant is at the top of a list that is cut.
    //   hits — the matches; sorted in place.
    // Throws nothing.
    inline void SortHits(std::vector<RefHit>& hits) noexcept
    {
        std::sort(hits.begin(), hits.end(), [](const RefHit& a, const RefHit& b) noexcept {
            if (a.openness != b.openness)
            {
                return a.openness > b.openness;
            }
            if (a.lastActivityMs != b.lastActivityMs)
            {
                return a.lastActivityMs > b.lastActivityMs;
            }
            return a.index < b.index; // a stable answer for sessions nothing is known about
        });
    }

    // ===== the shown state ====================================================================================================

    // What ShownState judges by.
    struct StateFacts
    {
        // The session has a tab in an open window of the Agentmaster that runs this profile NOW, so its saved state is current (the
        // app saves a change within a second). False while no app runs: the saved state is then the last run's.
        bool inRunningApp{ false };
        bool claudeRuns{ false }; // a claude process runs the conversation
        // The question the transcript ends on was asked by a claude that is gone, so nobody waits for its answer (agentcli.cpp
        // DeriveState). The app cannot see that and keeps the session in NeedsApproval.
        bool questionIsDead{ false };
        std::wstring_view appState; // the state Agentmaster saved for the session; "" when the profile has no record of it
        std::wstring_view derivedState; // the state read from claude's heartbeat and the transcript
    };

    // PURE: the state a session is shown in — `state` in --json, the STATE column, what `--state` filters by. The app's own state
    // while the app has the session's tab open: whether the user has SEEN a finished turn (Waiting for you, or Idle), an error
    // and work left in the background are things only the app knows; the heartbeat says "idle" to the first two alike. Else what
    // could be derived, else "Archived". A tab whose claude has not started keeps the app's state too: the board shows it so.
    //   facts — the session's facts; its views must stay alive as long as the answer is used.
    // Returns a view of one of the two states, or "Archived". Never throws.
    inline std::wstring_view ShownState(const StateFacts& facts) noexcept
    {
        if (facts.inRunningApp && !facts.appState.empty())
        {
            const bool falseAlarm = facts.questionIsDead && facts.appState == L"NeedsApproval";
            return falseAlarm ? facts.derivedState : facts.appState;
        }
        return facts.claudeRuns ? facts.derivedState : std::wstring_view{ L"Archived" };
    }

    // ===== --json =============================================================================================================

    // PURE: a JSON text in ASCII characters alone, every other one as its \uXXXX escape; any JSON reader gives back the same
    // values. Why: PowerShell decodes a program's output with the console's code page (437 here, 862 on a Hebrew Windows), so
    // `agentmaster sessions --json | ConvertFrom-Json` turned UTF-8 titles into garbage; ASCII reads the same in all of them.
    // Half a surrogate pair (a title cut in the middle of an emoji) becomes U+FFFD, as it did when the output was UTF-8: a lone
    // escape is one that Python, for one, accepts and then cannot print.
    //   text — a JSON document (json::Dump); its control characters are escaped already.
    // Returns the ASCII form. Throws std::bad_alloc only.
    inline std::wstring JsonAscii(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size() + text.size() / 8);
        const auto escape = [&out](wchar_t c) {
            constexpr std::wstring_view kHex = L"0123456789abcdef";
            const auto value = static_cast<unsigned>(c);
            out += L"\\u";
            out += kHex[(value >> 12) & 0xF];
            out += kHex[(value >> 8) & 0xF];
            out += kHex[(value >> 4) & 0xF];
            out += kHex[value & 0xF];
        };
        const auto isLow = [](wchar_t c) noexcept { return c >= 0xDC00 && c <= 0xDFFF; };
        for (size_t i = 0; i < text.size(); ++i)
        {
            const wchar_t c = text[i];
            if (c < 0x7F)
            {
                out += c;
            }
            else if (c >= 0xD800 && c <= 0xDBFF && i + 1 < text.size() && isLow(text[i + 1]))
            {
                escape(c);
                escape(text[++i]);
            }
            else
            {
                escape(c >= 0xD800 && c <= 0xDFFF ? static_cast<wchar_t>(0xFFFD) : c);
            }
        }
        return out;
    }
}
