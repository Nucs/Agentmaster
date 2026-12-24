// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — SessionTitler (see SessionTitler.h): the AI titles' hook tap, their job queue and worker, the hidden naming call
// and the guarded rename — for a new session's first prompt, and for a retitle on request: /retitle (AI_TITLES.md §12) and the
// menus' Rename Automatically (§13). Every decision it acts on is AiSessionTitle.h's (pure, harness-tested); this file only
// carries them out: registry reads and writes, the default titles of a folder, the system prompts' files, the transcript render,
// the child process, the listeners, the logs.

#include "SessionTitler.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm> // std::sort: AiRetitlesInProgress hands out a sorted list
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility> // std::pair: a listener and its token
#include <vector>

#include "AiSessionTitle.h"
#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException, AgentmasterStateDir, ShortId, ResolveClaudeDisplayTranscript
#include "ClaudeStatus.h" // RunClaudeCapture, RunClaudeStreamJson
#include "Engine.h" // SharedEngine().claudeExePath
#include "HookEvents.h" // HookMessage, HookEvent
#include "Persistence.h" // LoadAppSettings, NormDirKey, DeriveSessionTitle
#include "ProcessInspect.h" // ReadGitBranchForDir: the branch the Branch* naming techniques put in a default title
#include "ProfileBootstrap.h" // Profiles::detail::WideToUtf8 / Utf8ToWide
#include "SessionRegistry.h"
#include "SessionStore.h" // GetStoredSessionTitle / SetStoredSessionTitle: the title of a session on disk the registry has no record of
#include "TranscriptTurns.h" // RenderTranscriptTurnsFile at TurnsLevel::Minimal: what a retitle reads

namespace Agentmaster
{
    namespace
    {
        using namespace AiTitle;

        // The most naming jobs that may wait at once. A job takes 3–8 s; a burst of new sessions (a Telegram wizard's launches,
        // a user opening tabs in a row) queues a few. Past this many something is wrong (a model that never answers, a flood of
        // prompts): a new job is refused with a log line rather than growing a queue nobody drains — its session keeps the
        // folder's name, exactly as with the feature off.
        constexpr size_t kAiTitleQueueMax = 32;

        /// <summary>
        /// One session waiting for its title: a first-prompt naming (what the call needs, copied when the mark was taken) or a
        /// retitle (`retitle`: only what was asked and the callback — the worker reads the session fresh when it gets to it).
        /// </summary>
        struct TitleJob
        {
            std::wstring sessionId; // the session to rename
            std::wstring from; // the title the launch derived (the mark): the rename happens only while the title still IS this
            std::wstring prompt; // the first real prompt, as the hook carried it (the user prompt cuts it)
            std::wstring folder; // the session's launch folder: the examples' folder and the prompt's "Folder:" line
            bool retitle{ false }; // a retitle on request (RetitleOneSession), not a first-prompt naming (NameOneSession)
            std::wstring wish; // a retitle: the user's wish for the new title ("" = none)
            bool nameAtFirstPrompt{ false }; // a retitle: a session with no conversation yet is marked (AiRetitleRequest::nameAtFirstPrompt)
            std::optional<AiRetitleOnDisk> onDisk; // a retitle: what stands in for a record the registry does not hold
            AiRetitleDone done; // a retitle: called once with the outcome (empty for a naming job)
        };

        /// <summary>
        /// The titler's process-wide state. Reached only through TitlerStateRef(), which LEAKS it on purpose: the worker thread is
        /// detached and may still run when the process exits (an app quit ends the process without the engine's teardown — memory
        /// "app-quit-skips-engine-teardown"), and a static destroyed under it would be touched after its destructor.
        /// </summary>
        struct TitlerState
        {
            std::mutex mtx; // guards everything below
            std::weak_ptr<SessionRegistry> registry; // set by StartAiSessionTitles; weak, so a job never keeps the engine alive
            std::deque<TitleJob> jobs; // waiting, oldest first
            bool workerRunning{ false }; // a worker thread drains `jobs`; it clears this under the lock when it finds none
            // The sessions with a retitle queued or running: one at a time per session (a second one is refused while the first
            // works — two answers racing would rename the tab twice). It is also what the windows show (AiRetitleInProgress: the
            // pulsing title, the grayed menu item). Removed before the listeners and the job's callback run, so a retitle asked
            // right after the answer is taken, and a listener reads the end.
            std::unordered_set<std::wstring> retitling;
            // Who hears that a retitle was queued or ended: one entry per window (AddAiRetitleListener), with its token.
            std::vector<std::pair<uint64_t, AiRetitleListener>> listeners;
            uint64_t nextListener{ 1 }; // never reused, so a stale token removes nothing; 0 is "no listener"
        };

        /// <summary>The leaked process-wide state (see TitlerState for why it is never destroyed).</summary>
        /// <returns>The state.</returns>
        TitlerState& TitlerStateRef() noexcept
        {
            static TitlerState* const state = new TitlerState{}; // ⚠ never deleted: a detached worker may outlive main
            return *state;
        }

        /// <summary>One line into hooks.log, tagged by the caller ("[ai-title] …").</summary>
        /// <param name="line">The line, without its line break.</param>
        void TitleLog(const std::wstring& line) noexcept
        {
            try
            {
                AppendStateLog(L"hooks.log", line + L"\n");
            }
            catch (...)
            {
                // ⚠ DELIBERATELY BARE: the logger itself failed; nothing is left to report through (the logging-path rule).
            }
        }

        /// <summary>
        /// A system prompt's file in the profile's ai-title folder, written when missing or different (a byte compare): claude reads
        /// it at every call, and a prompt an update changed — or the user's own instructions, saved in the cog a moment ago — must
        /// reach the very next call. One writer at a time (a static mutex) — the titler's single worker is the only caller today;
        /// the lock keeps a second one safe. Two files live there: system.txt (the first-prompt naming: the user's
        /// aiTitleInstructions, else AiTitleSystemPrompt) and retitle-system.txt (/retitle: aiRetitleInstructions, else
        /// AiRetitleSystemPrompt). ⚠ The files are only the call's copy of the setting: settings.json is the source, and an edit
        /// made in a file here is overwritten by the next call.
        /// </summary>
        /// <param name="profileDir">The active profile.</param>
        /// <param name="leaf">The file's name inside &lt;profile&gt;\ai-title.</param>
        /// <param name="prompt">The prompt's text (written as UTF-8).</param>
        /// <returns>The file's full path, or "" when it could not be written (the job then keeps the title it has).</returns>
        /// <exception cref="std::bad_alloc">If a path or the prompt's bytes cannot be allocated.</exception>
        std::wstring EnsurePromptFile(const std::wstring& profileDir, const wchar_t* leaf, const std::wstring& prompt)
        {
            static std::mutex m;
            std::lock_guard lk{ m };
            const std::filesystem::path dir = std::filesystem::path{ profileDir } / L"ai-title";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec); // an error shows as the write below failing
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

