// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — NotificationSummarizer (see NotificationSummarizer.h): the notification summary's thread, transcript render,
// hidden model call and answer cleaning. Every decision it acts on is NotificationSummary.h's (pure, harness-tested); the call
// itself is AI titles' /retitle recipe (AiSessionTitle.h: the prompt on standard input as one stream-json line, the answer the
// stream's result line), because the ended turn is far past a command line's length.

#include "NotificationSummarizer.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "AiSessionTitle.h" // BuildAiRetitleArgs / BuildAiRetitleInputLine / ReadAiRetitleStreamLine: the stream-json call recipe
#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException, AgentmasterStateDir, ShortId, ResolveClaudeDisplayTranscript
#include "ClaudeStatus.h" // RunClaudeStreamJson
#include "Engine.h" // SharedEngine().claudeExePath
#include "ProfileBootstrap.h" // Profiles::detail::WideToUtf8 / Utf8ToWide
#include "TranscriptTurns.h" // RenderTranscriptTurnsFile at Compact, the newest turn only

namespace Agentmaster
{
    namespace
    {
        /// <summary>
        /// How many summary calls run now. A request beyond kNotifySummaryMaxConcurrent is refused instead of queued: the
        /// notification that asked waits at most kNotifySummaryWaitMs, and a queued call would only start when its answer can no
        /// longer be used. A plain atomic (no static object with a destructor), so a thread still running at process exit never
        /// touches a destroyed one.
        /// </summary>
        std::atomic<size_t> g_running{ 0 };

        /// <summary>One line into hooks.log ("[notify-summary] …").</summary>
        /// <param name="line">The line, without its line break.</param>
        void SummaryLog(const std::wstring& line) noexcept
        {
            try
            {
                AppendStateLog(L"hooks.log", L"[notify-summary] " + line + L"\n");
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE: the logger itself failed; nothing is left to report through (the logging-path rule).
            }
        }

        /// <summary>
        /// The system prompt's file, &lt;profile&gt;\notify-summary\system.txt, written when missing or different (claude reads it
        /// at every call, so a prompt an update changed reaches the very next call). One writer at a time: up to
        /// kNotifySummaryMaxConcurrent threads may ask at once.
        /// </summary>
        /// <param name="profileDir">The active profile.</param>
        /// <returns>The file's full path, or "" when it could not be written (the request then fails without a call).</returns>
        /// <exception cref="std::bad_alloc">If a path or the prompt's bytes cannot be allocated.</exception>
        std::wstring EnsureSystemPromptFile(const std::wstring& profileDir)
        {
            static std::mutex* const m = new std::mutex{}; // ⚠ never deleted: a detached thread may still lock it at exit
            std::lock_guard lk{ *m };
            const std::filesystem::path dir = std::filesystem::path{ profileDir } / L"notify-summary";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec); // an error shows as the write below failing
            const std::filesystem::path file = dir / L"system.txt";
            const std::string want = Profiles::detail::WideToUtf8(NotifySummarySystemPrompt());
            {
                std::ifstream in(file, std::ios::binary);
                const std::string have((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (have == want)
                {
                    return file.wstring();
                }
            }
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out.write(want.data(), static_cast<std::streamsize>(want.size()));
            return out ? file.wstring() : std::wstring{};
        }

        /// <summary>
        /// The whole job on the summarizer's thread: render the ended turn, ask the model, clean the answer. Fills `o`; never
        /// throws (a failure becomes o.why, logged by the caller).
        /// </summary>
        /// <param name="request">The request (its own copy).</param>
        /// <param name="claudeExe">The engine's claude.exe, copied when the request was taken.</param>
        /// <param name="o">The outcome to fill.</param>
        void SummarizeOne(const NotifySummaryRequest& request, const std::wstring& claudeExe, NotifySummaryOutcome& o) noexcept
        {
            try
            {
                // The conversation: the session's own transcript, else — a fork with no message of its own yet — its source's.
                const ClaudeDisplayTranscript display = ResolveClaudeDisplayTranscript(request.sessionId, request.forkParentId);
                if (display.path.empty())
                {
                    o.why = L"the session has no conversation yet";
                    return;
                }
                // The newest turn at Compact: the user's message, each tool call as one line with Claude's reason for it, the
                // final reply. Times in UTC: they only order the lines, and UTC needs no zone beside it.
                TurnsOptions opts = TurnsOptionsForLevel(TurnsLevel::Compact);
                opts.lastTurnOnly = true;
                const std::optional<std::wstring> turn = RenderTranscriptTurnsFile(display.path, opts, true);
                if (!turn || turn->empty())
                {
                    o.why = L"its transcript could not be read";
                    return;
                }
                const std::wstring profileDir = AgentmasterStateDir();
                const std::wstring systemFile = EnsureSystemPromptFile(profileDir);
                if (systemFile.empty())
                {
                    o.why = L"its system prompt's file could not be written";
                    return;
                }
                o.model = NotifySummaryModelOrDefault(request.model);
                const std::wstring userPrompt = BuildNotifySummaryUserPrompt(request.facts, CutNotifySummaryTurn(*turn, kNotifySummaryTurnChars));

                ClaudeStreamRun run;
                run.exe = claudeExe;
                run.args = AiTitle::BuildAiRetitleArgs(o.model, kNotifySummaryEffort, systemFile);
                // The profile's own folder: no CLAUDE.md there, and --setting-sources "" loads none anyway.
                run.workDir = (std::filesystem::path{ profileDir } / L"notify-summary").wstring();
                run.harnessName = L"notify-summary"; // AM_HARNESS: the Fleet Observer and the CLI skip the child
                run.stdinUtf8 = Profiles::detail::WideToUtf8(AiTitle::BuildAiRetitleInputLine(userPrompt));
                run.timeoutMs = kNotifySummaryCallTimeoutMs;
                std::optional<AiTitle::AiTitleOutput> got;
                run.onLine = [&got](std::string_view line) noexcept -> bool {
                    try
                    {
                        if (auto read = AiTitle::ReadAiRetitleStreamLine(Profiles::detail::Utf8ToWide(line)))
                        {
                            got = std::move(read);
                            return true; // the result line ends the conversation: the input closes and the child ends
                        }
                        return false;
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: this line is passed by; a lost result line reads as "no answer" below.
                        LogSwallowedException(L"NotificationSummarizer SummarizeOne (a line)");
                        return false;
                    }
                };
                const ClaudeStreamResult result = RunClaudeStreamJson(run);
                o.tookMs = result.tookMs;
                if (!got)
                {
                    if (!result.started)
                    {
                        o.why = L"claude could not start: " + result.error;
                    }
                    else if (result.timedOut)
                    {
                        o.why = L"the model did not answer within " + std::to_wstring(kNotifySummaryCallTimeoutMs / 1000) + L" s";
                    }
                    else
                    {
                        o.why = L"claude ended without an answer (exit code " + std::to_wstring(result.exitCode) + L")";
                    }
                    return;
                }
                if (!got->ok)
                {
                    o.why = got->error;
                    return;
                }
                if (const auto cleaned = CleanNotifySummary(got->text, kNotifySummaryMaxChars))
                {
                    o.ok = true;
                    o.summary = *cleaned;
                    return;
                }
                o.why = L"the model's answer held no summary";
            }
            catch (...)
            {
                // Rule #18. Recovery: no summary; the notification goes out without one.
                LogSwallowedException(L"NotificationSummarizer SummarizeOne");
                o.ok = false;
                o.summary.clear();
                if (o.why.empty())
                {
                    o.why = L"it failed (hooks.log says why)";
                }
            }
        }
    }

