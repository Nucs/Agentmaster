// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the AUTOMATIC RESTART after a lost connection (HOOKS.md "Connection lost mid-response — the automatic
// restart"). The user's request of 2026-11-08: "Lets add self healing for error "● API Error: Connection lost
// mid-response. The response above may be incomplete." by restarting session as uninterrupted automatically. As soon as
// this error state is detected, we shall restart the tab automatically (without switching to it and without opening a
// prompt asking for interrupted or uninterrupted restart)".
//
// WHAT CLAUDE CODE WRITES (2.1.310, read from its bundle and from real transcripts). When the response stream dies after
// output began, Claude Code finalizes the half-streamed reply and appends the synthetic row
//     {"type":"assistant", …"content":[{"type":"text","text":"API Error: Connection lost mid-response. The response above may
//      be incomplete."}]…, "error":"server_error", "truncatedAfterOutput":true, "isApiErrorMessage":true,
//      "streamCutCause":"stale_connection"}
// (the same text for the cut causes "stale_connection", "network_down", "stream_truncated" and a "stream_suspended" that
// was not a sleep; 2.1.282 / 2.1.291 wrote it without "streamCutCause"). The scanner turns it into Error (recon-error),
// and the claude then waits at the error until someone types — a restart alone does not help either: the half-reply
// above the error makes Claude Code's resume call the turn complete. Only "Restart uninterrupted"
// (RestartTurnChoice::LetTurnContinue — the API-error take-back line plus CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1,
// ApiErrorRewind.h / InterruptedTurns.h) continues the turn.
//
// EVERY CUT-OFF RESPONSE, NOT ONLY THAT ONE (2026-11-10: the user's "● API Error: The response stopped arriving. The response
// above may be incomplete." — session 0c947da9 — "is now stuck and did not self heal"). The same code path writes one row per
// way the stream died, and each leaves the claude waiting at the error the same way, healed by the same restart. The
// feature keeps its first error's name ("ConnectionLost…", the public setting autoRestartOnConnectionLost) and covers them
// all (IsCutOffResponseError):
//   * after output began, every text ending "The response above may be incomplete." — Connection lost mid-response, The
//     response stopped arriving (the stream watchdog: streamCutCause "watchdog"), Server error mid-response, Part of the
//     response never arrived, The response stream was malformed, Your computer went to sleep mid-response. Claude Code tells
//     a partial response by that very sentence (its print mode: `result.endsWith("The response above may be incomplete.")`);
//   * before any output, "… before a response was produced. Try again." / "… and no response was produced. Try again." — no
//     half-reply to take back, but the claude waits at the error all the same, and the restart's resume sends the turn again.
//
// TEMPORARY API FAILURES TOO (2026-11-10, the user: "Search claude code for other variants of errors we should recover from,
// also consider accepting part of the message and not exact message"). Claude Code retries a failed request by itself and
// only then writes an error row — 2.1.310 retries up to 10 times by default, CLAUDE_CODE_MAX_RETRIES is clamped to 15 (the
// 50000 Agentmaster ships included), a 529 is retried 3 times — so the row lands after minutes of retries, and the claude
// then waits at it forever, exactly like a cut-off one; the same restart continues the turn. Claude Code's own /goal feature
// retries that very set by itself (its turn classifier: overloaded, server_error, a transient flag or an unclassified error ->
// "retry", after 1, 5 and 15 minutes, 3 times; rate and usage limits -> "pause"; auth, billing, a missing model, a context
// limit -> "stop"). So the automatic restart heals two KINDS of API error (ClassifyAutoRestartError, AutoRestartErrorKind):
//   * CutOff — the stream cuts above (IsCutOffResponseError): its series' FIRST restart runs AT ONCE;
//   * Transient — a server-side or network failure that outlived Claude Code's own retries: "… This is a server-side issue,
//     usually temporary …" (every 5xx), "Repeated 529 Overloaded errors", "Internal server error", "Server is temporarily
//     limiting requests (not your usage limit)", "Connection error." / "Connection dropped (ECONNRESET)" / "Unable to connect
//     to API (ECONNREFUSED)" / "Request timed out" / "No response from API", "The socket connection was closed unexpectedly",
//     "Stream idle timeout", and the empty-response / unreadable-tool-call retries that also failed — restarted after a
//     BACK-OFF. Since 2026-11-25 both kinds follow one schedule per series (AutoRestartBackoffMs: 30 s, 1, 2, 4, 8, then every
//     10 minutes, each up to 10 % shorter per session and step, for 6 hours — "KEEP HEALING UNTIL IT WORKS" above); until then
//     the steps were Claude Code's own /goal steps (1, 5 and 15 minutes, +0–20 %) with at most 3 restarts in an hour.
// Both are matched by PHRASES — case-insensitive ASCII words anywhere in the text, never the exact message — and the HTTP
// status (the row's apiErrorStatus, else an "API Error: NNN" in the text) counts too: 408 and every 5xx are temporary failures
// whatever their words. NEVER restarted, checked FIRST (kAutoRestartNeverPhrases, and a 4xx status but 408 / 429): every
// error that needs the user — a usage or session limit, usage credits, a billing error, /login, an API key or credentials,
// /model ("Opus is experiencing high load, please use /model to switch to Sonnet" included), a refusal ("safeguards"), a prompt
// too long, a context limit, the output token maximum, a certificate problem — and every wording neither list knows.
//
// KEEP HEALING UNTIL IT WORKS (2026-11-25). Production session bd8f5806 hit "API Error: Overloaded" (529) at 06:54:04: Claude
// Code gave up after 3 tries in 13 s (it obeys the API's x-should-retry: false, so even CLAUDE_CODE_RETRY_WATCHDOG=1 — set in
// the user's own settings — did not keep it retrying), the first automatic restart met Overloaded again, an Error toast fired,
// and the second restart, 4 1/2 minutes later, healed it — while nothing on screen said a restart was coming. Session 3c9c2455
// hit the same error 31 s later and was never restarted: an unsent draft in its box held the restart with no end. The user
// asked for a design that self-heals by restarting, and picked (an AskUserHtmlQuestion of that day):
//   * the schedule "Doubling, for 6 h" — "every 10 min is the max we wait between tries and also 10% jitter to not overload
//     machine if many tabs are": AutoRestartBackoffMs (30 s, 1, 2, 4, 8 min, then every 10 min, each up to 10 % shorter), for
//     one SERIES of restarts until 6 h after its first error (kAutoRestartSeriesMs) — replacing the 3-in-30-min and
//     3-in-60-min budgets of 2026-11-08 / 2026-11-10;
//   * a heal wakes the rest: the first restarted session that gets a real reply back wakes every other session waiting on an
//     API error the restart heals, 10 s apart (ConnectionLostRestartLedger::NoteHeal / ClaimWakeSlot);
//   * the draft is carried, "Always, safely": an unsent draft no longer holds the restart (the window types it back into the
//     new box); only a box the user is typing in right now holds it (ConnectionLostRestartFacts::draftTyping);
//   * the tab badge's countdown and the Telegram card's line, each with Restart now and Stop (the user's own Stop declines:
//     ConnectionLostRestartFacts::userStopped), and a toast only when the automatic restart gives up — "BUT only one toast of the
//     same error type can be created in 5m": ErrorToastThrottle.
//
// WHAT THIS ADDS. The window hosting such a session's tab does that restart BY ITSELF — no question, no tab switch
// (TerminalPage.AgentTurns.cpp, "the AUTOMATIC RESTART after a lost connection"). The rules are pure and live here so
// the m5 harness pins them (TestConnectionLostRestart, tests_rewind.cpp):
//   * ClassifyAutoRestartError — which API errors it heals (CutOff / Transient) and which it never touches (None);
//   * DecideConnectionLostRestart — the REGISTRY gate, run on every change of a session the window hosts (no I/O): is it
//     an error the restart heals, on a tab Agentmaster can safely restart, with nothing a restart would destroy (a box the
//     user is typing in, a delivery in flight, background work), is the series still under its 6 hours, and has its back-off
//     (the series' step) passed?
//   * DecideConnectionLostRestartFromPlan — the TRANSCRIPT gate, one tail read per Error episode (off the UI thread):
//     restart only when the take-back really continues the turn, and at most once per error row;
//   * DecideConnectionLostRestartOutcome — after the restart: healed (a real reply came back, or the turn ended out of
//     Error), continuing (the turn runs, no reply yet), not healed, or still waiting;
//   * ShouldGiveRunnerBackAfterRestart — the Prompt Queue Runner the stop-on-error backstop paused gets its mode back once
//     the turn runs again (a healed turn must not leave its queue paused);
//   * ConnectionLostRestartLedger — the process-wide memory of the restarts made, each session's series, the fleet's last
//     heal and the wake slots (one engine per process, Rule #10);
//   * ErrorToastThrottle — at most one Error toast per error type per 5 minutes, across the whole app;
//   * AutoRestartErrorLabel / AutoRestartBadgeLine / AutoRestartHoldLine / AutoRestartGiveUpToastText — the words the badge and
//     the toast show.
//
// Header-only. Plain C++ (no Windows, no WinRT): the app and the m5 harness include it.

#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator> // std::size — the back-off table's length is the temporary-failure budget
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "ApiErrorRewind.h" // ApiErrorRewindPlan, ApiErrorTakeBackContinues — what the transcript gate reads
#include "SessionModels.h" // SessionState, AutorunnerState — what the registry gate and the runner give-back read

namespace Agentmaster
{
    // The sentence Claude Code ends every error row of a response cut off AFTER output began with ("API Error: Connection
    // lost mid-response. The response above may be incomplete.", "… The response stopped arriving. …", "… Server error
    // mid-response. …", …) — and the one its own print mode tells a partial result by. Matched without its final period.
    inline constexpr std::wstring_view kCutOffResponseMidStreamText = L"The response above may be incomplete";