        /// <summary>
        /// The first-prompt naming's system prompt file (&lt;profile&gt;\ai-title\system.txt), holding the prompt this call sends:
        /// AiTitleInstructionsOrDefault of the user's aiTitleInstructions and AiTitleSystemPrompt.
        /// </summary>
        /// <param name="profileDir">The active profile.</param>
        /// <param name="prompt">The system prompt to send (never empty: the built-in prompt stands in for blank instructions).</param>
        /// <returns>The file's full path, or "" when it could not be written.</returns>
        /// <exception cref="std::bad_alloc">If a path or the prompt's bytes cannot be allocated.</exception>
        std::wstring EnsureAiTitleSystemPromptFile(const std::wstring& profileDir, const std::wstring& prompt)
        {
            return EnsurePromptFile(profileDir, L"system.txt", prompt);
        }

        /// <summary>The words a log line adds when a call sent the user's own instructions ("" for the built-in prompt).</summary>
        /// <param name="kind">JudgeAiTitleInstructions of the stored setting against the call's built-in prompt.</param>
        /// <returns>", your own instructions" or "".</returns>
        const wchar_t* InstructionsLogNote(AiTitleInstructionsKind kind) noexcept
        {
            return kind == AiTitleInstructionsKind::Own ? L", your own instructions" : L"";
        }

        // Every naming technique the cog offers (TabTitleNaming). A tab keeps the name its technique gave it when it opened, after
        // the user picks another technique, so each technique's name of a folder is one of its default titles.
        constexpr TabTitleNaming kEveryTitleNaming[] = {
            TabTitleNaming::LastWord, TabTitleNaming::FolderName, TabTitleNaming::TwoFolders, TabTitleNaming::Capitals,
            TabTitleNaming::Branch, TabTitleNaming::BranchFolder, TabTitleNaming::BranchTwoFolders,
        };

        /// <summary>
        /// The DEFAULT titles of folders (the user's rule of 2026-11-26, AiSessionTitle.h): what DeriveSessionTitle names a tab
        /// there under every naming technique — as derived, since the compare (AiTitleIsDefaultName) ignores the case and the
        /// underscores the cog's two output transforms add — with the folder's git branch read ONCE per folder (ReadGitBranchForDir:
        /// a few small reads) for the three Branch techniques, plus "claude" (the name of a tab with no folder). Cached per folder
        /// for one job: an example candidate's test asks for its folders, and a registry holds many sessions of few folders. One
        /// instance per job, on the worker thread only (not thread-safe).
        /// </summary>
        class DefaultTitleLister
        {
        public:
            /// <summary>The default titles of one folder (cached; "" = none).</summary>
            /// <param name="folder">The folder as the record holds it (its case matters to the Capitals technique).</param>
            /// <returns>The folder's derived names under every technique (duplicates possible; the compare folds them).</returns>
            /// <exception cref="std::bad_alloc">If a name or the cache cannot be allocated.</exception>
            const std::vector<std::wstring>& Of(const std::wstring& folder)
            {
                static const std::vector<std::wstring> kNone;
                if (folder.empty())
                {
                    return kNone;
                }
                if (const auto it = _byFolder.find(folder); it != _byFolder.end())
                {
                    return it->second;
                }
                std::vector<std::wstring> names;
                TitleNamingOptions opts; // the case and the underscores as derived: the compare ignores both
                opts.branch = ReadGitBranchForDir(folder); // "" off git: the Branch techniques then fall back to the folder's name
                for (const TabTitleNaming naming : kEveryTitleNaming)
                {
                    opts.naming = naming;
                    names.push_back(DeriveSessionTitle(folder, opts));
                }
                return _byFolder.emplace(folder, std::move(names)).first->second;
            }

            /// <summary>The default titles of a session's two folders, with "claude".</summary>
            /// <param name="workingDir">Its launch folder ("" = none).</param>
            /// <param name="inferredDir">Its inferred folder ("" = none).</param>
            /// <returns>The list (never empty: "claude" is always in it).</returns>
            /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
            std::vector<std::wstring> OfSession(const std::wstring& workingDir, const std::wstring& inferredDir)
            {
                std::vector<std::wstring> out{ L"claude" }; // DeriveSessionTitle's own name for a tab with no folder
                const auto& a = Of(workingDir);
                out.insert(out.end(), a.begin(), a.end());
                const auto& b = Of(inferredDir);
                out.insert(out.end(), b.begin(), b.end());
                return out;
            }

            /// <summary>
            /// The example selections' default test over the registry's title read (AiTitleDefaultTest): a candidate's title is a
            /// default when it is one of ITS OWN folders' default titles. The candidate is found by id in `samples` (its raw folders:
            /// AiTitleSample holds only their keys, which are lower-cased and would derive other Capitals names).
            /// </summary>
            /// <param name="samples">The registry's title read the candidates came from; must outlive the returned test.</param>
            /// <returns>The test (it holds this lister and the samples by reference).</returns>
            /// <exception cref="std::bad_alloc">If the id index cannot be allocated.</exception>
            AiTitleDefaultTest TestFor(const std::vector<SessionTitleSample>& samples)
            {
                auto byId = std::make_shared<std::unordered_map<std::wstring, const SessionTitleSample*>>();
                byId->reserve(samples.size());
                for (const auto& s : samples)
                {
                    byId->emplace(s.id, &s);
                }
                return [this, byId](const AiTitleSample& candidate) {
                    const auto it = byId->find(candidate.id);
                    if (it == byId->end())
                    {
                        return false; // not from this read (cannot happen): judged by its title alone, never a default
                    }
                    return AiTitleIsDefaultName(candidate.title, OfSession(it->second->workingDir, it->second->inferredWorkingDir));
                };
            }

