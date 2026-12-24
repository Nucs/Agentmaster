// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — VoiceCorrect (see VoiceCorrect.h): the OS half of the voice notes' correction layer — the system prompt file
// and one hidden `claude -p` per note, through ClaudeStatus.h's RunClaudeCapture. And of the voice2text topic's "say the change"
// (VoiceRewrite.h): the same prompt file and hidden claude, with the prompt on standard input.

#include "VoiceCorrect.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string_view>

#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException
#include "ClaudeStatus.h" // RunClaudeCapture, RunClaudeStreamJson
#include "ProfileBootstrap.h" // Profiles::detail::WideToUtf8, Utf8ToWide
#include "VoiceRewrite.h"

namespace Agentmaster::Voice
{
    namespace
    {
        /// <summary>One line into the voice log.</summary>
        /// <param name="line">The line.</param>
        void CorrectLog(const std::wstring& line) noexcept
        {
            try
            {
                AppendStateLog(L"voice.log", line + L"\n");
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE: the logger itself failed; nothing left to report through.
            }
        }

        /// <summary>
        /// A system prompt's file in the profile's voice folder, written when missing or different (byte compare): claude reads it at
        /// every call, and a prompt changed by an update must reach the next call. One writer at a time (a static mutex): the voice
        /// thread corrects while a worker thread rewrites.
        /// </summary>
        /// <param name="profileDir">The active profile.</param>
        /// <param name="leaf">The file's name.</param>
        /// <param name="prompt">What it must hold.</param>
        /// <returns>The file's full path, or "" when it could not be written.</returns>
        std::wstring EnsureSystemPromptFile(const std::wstring& profileDir, const wchar_t* leaf, const std::wstring& prompt)
        {
            static std::mutex m;
            std::lock_guard lk{ m };
            const std::filesystem::path dir = std::filesystem::path{ profileDir } / L"voice";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            const std::filesystem::path file = dir / leaf;
            const std::string want = Profiles::detail::WideToUtf8(prompt);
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
    }

    CorrectionResult CorrectTranscript(const std::wstring& claudeExe, const std::wstring& profileDir, const std::wstring& model, const std::wstring& effort,
                                       const std::wstring& text, const std::wstring& glossary, const std::vector<std::wstring>& alternatives,
                                       uint32_t timeoutMs) noexcept
    {
        CorrectionResult r;
        try
        {
            if (claudeExe.empty())
            {
                r.error = L"Claude Code was not found on this PC";
                return r;
            }
            const std::wstring systemFile = EnsureSystemPromptFile(profileDir, L"correct-system.txt", CorrectionSystemPrompt());
            if (systemFile.empty())
            {
                r.error = L"the correction's system prompt could not be written";
                return r;
            }
            const std::wstring args = BuildCorrectionArgs(model, effort.empty() ? std::wstring{ L"low" } : effort, systemFile,
                                                          BuildCorrectionUserPrompt(text, glossary, alternatives));
            // The working folder is the profile's voice folder: no CLAUDE.md there (and --setting-sources "" loads none anyway),
            // nothing of the session's repository reaches the model besides the glossary.
            const ClaudeCaptureResult run = RunClaudeCapture(claudeExe, args, (std::filesystem::path{ profileDir } / L"voice").wstring(), timeoutMs);
            r.ms = run.tookMs;
            if (!run.started)
            {
                r.error = L"claude could not start: " + run.error;
                return r;
            }
            if (run.timedOut)
            {
                r.error = L"the correction did not answer within " + std::to_wstring(timeoutMs / 1000) + L" s";
                return r;
            }
            const CorrectionOutput out = ParseCorrectionOutput(run.out);
            if (!out.ok)
            {
                r.error = out.error + (run.exitCode ? L" (exit code " + std::to_wstring(run.exitCode) + L")" : std::wstring{});
                return r;
            }
            if (!AcceptCorrection(text, out.text))
            {
                // The model answered instead of correcting (or said nothing): the transcript stands; the log keeps the start of
                // what it said, for the record.
                r.error = L"the correction was not a correction (kept the transcript)";
                CorrectLog(L"[voice] correction refused by the guard: " + out.text.substr(0, 200));
                return r;
            }
            r.text = out.text;
            r.ok = true;
            return r;
        }
        catch (...)
        {
            LogSwallowedException(L"Voice::CorrectTranscript");
            r.ok = false;
            r.error = L"the correction failed (an exception; see hooks.log)";
            return r;
        }
    }

    RewriteResult RewriteText(const std::wstring& claudeExe, const std::wstring& profileDir, const std::wstring& model, const std::wstring& effort,
                              const std::wstring& text, const std::wstring& instruction) noexcept
    {
        RewriteResult r;
        try
        {
            if (claudeExe.empty())
            {
                r.error = L"Claude Code was not found on this PC";
                return r;
            }
            const std::wstring systemFile = EnsureSystemPromptFile(profileDir, L"rewrite-system.txt", RewriteSystemPrompt());
            if (systemFile.empty())
            {
                r.error = L"its system prompt could not be written";
                return r;
            }
            ClaudeStreamRun run;
            run.exe = claudeExe;
            run.args = BuildRewriteArgs(model, effort.empty() ? std::wstring{ L"low" } : effort, systemFile);
            run.workDir = (std::filesystem::path{ profileDir } / L"voice").wstring(); // the correction's folder: no CLAUDE.md there
            run.harnessName = L"voice-rewrite"; // AM_HARNESS: the Fleet Observer and the CLI skip the child
            run.stdinUtf8 = Profiles::detail::WideToUtf8(BuildRewriteInputLine(BuildRewriteUserPrompt(text, instruction)));
            run.timeoutMs = kRewriteTimeoutMs;
            std::optional<RewriteStreamLine> got;
            run.onLine = [&got](std::string_view line) noexcept -> bool {
                try
                {
                    if (auto read = ReadRewriteStreamLine(Profiles::detail::Utf8ToWide(line)))
                    {
                        got = std::move(read);
                        return true; // the result line ends the conversation: the input closes and the child ends by itself
                    }
                    return false;
                }
                catch (...)
                {
                    // Rule #18. Recovery: this line is passed by; a lost result line reads as "no answer" below.
                    LogSwallowedException(L"Voice::RewriteText (a line)");
                    return false;
                }
            };
            const ClaudeStreamResult result = RunClaudeStreamJson(run);
            r.ms = result.tookMs;
            if (!got)
            {
                r.error = !result.started ? L"claude could not start: " + result.error :
                          result.timedOut ? L"Claude did not answer within " + std::to_wstring(kRewriteTimeoutMs / 1000) + L" s" :
                                            L"claude ended without an answer (exit code " + std::to_wstring(result.exitCode) + L")";
                if (!result.errTail.empty())
                {
                    CorrectLog(L"[voice] rewrite: claude said on its error output: " + result.errTail.substr(0, 400));
                }
                return r;
            }
            if (!got->ok)
            {
                r.error = got->error;
                return r;
            }
            const int64_t took = r.ms;
            r = ReadRewriteAnswer(got->text, text);
            r.ms = took;
            if (!r.ok)
            {
                // The log keeps the start of what the model said: "it did not work" alone could not be looked into.
                CorrectLog(L"[voice] rewrite not used (" + r.error + L"): " + got->text.substr(0, 200));
            }
            return r;
        }
        catch (...)
        {
            // Rule #18. Recovery: the text stays as it is, and the topic says so.
            LogSwallowedException(L"Voice::RewriteText");
            r.ok = false;
            r.error = L"it failed (an exception; see hooks.log)";
            return r;
        }
    }
}