    // The word three of those rows name the cut by ("Connection lost mid-response", "Server error mid-response", "Your computer
    // went to sleep mid-response") — matched too, so those stay recognized should a later Claude Code drop the sentence above.
    // Only Claude Code's stream-cut templates use it.
    inline constexpr std::wstring_view kCutOffResponseMidResponseText = L"mid-response";

    // The words of the error rows of a stream cut off BEFORE any output ("API Error: Connection lost before a response was
    // produced. Try again.", "… The response stalled before a response was produced. …", "… Your computer went to sleep
    // before a response was produced. …") and of the malformed / never-arrived variants of it ("… and no response was
    // produced. Try again.").
    inline constexpr std::wstring_view kCutOffResponseBeforeOutputText = L"before a response was produced";
    inline constexpr std::wstring_view kCutOffResponseNoOutputText = L"no response was produced";

    // How long after an automatic restart the window waits to see the turn run again before it calls the restart a
    // failure (and shows the Error toast it held). It covers the restart's held start (up to kApiErrorRewindExitWaitMs,
    // 15 s, for the old claude to exit before the take-back line is written), a slow claude.exe start on a loaded PC
    // (MCP servers included) and the first request of the continuation. Too short would toast for a restart that is
    // still healing; too long only delays the toast of a restart that failed.
    inline constexpr int64_t kConnectionLostRestartConfirmMs = 120LL * 1000;

    // Does `text` contain the ASCII words `needle`, ignoring ASCII case? Pure; allocates nothing.
    //   text   — the text searched (any UTF-16; a non-ASCII character can never be part of a match, the needle being ASCII).
    //   needle — ASCII words (an empty needle matches nothing).
    // Returns true when the words are in the text. Never throws.
    inline bool ContainsAsciiWordsNoCase(std::wstring_view text, std::wstring_view needle) noexcept
    {
        if (needle.empty() || text.size() < needle.size())
        {
            return false;
        }
        const auto fold = [](wchar_t c) noexcept { return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c; };
        for (size_t start = 0; start + needle.size() <= text.size(); ++start)
        {
            size_t i = 0;
            while (i < needle.size() && fold(text[start + i]) == fold(needle[i]))
            {
                ++i;
            }
            if (i == needle.size())
            {
                return true;
            }
        }
        return false;
    }

    // Is this API error text one of Claude Code's CUT-OFF RESPONSES — the stream died after output began
    // (kCutOffResponseMidStreamText: "… The response above may be incomplete."; kCutOffResponseMidResponseText: "…
    // mid-response") or before any output (kCutOffResponseBeforeOutputText / kCutOffResponseNoOutputText: "… Try again.")? A
    // case-insensitive search for the
    // words anywhere in the text, so another prefix ("API Error: " today) or an added tail still matches. Only the text of an
    // API-error row is ever asked (SessionInfo::errorMessage is set from one; so is ApiErrorRewindPlan::errorText), so the
    // phrases cannot meet Claude Code's unrelated "may be incomplete" messages (a download, IDE detection). Pure; allocates
    // nothing.
    //   errorText — the error row's text as the scanner captured it (SessionInfo::errorMessage) or as the take-back planner
    //               read it (ApiErrorRewindPlan::errorText). Empty never matches.
    // Returns true for a cut-off response. Never throws.
    // ⚠ HTTP errors that outlived Claude Code's own retries ("API Error: 500 …", "529 Overloaded", "Rate limited"), usage
    //   limits and refusals are NOT cut-off responses and must never match: a restart of those repeats a request the server
    //   refused, or one the user's plan does not allow.
    inline bool IsCutOffResponseError(std::wstring_view errorText) noexcept
    {
        return ContainsAsciiWordsNoCase(errorText, kCutOffResponseMidStreamText) || ContainsAsciiWordsNoCase(errorText, kCutOffResponseMidResponseText) ||
               ContainsAsciiWordsNoCase(errorText, kCutOffResponseBeforeOutputText) || ContainsAsciiWordsNoCase(errorText, kCutOffResponseNoOutputText);
    }

    // ===== which API errors the automatic restart heals (2026-11-10: temporary failures beside the cut-off responses) =====