    bool RequestNotificationSummary(const NotifySummaryRequest& request, NotifySummaryDone done) noexcept
    {
        try
        {
            // Copied once, as the AI titles do: the UI thread writes it only on a Settings save that changes the claude path.
            const std::wstring claudeExe = SharedEngine().claudeExePath;
            if (claudeExe.empty() || request.sessionId.empty())
            {
                SummaryLog(ShortId(request.sessionId) + L" not asked: " + (claudeExe.empty() ? L"Claude Code was not found on this PC" : L"no session"));
                return false;
            }
            // Take a seat, or refuse: a seat taken here is always given back by the thread below (or right here on a throw).
            size_t running = g_running.load();
            do
            {
                if (running >= kNotifySummaryMaxConcurrent)
                {
                    SummaryLog(ShortId(request.sessionId) + L" not asked: " + std::to_wstring(running) + L" summaries are being written already");
                    return false;
                }
            } while (!g_running.compare_exchange_weak(running, running + 1));
            try
            {
                std::thread([request, claudeExe, done = std::move(done)]() noexcept {
                    NotifySummaryOutcome o;
                    SummarizeOne(request, claudeExe, o);
                    SummaryLog(ShortId(request.sessionId) +
                               (o.ok ? (L" written (" + o.model + L", " + std::to_wstring(o.tookMs) + L" ms, " + std::to_wstring(o.summary.size()) + L" characters)") :
                                       (L" none: " + o.why + (o.model.empty() ? std::wstring{} : L" (" + o.model + L", " + std::to_wstring(o.tookMs) + L" ms)"))));
                    // The seat goes back BEFORE the callback: a callback that asks again (it never does today) is not refused.
                    g_running.fetch_sub(1);
                    try
                    {
                        if (done)
                        {
                            done(o);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: the window's own wait ends the notification's hold without the summary.
                        LogSwallowedException(L"NotificationSummarizer callback");
                    }
                }).detach();
            }
            catch (...)
            {
                g_running.fetch_sub(1); // the thread never started: give the seat back
                throw;
            }
            return true;
        }
        catch (...)
        {
            // Rule #18. Recovery: refused; the notification goes out without a summary.
            LogSwallowedException(L"RequestNotificationSummary");
            return false;
        }
    }
}
