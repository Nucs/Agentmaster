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
// The same worker also renames a session ON REQUEST (RequestAiRetitle, AI_TITLES.md §12 and §13): /retitle in its Telegram
// topic (MESSAGING.md §21.63), and "Rename Automatically" in every menu of the PC that has Rename. A retitle queues behind the
// first-prompt namings — still one naming call at a time — reads the session's Minimal transcript and the titles of its
// folder's tabs and of other folders' latest active tabs (the lists both namings share), asks the model through standard input
// (the prompt is far past a command line's length), and renames the session only while its title is still the one the model was
// shown; its caller hears how it ended through a callback, and every window hears that it began and ended (AddAiRetitleListener:
// the title pulses meanwhile).
//
// Both calls read the settings fresh per job: the model, and the INSTRUCTIONS — the system prompt the user may rewrite in the
// cog's two boxes (AppSettings::aiTitleInstructions / aiRetitleInstructions, AI_TITLES.md §7a; "" = the built-in prompt) —
// written to the profile's ai-title folder for the call to read.
//
// The titles SUGGESTED in the launch dialogs (AI_TITLES.md §14; the pure half is TitleSuggest.h) are asked for here too, each on
// a thread of its own: a dialog waits on screen for them, so they never stand behind the naming queue. A request is a TICKET. The
// dialog hears its answer (RequestTitleSuggestions), takes it (TakeTitleSuggestions), drops it when it closes
// (CancelTitleSuggestions), or — when the user launches before the answer is there — hands the ticket to the new session
// (LandTitleSuggestionsOn), whose title it then becomes. A fork whose title nobody chose is named again from its first prompt
// (NoteForkForAiSessionTitle).
//
// ASKING AGAIN GOES ON WITH THE SAME CONVERSATION (AI_TITLES.md §15; the user's request of 2026-12-25). The refresh button of a
// dialog asks the claude that wrote the titles on screen for three more (TitleSuggestRequest::continues, TitleSuggestGoesOn). A
// session's title is asked for in batches: both namings ask for several titles at once, the first good one is the session's, and
// the next requests for that session take the others with no model call; with none left, the claude that wrote them is asked for
// more while it still waits, a couple of minutes at the most (AiSessionTitle.h AiTitleSpares, kAiRetitleIdleMs).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Agentmaster
{
    class SessionRegistry;
    struct HookMessage;
    namespace AiTitle
    {
        struct AiTitleSpares; // AiSessionTitle.h
    }

    /// <summary>How one retitle ended (RequestAiRetitle's callback): renamed, or why the title was kept.</summary>
    struct AiRetitleOutcome
    {
        bool renamed{ false }; // the session carries `to` now (its title was written; the windows and the topic follow)
        std::wstring from; // the title the session had when the model was asked ("" when the job ended before it read one)
        std::wstring to; // the new title (renamed); else the model's refused answer, when there was one ("" otherwise)
        // Why nothing was renamed, as a plain sentence for the user — no markup, no trailing period ("the session has no
        // conversation yet", "the model answered the title it already has"); "" when renamed.
        std::wstring why;
        // Nothing was renamed NOW because the session has no conversation yet, and it carries the first-prompt naming's mark:
        // its first real prompt names it (AiRetitleRequest::nameAtFirstPrompt). `why` says so too.
        bool atFirstPrompt{ false };
        std::wstring model; // the model that wrote the title, or was asked for one ("" when the job ended before that)
        int64_t tookMs{ 0 }; // the model's time (0 = no call: the job ended before one, or the title was left from an earlier answer)
        size_t turns{ 0 }; // the turns the Minimal transcript held
        size_t turnsLeftOut{ 0 }; // the turns left out of its middle to keep the prompt within its budget
    };

    /// <summary>
    /// Called ONCE when a retitle ends, on the titler's worker thread. Must not throw (a throw is caught and logged, Rule #18) and
    /// should return quickly: the next naming job waits for it.
    /// </summary>
    using AiRetitleDone = std::function<void(const AiRetitleOutcome&)>;

    /// <summary>Whether RequestAiRetitle queued the job; anything but Queued means `done` will never be called.</summary>
    enum class AiRetitleStart
    {
        Queued, // the job waits for (or is on) the worker; `done` will be called exactly once
        AlreadyRunning, // a retitle of this session is queued or running already: one at a time per session
        QueueFull, // kAiTitleQueueMax naming jobs wait already (something is stuck): refused, logged
        Unavailable, // the titler has no registry (not started, or the engine is gone), or the job could not be queued
    };

    /// <summary>
    /// A session the registry may hold no record of: a transcript on disk that Agentmaster never opened, as the Sessions page
    /// lists it. A retitle cannot read its title and its folders from a record, so its caller hands over what the row shows.
    /// </summary>
    struct AiRetitleOnDisk
    {
        std::wstring title; // the title the row shows now (what the prompt names as the current one, unless a title is stored)
        std::wstring workingDir; // its launch folder ("" = unknown: no folder examples, and the prompt's folder line is empty)
        std::wstring inferredWorkingDir; // the folder its work concentrates in ("" = unknown, or the launch folder itself)
    };

    /// <summary>One request for a new title (RequestAiRetitle).</summary>
    struct AiRetitleRequest
    {
        std::wstring sessionId; // the session to rename
        std::wstring wish; // the user's wish for the new title (NormalizeAiRetitleWish's text; "" = none)
        // A session with no conversation yet gives the model nothing to name it from. true = mark it for the first-prompt naming
        // instead (SessionInfo::aiTitlePendingFrom = the title it has now), so its first real prompt names it whatever the cog's
        // two AI-title switches say: the menus' Rename Automatically, where the user asked for a name for THIS session. false =
        // only say why the title is kept (/retitle: its topic shows the reason, and the user asks again).
        bool nameAtFirstPrompt{ false };
        // Set by a caller that lists sessions the registry may not know (the Sessions page). A record always wins over it; with
        // neither, the session is gone and the job says so.
        std::optional<AiRetitleOnDisk> onDisk;
    };

    /// <summary>
    /// Asks the titler for a new title of a session (AI_TITLES.md §12, §13): the job queues behind the naming jobs already waiting
    /// (one model call at a time), and the worker reads the session fresh when it gets to it — its title then is "the title right
    /// now" the prompt names, and the guarded rename writes only while the title is still that one (WriteAiRetitle). Asked again
    /// for a session that still has the title it was given and has no new turn, the job takes the next title of the same answer,
    /// which needs no model and is there at once (KeepSpareAiTitles). The session may be running, parked or closed: only its
    /// transcript is read. Works whatever the cog's AI-title switches say (those decide only the automatic naming at a first
    /// prompt); the AI title model setting is the model asked, and the cog's second instructions box (aiRetitleInstructions, "" = the
    /// built-in prompt) its system prompt. Cheap and non-blocking: a lock, a queue push, maybe a thread start, and the listeners'
    /// calls.
    /// </summary>
    /// <param name="request">What to rename, and how (AiRetitleRequest).</param>
    /// <param name="done">Called once with the outcome when the job ends — only when the result is Queued. May be empty.</param>
    /// <returns>Queued, or why not (then `done` is never called). Never throws: a failure is logged (Rule #18) and reads as
    /// Unavailable.</returns>
    AiRetitleStart RequestAiRetitle(AiRetitleRequest request, AiRetitleDone done) noexcept;

    /// <summary>
    /// RequestAiRetitle for a session the registry knows, with a wish and nothing else: /retitle's form (a session with no
    /// conversation yet keeps its title, and the outcome says so).
    /// </summary>
    /// <param name="sessionId">The session to rename.</param>
    /// <param name="wish">The user's wish for the new title (NormalizeAiRetitleWish's text; "" = none).</param>
    /// <param name="done">Called once with the outcome when the job ends — only when the result is Queued.</param>
    /// <returns>Queued, or why not (then `done` is never called). Never throws, as above.</returns>
    AiRetitleStart RequestAiRetitle(const std::wstring& sessionId, const std::wstring& wish, AiRetitleDone done) noexcept;

    /// <summary>
    /// Whether a new title for this session is being written on request right now: its retitle waits in the queue or runs. The
    /// menus gray Rename Automatically by it, and the title pulses while it holds. The first-prompt naming does not count.
    /// </summary>
    /// <param name="sessionId">The session.</param>
    /// <returns>True from the moment RequestAiRetitle queued the job until it ended. False when the read fails (logged).</returns>
    bool AiRetitleInProgress(const std::wstring& sessionId) noexcept;

    /// <summary>
    /// Every session whose new title is being written on request right now (AiRetitleInProgress), for a list that judges many
    /// rows at once.
    /// </summary>
    /// <returns>The ids, SORTED (a caller may binary-search them); empty when none, and when the read fails (logged).</returns>
    std::vector<std::wstring> AiRetitlesInProgress() noexcept;

    /// <summary>
    /// Told that one session's retitle was queued or has ended. It carries only the id, never which of the two happened: a job
    /// that ends within milliseconds can overtake the call that announced it, so a listener reads AiRetitleInProgress (and the
    /// title) itself. Called on the requesting thread or the titler's worker, outside every lock; a throw is caught and logged.
    /// ⚠ Hold the listening window WEAKLY and hop to its UI thread: a call may still run just after RemoveAiRetitleListener.
    /// </summary>
    using AiRetitleListener = std::function<void(const std::wstring& sessionId)>;

    /// <summary>Registers a listener. Every window registers one at its engine init and removes it in ~TerminalPage (Rule #10).</summary>
    /// <param name="listener">The callback; an empty one is ignored.</param>
    /// <returns>A token for RemoveAiRetitleListener (never reused), or 0 when nothing was registered.</returns>
    /// <exception cref="std::bad_alloc">If the entry cannot be allocated.</exception>
    uint64_t AddAiRetitleListener(AiRetitleListener listener);

    /// <summary>
    /// Removes a listener; 0 or an unknown token does nothing. Takes the titler's own lock and touches nothing else, so it is
    /// safe on whatever thread destroys the window.
    /// </summary>
    /// <param name="token">AddAiRetitleListener's value.</param>
    void RemoveAiRetitleListener(uint64_t token) noexcept;

    /// <summary>What WriteAiRetitle did with a new title.</summary>
    enum class AiRetitleWrite
    {
        Written, // the session carries the new title
        RenamedMeanwhile, // its title is no longer the one the model was shown: the user's rename stays
        Gone, // no record, and the caller named no session on disk either
        NotSaved, // a session on disk whose title could not be stored (the session store refused the write)
    };

    /// <summary>
    /// THE GUARDED RENAME of a retitle: writes `title` only while the session's title is still the one the model was shown, so a
    /// rename the user made while the model thought always wins. A session with a record is renamed through the registry (every
    /// window, the store and the Telegram topic follow, Rule #11); one without a record — a transcript on disk — gets a stored
    /// title (SessionStore), which the Sessions page and the AI search read. A session that gained its record while the model
    /// thought (the user resumed it) is judged by that record. Public for the test harness, which cannot run the model call
    /// around it.
    /// </summary>
    /// <param name="registry">The session registry.</param>
    /// <param name="sessionId">The session.</param>
    /// <param name="shown">The title the model was shown.</param>
    /// <param name="storedBefore">The stored title read when the job began, for a session with no record then ("" = none
    /// stored): a different one now means the user renamed it. nullopt = the session had a record.</param>
    /// <param name="title">The new title (not empty).</param>
    /// <returns>What happened.</returns>
    /// <exception cref="std::bad_alloc">If a copy cannot be allocated; nothing was written then.</exception>
    AiRetitleWrite WriteAiRetitle(SessionRegistry& registry, const std::wstring& sessionId, const std::wstring& shown, const std::optional<std::wstring>& storedBefore, const std::wstring& title);

    /// <summary>
    /// Keeps what one title request leaves for the next one of the same session: the good titles of its answer that were not used,
    /// and every title the session had or was given (AiSessionTitle.h AiTitleSpares; what may still use them is AiTitleGoesOn). It
    /// replaces what was kept for that session. In memory only, for the sessions named last: the oldest entry gives way.
    /// The first-prompt naming calls it after its rename, so that a user who does not like the title gets the next one at once.
    /// Public for the test harness too, which cannot run the model call in front of it.
    /// </summary>
    /// <param name="sessionId">The session ("" does nothing).</param>
    /// <param name="spares">What is left. One without a title and without earlier titles is not worth an entry: nothing is kept.</param>
    /// <param name="model">The model that wrote them (AiRetitleOutcome::model names it when one is used).</param>
    void KeepSpareAiTitles(const std::wstring& sessionId, const AiTitle::AiTitleSpares& spares, const std::wstring& model) noexcept;

    // ===== titles suggested in the launch dialogs (AI_TITLES.md §14) ======================================================

    /// <summary>One request for suggested titles: what the dialog knows about the session that is about to start.</summary>
    struct TitleSuggestRequest
    {
        bool fork{ false }; // the fork dialog asks (else the new-session card)
        // The first message typed in the dialog (NormalizeOpeningMessage's text). Blank, or a command, = none: the titles are then a
        // guess - a fork's from its source's conversation, a new session's from the folder and the tab the user was on.
        std::wstring message;
        std::wstring folder; // the folder the session will work in
        std::wstring automaticTitle; // the name the launch gives by itself: never offered
        std::wstring sourceId; // a fork: the session it is forked from (its transcript is read for a guess)
        std::wstring sourceTitle; // a fork: that session's title now: never offered
        std::wstring previousId; // a new session: the session of the tab the user was on a moment ago ("" = none)
        std::vector<std::wstring> seen; // every title this dialog offered so far: a refresh must bring new ones
        // The refresh button: the ticket of the answer whose titles are on screen (0 = none). The claude that wrote them is asked for
        // three MORE in the same conversation when it still waits and is still asked about the same thing (TitleSuggestGoesOn);
        // otherwise it is ended and a new one is asked everything. ⚠ Either way that ticket names nothing afterwards.
        uint64_t continues{ 0 };
    };

    /// <summary>
    /// Whether a request may go on with the conversation another one began: everything its claude was told is still so. The message
    /// decides most (another message is another session to name), then the folder, the automatic name and, for a fork, its source;
    /// `seen` and `continues` say nothing about what is asked.
    /// </summary>
    /// <param name="before">The request the conversation answered last.</param>
    /// <param name="now">The new one.</param>
    /// <returns>True when three more titles are all that is asked for.</returns>
    inline bool TitleSuggestGoesOn(const TitleSuggestRequest& before, const TitleSuggestRequest& now) noexcept
    {
        return before.fork == now.fork && before.message == now.message && before.folder == now.folder && before.automaticTitle == now.automaticTitle &&
               before.sourceId == now.sourceId && before.sourceTitle == now.sourceTitle && before.previousId == now.previousId;
    }

    /// <summary>What came of one request.</summary>
    struct TitleSuggestAnswer
    {
        std::vector<std::wstring> titles; // best first, at most three (a second line after a lone CR); empty = none came
        std::wstring why; // why none came: a plain sentence for a tooltip, no trailing period ("" when titles came)
        int64_t tookMs{ 0 }; // from the request to the answer
    };

    /// <summary>
    /// Called ONCE with a request's answer, on a thread of the titler's; never after CancelTitleSuggestions returned for a request
    /// that was still running, and never for one handed to LandTitleSuggestionsOn. Must not throw (caught and logged, Rule #18).
    /// ⚠ Hold the dialog WEAKLY and hop to its UI thread: a call may already be on its way when the dialog closes.
    /// </summary>
    using TitleSuggestDone = std::function<void(uint64_t ticket, const TitleSuggestAnswer& answer)>;

    /// <summary>
    /// Asks for titles for a session that is about to start. Cheap and non-blocking: a lock and a thread start; the thread reads
    /// what the request needs and asks one hidden claude (~1-3 s), or, for a refresh, the one that wrote the titles on screen
    /// (TitleSuggestRequest::continues: under a second, and nothing is read again). Works whatever the cog's AI-title switches say:
    /// the caller decides when to ask by itself, and the refresh button always may. Uses the AI titles' model setting, and the
    /// first-prompt naming's instructions as the style rules.
    /// </summary>
    /// <param name="request">What to go on.</param>
    /// <param name="done">Called once with the answer. May be empty when the ticket is handed to a session at once
    /// (LandTitleSuggestionsOn): the answer then goes to that session, and nobody else waits for it.</param>
    /// <returns>The request's ticket, or 0 when nothing was asked (the titler is not running, too many requests are, or a failure,
    /// which is logged): `done` is never called then.</returns>
    uint64_t RequestTitleSuggestions(TitleSuggestRequest request, TitleSuggestDone done) noexcept;

    /// <summary>
    /// The dialog has the answer: the titler forgets it, and its claude goes on waiting for a refresh (TitleSuggestRequest::continues),
    /// at most kTitleSuggestIdleMs. ⚠ Whoever calls this still calls CancelTitleSuggestions when the dialog closes: until then the
    /// waiting claude holds its memory. An unknown ticket, 0 and one whose answer is not there yet do nothing.
    /// </summary>
    /// <param name="ticket">RequestTitleSuggestions' ticket.</param>
    void TakeTitleSuggestions(uint64_t ticket) noexcept;

    /// <summary>
    /// Nobody waits for this request any more, nor will anyone go on from it: its claude is ended within ~100 ms, and its answer is
    /// forgotten when it is there already. An unknown ticket, 0 and one that was handed to a session do nothing.
    /// </summary>
    /// <param name="ticket">RequestTitleSuggestions' ticket.</param>
    void CancelTitleSuggestions(uint64_t ticket) noexcept;

    /// <summary>
    /// The user launched before the titles were there: hands the request to the session that just started. Its best title becomes
    /// the session's the moment it comes — at once when it is there already — but only while the session still carries the title it
    /// opened with (a rename always wins). Until then the session's title pulses, as while a title asked for by a menu is written
    /// (AiRetitleInProgress).
    /// </summary>
    /// <param name="ticket">The ticket. 0 and an unknown one do nothing.</param>
    /// <param name="sessionId">The new session.</param>
    /// <param name="from">The title it opened with.</param>
    /// <param name="staysOpen">The titles are a guess made without a message: the one that lands stays open, so the session's
    /// first real prompt names it again (its mark moves along). False: the title that lands is the session's.</param>
    void LandTitleSuggestionsOn(uint64_t ticket, const std::wstring& sessionId, const std::wstring& from, bool staysOpen) noexcept;

    /// <summary>
    /// A fork started with a title nobody chose, and its first prompt may name it: remembers which session it was forked from, so
    /// that naming can say what the FORK does (the record forgets its source with the fork's first hook). In memory only: after a
    /// restart such a fork is named like a new session.
    /// </summary>
    /// <param name="forkId">The fork.</param>
    /// <param name="sourceId">Its source.</param>
    /// <param name="sourceTitle">The source's title at the fork.</param>
    void NoteForkForAiSessionTitle(const std::wstring& forkId, const std::wstring& sourceId, const std::wstring& sourceTitle) noexcept;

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