    // Where the ASCII words `needle` first occur in `text` at or after `from`, ignoring ASCII case — the position-returning twin
    // of ContainsAsciiWordsNoCase, for the readers that must look right behind the match (HttpStatusInErrorText). Pure;
    // allocates nothing.
    //   text   — the text searched (any UTF-16; a non-ASCII character can never be part of a match, the needle being ASCII).
    //   needle — ASCII words (an empty needle matches nothing).
    //   from   — the first position a match may start at (past the end finds nothing).
    // Returns the match's position, or std::wstring_view::npos when there is none. Never throws.
    inline size_t FindAsciiWordsNoCase(std::wstring_view text, std::wstring_view needle, size_t from = 0) noexcept
    {
        if (needle.empty() || from > text.size() || text.size() - from < needle.size())
        {
            return std::wstring_view::npos;
        }
        const auto fold = [](wchar_t c) noexcept { return (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c; };
        for (size_t start = from; start + needle.size() <= text.size(); ++start)
        {
            size_t i = 0;
            while (i < needle.size() && fold(text[start + i]) == fold(needle[i]))
            {
                ++i;
            }
            if (i == needle.size())
            {
                return start;
            }
        }
        return std::wstring_view::npos;
    }

    // The words of every API error the automatic restart must NEVER heal, because only the user can: checked BEFORE every other
    // rule, so a text that also carries a "temporary" phrase ("Unable to connect to API: SSL certificate …") stays the user's.
    // Lower-case ASCII, matched case-insensitively anywhere in the text (ContainsAsciiWordsNoCase). Each line quotes the
    // Claude Code text (2.1.310's bundle, or a real transcript row on this PC) it is there for. Errors whose words match no list
    // are never restarted either: the lists only ever ADD a restart for words they know.
    inline constexpr std::wstring_view kAutoRestartNeverPhrases[] = {
        L"hit your", // "You've hit your limit · resets 2am", "You've hit your session limit · …", "… your monthly spend limit."
        L"extra usage", // "You're out of extra usage · resets …"
        L"usage credits", // "You're out of usage credits. Run /usage-credits …", "Usage credits are required for this model."
        L"spend limit", // "You've hit your monthly spend limit."
        L"credit balance", // "Credit balance is too low"
        L"billing", // a billing error ("billing_error")
        L"/login", // "Not logged in · Please run /login", "Please run /login · API Error: 401 Invalid authentication credentials"
        L"log in", // a sign-in only the user can do
        L"sign in", // "… sign out and sign in again for the plan to take effect."
        L"authentication", // "Invalid authentication credentials", "authentication_error"
        L"oauth", // "OAuth token has expired. Please obtain a new token …", "OAuth token has been revoked"
        L"api key", // "Invalid API key · Fix external API key"
        L"credentials", // "Could not load AWS credentials · … Check or refresh your … credentials and try again."
        L"verification", // "verification_required"
        L"/model", // "Opus is experiencing high load, please use /model to switch to Sonnet", "… Run /model to pick a different model."
        L"safeguards", // a refusal: "API Error: Opus 5.5's safeguards flagged this message (…)"
        L"content filtering", // "Output blocked by content filtering policy"
        L"prompt is too long", // the context is full ("Prompt is too long", "Prompt is too long · the request is ~… tokens")
        L"context window", // "API Error: The model has reached its context window limit."
        L"output token maximum", // "API Error: Claude's response exceeded the 32000 output token maximum. …"
        L"autocompact", // "Autocompact is thrashing: the context refilled to the limit …"
        L"certificate", // "API Error: Unable to connect to API: SSL certificate verification failed (…)" — a TLS set-up, not an outage
        L"ssl error", // "API Error: Unable to connect to API: SSL error (ERR_SSL_…)"
    };

    // The words of the TEMPORARY server-side and network failures Claude Code writes once its own retries gave up — restarted
    // after a back-off (AutoRestartBackoffMs). Lower-case ASCII, matched case-insensitively anywhere in the text, so another
    // prefix, a status in front, a JSON body around them or a changed tail still matches. Each line quotes the text it is there
    // for (2.1.310's bundle: its `${Kl}: …` templates and kbe()'s connection words; older versions' rows on this PC).
    inline constexpr std::wstring_view kTransientFailurePhrases[] = {
        L"server-side issue", // "API Error: 500 Internal server error. This is a server-side issue, usually temporary — try again in a moment."
        L"usually temporary", // "… The API is at capacity — this is usually temporary. …", "… Connection to the API was lost (EPIPE). This is usually temporary — try again."
        L"overloaded", // "API Error: Repeated 529 Overloaded errors. …", "API Error: 529 Overloaded. …", "API Error: Overloaded", "overloaded_error"
        L"internal server error", // "API Error: 500 {"type":"error","error":{"type":"api_error","message":"Internal server error"},…}" (older), "API Error: Internal server error"
        L"bad gateway", // "502 Bad Gateway"
        L"service unavailable", // "503 Service Unavailable"
        L"gateway timeout", // "504 Gateway Timeout"
        L"temporarily limiting requests", // "API Error: Server is temporarily limiting requests (not your usage limit) · Rate limited"
        L"not your usage limit", // the same 429, should its first words change
        L"temporary capacity issue", // "API Error: Request rejected (429) · this may be a temporary capacity issue."
        L"connection error", // "API Error: Connection error." (older Claude Code)
        L"connection dropped", // "API Error: Connection dropped (ECONNRESET)"
        L"connection lost", // "API Error: Connection lost", "… Connection lost while your computer was asleep" (a cut-off one is matched first)
        L"connection closed", // "API Error: Connection closed before the response finished"
        L"connection refused", // "API Error: Connection refused — a firewall or proxy may be blocking it (ECONNREFUSED)"
        L"connection to the api", // "API Error: Connection to the API was lost (ECONNRESET). This is usually temporary — try again."
        L"unable to connect to api", // "API Error: Unable to connect to API (ECONNREFUSED)" (a certificate problem is never restarted: checked first)
        L"reach the api server", // "API Error: Can't reach the API server — check your internet or DNS (ENOTFOUND)"
        L"no internet route", // "API Error: No internet route — check your connection or VPN (ENETUNREACH)"
        L"socket connection", // "API Error: The socket connection was closed unexpectedly. For more information, …" (older Claude Code)
        L"socket hang up", // Node's own words for a dropped socket
        L"request timed out", // "Request timed out", "API Error: Request timed out. Check your internet connection and proxy settings"
        L"no response from api", // "API Error: No response from API (waited 5m). If a proxy or gateway on your network holds responses …"
        L"stream idle timeout", // "API Error: Stream idle timeout - no chunks received" (2.1.220 – 2.1.291)
        L"empty response", // "The model returned an empty response (retry also failed)."
        L"tool call could not be parsed", // "The model's tool call could not be parsed (retry also failed)."
    };

    // What the automatic restart makes of an API error (ClassifyAutoRestartError).
    enum class AutoRestartErrorKind : uint8_t
    {
        // Not one it heals: the error needs the user (kAutoRestartNeverPhrases, a 4xx status), or its words are not known.
        None,
        // The response stream was cut off (IsCutOffResponseError): its series' first restart runs AT ONCE, later ones wait
        // their step (AutoRestartBackoffMs).
        CutOff,
        // A server-side or network failure that outlived Claude Code's own retries (kTransientFailurePhrases, a 408 / 5xx
        // status): restarted after a back-off (AutoRestartBackoffMs).
        Transient,
    };

    // The words a log line names a kind by ("[auto-restart] … a cut-off response: …"). Pure; never throws.
    //   kind — the kind.
    // Returns a static string ("another error" for None and for a value outside the enum).
    inline const wchar_t* AutoRestartErrorKindWords(AutoRestartErrorKind kind) noexcept
    {
        switch (kind)
        {
        case AutoRestartErrorKind::CutOff:
            return L"a cut-off response";
        case AutoRestartErrorKind::Transient:
            return L"a temporary API failure";
        case AutoRestartErrorKind::None:
            break;
        }
        return L"another error";
    }

    // The HTTP status an error TEXT names right after "API Error: " ("API Error: 529 Overloaded. …", "API Error: 500
    // {"type":"error",…}", "Please run /login · API Error: 401 …") — exactly three ASCII digits not followed by a fourth. For
    // the rows whose apiErrorStatus is absent (older Claude Code wrote the status into the text only) and for the transcript
    // gate, whose plan carries no status. Pure; allocates nothing.
    //   text — the error row's text.
    // Returns the status (100–999), or 0 when the text names none. Never throws.
    inline int HttpStatusInErrorText(std::wstring_view text) noexcept
    {
        constexpr std::wstring_view kPrefix = L"API Error: ";
        const size_t at = FindAsciiWordsNoCase(text, kPrefix);
        if (at == std::wstring_view::npos)
        {
            return 0;
        }
        const size_t d = at + kPrefix.size();
        const auto isDigit = [](wchar_t c) noexcept { return c >= L'0' && c <= L'9'; };
        if (d + 3 > text.size() || !isDigit(text[d]) || !isDigit(text[d + 1]) || !isDigit(text[d + 2]) || (d + 3 < text.size() && isDigit(text[d + 3])) || text[d] == L'0')
        {
            return 0; // not a three-digit status ("API Error: Connection lost …", "API Error: 1234 …", "API Error: 042")
        }
        return (text[d] - L'0') * 100 + (text[d + 1] - L'0') * 10 + (text[d + 2] - L'0');
    }

    // Is this HTTP status a TEMPORARY failure whatever the words around it? 408 (the request timed out) and every 5xx (500
    // Internal Server Error, 502 / 503 / 504, 529 Overloaded) — the statuses Claude Code itself retries, 429 aside (a 429 is a
    // usage limit unless its words say otherwise: kTransientFailurePhrases). Pure; never throws.
    //   status — the status (0 = none).
    // Returns true for 408 and 500–599.
    inline bool IsTransientHttpStatus(int status) noexcept
    {
        return status == 408 || (status >= 500 && status <= 599);
    }

    // Is this HTTP status a request only the USER can fix? Every 4xx but 408 (a timeout) and 429 (a rate or usage limit, which
    // the phrases decide): a 400 bad request, a 401 / 403 sign-in, a 404 model, a 413 prompt too large — a restart would send
    // the same request again. Pure; never throws.
    //   status — the status (0 = none).
    // Returns true for 400–499 but 408 and 429.
    inline bool IsUserActionHttpStatus(int status) noexcept
    {
        return status >= 400 && status <= 499 && status != 408 && status != 429;
    }

    // WHICH API ERRORS THE AUTOMATIC RESTART HEALS. The rules, in order:
    //   1. an empty text, any kAutoRestartNeverPhrases words, or a user-action status (IsUserActionHttpStatus) -> None — the
    //      error needs the user, whatever else its text says;
    //   2. a cut-off response (IsCutOffResponseError) -> CutOff — restarted at once;
    //   3. any kTransientFailurePhrases words, or a temporary status (IsTransientHttpStatus) -> Transient — restarted after a
    //      back-off;
    //   4. anything else -> None (an unknown wording is never restarted).
    // The status is the row's own (`httpStatus`, from its apiErrorStatus) when given, else the one the text names
    // (HttpStatusInErrorText). Only the text of an API-error row is ever asked (SessionInfo::errorMessage is set from one; so
    // is ApiErrorRewindPlan::errorText). Pure; allocates nothing.
    //   errorText  — the error row's text (SessionInfo::errorMessage, or ApiErrorRewindPlan::errorText — its first line, at
    //                most 160 characters: every phrase above sits in the first sentence).
    //   httpStatus — the row's apiErrorStatus (SessionInfo::errorStatus), 0 when unknown or absent.
    // Returns the kind. Never throws.
    // ⚠ Rule 1 comes first on purpose: never move a "never" phrase below the cut-off or the temporary ones.
    inline AutoRestartErrorKind ClassifyAutoRestartError(std::wstring_view errorText, int httpStatus) noexcept
    {
        if (errorText.empty())
        {
            return AutoRestartErrorKind::None;
        }
        for (const auto phrase : kAutoRestartNeverPhrases)
        {
            if (ContainsAsciiWordsNoCase(errorText, phrase))
            {
                return AutoRestartErrorKind::None;
            }
        }
        const int status = httpStatus != 0 ? httpStatus : HttpStatusInErrorText(errorText);
        if (IsUserActionHttpStatus(status))
        {
            return AutoRestartErrorKind::None;
        }
        if (IsCutOffResponseError(errorText))
        {
            return AutoRestartErrorKind::CutOff;
        }
        for (const auto phrase : kTransientFailurePhrases)
        {
            if (ContainsAsciiWordsNoCase(errorText, phrase))
            {
                return AutoRestartErrorKind::Transient;
            }
        }
        return IsTransientHttpStatus(status) ? AutoRestartErrorKind::Transient : AutoRestartErrorKind::None;
    }

    // Is the registry's error text the same error row as the take-back planner's? The planner keeps the row's FIRST LINE,
    // trimmed, at most 160 characters with an ellipsis for a cut (ApiErrorRewindPlan::errorText); the registry keeps the whole
    // text (SessionInfo::errorMessage). The transcript gate counts the registry's HTTP status (SessionInfo::errorStatus) only for
    // that row — a newer error the registry has not seen yet must not borrow an older row's status. Pure; allocates nothing.
    //   registryText — SessionInfo::errorMessage.
    //   planText     — ApiErrorRewindPlan::errorText.
    // Returns true when the registry's text, past its leading white space, starts with the planner's line (its ellipsis
    // dropped); false when either is empty. Never throws.
    inline bool SameApiErrorText(std::wstring_view registryText, std::wstring_view planText) noexcept
    {
        while (!registryText.empty() && (registryText.front() == L' ' || registryText.front() == L'\t' || registryText.front() == L'\r' || registryText.front() == L'\n'))
        {
            registryText.remove_prefix(1);
        }
        if (!planText.empty() && planText.back() == L'\x2026')
        {
            planText.remove_suffix(1); // FirstLineCapped's mark of a line cut at 160 characters
        }
        return !planText.empty() && registryText.size() >= planText.size() && registryText.substr(0, planText.size()) == planText;
    }

    // ===== the schedule: one SERIES of restarts per stretch of trouble (2026-11-25, the user's picks) =====================

    // The wait before each automatic restart of a series, by the restarts the series already made: 30 s, 1, 2, 4 and 8 minutes,
    // then 10 minutes for every later one (the last step repeats). The user's "Doubling, for 6 h" with "every 10 min is the max
    // we wait between tries" — a short blip heals within a minute or two, a long outage is never more than 10 minutes blind.
    // ⚠ The last step is the cap: kAutoRestartMaxWaitMs, kAutoRestartSeriesGapMs and the tests read it from here.
    inline constexpr int64_t kAutoRestartStepsMs[] = { 30LL * 1000, 60LL * 1000, 2LL * 60 * 1000, 4LL * 60 * 1000, 8LL * 60 * 1000, 10LL * 60 * 1000 };

    // The longest wait between two automatic restarts of a session (the schedule's last step, which repeats). A wait is never
    // longer: the jitter only ever SHORTENS a step (AutoRestartBackoffMs), so "10 min is the max" holds for every session.
    inline constexpr int64_t kAutoRestartMaxWaitMs = kAutoRestartStepsMs[std::size(kAutoRestartStepsMs) - 1];

    // The most a session's own share SHORTENS a step (percent): the user's "10% jitter to not overload machine if many tabs are".
    // The share is fixed per session and step (an FNV-1a hash of the id and the step, never a random draw: the gate is pure and
    // re-judged every tick), so a fleet hit by one outage spreads its restarts over up to a minute at the 10-minute step instead
    // of starting every claude.exe in the same second — and the cap above is never exceeded.
    inline constexpr int64_t kAutoRestartJitterPercent = 10;

    // How long a series may go on: no automatic restart starts later than 6 hours after the series' first error — the ceiling
    // Claude Code's own unattended retry mode uses (CLAUDE_CODE_RETRY_WATCHDOG's default wait, 21,600,000 ms in 2.1.322). Past
    // it the session waits in Error for the user, with one toast (the gate's GiveUp). Replaces the budgets of 2026-11-08 (3 in
    // 30 minutes for a cut-off response) and 2026-11-10 (3 in 60 minutes for a temporary failure).
    inline constexpr int64_t kAutoRestartSeriesMs = 6LL * 60 * 60 * 1000;

    // A new Error episode CONTINUES the series of the session's last automatic restart when it began less than this long after
    // that restart (the longest wait: a session that ran longer than the schedule's longest step after its restart has
    // recovered); otherwise it starts a new series at the first step. A restart that met the same outage again is a few seconds
    // to a minute old; a session that worked for a while and then hit something new starts over at 30 s.
    inline constexpr int64_t kAutoRestartSeriesGapMs = kAutoRestartMaxWaitMs;

    // The gap between two restarts a heal wakes ("Heal wakes the rest"): the woken sessions restart one by one, 10 seconds
    // apart across the whole app, so a fleet that waited on one outage does not start every claude.exe (and its MCP servers)
    // at the same moment.
    inline constexpr int64_t kAutoRestartWakeGapMs = 10LL * 1000;

    // The session's own jitter share for one step of its series (percent, 0 to kAutoRestartJitterPercent). Pure; allocates
    // nothing.
    //   sessionId — the session (its id's UTF-16 units feed the hash).
    //   step      — the step index (the restarts the series already made); mixed into the hash so a session's share differs
    //               from step to step and two sessions that collide on one step rarely collide on the next.
    // Returns the share. Never throws.
    inline int64_t AutoRestartJitterPercent(std::wstring_view sessionId, size_t step) noexcept
    {
        uint32_t hash = 2166136261u; // FNV-1a over the id's UTF-16 units, then the step's low bytes
        for (const wchar_t c : sessionId)
        {
            hash ^= static_cast<uint32_t>(c);
            hash *= 16777619u;
        }
        for (int i = 0; i < 4; ++i)
        {
            hash ^= static_cast<uint32_t>((step >> (8 * i)) & 0xFF);
            hash *= 16777619u;
        }
        return static_cast<int64_t>(hash % static_cast<uint32_t>(kAutoRestartJitterPercent + 1));
    }

    // The wait before the next automatic restart of a session, counted from the start of the Error episode it is for. Pure;
    // allocates nothing.
    //   kind           — the error's kind (ClassifyAutoRestartError). A CUT-OFF response's FIRST restart of a series runs at
    //                    once, as since 2026-11-08 (the stream died; the request itself was fine); every later restart of the
    //                    series, of either kind, waits its step. None waits nothing (the gate ignores it before reading this).
    //   seriesRestarts — the restarts the series already made (AutoRestartSeriesFor): 0 -> 30 s, 1 -> 1 min, 2 -> 2 min,
    //                    3 -> 4 min, 4 -> 8 min, 5 or more -> 10 min.
    //   sessionId      — the session (its share, AutoRestartJitterPercent).
    // Returns the wait in milliseconds: the step minus the session's 0–10 % share (27–30 s, 54–60 s, …, 9–10 min); 0 for a
    // cut-off response's first restart and for None. Never throws.
    inline int64_t AutoRestartBackoffMs(AutoRestartErrorKind kind, size_t seriesRestarts, std::wstring_view sessionId) noexcept
    {
        if (kind == AutoRestartErrorKind::None || (kind == AutoRestartErrorKind::CutOff && seriesRestarts == 0))
        {
            return 0;
        }
        const size_t last = std::size(kAutoRestartStepsMs) - 1;
        const size_t step = seriesRestarts < last ? seriesRestarts : last;
        const int64_t base = kAutoRestartStepsMs[step];
        return base - base * AutoRestartJitterPercent(sessionId, seriesRestarts) / 100;
    }

    // Does a new Error episode continue the series of the session's last automatic restart? Pure; never throws.
    //   lastRestartUnixMs  — the wall clock of the session's newest automatic restart (0 = never restarted: no series).
    //   errorEpisodeUnixMs — when the new Error episode began (SessionInfo::stateChangedAtUnixMs).
    // Returns true when the episode began less than kAutoRestartSeriesGapMs after that restart — or before it (the very episode
    // the restart was made for, judged again, or a clock that went back: never a reason to start over and wait less).
    inline bool AutoRestartSeriesContinues(int64_t lastRestartUnixMs, int64_t errorEpisodeUnixMs) noexcept
    {
        return lastRestartUnixMs > 0 && errorEpisodeUnixMs - lastRestartUnixMs < kAutoRestartSeriesGapMs;
    }

    // Has a series gone on for its whole 6 hours? Pure; never throws.
    //   seriesStartUnixMs — the series' first error (AutoRestartSeriesView::startUnixMs; 0 = unknown, never over).
    //   nowUnixMs         — the wall clock now.
    // Returns true once kAutoRestartSeriesMs have passed since the series' first error.
    inline bool AutoRestartSeriesOver(int64_t seriesStartUnixMs, int64_t nowUnixMs) noexcept
    {
        return seriesStartUnixMs > 0 && nowUnixMs - seriesStartUnixMs >= kAutoRestartSeriesMs;
    }

    // What the registry gate decided for one session at one moment. The order is the order of the checks: a session that
    // is not this feature's business is Ignore (nothing logged); an error it heals but Agentmaster will not restart is Decline
    // (logged once per Error episode); a series past its 6 hours is GiveUp; one it will restart once something ends is Hold; a
    // restart whose back-off has not passed is Wait; Go starts the transcript gate.
    enum class ConnectionLostRestartGate
    {
        // Not this feature's business: not a live Claude session hosted in this window, not in an unacknowledged Error,
        // an error the automatic restart does not heal (ClassifyAutoRestartError: None), or a dormant tab (its own start takes
        // the error back — the restored resume and Deactivate's wake do — and the shipped CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1
        // continues it).
        Ignore,
        // An error it heals that this window will not restart: the switch is off, an adopted tab, the take-back switch is off,
        // a stop intent the user recorded, or the user's own Stop of this automatic restart (the badge's or Telegram's). The
        // session stays in Error for the user, as without the feature.
        Decline,
        // The series has gone on for kAutoRestartSeriesMs (6 hours) since its first error: the automatic restart stops, and
        // the window shows its one give-up toast. The session waits in Error for the user.
        GiveUp,
        // An error it heals that this window WILL restart once the reason passes (a box the user is typing in, a delivery or a
        // draft fill owning the input box, background work a restart would end). Re-evaluated on every registry change of the
        // session and on every liveness tick. No toast meanwhile (the user's "toast only when it gives up").
        Hold,
        // A restart whose back-off (ConnectionLostRestartFacts::backoffMs: the series' step, or an earlier wake slot) has not
        // passed since the Error episode began: restarted once it has. Re-evaluated on every liveness tick, like a hold.
        Wait,
        // Restart it — after the transcript gate (DecideConnectionLostRestartFromPlan) agrees.
        Go,
    };

    // The registry facts the gate reads, gathered by the window from the session's record and its own state. Plain
    // values, so a test can state every case.
    struct ConnectionLostRestartFacts
    {
        bool settingOn{ false }; // AppSettings::autoRestartOnConnectionLost — the feature's switch
        bool takeBackOn{ false }; // AppSettings::resumeApiErrorTurns — without it a restart never takes the error back, so it would heal nothing
        bool isClaude{ false }; // SessionInfo::kind == AgentKind::Claude (a Codex rollout has no such rows)
        bool live{ false }; // SessionInfo::live (an archived record has no tab to restart)
        bool hostedHere{ false }; // this window's _claudeTabs holds the session's tab (only the hosting window may restart its ConPTY)
        bool started{ false }; // SessionInfo::started — its claude ran in this tab (false == a dormant tab)
        bool external{ false }; // SessionInfo::external — an ADOPTED session: its ConPTY is the user's own shell
        bool stopIntent{ false }; // SessionInfo::stopForkedTurn — the user chose that this session's continued turn be STOPPED ("Fork interrupted" / "Restart interrupted"); a LetTurnContinue restart would clear that choice
        bool userStopped{ false }; // the user pressed Stop on this automatic restart (the badge's ✕ Stop auto-restart, Telegram's ✋ Stop): this Error episode is theirs
        SessionState state{ SessionState::Idle }; // SessionInfo::state
        bool errorDismissed{ false }; // SessionInfo::errorDismissed — the user acknowledged this error ("Move to Idle/Done")
        std::wstring_view errorMessage; // SessionInfo::errorMessage — the error row's text the scanner captured
        int errorStatus{ 0 }; // SessionInfo::errorStatus — the error row's apiErrorStatus (0 = none): a 408 / 5xx is a temporary failure, a 4xx but 408 / 429 needs the user (ClassifyAutoRestartError)
        // The user is typing in the session's box RIGHT NOW: its live text differs from the draft the last scan recorded. An
        // unsent draft itself no longer holds the restart — the window carries it across (the user's "Always, safely") — but a
        // restart in the middle of a keystroke would lose the keys typed while claude restarts.
        bool draftTyping{ false };
        bool boxBusy{ false }; // a delivery, a draft swap, a draft type-back or the fork stop watch owns the input box
        bool backgroundWork{ false }; // claude's heartbeat says busy / shell, or its side files are fresh (agents, shells)
        bool seriesOver{ false }; // the session's series has gone on for its 6 hours (AutoRestartSeriesOver)
        bool restartNow{ false }; // the user pressed Restart now (the badge's ⟳, Telegram's 🔁): the back-off is skipped, nothing else is
        int64_t errorAgeMs{ 0 }; // how long this Error episode has lasted (wall clock: now − SessionInfo::stateChangedAtUnixMs)
        int64_t backoffMs{ 0 }; // the wait before the restart, from the episode's start (AutoRestartBackoffMs of the series' step, or an earlier wake slot); 0 = restart at once
    };

    // The registry gate's answer: the verdict and, for every verdict but Go, why — a static string for the log.
    struct ConnectionLostRestartRuling
    {
        ConnectionLostRestartGate gate{ ConnectionLostRestartGate::Ignore };
        std::wstring_view reason; // a string literal (static storage), never a view into the facts
    };

    // THE REGISTRY GATE: should the window restart this session now, later, or never for this Error episode? Pure and
    // cheap (no I/O), so the window runs it on every registry change of every session it hosts.
    //   f — the facts (ConnectionLostRestartFacts).
    // Returns the ruling; its reason is a string literal. Never throws.
    // ⚠ The checks are ordered: Ignore before Decline before GiveUp before Hold before Wait before Go. A Decline must stay a
    //   Decline whatever holds (typing must not turn "the switch is off" into "waiting for the typing"), and a session that is
    //   not in an error the restart heals must read Ignore whatever else is true, or the window would log a line for every
    //   session it hosts. A series past its 6 hours gives up whatever holds. The back-off comes last: it is the restart's own
    //   pacing, never a reason to skip a decline or a hold — and the only check the user's Restart now skips.
    inline ConnectionLostRestartRuling DecideConnectionLostRestart(const ConnectionLostRestartFacts& f) noexcept
    {
        if (!f.isClaude || !f.live || !f.hostedHere)
        {
            return { ConnectionLostRestartGate::Ignore, L"not a live Claude session hosted in this window" };
        }
        if (f.state != SessionState::Error || f.errorDismissed)
        {
            return { ConnectionLostRestartGate::Ignore, L"not in an unacknowledged Error" };
        }
        // Which error it is decides everything below: a cut-off response restarts at once, a temporary failure after its
        // back-off, anything else (an error that needs the user, an unknown wording) never.
        const AutoRestartErrorKind kind = ClassifyAutoRestartError(f.errorMessage, f.errorStatus);
        if (kind == AutoRestartErrorKind::None)
        {
            return { ConnectionLostRestartGate::Ignore, L"an error the automatic restart does not heal (it needs you, or its words are unknown)" };
        }
        if (!f.started)
        {
            // A dormant tab heals at its own start: the restore and the Deactivate seams take the error back before the
            // resumed claude reads the file, and the shipped CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 continues it. Restarting
            // it would only start a claude nobody looks at (and _RestartPaneWithTurnChoice refuses a never-started control).
            return { ConnectionLostRestartGate::Ignore, L"a dormant tab (its own start takes the error back)" };
        }
        if (!f.settingOn)
        {
            return { ConnectionLostRestartGate::Decline, L"the automatic restart is off (Settings > Sessions)" };
        }
        if (f.external)
        {
            // An adopted session's ConPTY is the shell the user typed `claude` into: a restart replays that shell's
            // profile, it does not resume the conversation (the Deactivate seam refuses these tabs for the same reason).
            return { ConnectionLostRestartGate::Decline, L"an adopted session (its tab hosts the user's own shell, which a restart would replace)" };
        }
        if (!f.takeBackOn)
        {
            return { ConnectionLostRestartGate::Decline, L"\"Continue a turn that ended in an API error\" is off (a restart would wait at the error)" };
        }
        if (f.stopIntent)
        {
            // "Fork interrupted" / "Restart interrupted" recorded that the next continuation of this session must be stopped:
            // "Restart uninterrupted" is exactly the answer the user did not give (it clears that intent and lets the turn run).
            return { ConnectionLostRestartGate::Decline, L"the user chose to keep this session's turn stopped (\"Fork interrupted\" / \"Restart interrupted\")" };
        }
        if (f.userStopped)
        {
            // The badge's ✕ Stop auto-restart or Telegram's ✋ Stop: the user takes this error over. No toast (they know).
            return { ConnectionLostRestartGate::Decline, L"you stopped the automatic restart of this error" };
        }
        if (f.seriesOver)
        {
            return { ConnectionLostRestartGate::GiveUp, L"the automatic restarts have gone on for 6 hours and the API still fails" };
        }
        if (f.draftTyping)
        {
            // An unsent draft is carried across the restart; only keys typed WHILE claude restarts would be lost, so the restart
            // waits until the box stops changing (the next scan records what the user typed, and the facts then match).
            return { ConnectionLostRestartGate::Hold, L"you are typing in its input box" };
        }
        if (f.boxBusy)
        {
            return { ConnectionLostRestartGate::Hold, L"a delivery, a draft fill or the fork stop watch owns the input box" };
        }
        if (f.backgroundWork)
        {
            return { ConnectionLostRestartGate::Hold, L"claude still runs background work (a shell or an agent) that a restart would end" };
        }
        if (!f.restartNow && f.errorAgeMs < f.backoffMs)
        {
            // The series' step (or a wake slot) has not come yet: an outage gets time to pass before the restart sends the request
            // again (the window logs how long is left and shows it on the badge and the Telegram card).
            return { ConnectionLostRestartGate::Wait, L"the wait before the next automatic restart (the API failed again just now)" };
        }
        return { ConnectionLostRestartGate::Go, L"" };
    }

    // What the transcript gate decided once the take-back planner read the session's tail.
    enum class ConnectionLostPlanVerdict
    {
        // Restart it (RestartTurnChoice::LetTurnContinue).
        Restart,
        // The active branch no longer ends in an API error (the planner's NotApplicable): the user rewound or retried
        // meanwhile, or the error was taken back already. Nothing to heal.
        NothingToTakeBack,
        // The planner left the error alone (a refusal, an unknown shape, a torn last line, a file larger than it reads):
        // a restart would take nothing back and the new claude would wait at the error.
        NotTakenBack,
        // The transcript's active error is not one the automatic restart heals (ClassifyAutoRestartError: None — the
        // registry's message was stale).
        NotThisError,
        // The take-back lands on a row Claude Code does not continue from by itself (a meta row, a compaction summary).
        WouldNotContinue,
        // This very error row was restarted for already: that restart did not take it back (another tab's claude runs the
        // conversation, the old claude outlived the 15 s wait), so a second restart would fail the same way.
        AlreadyRestarted,
        // (The budgets of 2026-11-08 / 2026-11-10 — 3 restarts in 30 or 60 minutes, "over-budget" — are gone since 2026-11-25:
        // the series' 6-hour ceiling is the registry gate's GiveUp, judged again on a fresh record right before this gate.)
    };

    // The log word of a transcript-gate verdict ("restart", "nothing-to-take-back", …). Pure; never throws.
    //   v — the verdict.
    // Returns a static string ("unknown" for a value outside the enum — a verdict cast from a stray integer).
    inline const wchar_t* ConnectionLostPlanVerdictName(ConnectionLostPlanVerdict v) noexcept
    {
        switch (v)
        {
        case ConnectionLostPlanVerdict::Restart:
            return L"restart";
        case ConnectionLostPlanVerdict::NothingToTakeBack:
            return L"nothing-to-take-back";
        case ConnectionLostPlanVerdict::NotTakenBack:
            return L"not-taken-back";
        case ConnectionLostPlanVerdict::NotThisError:
            return L"not-this-error";
        case ConnectionLostPlanVerdict::WouldNotContinue:
            return L"would-not-continue";
        case ConnectionLostPlanVerdict::AlreadyRestarted:
            return L"already-restarted";
        }
        return L"unknown";
    }

    // The transcript gate's answer: the verdict and a sentence for the log (empty for Restart).
    struct ConnectionLostPlanRuling
    {
        ConnectionLostPlanVerdict verdict{ ConnectionLostPlanVerdict::NothingToTakeBack };
        std::wstring reason;
    };

    // What the process remembers of one session's automatic restarts (ConnectionLostRestartLedger::Look, whose Entry this is):
    // the transcript gate's "never twice for one row", and the series the session's newest restart belongs to — its first error
    // (the 6-hour ceiling), its restarts so far (the schedule's step) and when the newest one ran (does a new error continue it?).
    struct AutoRestartHistory
    {
        std::wstring lastErrorUuid; // the error row of the newest automatic restart ("" when none)
        int64_t lastRestartUnixMs{ 0 }; // the wall clock of the newest automatic restart (0 = never restarted)
        int64_t seriesStartUnixMs{ 0 }; // the first error of that restart's series (its Error episode's start)
        size_t seriesRestarts{ 0 }; // the automatic restarts that series made, the newest included
    };

    // The series a new Error episode belongs to: the one of the session's newest restart (AutoRestartSeriesContinues), or a
    // new one that starts with this episode.
    struct AutoRestartSeriesView
    {
        size_t restarts{ 0 }; // the restarts the series already made: the step of the next one (AutoRestartBackoffMs)
        int64_t startUnixMs{ 0 }; // the series' first error: the start of its 6 hours (AutoRestartSeriesOver)
    };

    // Which series a new Error episode belongs to. Pure; never throws.
    //   history            — the ledger's memory of the session (ConnectionLostRestartLedger::Look).
    //   errorEpisodeUnixMs — when the episode began (SessionInfo::stateChangedAtUnixMs).
    // Returns the series of the newest restart when the episode continues it, else a new series (no restarts, starting at the
    // episode). A series whose recorded start is unknown (0) starts at the episode.
    inline AutoRestartSeriesView AutoRestartSeriesFor(const AutoRestartHistory& history, int64_t errorEpisodeUnixMs) noexcept
    {
        AutoRestartSeriesView view;
        if (AutoRestartSeriesContinues(history.lastRestartUnixMs, errorEpisodeUnixMs))
        {
            view.restarts = history.seriesRestarts;
            view.startUnixMs = history.seriesStartUnixMs > 0 ? history.seriesStartUnixMs : errorEpisodeUnixMs;
            return view;
        }
        view.startUnixMs = errorEpisodeUnixMs;
        return view;
    }

    // THE TRANSCRIPT GATE: once PlanApiErrorRewindForSession has read the session's tail, may the window restart it? The
    // restart must HEAL — the planner must take this error back onto a row Claude Code continues from, and the error must be
    // one the automatic restart heals (ClassifyAutoRestartError) — and it must not loop on one row: never twice for one error
    // row (that restart did not take it back, so a second would fail alike). How MANY restarts a stretch of trouble gets is the
    // series' business (the schedule and its 6 hours, judged by the registry gate on a fresh record right before this). Pure.
    //   plan        — the take-back plan of the session's transcript (ApiErrorRewind.h).
    //   errorStatus — the error row's HTTP status as the registry knows it (SessionInfo::errorStatus), 0 when unknown — pass
    //                 it only when the registry's text is the plan's row (SameApiErrorText).
    //   history     — what the ledger remembers of this session (ConnectionLostRestartLedger::Look).
    // Returns the ruling.
    // Throws std::bad_alloc only, when the reason sentence cannot be allocated (the caller's catch logs it, Rule #18).
    inline ConnectionLostPlanRuling DecideConnectionLostRestartFromPlan(const ApiErrorRewindPlan& plan, int errorStatus, const AutoRestartHistory& history)
    {
        if (plan.verdict == ApiErrorRewindVerdict::NotApplicable)
        {
            return { ConnectionLostPlanVerdict::NothingToTakeBack, L"the transcript's active branch no longer ends in an API error" };
        }
        if (plan.verdict != ApiErrorRewindVerdict::Rewind)
        {
            return { ConnectionLostPlanVerdict::NotTakenBack, L"the take-back planner leaves this error alone: " + (plan.reason.empty() ? std::wstring{ L"(no reason given)" } : plan.reason) };
        }
        const AutoRestartErrorKind kind = ClassifyAutoRestartError(plan.errorText, errorStatus);
        if (kind == AutoRestartErrorKind::None)
        {
            return { ConnectionLostPlanVerdict::NotThisError, L"the transcript's error is \"" + plan.errorText + L"\", not one the automatic restart heals" };
        }
        if (!ApiErrorTakeBackContinues(plan))
        {
            return { ConnectionLostPlanVerdict::WouldNotContinue, L"the take-back lands on a " + plan.targetKind + L" row, which Claude Code does not continue by itself" };
        }
        if (!plan.errorUuid.empty() && plan.errorUuid == history.lastErrorUuid)
        {
            return { ConnectionLostPlanVerdict::AlreadyRestarted, L"this error row was restarted for already, and that restart did not take it back" };
        }
        return { ConnectionLostPlanVerdict::Restart, std::wstring{} };
    }

    // The transcript gate with the registry's status unknown — the cut-off response's original call shape (2026-11-08), which
    // the tests of that family keep using. Equal to DecideConnectionLostRestartFromPlan(plan, 0, { lastRestartedErrorUuid }).
    // Pure.
    //   plan                    — the take-back plan of the session's transcript (ApiErrorRewind.h).
    //   lastRestartedErrorUuid  — the error row the previous automatic restart of this session was made for ("" when none).
    // Returns the ruling.
    // Throws std::bad_alloc only, when the history or the reason sentence cannot be allocated (the caller's catch logs it).
    inline ConnectionLostPlanRuling DecideConnectionLostRestartFromPlan(const ApiErrorRewindPlan& plan, std::wstring_view lastRestartedErrorUuid)
    {
        AutoRestartHistory history;
        history.lastErrorUuid.assign(lastRestartedErrorUuid);
        return DecideConnectionLostRestartFromPlan(plan, 0, history);
    }

    // What became of a session the window restarted automatically.
    enum class ConnectionLostRestartOutcome
    {
        // Not decided yet: the restart's held start, the take-back line, the claude's start and its first request take a
        // few seconds, and an Error the scanner asserts again meanwhile (the error stays the active leaf until the line is
        // written) is part of that, not a failure.
        Waiting,
        // The continuation RUNS (Running, or NeedsApproval — it asked for a permission) but no real reply has come back yet:
        // its request is in flight, or Claude Code retries it in place. Watched on (since 2026-11-25 only a real reply heals:
        // a turn that runs proves the restart started it, not that the API answers again).
        Continuing,
        // The API answered: a real reply came back after the restart (SessionInfo::lastRealReplyUnixMs, a transcript assistant
        // row with usage), or a turn ENDED after the restart with the session out of Error (a continuation answered so fast
        // that no scan saw it run — measured with the e2e mock, flows/06 INT-01). This heal wakes the rest of the fleet
        // (ConnectionLostRestartLedger::NoteHeal).
        Healed,
        // The restart did not heal it: kConnectionLostRestartConfirmMs passed with no turn going on, the continuation ran and
        // the session is in Error again, or a turn ended after the restart with the session in Error (the continuation itself
        // failed). The next Error episode is the series' next step.
        NotHealed,
        // The continuation ran and came to rest OUT of Error with no reply and no turn end the window saw (the user's Esc, a
        // stop the scanner synthesized): nothing failed, so there is nothing to retry — and nothing proves the API answers, so
        // it wakes nobody. The window lets the track go.
        Ended,
        // The session left the fleet (its tab closed): nothing to watch.
        Gone,
    };

    // AFTER THE RESTART: did it heal the session? Pure.
    //   live                   — SessionInfo::live now.
    //   state                  — SessionInfo::state now.
    //   turnEndedSinceRestart  — SessionInfo::turnEndUnixMs is newer than the restart (wall clock). Only a REAL Stop hook or a
    //                            transcript line with a terminal stop_reason stamps it — never a synthesized Stop — and the
    //                            old claude's hooks are dropped once the restart retired its host token, so a newer stamp is
    //                            the new claude finishing a turn: the continuation.
    //   ranSinceRestart        — the window saw the session Running (or Needs approval) since the restart: an Error after that
    //                            is the continuation's own death, never the held start's transitional Error, which comes first.
    //   realReplySinceRestart  — SessionInfo::lastRealReplyUnixMs is newer than the restart: the API answered the continuation.
    //   sinceRestartMs         — milliseconds since the restart ran (a monotonic clock; negative reads as 0).
    // Returns the outcome. Never throws.
    // ⚠ The order: a real reply heals whatever the state is now (the continuation got through, then maybe hit a NEW error —
    //   that one is a new Error episode of its own); Running is only Continuing; an Error counts as a failure once the
    //   continuation ran (or its turn ended), never in the held start's first seconds.
    inline ConnectionLostRestartOutcome DecideConnectionLostRestartOutcome(bool live, SessionState state, bool turnEndedSinceRestart, bool ranSinceRestart, bool realReplySinceRestart, int64_t sinceRestartMs) noexcept
    {
        if (!live)
        {
            return ConnectionLostRestartOutcome::Gone;
        }
        if (realReplySinceRestart)
        {
            return ConnectionLostRestartOutcome::Healed;
        }
        if (state == SessionState::Running || state == SessionState::NeedsApproval)
        {
            return ConnectionLostRestartOutcome::Continuing;
        }
        if (turnEndedSinceRestart)
        {
            // The continuation ran and ended. In Error it died again (an Error before that end is the held start's, which
            // ends no turn); anywhere else it finished, too fast for a scan to have seen it run.
            return state == SessionState::Error ? ConnectionLostRestartOutcome::NotHealed : ConnectionLostRestartOutcome::Healed;
        }
        if (state == SessionState::Error && ranSinceRestart)
        {
            return ConnectionLostRestartOutcome::NotHealed; // it ran, got no reply, and died again (Overloaded once more)
        }
        if (sinceRestartMs >= kConnectionLostRestartConfirmMs && !ranSinceRestart)
        {
            return ConnectionLostRestartOutcome::NotHealed; // nothing ran within the confirm window
        }
        if (ranSinceRestart && state != SessionState::Error)
        {
            // It ran and came to rest out of Error with no reply and no turn end the window saw (an Esc, a stop the scanner
            // synthesized): nothing failed, so nothing to retry — the window lets the track go without a step or a wake.
            return ConnectionLostRestartOutcome::Ended;
        }
        return ConnectionLostRestartOutcome::Waiting;
    }

    // Should a session the automatic restart HEALED get back the Prompt Queue Runner mode that the stop-on-error backstop
    // took away when the cut-off response put it in Error? Only when the record of that pause belongs to the very Error
    // episode that was healed, nothing changed the mode since (it is still Off), and the pause took a real mode away (an
    // interrupt hold's Off is not given back). Pure.
    //   a                — the session's runner state now (AutorunnerState::stopOnErrorPausedMode / …EpisodeMs are set by
    //                      Scheduler::OnObserved and forgotten by ClearInterruptHold — every later mode decision).
    //   healedEpisodeMs  — SessionInfo::stateChangedAtUnixMs of the Error episode the automatic restart was made for.
    // Returns true when the runner should go back to a.stopOnErrorPausedMode. Never throws.
    inline bool ShouldGiveRunnerBackAfterRestart(const AutorunnerState& a, int64_t healedEpisodeMs) noexcept
    {
        return a.mode == AutorunnerMode::Off && a.stopOnErrorPausedMode != AutorunnerMode::Off && a.stopOnErrorPausedEpisodeMs != 0 &&
               a.stopOnErrorPausedEpisodeMs == healedEpisodeMs;
    }

    // ShouldGiveRunnerBackAfterRestart for a SERIES (2026-11-25): the stop-on-error pause is recorded at the series' FIRST error,
    // but a series often heals on a later episode (each failed continuation is a new Error episode: this morning's bd8f5806 healed
    // on its second restart), so a pause recorded at any episode of the healed series — from its first error up to the healed
    // episode — is given back. Every other rule is the original's (still Off, a real mode taken, a stamped pause). Pure.
    //   a                — the session's runner state now.
    //   seriesStartUnixMs — the healed series' first error (ConnectionLostRestartLedger::Look's seriesStartUnixMs); 0 = unknown,
    //                       which reads as the original rule (only the healed episode itself).
    //   healedEpisodeMs   — SessionInfo::stateChangedAtUnixMs of the Error episode the healing restart was made for.
    // Returns true when the runner should go back to a.stopOnErrorPausedMode. Never throws.
    inline bool ShouldGiveRunnerBackAfterSeries(const AutorunnerState& a, int64_t seriesStartUnixMs, int64_t healedEpisodeMs) noexcept
    {
        if (seriesStartUnixMs <= 0 || seriesStartUnixMs > healedEpisodeMs)
        {
            return ShouldGiveRunnerBackAfterRestart(a, healedEpisodeMs);
        }
        return a.mode == AutorunnerMode::Off && a.stopOnErrorPausedMode != AutorunnerMode::Off && a.stopOnErrorPausedEpisodeMs != 0 &&
               a.stopOnErrorPausedEpisodeMs >= seriesStartUnixMs && a.stopOnErrorPausedEpisodeMs <= healedEpisodeMs;
    }

    // The process-wide memory of the automatic restarts: per session, the error row the newest one was made for and the series
    // it belongs to; for the whole app, the newest heal and the queue of the restarts a heal wakes. One instance per process
    // (SharedConnectionLostRestartLedger), because one engine serves every window (Rule #10), a tab torn out into another window
    // must keep its series, and a heal in one window wakes the sessions every other window waits on. Thread-safe (every
    // window's UI thread uses it). Wall-clock times throughout (the Error episodes it compares with are wall clock). In memory
    // only: an app restart starts every series afresh, which is fine — the app's own restart already resumed every tab once.
    class ConnectionLostRestartLedger
    {
    public:
        // What the ledger knows about one session (AutoRestartHistory: the newest restart's error row and its series).
        using Entry = AutoRestartHistory;

        // Look a session up.
        //   sessionId — the session.
        // Returns its entry (empty for a session never restarted, or whose series the user stopped).
        // Throws std::system_error when the mutex cannot be locked, std::bad_alloc when the copy cannot be allocated.
        Entry Look(std::wstring_view sessionId) const
        {
            std::lock_guard lock{ _mtx };
            const auto it = _sessions.find(sessionId);
            return it == _sessions.end() ? Entry{} : it->second.history;
        }

        // Record an automatic restart, BEFORE it runs (so nothing that runs inside it can start a second one): it continues the
        // series of the session's previous restart when the Error episode it is for continues it (AutoRestartSeriesFor), else it
        // starts a new series at that episode. A wake slot the session claimed is used up by it.
        //   sessionId          — the session restarted.
        //   errorUuid          — the error row it is made for (ApiErrorRewindPlan::errorUuid; "" when unknown).
        //   errorEpisodeUnixMs — when the Error episode it is for began (SessionInfo::stateChangedAtUnixMs).
        //   nowUnixMs          — the wall clock now.
        // Returns the series after the restart (its restarts include this one; its start is its first error).
        // Throws std::system_error when the mutex cannot be locked, std::bad_alloc when the record cannot grow.
        AutoRestartSeriesView NoteRestart(std::wstring_view sessionId, std::wstring_view errorUuid, int64_t errorEpisodeUnixMs, int64_t nowUnixMs)
        {
            std::lock_guard lock{ _mtx };
            auto it = _sessions.find(sessionId);
            if (it == _sessions.end())
            {
                it = _sessions.emplace(std::wstring{ sessionId }, Record{}).first;
            }
            auto& rec = it->second;
            AutoRestartSeriesView series = AutoRestartSeriesFor(rec.history, errorEpisodeUnixMs);
            ++series.restarts;
            rec.history.seriesStartUnixMs = series.startUnixMs;
            rec.history.seriesRestarts = series.restarts;
            rec.history.lastRestartUnixMs = nowUnixMs;
            rec.history.lastErrorUuid.assign(errorUuid);
            rec.wakeSlotUnixMs = 0; // the restart a wake slot was claimed for is this one: the slot is spent
            rec.wakeForHealUnixMs = 0;
            return series;
        }

        // The user's Stop (the badge's, Telegram's): forget the session's series, so the next Error episode — after whatever
        // the user does about this one — starts a new series at the first step. The error row is forgotten too (a manual
        // restart of the same row is the user's call).
        //   sessionId — the session.
        // Throws std::system_error when the mutex cannot be locked.
        void EndSeries(std::wstring_view sessionId)
        {
            std::lock_guard lock{ _mtx };
            _sessions.erase(std::wstring{ sessionId });
        }

        // A session the automatic restart restarted got a real reply back: the API answers again. Recorded once per restart;
        // the newest such heal is what wakes every session still waiting on an API error (FleetHealUnixMs).
        //   sessionId    — the healed session.
        //   replyUnixMs  — when its reply was written (SessionInfo::lastRealReplyUnixMs, or the turn's end).
        // Returns true the first time a restart is noted healed (the caller logs the wake), false for a session never restarted,
        // a reply older than its newest restart, or a restart already noted.
        // Throws std::system_error when the mutex cannot be locked.
        bool NoteHeal(std::wstring_view sessionId, int64_t replyUnixMs)
        {
            std::lock_guard lock{ _mtx };
            const auto it = _sessions.find(sessionId);
            if (it == _sessions.end())
            {
                return false;
            }
            auto& rec = it->second;
            if (rec.history.lastRestartUnixMs <= 0 || replyUnixMs <= rec.history.lastRestartUnixMs || rec.healedRestartUnixMs == rec.history.lastRestartUnixMs)
            {
                return false;
            }
            rec.healedRestartUnixMs = rec.history.lastRestartUnixMs;
            _fleetHealUnixMs = (std::max)(_fleetHealUnixMs, replyUnixMs);
            return true;
        }

        // The newest heal of any session (0 = none yet). A session whose Error episode began BEFORE it waits on an outage that has
        // passed for someone: the window claims it a wake slot.
        // Throws std::system_error when the mutex cannot be locked.
        int64_t FleetHealUnixMs() const
        {
            std::lock_guard lock{ _mtx };
            return _fleetHealUnixMs;
        }

        // The moment a session a heal woke may restart: the next free slot of the app's wake queue, kAutoRestartWakeGapMs after
        // the one before (so the woken sessions restart one by one, 10 s apart). Idempotent: a session asking again for the same
        // heal gets the slot it already has (the gate is re-judged every tick).
        //   sessionId — the woken session.
        //   healUnixMs — the heal that woke it (FleetHealUnixMs).
        //   nowUnixMs  — the wall clock now (a slot is never in the past when claimed).
        // Returns the slot's wall-clock time.
        // Throws std::system_error when the mutex cannot be locked, std::bad_alloc when the record cannot be made.
        int64_t ClaimWakeSlot(std::wstring_view sessionId, int64_t healUnixMs, int64_t nowUnixMs)
        {
            std::lock_guard lock{ _mtx };
            auto it = _sessions.find(sessionId);
            if (it == _sessions.end())
            {
                it = _sessions.emplace(std::wstring{ sessionId }, Record{}).first;
            }
            auto& rec = it->second;
            if (rec.wakeSlotUnixMs > 0 && rec.wakeForHealUnixMs == healUnixMs)
            {
                return rec.wakeSlotUnixMs;
            }
            const int64_t slot = (std::max)(nowUnixMs, _nextWakeSlotUnixMs);
            _nextWakeSlotUnixMs = slot + kAutoRestartWakeGapMs;
            rec.wakeSlotUnixMs = slot;
            rec.wakeForHealUnixMs = healUnixMs;
            return slot;
        }

    private:
        // One session's memory.
        struct Record
        {
            AutoRestartHistory history; // the newest restart's row and series
            int64_t healedRestartUnixMs{ 0 }; // the restart (its lastRestartUnixMs) a heal was noted for: one wake per restart
            int64_t wakeSlotUnixMs{ 0 }; // the wake slot this session claimed (0 = none)
            int64_t wakeForHealUnixMs{ 0 }; // the heal that slot was claimed for
        };

        mutable std::mutex _mtx;
        std::map<std::wstring, Record, std::less<>> _sessions; // std::less<> — Look takes a wstring_view without a copy
        int64_t _fleetHealUnixMs{ 0 }; // the newest heal of any session
        int64_t _nextWakeSlotUnixMs{ 0 }; // the earliest free slot of the wake queue
    };

    // The one ledger of this process (a function-local static: built on first use, thread-safe by the language).
    // Returns the ledger. Never throws.
    inline ConnectionLostRestartLedger& SharedConnectionLostRestartLedger() noexcept
    {
        static ConnectionLostRestartLedger ledger;
        return ledger;
    }

    // ===== at most one Error toast per error type per 5 minutes (2026-11-25, the user's "only one toast of the same error ====
    // ===== type can be created in 5m (others are no-op if was within recent 5m)") ==============================================

    // How long after an Error toast another one of the same error type is a no-op (5 minutes), across the whole app: an outage
    // that stops every session on "API Error: Overloaded" toasts once, not once per session.
    inline constexpr int64_t kErrorToastThrottleMs = 5LL * 60 * 1000;

    // The ERROR TYPE an Error toast is throttled by. Pure.
    //   errorText  — the error's text (SessionInfo::errorMessage).
    //   httpStatus — the row's HTTP status (SessionInfo::errorStatus), 0 when unknown.
    // Returns "http <status>" when the row or the text names a status (every "API Error: Overloaded" with its 529 is one type,
    // whatever its words), else the text's first line, trimmed, ASCII letters lowered and every run of digits written "#" (a
    // "Prompt is too long · the request is ~123456 tokens" is one type for every session), at most 120 characters; "error" for an
    // empty text.
    // Throws std::bad_alloc only, when the key cannot be allocated.
    inline std::wstring ErrorToastTypeKey(std::wstring_view errorText, int httpStatus)
    {
        const int status = httpStatus != 0 ? httpStatus : HttpStatusInErrorText(errorText);
        if (status >= 100 && status <= 999)
        {
            return L"http " + std::to_wstring(status);
        }
        const size_t eol = errorText.find_first_of(L"\r\n");
        std::wstring_view line = errorText.substr(0, eol);
        while (!line.empty() && (line.front() == L' ' || line.front() == L'\t'))
        {
            line.remove_prefix(1);
        }
        while (!line.empty() && (line.back() == L' ' || line.back() == L'\t'))
        {
            line.remove_suffix(1);
        }
        std::wstring key;
        key.reserve((std::min)(line.size(), size_t{ 120 }));
        for (const wchar_t c : line)
        {
            if (key.size() >= 120)
            {
                break;
            }
            if (c >= L'0' && c <= L'9')
            {
                if (key.empty() || key.back() != L'#')
                {
                    key.push_back(L'#'); // a run of digits is one '#': token counts, ids and times never split a type
                }
                continue;
            }
            key.push_back((c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : c);
        }
        return key.empty() ? std::wstring{ L"error" } : key;
    }

    // The process-wide memory of the Error toasts shown, by error type (ErrorToastTypeKey). One instance per process
    // (SharedErrorToastThrottle): toasts are fired by the window hosting each tab, and the throttle spans every window.
    // Thread-safe.
    class ErrorToastThrottle
    {
    public:
        // May an Error toast of this type be shown now? The first one, or one kErrorToastThrottleMs or more after the last one
        // shown, may; it is then recorded. Every other is a no-op for the caller (it shows nothing).
        //   typeKey — the error type (ErrorToastTypeKey).
        //   nowMs   — the caller's monotonic clock (the same clock on every call).
        // Returns true when the toast may show (and is now the type's last one).
        // ⚠ A time before the type's last toast (a clock that went back) reads as "within the window": a refusal costs one toast,
        //   a wrong allowance a burst of them.
        // Throws std::system_error when the mutex cannot be locked, std::bad_alloc when the record cannot grow.
        bool Allow(std::wstring_view typeKey, int64_t nowMs)
        {
            std::lock_guard lock{ _mtx };
            if (const auto it = _lastShownMs.find(typeKey); it != _lastShownMs.end() && nowMs - it->second < kErrorToastThrottleMs)
            {
                return false;
            }
            // Forget the types whose window has passed before the map grows (an app that runs for weeks meets many types).
            if (_lastShownMs.size() >= 64)
            {
                for (auto it = _lastShownMs.begin(); it != _lastShownMs.end();)
                {
                    it = nowMs - it->second >= kErrorToastThrottleMs ? _lastShownMs.erase(it) : std::next(it);
                }
            }
            _lastShownMs.insert_or_assign(std::wstring{ typeKey }, nowMs);
            return true;
        }

        // When the type's last toast was shown (for the log's "N s ago"), 0 when none is remembered.
        //   typeKey — the error type.
        // Throws std::system_error when the mutex cannot be locked.
        int64_t LastShownMs(std::wstring_view typeKey) const
        {
            std::lock_guard lock{ _mtx };
            const auto it = _lastShownMs.find(typeKey);
            return it == _lastShownMs.end() ? 0 : it->second;
        }

    private:
        mutable std::mutex _mtx;
        std::map<std::wstring, int64_t, std::less<>> _lastShownMs; // error type -> when its last toast showed
    };

    // The one throttle of this process (a function-local static: built on first use, thread-safe by the language).
    // Returns the throttle. Never throws.
    inline ErrorToastThrottle& SharedErrorToastThrottle() noexcept
    {
        static ErrorToastThrottle throttle;
        return throttle;
    }

    // ===== the words the badge, the Telegram card and the toast show (2026-11-25) ==============================================

    // A short name for the error a restart waits on, for the badge and the toast: "Overloaded (529)", "Connection lost
    // mid-response", "529 Overloaded". Pure.
    //   errorText  — the error's text (SessionInfo::errorMessage).
    //   httpStatus — the row's HTTP status (SessionInfo::errorStatus), 0 when unknown.
    // Returns the text's first line without a leading "API Error:", cut at its first sentence end (". ", a final ".", " · "),
    // trimmed, at most 48 characters (an ellipsis marks a cut); the status in parentheses when the row names one the words do
    // not; "an API error" for an empty text.
    // Throws std::bad_alloc only.
    inline std::wstring AutoRestartErrorLabel(std::wstring_view errorText, int httpStatus)
    {
        std::wstring_view line = errorText.substr(0, errorText.find_first_of(L"\r\n"));
        const auto trim = [](std::wstring_view v) {
            while (!v.empty() && (v.front() == L' ' || v.front() == L'\t'))
            {
                v.remove_prefix(1);
            }
            while (!v.empty() && (v.back() == L' ' || v.back() == L'\t'))
            {
                v.remove_suffix(1);
            }
            return v;
        };
        line = trim(line);
        constexpr std::wstring_view kPrefix = L"API Error:";
        if (FindAsciiWordsNoCase(line, kPrefix) == 0)
        {
            line = trim(line.substr(kPrefix.size()));
        }
        size_t cut = line.size();
        if (const size_t dot = line.find(L". "); dot != std::wstring_view::npos)
        {
            cut = (std::min)(cut, dot);
        }
        if (const size_t mid = line.find(L" \x00B7 "); mid != std::wstring_view::npos)
        {
            cut = (std::min)(cut, mid);
        }
        line = trim(line.substr(0, cut));
        if (!line.empty() && line.back() == L'.')
        {
            line.remove_suffix(1);
        }
        std::wstring label{ line.size() > 48 ? line.substr(0, 47) : line };
        if (line.size() > 48)
        {
            label.push_back(L'\x2026');
        }
        if (label.empty())
        {
            return L"an API error";
        }
        const int status = httpStatus != 0 ? httpStatus : HttpStatusInErrorText(errorText);
        if (status >= 100 && status <= 999 && label.find(std::to_wstring(status)) == std::wstring::npos)
        {
            label += L" (" + std::to_wstring(status) + L")";
        }
        return label;
    }

    // A wait as the badge counts it down: "4:26", "0:05", "1:02:03" past an hour. Pure.
    //   ms — the wait (negative reads as 0).
    // Returns the words. Throws std::bad_alloc only.
    inline std::wstring AutoRestartCountdownWords(int64_t ms)
    {
        const int64_t total = ms > 0 ? (ms + 999) / 1000 : 0; // round UP: a wait of 0.4 s still reads 0:01 until it is over
        const int64_t h = total / 3600, m = (total % 3600) / 60, s = total % 60;
        const auto two = [](int64_t v) { return (v < 10 ? std::wstring{ L"0" } : std::wstring{}) + std::to_wstring(v); };
        return h > 0 ? std::to_wstring(h) + L":" + two(m) + L":" + two(s) : std::to_wstring(m) + L":" + two(s);
    }

    // The tab badge's restart row while a restart WAITS for its time: "⟳ restarts by itself in 4:26 · try 2 · Overloaded (529)",
    // "⟳ restarting now · try 2 · …" once the time has come. Pure.
    //   dueUnixMs  — when the restart runs (SessionInfo::autoRestartDueUnixMs).
    //   nowUnixMs  — the wall clock now.
    //   tryNumber  — the restart's number in its series (SessionInfo::autoRestartTry; 0 reads as 1).
    //   errorLabel — AutoRestartErrorLabel of the error.
    // Returns the line. Throws std::bad_alloc only.
    inline std::wstring AutoRestartBadgeLine(int64_t dueUnixMs, int64_t nowUnixMs, int tryNumber, std::wstring_view errorLabel)
    {
        std::wstring line = dueUnixMs > nowUnixMs ? L"\x27F3 restarts by itself in " + AutoRestartCountdownWords(dueUnixMs - nowUnixMs) : std::wstring{ L"\x27F3 restarting now" };
        line += L" \x00B7 try " + std::to_wstring(tryNumber > 0 ? tryNumber : 1);
        if (!errorLabel.empty())
        {
            line += L" \x00B7 ";
            line += errorLabel;
        }
        return line;
    }

    // The tab badge's restart row while a restart is HELD: "⏸ restart waits: you are typing in its input box · try 2 · …". Pure.
    //   hold       — why it waits (SessionInfo::autoRestartHold: the gate's Hold reason).
    //   tryNumber  — the restart's number in its series (0 reads as 1).
    //   errorLabel — AutoRestartErrorLabel of the error.
    // Returns the line. Throws std::bad_alloc only.
    inline std::wstring AutoRestartHoldLine(std::wstring_view hold, int tryNumber, std::wstring_view errorLabel)
    {
        std::wstring line = L"\x23F8 restart waits: ";
        line += hold;
        line += L" \x00B7 try " + std::to_wstring(tryNumber > 0 ? tryNumber : 1);
        if (!errorLabel.empty())
        {
            line += L" \x00B7 ";
            line += errorLabel;
        }
        return line;
    }

    // The give-up toast's second line: "Stopped restarting by itself after 26 tries: Overloaded (529). It waits for you." Pure.
    //   tries      — the automatic restarts the series made (0: it could not restart at all).
    //   errorLabel — AutoRestartErrorLabel of the error.
    // Returns the line. Throws std::bad_alloc only.
    inline std::wstring AutoRestartGiveUpToastText(size_t tries, std::wstring_view errorLabel)
    {
        std::wstring text = tries == 0 ? std::wstring{ L"Could not restart by itself" } :
                                         L"Stopped restarting by itself after " + std::to_wstring(tries) + (tries == 1 ? L" try" : L" tries");
        text += L": ";
        text += errorLabel.empty() ? std::wstring_view{ L"an API error" } : errorLabel;
        text += L". It waits for you.";
        return text;
    }
}