        private:
            std::unordered_map<std::wstring, std::vector<std::wstring>> _byFolder;
        };

        /// <summary>
        /// The registry's title read as the example selections take it: each record's folders turned into keys (NormDirKey — the
        /// selections stay pure and never touch the file system), its openness, its newness and its last activity.
        /// </summary>
        /// <param name="registrySamples">SessionRegistry::TitleSamples.</param>
        /// <returns>One sample per record, in the same order.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<AiTitleSample> ToAiTitleSamples(const std::vector<SessionTitleSample>& registrySamples)
        {
            std::vector<AiTitleSample> samples;
            samples.reserve(registrySamples.size());
            for (const auto& s : registrySamples)
            {
                AiTitleSample a;
                a.id = s.id;
                a.title = s.title;
                a.dirKey = s.workingDir.empty() ? std::wstring{} : NormDirKey(s.workingDir);
                a.inferredKey = s.inferredWorkingDir.empty() ? std::wstring{} : NormDirKey(s.inferredWorkingDir);
                a.live = s.live;
                a.newestMs = s.newestUnixMs;
                a.activeMs = s.lastActivityUnixMs;
                samples.push_back(std::move(a));
            }
            return samples;
        }

        /// <summary>
        /// Names ONE session (the worker's body for a job): the examples from the registry, the hidden naming call, the answer
        /// cleaned and kept apart from the open tabs' titles, and the guarded rename — written only while the session still
        /// carries the title it was launched with, so a rename the user made while the model thought always wins. Every failure
        /// keeps the folder's name and says why in hooks.log ("[ai-title] … kept …").
        /// </summary>
        /// <param name="job">The job.</param>
        void NameOneSession(const TitleJob& job) noexcept
        {
            const std::wstring tag = L"[ai-title] " + ShortId(job.sessionId) + L" ";
            try
            {
                std::shared_ptr<SessionRegistry> registry;
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    registry = TitlerStateRef().registry.lock();
                }
                if (!registry)
                {
                    return; // the engine is gone (process teardown): nothing to rename
                }
                // The settings are read fresh: a model or instructions saved in the cog a moment ago apply to the very next title.
                const AppSettings settings = LoadAppSettings();
                const std::wstring model = AiTitleModelOrDefault(settings.aiTitleModel);
                // The system prompt: the user's own instructions (AI_TITLES.md §7a), else the built-in prompt. Judged once for the
                // log line, so hooks.log tells which wording named a tab.
                const std::wstring instructions = AiTitleInstructionsOrDefault(settings.aiTitleInstructions, AiTitleSystemPrompt());
                const AiTitleInstructionsKind instructionsKind = JudgeAiTitleInstructions(settings.aiTitleInstructions, AiTitleSystemPrompt());
                // Copied once: the UI thread writes it only on a Settings save that changes the claude path (the Telegram /status
                // and Search workers read it the same way).
                const std::wstring claudeExe = SharedEngine().claudeExePath;
                if (claudeExe.empty())
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: Claude Code was not found on this PC");
                    return;
                }
                // The examples, a reference for the user's preferred title style: every record's name and folders (a lean copy),
                // then the rule both namings share (the user's pick of 2026-12-02) — ten of the folder (its open tabs first, closed
                // ones after) and ten open tabs of other folders, most recently active first — never a DEFAULT title (the user's
                // rule of 2026-11-26, "in retitle AND automated titling"): a tab nobody renamed teaches no style.
                const std::vector<SessionTitleSample> registrySamples = registry->TitleSamples();
                const std::vector<AiTitleSample> samples = ToAiTitleSamples(registrySamples);
                DefaultTitleLister defaults;
                const AiTitleExampleLists examples = SelectAiTitleExampleLists(samples, job.sessionId, job.folder.empty() ? std::wstring{} : NormDirKey(job.folder),
                                                                               defaults.TestFor(registrySamples), job.from);
                // The session's own default titles: its folder's names under every technique, "claude", and the mark itself (the
                // title the launch derived — a default by definition, whatever the folder lookup gives). The prompt lists them as
                // never-answers, and an answer that is one of them is refused below.
                std::vector<std::wstring> ownDefaults = defaults.OfSession(job.folder, std::wstring{});
                ownDefaults.push_back(job.from);
                const std::wstring profileDir = AgentmasterStateDir();
                const std::wstring systemFile = EnsureAiTitleSystemPromptFile(profileDir, instructions);
                if (systemFile.empty())
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: the system prompt's file could not be written");
                    return;
                }
                const std::wstring args = BuildAiTitleArgs(model, kAiTitleEffort, systemFile, BuildAiTitleUserPrompt(job.folder, examples, job.prompt, ownDefaults));
                // The working folder is the profile's ai-title folder: no CLAUDE.md there (and --setting-sources "" loads none
                // anyway), so nothing of the session's repository reaches the model but its folder's path and titles.
                const ClaudeCaptureResult run = RunClaudeCapture(claudeExe, args, (std::filesystem::path{ profileDir } / L"ai-title").wstring(), kAiTitleTimeoutMs);
                if (!run.started)
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: claude could not start: " + run.error);
                    return;
                }
                if (run.timedOut)
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: the naming call did not answer within " + std::to_wstring(kAiTitleTimeoutMs / 1000) + L" s");
                    return;
                }
                const AiTitleOutput out = ParseAiTitleOutput(run.out);
                if (!out.ok)
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: " + out.error + (run.exitCode ? L" (exit code " + std::to_wstring(run.exitCode) + L")" : std::wstring{}));
                    return;
                }
                const std::optional<std::wstring> cleaned = SanitizeAiTitle(out.text, kAiTitleMaxChars);
                if (!cleaned)
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: the answer held no title (" + out.text.substr(0, 120) + L")");
                    return;
                }
                // A default title is no title (the user's rule of 2026-11-26): the folder's own name under any technique, "claude",
                // or one of those with a fork / handover suffix or a number. Judged BEFORE the dedupe, whose " 2" would only hide it.
                if (AiTitleIsDefaultName(*cleaned, ownDefaults))
                {
                    TitleLog(tag + L"kept \x201C" + job.from + L"\x201D: the model answered a default title (\x201C" + *cleaned + L"\x201D)");
                    return;
                }
                // Kept apart from every OPEN tab the prompt listed (both lists): two tabs side by side under one name are what a
                // title is for avoiding.
                const std::wstring title = DedupeAiTitle(*cleaned, examples.All());
                // The guarded rename. A lean pre-check first: Update notifies every observer (each window, the bot, the autosave)
                // even when its mutation changes nothing, and a session the user renamed meanwhile needs no notification at all.
                // The same compare runs again INSIDE the update, which is what decides: a rename that lands between the two
                // still wins.
                if (const auto now = registry->GetWithoutQueue(job.sessionId); !now || now->title != job.from)
                {
                    TitleLog(tag + L"kept the title \x201C" + (now ? now->title : std::wstring{ L"(the session is gone)" }) + L"\x201D: renamed while the model named it");
                    return;
                }
                bool applied = false;
                registry->Update(job.sessionId, [&](SessionInfo& s) {
                    if (s.title == job.from)
                    {
                        s.title = title;
                        applied = true;
                    }
                });
                if (!applied)
                {
                    TitleLog(tag + L"kept the title: renamed while the model named it");
                    return;
                }
                TitleLog(tag + L"\x201C" + job.from + L"\x201D -> \x201C" + title + L"\x201D (" + model + L", " + std::to_wstring(run.tookMs) + L" ms, " +
                         std::to_wstring(examples.folder.size()) + L" folder and " + std::to_wstring(examples.recent.size()) + L" recent example titles" +
                         InstructionsLogNote(instructionsKind) + L")");
            }
            catch (...)
            {
                // Rule #18. Recovery: the session keeps the folder's name (its mark was taken: it is not asked again).
                LogSwallowedException(L"SessionTitler NameOneSession");
            }
        }

        /// <summary>
        /// The last line a child wrote on its standard error, cut to 200 characters: what a claude that ended without an answer
        /// says about why (an unknown flag, no login).
        /// </summary>
        /// <param name="errTail">The stream's tail (ClaudeStreamResult::errTail), taken by value: it is trimmed in place.</param>
        /// <returns>The line ("" when there is none).</returns>
        /// <exception cref="std::bad_alloc">If the line cannot be allocated.</exception>
        std::wstring LastErrorLine(std::wstring errTail)
        {
            std::wstring& said = errTail;
            while (!said.empty() && (said.back() == L'\n' || said.back() == L'\r' || said.back() == L' '))
            {
                said.pop_back();
            }
            const size_t lastLine = said.find_last_of(L'\n');
            said = lastLine == std::wstring::npos ? said : said.substr(lastLine + 1);
            return said.size() > 200 ? said.substr(0, 200) + L"\x2026" : said;
        }

        /// <summary>
        /// Tells every listener that a session's retitle was queued or has ended (AiRetitleListener). The list is copied under the
        /// lock and called outside it: a listener reads AiRetitleInProgress, which takes that lock. One listener's failure (its
        /// window tearing down) never keeps the others from hearing.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        void NotifyRetitleListeners(const std::wstring& sessionId) noexcept
        {
            try
            {
                std::vector<std::pair<uint64_t, AiRetitleListener>> listeners;
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    listeners = TitlerStateRef().listeners;
                }
                for (const auto& [token, listener] : listeners)
                {
                    try
                    {
                        listener(sessionId);
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"SessionTitler retitle listener"); // Rule #18. Recovery: that window's title keeps its look
                    }
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: nobody hears it (the list could not be copied); the next retitle's calls bring every window
                // up to date, since a listener re-reads the whole set.
                LogSwallowedException(L"SessionTitler NotifyRetitleListeners");
            }
        }

        /// <summary>
        /// Renames ONE session on request (/retitle, AI_TITLES.md §12, and the menus' Rename Automatically, §13; the worker's body
        /// for a retitle job): the session read fresh — its record, else what the caller's row shows for a session Agentmaster never
        /// opened —, whose title now is what the prompt names and what the rename guards; its Minimal transcript (the fork source's
        /// for a fork with no message of its own, ResolveClaudeDisplayTranscript) cut to the budget, the two example lists, its
        /// folders' default titles, one hidden claude fed the prompt on standard input, the answer cleaned and judged (never the
        /// title it has, never a default title), kept apart from the listed open tabs' titles, and the guarded rename
        /// (WriteAiRetitle). A session with no conversation yet is marked for the first-prompt naming when the job asks for that.
        /// Every way it ends fills `o` (renamed, or why not — a sentence the topic shows) and logs one "[ai-title] … retitle …"
        /// line.
        /// </summary>
        /// <param name="job">The job (a retitle: what was asked).</param>
        /// <param name="o">Receives how it ended.</param>
        void RetitleOneSession(const TitleJob& job, AiRetitleOutcome& o) noexcept
        {
            const std::wstring tag = L"[ai-title] " + ShortId(job.sessionId) + L" retitle ";
            const auto kept = [&](std::wstring why) {
                o.renamed = false;
                o.why = std::move(why);
                TitleLog(tag + L"kept \x201C" + o.from + L"\x201D: " + o.why + (o.to.empty() ? std::wstring{} : L" (\x201C" + o.to + L"\x201D)"));
            };
            try
            {
                std::shared_ptr<SessionRegistry> registry;
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    registry = TitlerStateRef().registry.lock();
                }
                if (!registry)
                {
                    kept(L"Agentmaster is shutting down");
                    return;
                }
                const auto s = registry->GetWithoutQueue(job.sessionId);
                if (!s && !job.onDisk)
                {
                    kept(L"the session is gone");
                    return;
                }
                // The session as it is NOW: its record, else — a transcript on disk Agentmaster never opened — its stored title
                // (the user may have edited it on the Sessions page since the click) or the title its row showed, and its folders.
                std::optional<std::wstring> storedBefore; // set for a session with no record: what the guarded rename compares
                if (!s)
                {
                    storedBefore = GetStoredSessionTitle(job.sessionId);
                }
                const std::wstring shown = s ? s->title : (!storedBefore->empty() ? *storedBefore : job.onDisk->title);
                const std::wstring workingDir = s ? s->workingDir : job.onDisk->workingDir;
                const std::wstring inferredDir = s ? s->inferredWorkingDir : job.onDisk->inferredWorkingDir;
                o.from = shown;
                if (s && s->kind != AgentKind::Claude)
                {
                    kept(L"it runs Codex, and a title is written from a Claude Code conversation");
                    return;
                }
                // The conversation: the session's own transcript, else — a fork with no message of its own yet — its source's
                // (the conversation is the same; every view of a session's conversation reads it so).
                const ClaudeDisplayTranscript display = ResolveClaudeDisplayTranscript(job.sessionId, s ? s->forkParentId : std::wstring{});
                AiRetitleTranscript transcript; // no turn: the session has no conversation yet
                if (!display.path.empty())
                {
                    // The user's pick "am cli transcript on minimal level": the turns view at Minimal (the user's messages and each
                    // turn's final reply, the fork chain's sessions included). Its times in UTC: they only order the turns for the
                    // model, and UTC needs no time zone beside it.
                    const std::optional<std::wstring> minimal = RenderTranscriptTurnsFile(display.path, TurnsOptionsForLevel(TurnsLevel::Minimal), true);
                    if (!minimal || minimal->empty())
                    {
                        kept(L"its transcript could not be read");
                        return;
                    }
                    transcript = CutAiRetitleTranscript(*minimal, kAiRetitleTranscriptChars, kAiRetitleTurnChars);
                }
                o.turns = transcript.turns;
                o.turnsLeftOut = transcript.turnsLeftOut;
                if (transcript.turns == 0)
                {
                    // No transcript, or one with no turn in it (a session that only ran /clear or /model): a model asked to name
                    // that could only guess. Asked for by a menu, the session gets the first-prompt naming's mark instead, so its
                    // first real prompt names it — the title it has now is the mark, whoever chose it: the naming never answers
                    // it, and a rename made before that prompt drops the mark (DecideAiTitleOnPrompt).
                    if (job.nameAtFirstPrompt && s && !shown.empty())
                    {
                        registry->Update(job.sessionId, [&](SessionInfo& x) {
                            if (x.title == shown)
                            {
                                x.aiTitlePendingFrom = x.title;
                                o.atFirstPrompt = true;
                            }
                        });
                    }
                    kept(o.atFirstPrompt ? L"the session has no conversation yet: its first prompt names it" : L"the session has no conversation yet");
                    return;
                }
                // Copied once, as NameOneSession does: the UI thread writes it only on a Settings save that changes the claude path.
                // Read AFTER everything that can end the job without a model: the test harness runs those ways out, and it must
                // never reach SharedEngine().
                const std::wstring claudeExe = SharedEngine().claudeExePath;
                if (claudeExe.empty())
                {
                    kept(L"Claude Code was not found on this PC");
                    return;
                }

                // The titles, a reference for the user's preferred title style: the folder's tabs and the latest active open tabs
                // of other folders (the rule both namings share, SelectAiTitleExampleLists), never a default title of their own
                // folders; and the session's own default titles, listed as never-answers and refused below.
                const std::vector<SessionTitleSample> registrySamples = registry->TitleSamples();
                const std::vector<AiTitleSample> samples = ToAiTitleSamples(registrySamples);
                DefaultTitleLister defaults;
                const AiTitleExampleLists examples =
                    SelectAiTitleExampleLists(samples, job.sessionId, workingDir.empty() ? std::wstring{} : NormDirKey(workingDir), defaults.TestFor(registrySamples));
                const std::vector<std::wstring> ownDefaults = defaults.OfSession(workingDir, inferredDir);

                // The settings are read fresh: a model or instructions saved in the cog a moment ago apply to this very call. The
                // system prompt is the user's own retitle instructions (AI_TITLES.md §7a), else the built-in prompt.
                const AppSettings settings = LoadAppSettings();
                o.model = AiTitleModelOrDefault(settings.aiTitleModel);
                const AiTitleInstructionsKind instructionsKind = JudgeAiTitleInstructions(settings.aiRetitleInstructions, AiRetitleSystemPrompt());
                const std::wstring profileDir = AgentmasterStateDir();
                const std::wstring systemFile =
                    EnsurePromptFile(profileDir, L"retitle-system.txt", AiTitleInstructionsOrDefault(settings.aiRetitleInstructions, AiRetitleSystemPrompt()));
                if (systemFile.empty())
                {
                    kept(L"its system prompt's file could not be written");
                    return;
                }
                const std::wstring userPrompt = BuildAiRetitleUserPrompt(workingDir, shown, ownDefaults, examples, transcript.text, job.wish);

                // The call: the prompt on STANDARD INPUT as one stream-json line (it is far past a command line's 32,767
                // characters), the answer the stream's result line. The working folder is the profile's ai-title folder (no
                // CLAUDE.md there, and --setting-sources "" loads none anyway).
                ClaudeStreamRun run;
                run.exe = claudeExe;
                run.args = BuildAiRetitleArgs(o.model, kAiTitleEffort, systemFile);
                run.workDir = (std::filesystem::path{ profileDir } / L"ai-title").wstring();
                run.harnessName = L"ai-retitle"; // AM_HARNESS: the Fleet Observer and the CLI skip the child
                run.stdinUtf8 = Profiles::detail::WideToUtf8(BuildAiRetitleInputLine(userPrompt));
                run.timeoutMs = kAiRetitleTimeoutMs;
                std::optional<AiTitleOutput> got;
                run.onLine = [&got](std::string_view line) noexcept -> bool {
                    try
                    {
                        if (auto read = ReadAiRetitleStreamLine(Profiles::detail::Utf8ToWide(line)))
                        {
                            got = std::move(read);
                            return true; // the result line ends the conversation: the input closes and the child ends by itself
                        }
                        return false;
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: this line is passed by; a lost result line reads as "no answer" below.
                        LogSwallowedException(L"SessionTitler RetitleOneSession (a line)");
                        return false;
                    }
                };
                const ClaudeStreamResult result = RunClaudeStreamJson(run);
                o.tookMs = result.tookMs;
                if (!got)
                {
                    if (!result.started)
                    {
                        kept(L"claude could not start: " + result.error);
                    }
                    else if (result.timedOut)
                    {
                        kept(L"the model did not answer within " + std::to_wstring(kAiRetitleTimeoutMs / 60000) + L" min");
                    }
                    else
                    {
                        const std::wstring said = LastErrorLine(result.errTail);
                        kept(L"claude ended without an answer (exit code " + std::to_wstring(result.exitCode) + L")" + (said.empty() ? std::wstring{} : L": " + said));
                    }
                    return;
                }
                if (!got->ok)
                {
                    kept(got->error);
                    return;
                }
                const std::optional<std::wstring> cleaned = SanitizeAiTitle(got->text, kAiTitleMaxChars);
                switch (JudgeAiRetitleAnswer(cleaned, shown, ownDefaults))
                {
                case AiRetitleAnswer::NoTitle:
                    // Spelled in full: an unqualified `detail` could also name another header's Agentmaster::…::detail here.
                    o.to = AiTitle::detail::AiTitleOneLine(got->text, 120);
                    kept(L"the model's answer held no title");
                    return;
                case AiRetitleAnswer::SameAsNow:
                    o.to = *cleaned;
                    kept(L"the model answered the title it already has");
                    return;
                case AiRetitleAnswer::DefaultTitle:
                    o.to = *cleaned;
                    kept(L"the model answered a default title");
                    return;
                case AiRetitleAnswer::Rename:
                default:
                    break;
                }
                // Kept apart from every OPEN tab the prompt listed (both lists): two tabs side by side under one name are what a
                // title is for avoiding.
                const std::wstring title = DedupeAiTitle(*cleaned, examples.All());
                o.to = title;
                switch (WriteAiRetitle(*registry, job.sessionId, shown, storedBefore, title))
                {
                case AiRetitleWrite::RenamedMeanwhile:
                    kept(L"it was renamed while the model named it");
                    return;
                case AiRetitleWrite::Gone:
                    kept(L"the session is gone");
                    return;
                case AiRetitleWrite::NotSaved:
                    kept(L"its new title could not be saved");
                    return;
                case AiRetitleWrite::Written:
                default:
                    break;
                }
                o.renamed = true;
                o.why.clear();
                TitleLog(tag + L"\x201C" + o.from + L"\x201D -> \x201C" + title + L"\x201D (" + o.model + L", " + std::to_wstring(o.tookMs) + L" ms, " +
                         std::to_wstring(transcript.turns) + L" turns" +
                         (transcript.turnsLeftOut ? L" (" + std::to_wstring(transcript.turnsLeftOut) + L" left out)" : std::wstring{}) + L", " +
                         std::to_wstring(transcript.text.size()) + L" characters of transcript, " + std::to_wstring(examples.folder.size()) + L" folder and " +
                         std::to_wstring(examples.recent.size()) + L" recent example titles" + (job.wish.empty() ? std::wstring{} : L", a wish") +
                         InstructionsLogNote(instructionsKind) + L")");
            }
            catch (...)
            {
                // Rule #18. Recovery: the session keeps the title it has, and the caller hears that it failed.
                LogSwallowedException(L"SessionTitler RetitleOneSession");
                o.renamed = false;
                o.why = L"it failed (hooks.log says why)";
            }
        }

        /// <summary>
        /// Calls a retitle's callback once with its outcome. Never throws: a callback's exception is logged (Rule #18) and the
        /// worker goes on with the next job.
        /// </summary>
        /// <param name="done">The callback (empty = nothing to call).</param>
        /// <param name="outcome">How the job ended.</param>
        void CallRetitleDone(const AiRetitleDone& done, const AiRetitleOutcome& outcome) noexcept
        {
            if (!done)
            {
                return;
            }
            try
            {
                done(outcome);
            }
            catch (...)
            {
                // Rule #18. Recovery: the outcome is lost for the caller (a topic hears nothing more); the rename stands.
                LogSwallowedException(L"SessionTitler retitle callback");
            }
        }

        /// <summary>
        /// The worker thread's body: drains the queue one job at a time (one naming call at a time keeps a burst of new sessions
        /// from starting a burst of claude processes), and ends when it finds the queue empty — clearing `workerRunning` under the
        /// same lock the producer checks, so a job queued at that instant either is seen here or starts a new worker. A retitle job
        /// gives its session's "retitling" mark back BEFORE the listeners and its callback run, so the windows read the end and the
        /// user's next request is taken.
        /// </summary>
        void TitleWorkerLoop() noexcept
        {
            for (;;)
            {
                TitleJob job;
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    auto& st = TitlerStateRef();
                    if (st.jobs.empty())
                    {
                        st.workerRunning = false;
                        return;
                    }
                    job = std::move(st.jobs.front());
                    st.jobs.pop_front();
                }
                if (!job.retitle)
                {
                    NameOneSession(job); // never throws
                    continue;
                }
                AiRetitleOutcome outcome;
                RetitleOneSession(job, outcome); // never throws
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    TitlerStateRef().retitling.erase(job.sessionId);
                }
                NotifyRetitleListeners(job.sessionId); // never throws; the title is written already, so a window shows it as the pulse ends
                CallRetitleDone(job.done, outcome); // never throws
            }
        }

        /// <summary>
        /// Queues one naming job and makes sure a worker drains it: the first job of a quiet spell starts a worker thread (detached:
        /// it ends by itself when the queue is empty), a job queued while one runs is picked up by it. A full queue refuses the
        /// job (kAiTitleQueueMax, logged): the session keeps its folder's name.
        /// </summary>
        /// <param name="job">The job.</param>
        void EnqueueTitleJob(TitleJob job) noexcept
        {
            const std::wstring id = job.sessionId;
            bool startWorker = false;
            try
            {
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    auto& st = TitlerStateRef();
                    if (st.jobs.size() >= kAiTitleQueueMax)
                    {
                        // Logged under the lock on purpose: AppendStateLog takes only its own leaf mutex, never this one.
                        TitleLog(L"[ai-title] " + ShortId(id) + L" kept its folder's name: " + std::to_wstring(st.jobs.size()) + L" titles are waiting already");
                        return;
                    }
                    st.jobs.push_back(std::move(job));
                    if (!st.workerRunning)
                    {
                        st.workerRunning = true;
                        startWorker = true;
                    }
                }
                if (startWorker)
                {
                    std::thread([]() noexcept { TitleWorkerLoop(); }).detach();
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: the thread could not start (or the queue could not grow). The flag goes back down, so the next
                // job tries to start a worker again; a job already queued waits for that one.
                LogSwallowedException(L"SessionTitler EnqueueTitleJob");
                if (startWorker)
                {
                    std::lock_guard lk{ TitlerStateRef().mtx };
                    TitlerStateRef().workerRunning = false;
                }
            }
        }
    }

    void StartAiSessionTitles(const std::shared_ptr<SessionRegistry>& registry) noexcept
    {
        try
        {
            std::lock_guard lk{ TitlerStateRef().mtx };
            TitlerStateRef().registry = registry;
        }
        catch (...)
        {
            // Rule #18. Recovery: the titler stays without a registry and names nothing (every session keeps its folder's name).
            LogSwallowedException(L"StartAiSessionTitles");
        }
    }

    void NoteHookForAiSessionTitle(const HookMessage& m) noexcept
    {
        // Every hook of every session passes here: everything but a prompt leaves at the first compare.
        if (m.event != HookEvent::UserPromptSubmit || m.promptText.empty() || m.sessionId.empty())
        {
            return;
        }
        try
        {
            std::shared_ptr<SessionRegistry> registry;
            {
                std::lock_guard lk{ TitlerStateRef().mtx };
                registry = TitlerStateRef().registry.lock();
            }
            if (!registry)
            {
                return;
            }
            // A lean read decides whether the prompt can matter at all (no queue copied): an unmarked session — almost every
            // prompt — leaves here without a registry update, so it notifies nobody.
            const auto before = registry->GetWithoutQueue(m.sessionId);
            if (!before)
            {
                return;
            }
            const AiTitlePromptVerdict first = DecideAiTitleOnPrompt(before->aiTitlePendingFrom, before->title, m.promptText);
            if (first == AiTitlePromptVerdict::NotPending || first == AiTitlePromptVerdict::Wait)
            {
                if (first == AiTitlePromptVerdict::Wait)
                {
                    TitleLog(L"[ai-title] " + ShortId(m.sessionId) + L" waits: its prompt is a command, not a task");
                }
                return;
            }
            // The mark is taken in ONE update that judges the record as it is now (a second prompt racing this one, or a rename,
            // may have moved it since the read above): only the update that finds the mark takes it, so a session is named at
            // most once, and a mark is cleared whether the session is named or was renamed.
            AiTitlePromptVerdict verdict = AiTitlePromptVerdict::NotPending;
            TitleJob job;
            registry->Update(m.sessionId, [&](SessionInfo& s) {
                verdict = DecideAiTitleOnPrompt(s.aiTitlePendingFrom, s.title, m.promptText);
                if (verdict == AiTitlePromptVerdict::Name || verdict == AiTitlePromptVerdict::Renamed)
                {
                    job.sessionId = s.id;
                    job.from = s.aiTitlePendingFrom;
                    job.folder = s.workingDir;
                    s.aiTitlePendingFrom.clear();
                }
            });
            if (verdict == AiTitlePromptVerdict::Renamed)
            {
                TitleLog(L"[ai-title] " + ShortId(m.sessionId) + L" not named: it was renamed before its first prompt (its mark \x201C" + job.from + L"\x201D is dropped)");
                return;
            }
            if (verdict != AiTitlePromptVerdict::Name)
            {
                return; // the race: another prompt took the mark first (or it waits again)
            }
            job.prompt = m.promptText;
            TitleLog(L"[ai-title] " + ShortId(m.sessionId) + L" naming \x201C" + job.from + L"\x201D from its first prompt (" + std::to_wstring(m.promptText.size()) + L" characters)");
            EnqueueTitleJob(std::move(job));
        }
        catch (...)
        {
            // Rule #18. Recovery: this prompt names nothing; a mark not yet taken stays for the next prompt.
            LogSwallowedException(L"NoteHookForAiSessionTitle");
        }
    }

    AiRetitleWrite WriteAiRetitle(SessionRegistry& registry, const std::wstring& sessionId, const std::wstring& shown, const std::optional<std::wstring>& storedBefore, const std::wstring& title)
    {
        // A lean pre-check first, as NameOneSession's: Update notifies every observer (each window, the bot, the fleet writer) even
        // when its mutation changes nothing, and a session renamed meanwhile needs no notification. The compare inside the update
        // is what decides.
        if (const auto now = registry.GetWithoutQueue(sessionId))
        {
            if (now->title != shown)
            {
                return AiRetitleWrite::RenamedMeanwhile;
            }
            bool applied = false;
            registry.Update(sessionId, [&](SessionInfo& x) {
                if (x.title == shown)
                {
                    x.title = title;
                    applied = true;
                }
            });
            return applied ? AiRetitleWrite::Written : AiRetitleWrite::RenamedMeanwhile;
        }
        if (!storedBefore)
        {
            return AiRetitleWrite::Gone; // its record left the registry while the model thought, and nothing on disk was asked for
        }
        // A transcript on disk with no record: its title is the stored one (the Sessions page's Edit Title writes the same key).
        // Another writer between this read and the write below is a user's edit within microseconds; the later one stands.
        if (GetStoredSessionTitle(sessionId) != *storedBefore)
        {
            return AiRetitleWrite::RenamedMeanwhile;
        }
        return SetStoredSessionTitle(sessionId, title) ? AiRetitleWrite::Written : AiRetitleWrite::NotSaved;
    }

    bool AiRetitleInProgress(const std::wstring& sessionId) noexcept
    {
        try
        {
            std::lock_guard lk{ TitlerStateRef().mtx };
            return TitlerStateRef().retitling.count(sessionId) != 0;
        }
        catch (...)
        {
            // Rule #18. Only the lock can throw (std::system_error). Recovery: "not in progress" - a title stands still, a menu
            // item stays enabled, and a second request is refused by RequestAiRetitle itself.
            LogSwallowedException(L"AiRetitleInProgress");
            return false;
        }
    }

    std::vector<std::wstring> AiRetitlesInProgress() noexcept
    {
        try
        {
            std::vector<std::wstring> ids;
            {
                std::lock_guard lk{ TitlerStateRef().mtx };
                ids.assign(TitlerStateRef().retitling.begin(), TitlerStateRef().retitling.end());
            }
            std::sort(ids.begin(), ids.end());
            return ids;
        }
        catch (...)
        {
            LogSwallowedException(L"AiRetitlesInProgress"); // Rule #18. Recovery: "none" - every title stands still
            return {};
        }
    }

    uint64_t AddAiRetitleListener(AiRetitleListener listener)
    {
        if (!listener)
        {
            return 0; // nothing to call - and 0 is the "no token" value RemoveAiRetitleListener ignores
        }
        std::lock_guard lk{ TitlerStateRef().mtx };
        auto& st = TitlerStateRef();
        const uint64_t token = st.nextListener++;
        st.listeners.emplace_back(token, std::move(listener));
        return token;
    }

    void RemoveAiRetitleListener(uint64_t token) noexcept
    {
        if (token == 0)
        {
            return;
        }
        try
        {
            std::lock_guard lk{ TitlerStateRef().mtx };
            auto& listeners = TitlerStateRef().listeners;
            for (auto it = listeners.begin(); it != listeners.end(); ++it)
            {
                if (it->first == token)
                {
                    listeners.erase(it);
                    return;
                }
            }
        }
        catch (...)
        {
            // Rule #18. Only the lock can throw (std::system_error). Recovery: the entry stays, and a later call reaches a dead weak
            // reference, which every window's listener treats as "nothing to do".
            LogSwallowedException(L"RemoveAiRetitleListener");
        }
    }

    AiRetitleStart RequestAiRetitle(const std::wstring& sessionId, const std::wstring& wish, AiRetitleDone done) noexcept
    {
        try
        {
            AiRetitleRequest request;
            request.sessionId = sessionId;
            request.wish = wish;
            return RequestAiRetitle(std::move(request), std::move(done));
        }
        catch (...)
        {
            LogSwallowedException(L"RequestAiRetitle (copy)"); // Rule #18. Recovery: nothing was queued, `done` is never called
            return AiRetitleStart::Unavailable;
        }
    }

    AiRetitleStart RequestAiRetitle(AiRetitleRequest request, AiRetitleDone done) noexcept
    {
        // Moved out first: `request` gives its parts to the job, while the id serves the log lines and the undo below.
        const std::wstring sessionId = std::move(request.sessionId);
        const size_t wishChars = request.wish.size();
        bool queued = false; // the job is in the queue (taken back out if the worker cannot start)
        bool startWorker = false;
        size_t ahead = 0; // the naming jobs that wait before this one (for the log line)
        try
        {
            {
                std::lock_guard lk{ TitlerStateRef().mtx };
                auto& st = TitlerStateRef();
                if (st.registry.expired())
                {
                    return AiRetitleStart::Unavailable; // never started, or the engine is gone: nothing could rename it
                }
                if (st.retitling.count(sessionId) != 0)
                {
                    return AiRetitleStart::AlreadyRunning;
                }
                if (st.jobs.size() >= kAiTitleQueueMax)
                {
                    // Logged under the lock on purpose, as EnqueueTitleJob does: AppendStateLog takes only its own leaf mutex.
                    TitleLog(L"[ai-title] " + ShortId(sessionId) + L" retitle refused: " + std::to_wstring(st.jobs.size()) + L" titles are waiting already");
                    return AiRetitleStart::QueueFull;
                }
                TitleJob job;
                job.sessionId = sessionId;
                job.retitle = true;
                job.wish = std::move(request.wish);
                job.nameAtFirstPrompt = request.nameAtFirstPrompt;
                job.onDisk = std::move(request.onDisk);
                job.done = std::move(done);
                ahead = st.jobs.size();
                st.jobs.push_back(std::move(job));
                queued = true;
                st.retitling.insert(sessionId);
                if (!st.workerRunning)
                {
                    st.workerRunning = true;
                    startWorker = true;
                }
            }
            if (startWorker)
            {
                // The only thing past the push that may fail (std::system_error): with no worker started, the job cannot have run
                // yet, so the catch below may take it back out.
                std::thread([]() noexcept { TitleWorkerLoop(); }).detach();
            }
            // From here the job stands — a running worker may have taken it already —, so a log line that cannot be built must
            // not undo it: its failure is logged on its own.
            try
            {
                TitleLog(L"[ai-title] " + ShortId(sessionId) + L" retitle asked" +
                         (wishChars == 0 ? std::wstring{} : L" with a wish (" + std::to_wstring(wishChars) + L" characters)") +
                         (ahead ? L", " + std::to_wstring(ahead) + L" naming job(s) ahead" : std::wstring{}));
            }
            catch (...)
            {
                LogSwallowedException(L"RequestAiRetitle (log)"); // Rule #18. Recovery: the line is lost, the job stands.
            }
            // The windows hear it last, once nothing can take the job back out: their title pulses from here. A job that ended
            // meanwhile announced its end before this call, which is why a listener reads the set and trusts no order.
            NotifyRetitleListeners(sessionId); // never throws
            return AiRetitleStart::Queued;
        }
        catch (...)
        {
            // Rule #18. Recovery: the request is refused as a whole (Unavailable), so the caller's word stays true — `done` is
            // never called: the job is taken back out of the queue (it could otherwise run later and answer a refused command),
            // the session's retitling mark is dropped, and the worker flag goes back down when this call raised it.
            LogSwallowedException(L"RequestAiRetitle");
            try
            {
                std::lock_guard lk{ TitlerStateRef().mtx };
                auto& st = TitlerStateRef();
                if (queued)
                {
                    for (auto it = st.jobs.begin(); it != st.jobs.end(); ++it)
                    {
                        if (it->retitle && it->sessionId == sessionId)
                        {
                            st.jobs.erase(it);
                            break;
                        }
                    }
                    st.retitling.erase(sessionId);
                }
                if (startWorker)
                {
                    st.workerRunning = false;
                }
            }
            catch (...)
            {
                // Rule #18. The lock itself failed (std::system_error): nothing more can be undone; a job left queued runs with the
                // next worker and calls its callback then.
                LogSwallowedException(L"RequestAiRetitle (undo)");
            }
            return AiRetitleStart::Unavailable;
        }
    }
}
