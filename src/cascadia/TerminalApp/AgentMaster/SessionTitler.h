// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — SessionTitler: the OS half of AI SESSION TITLES (doc/agentmaster/AI_TITLES.md; the pure half, with the whole
// flow, is AiSessionTitle.h). One per process, like the registry it reads: the engine starts it once (Engine.cpp), and the
// hooks bridge's sink hands it every hook message right after the registry applied it. A marked session's first real prompt
// becomes ONE job on a worker thread of the titler's own — never the bridge's pipe thread, which must keep reading hooks — that
// runs a hidden `claude -p` (ClaudeStatus.h RunClaudeCapture) and writes the answer as the session's title through the registry,
// so every window, the Manager and the Telegram topic follow (Rule #11).
//
// The same worker also runs /RETITLE (AI_TITLES.md §12, MESSAGING.md §21.63): a running session renamed on request from its
// Telegram topic (RequestAiRetitle). It queues behind the first-prompt namings — still one naming call at a time — reads the
// session's Minimal transcript and the titles of its folder's tabs and of other folders' latest active tabs (the lists both
// namings share), asks the model through standard input (the prompt is far past a command line's length), and renames the
// session only while its title is still the one the model was shown; its caller hears how it ended through a callback.
//
// Both calls read the settings fresh per job: the model, and the INSTRUCTIONS — the system prompt the user may rewrite in the
// cog's two boxes (AppSettings::aiTitleInstructions / aiRetitleInstructions, AI_TITLES.md §7a; "" = the built-in prompt) —
// written to the profile's ai-title folder for the call to read.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace Agentmaster
{
    class SessionRegistry;
    struct HookMessage;

    /// <summary>How one /retitle ended (RequestAiRetitle's callback): renamed, or why the title was kept.</summary>
    struct AiRetitleOutcome
    {
        bool renamed{ false }; // the session carries `to` now (the registry was written; the windows and the topic follow)
        std::wstring from; // the title the session had when the model was asked ("" when the job ended before it read one)
        std::wstring to; // the new title (renamed); else the model's refused answer, when there was one ("" otherwise)
        // Why nothing was renamed, as a plain sentence for the user — no markup, no trailing period ("the session has no
        // conversation yet", "the model answered the title it already has"); "" when renamed.
        std::wstring why;
        std::wstring model; // the model asked ("" when the job ended before the call)
        int64_t tookMs{ 0 }; // the call's time (0 = no call)
        size_t turns{ 0 }; // the turns the Minimal transcript held
        size_t turnsLeftOut{ 0 }; // the turns left out of its middle to keep the prompt within its budget
    };

    /// <summary>
    /// Called ONCE when a /retitle ends, on the titler's worker thread (or on the caller's, when the job could not be queued after
    /// all). Must not throw (a throw is caught and logged, Rule #18) and should return quickly: the next naming job waits for it.
    /// </summary>
    using AiRetitleDone = std::function<void(const AiRetitleOutcome&)>;

    /// <summary>Whether RequestAiRetitle queued the job; anything but Queued means `done` will never be called.</summary>
    enum class AiRetitleStart
    {
        Queued, // the job waits for (or is on) the worker; `done` will be called exactly once
        AlreadyRunning, // a /retitle of this session is queued or running already: one at a time per session
        QueueFull, // kAiTitleQueueMax naming jobs wait already (something is stuck): refused, logged
        Unavailable, // the titler has no registry (not started, or the engine is gone), or the job could not be queued
    };

    /// <summary>
    /// Asks the titler for a new title of a RUNNING session (/retitle, AI_TITLES.md §12): the job queues behind the naming jobs
    /// already waiting (one model call at a time), and the worker reads the session fresh when it gets to it — its title then is
    /// "the title right now" the prompt names, and the guarded rename writes only while the title is still that one. Works
    /// whatever the cog's AI-title switches say (those decide only the automatic naming at a first prompt); the AI title model
    /// setting is the model asked, and the cog's /retitle instructions (aiRetitleInstructions, "" = the built-in prompt) are its
    /// system prompt. Cheap and non-blocking: a lock, a queue push, maybe a thread start.
    /// </summary>
    /// <param name="sessionId">The session to rename.</param>
    /// <param name="wish">The user's wish for the new title (NormalizeAiRetitleWish's text; "" = none).</param>
    /// <param name="done">Called once with the outcome when the job ends — only when the result is Queued.</param>
    /// <returns>Queued, or why not (then `done` is never called).</returns>
    AiRetitleStart RequestAiRetitle(const std::wstring& sessionId, const std::wstring& wish, AiRetitleDone done) noexcept;

    /// <summary>
    /// Starts the AI titles for this process: the titler keeps the registry WEAKLY (a job that outlives the engine's teardown
    /// finds nothing to rename and ends). Called once by the engine's init, before the hooks bridge starts; a second call only
    /// replaces the registry it reads (harmless, and what a test harness that builds a second engine would want).
    /// </summary>
    /// <param name="registry">The process's session registry (the one the bridge's sink applies hooks to).</param>
    void StartAiSessionTitles(const std::shared_ptr<SessionRegistry>& registry) noexcept;

    /// <summary>
    /// One hook message, AFTER the registry applied it (the bridge's sink calls the registry first, so the record a prompt
    /// belongs to is as the hook left it). Only a UserPromptSubmit with a prompt can matter: the session's AI-title mark
    /// (SessionInfo::aiTitlePendingFrom) is judged against it (AiSessionTitle.h DecideAiTitleOnPrompt) — a slash command or a shell
    /// escape waits, a renamed session drops its mark, and the first real prompt takes the mark in ONE registry update (so two
    /// prompts racing can never both name it) and queues the naming job. Cheap for every other message: one event compare, and
    /// for a prompt one lean registry read. Runs on the bridge's pipe thread and never blocks it on the model call.
    /// </summary>
    /// <param name="m">The hook message.</param>
    void NoteHookForAiSessionTitle(const HookMessage& m) noexcept;
}
