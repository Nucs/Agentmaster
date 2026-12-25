// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — SessionSearchAgent: the Sessions browser's AI search (SESSIONS.md §9).
//
// The user writes what they look for ("the session where I fixed the tab drag crash"); a hosted
// Sonnet conversation understands it, searches with the page's own search (SessionSearchTools.h)
// and tells the page which sessions to show. This class is that conversation plus what a page
// needs to show it:
//
//   - ONE conversation for the whole process. Every window's Sessions page is a view of it (the
//     engine's rule: one fleet, many lenses), so two windows never run two model conversations.
//   - It is AGENTIC: the conversation keeps its context, so a follow-up ("only the open ones")
//     refers to what was shown. Claude Code compacts the context at 500,000 tokens by itself.
//   - RESET throws the conversation away (the page's crossed-circle button): the process ends, a
//     fresh one starts, the list goes back to normal.
//   - Nothing is written under ~/.claude (--no-session-persistence), so the search conversation
//     never shows up among the sessions it searches. What survives a restart is Agentmaster's own
//     record of it (the harness record) and the last shown list, both in <profile>\harness\.
//
// The model and the tools are fixed here on purpose — the feature is "the fastest useful
// answer", not a configurable chat: the assistants' Sonnet, no built-in tools, two in-process tool servers.
// The one thing the user picks is the THINKING LEVEL (the strip's "thinking off" toggle; the
// user's request of 2026-10-14): off (the default, and the fastest) or adaptive thinking at one of
// Claude Code's effort levels. A change applies from the next request, to the running process
// (HarnessConversation::SetThinking), so the conversation keeps its context.
//
// Threads: every method may be called from any thread and returns at once. Listeners are called
// on the conversation's threads (never a UI thread): a page marshals to its own dispatcher.
// Plain C++, no WinRT (the .cpp is <PrecompiledHeader>NotUsing</PrecompiledHeader>).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "AgentHarness.h" // HarnessState / HarnessUsage
#include "AiToggleSignal.h" // AiSearchUnseen — the answer the AI toggles signal until a view shows it (SessionSearchSnapshot::unseen)
#include "AssistantModels.h" // kAssistantModel
#include "SessionSearchTools.h" // SessionCatalog
#include "TranscriptStore.h" // SessionIndexEntry

namespace Agentmaster
{
    struct SessionIndexStatus;

    /// <summary>
    /// The AI search's SESSION INDEX: the catalog (SessionCatalog) that every search and grep of a conversation reads, kept
    /// up to date by a background task (the index keeper) that reads the sessions' sidecar index files in steps, newest
    /// first, and publishes what it has after each step. ONE per process in the app (SharedSessionCatalogKeeper), read by
    /// BOTH search conversations — the Sessions page's and the Telegram Search topic's — and never freed: the user's rule
    /// of 2026-10-18, "searches must never miss" (SESSIONS.md §9.13 / §9.15).
    /// </summary>
    /// <remarks>
    /// Why it is shared and kept (the 2026-10-17 diagnosis, SESSIONS.md §9.13): each conversation used to build its own
    /// index, free it when it parked or its page closed, and search whatever a rebuild had reached after ~2 s — a list of
    /// 1 to 34 sessions after a pause, which the model then reported as "nothing found, still being indexed". A shared,
    /// kept index costs its memory once (about 40-60 MB for 4,500 sessions) and a rebuild never. A test makes its own keeper
    /// (or lets the agent make a private one), so no test touches the app's.
    /// Thread-safe: every method may be called from any thread. Ensure returns at once; WaitFor blocks its caller (a tool
    /// call) for at most the time it is given.
    /// </remarks>
    class SessionCatalogKeeper
    {
    public:
        /// <summary>Make a keeper. Reads nothing until Ensure or WaitFor asks for a period.</summary>
        /// <param name="sources">The open sessions (live titles, the `open` filter) and, in a test, the scratch folders.</param>
        /// <exception cref="std::bad_alloc">If the keeper cannot be allocated.</exception>
        explicit SessionCatalogKeeper(SessionCatalogSources sources = {});

        /// <summary>Stops the background task (Shutdown). Blocks until it returned.</summary>
        ~SessionCatalogKeeper();

        SessionCatalogKeeper(const SessionCatalogKeeper&) = delete;
        SessionCatalogKeeper& operator=(const SessionCatalogKeeper&) = delete;

        /// <summary>
        /// Make sure a fresh index from `sinceUnixMs` on exists or is on its way: start the background task when none runs
        /// and the index there is too short or older than half of kSessionCatalogMaxAgeMs. Returns at once (a UI thread
        /// calls it, through Prewarm and Ask).
        /// </summary>
        /// <param name="sinceUnixMs">The earliest instant a search may ask for; 0 = every session. The keeper reads the
        /// widest period ever asked, so a shorter one never throws a longer index away.</param>
        /// <remarks>Never throws: without a thread for the task, a search uses the index there is.</remarks>
        void Ensure(int64_t sinceUnixMs) noexcept;

        /// <summary>
        /// The index for a search from `sinceUnixMs` on: waits until the newest index covers that period, is fresh and
        /// carries the session store's titles, tags and favorites (SessionCatalog::storeOverlay - a process's first step
        /// is published before the store was read), the background task ended (nothing better is coming), `cancelled`
        /// answers true, or `maxWaitMs` passed.
        /// </summary>
        /// <param name="sinceUnixMs">The search's lower time bound (0 = every session).</param>
        /// <param name="cancelled">Empty = never; else asked every 100 ms: true ends the wait (the search is not wanted).</param>
        /// <param name="maxWaitMs">The longest wait.</param>
        /// <returns>The newest index — complete for the period when the task got there in time, else a shorter or older one
        /// (the caller checks SessionCatalog::coveredSinceUnixMs and must not present it as complete); null when no index
        /// was ever published.</returns>
        /// <remarks>Never throws (a failure is logged and answers null).</remarks>
        std::shared_ptr<const SessionCatalog> WaitFor(int64_t sinceUnixMs, const std::function<bool()>& cancelled, int64_t maxWaitMs) noexcept;

        /// <summary>The newest published index, or null. Reads nothing, waits for nothing. Never throws.</summary>
        std::shared_ptr<const SessionCatalog> Current() const noexcept;

        /// <summary>Where the index stands (SessionIndexStatus). Never throws.</summary>
        SessionIndexStatus Status() const noexcept;

        /// <summary>
        /// Free the index and stop a running build (its sidecar files stay, so the next build continues). For a PRIVATE
        /// keeper (a test, an agent made without a shared one); the app's shared keeper is never released.
        /// </summary>
        void Release() noexcept;

        /// <summary>Stop the background task for good and wait for it. Never throws.</summary>
        void Shutdown() noexcept;

    private:
        struct Impl;
        std::shared_ptr<Impl> _impl;
    };

    /// <summary>
    /// The process's ONE session index (SessionCatalogKeeper), made on the first call and never destroyed (the engine's
    /// rule: the app ends with TerminateProcess). Its open sessions come from the shared engine's registry.
    /// </summary>
    /// <returns>The keeper; the same pointer every time.</returns>
    /// <exception cref="std::bad_alloc">On the first call only, if it cannot be made (a later call tries again).</exception>
    /// <remarks>⚠ App-only, like SharedSessionSearchAgent: the first call touches SharedEngine(). Tests make their own keeper.</remarks>
    std::shared_ptr<SessionCatalogKeeper> SharedSessionCatalogKeeper();

    // What the agent needs from its host. Every member is optional for a test.
    struct SessionSearchAgentOptions
    {
        /// <summary>
        /// The session index this conversation searches. The app passes SharedSessionCatalogKeeper() to BOTH search
        /// conversations; null (a test) = the agent makes a private one from `openSessions`.
        /// </summary>
        /// <remarks>With a shared keeper, ReleaseCatalog() frees nothing (the index is the process's).</remarks>
        std::shared_ptr<SessionCatalogKeeper> catalogKeeper;

        // The sessions that have a tab open now, as (id, tab title): the `open` filter and the
        // live titles of a search. Called on the search thread; must be thread-safe.
        std::function<std::vector<std::pair<std::wstring, std::wstring>>()> openSessions;

        // The native claude.exe, or empty when there is none. Called on the conversation's
        // worker thread at every process start. Empty function = the path given to
        // SetClaudeExePath (the app's way: the path is owned by the UI thread).
        std::function<std::wstring()> claudeExe;

        // false: keep nothing in the profile (tests). true: the conversation's record and the
        // last shown list survive a restart.
        bool persist{ true };

        std::wstring name{ L"sessions-search" }; // the conversation key (file names, the child's AM_HARNESS mark)
        std::wstring model{ kAssistantModel };
        // The thinking level the agent STARTS with (SetThinkingLevel changes it). Low = adaptive
        // thinking at effort low: the fastest level that works. ⚠ Off is not offered: the agent
        // runs it as Low (OfferedHarnessThinkingLevel, in the constructor), because every request
        // at Off fails on Claude Code 2.1.310. The app seeds the persisted level right after the
        // agent exists (AppSettings::sessionsAiThinkingLevel), before its first process starts.
        HarnessThinkingLevel thinkingLevel{ HarnessThinkingLevel::Low };
        int64_t autoCompactTokens{ 500000 };

        // SESSIONS_DB.md §8.2: the profile whose SESSION DATABASE the agent searches, or empty for the
        // page search. Non-empty: the model gets the database's read tools (search, session, messages,
        // grep, files, who_touched, timeline, usage, related, sql — SessionDbToolDefs.h) as the server
        // `agentmaster`, each call forwarded to the profile's service (agentmaster-sessiondb.exe,
        // started when none runs), and DatabaseSystemPrompt(); no session index is read (no index
        // keeper, no sidecar gather) except the few sidecar files of the sessions it shows. The app
        // sets it when AppSettings::sessionDbMode is On at the agent's creation AND the service is
        // installed (SearchDatabaseProfileIfUsable), so a change of the mode reaches the AI search at
        // the next start of the app (the agent lives for the process).
        std::wstring sessionDbProfile;

        /// <summary>
        /// The window and tab tools (SESSIONS.md §9.14): with `census` set, the model gets the server `tabs` (list,
        /// resume, fork, deactivate). The app passes MakeEngineTabTools(); a test passes fakes; empty = no tabs server.
        /// </summary>
        /// <remarks>
        /// Its `originWindowId` member is IGNORED: the agent itself answers it with the window of the running request
        /// (Ask's originWindowId), since only the agent knows which request is running. The other members are called on
        /// the SDK's reader thread and must be thread-safe.
        /// </remarks>
        SessionSearchToolset::Callbacks::TabTools tabTools;

        /// <summary>
        /// A system prompt to use INSTEAD of the built-in one (SessionSearchToolset::SystemPrompt / DatabaseSystemPrompt);
        /// empty = the built-in. Only the prompt eval sets it (harness_live --eval --agent-prompt-file, SESSIONS.md
        /// §9.15): a prompt is tried on the real model without a build, and the winner is then compiled in.
        /// </summary>
        /// <remarks>⚠ The app never sets it: the built-in text is the one the m5 suite pins to the tools' behavior.</remarks>
        std::wstring systemPrompt;

        /// <summary>
        /// Called after EVERY tool call of the conversation with the tool's full name ("mcp__sessions__search"), the
        /// arguments the model sent (JSON text) and the WHOLE result the model read. The conversation's record keeps
        /// only a 2,000-character preview of a result (kHarnessMaxToolResultChars), and the eval must know every id a
        /// result named, to tell a session the tools never found from one the model saw and left out (SESSIONS.md
        /// §9.15). Empty = none (the app).
        /// </summary>
        /// <remarks>Called on the SDK's reader thread, possibly from two read-only calls of one model step at the same
        /// time: it must be thread-safe, and must not throw (a throw is logged and swallowed).</remarks>
        std::function<void(const std::wstring& tool, const std::wstring& argumentsJson, const std::wstring& result, bool isError)> toolResultTap;

        /// <summary>
        /// The folder of this conversation's CONVERSATION LOG (SessionSearchLog.h, SESSIONS.md §9.17): every request, the
        /// model's plan, every tool call with its WHOLE result, the shown sessions with their whys, the reply, and each
        /// request's time, tokens and cost, as JSON lines in &lt;dir&gt;\&lt;name&gt;-&lt;yyyy-MM-dd&gt;.jsonl — for reviewing and
        /// analyzing real requests (tools/ai-search-eval/review_log.py). Empty = no log (the default).
        /// </summary>
        /// <remarks>
        /// The app passes SessionSearchLogDirIfDebug(): DEBUG MODE ONLY, because the lines hold the user's words and whole
        /// transcript excerpts. Read once, by the constructor: the log is on for the agent's whole life, or never.
        /// </remarks>
        std::wstring conversationLogDir;
    };

    /// <summary>
    /// Where the session index of an agent stands (SessionSearchAgent::IndexStatus): what a search made now would cover.
    /// A diagnostic for the eval and the live test; the tools themselves report an index that is not complete in their
    /// results (FormatSessionSearchResult's `indexing`).
    /// </summary>
    struct SessionIndexStatus
    {
        size_t sessions{ 0 }; // sessions in the newest published index (0 = none yet)
        bool complete{ false }; // it holds every session of the period it was asked for
        int64_t sinceUnixMs{ 0 }; // the period it was asked for starts here (0 = all time)
        int64_t coveredSinceUnixMs{ 0 }; // it is complete from here on (later than sinceUnixMs while it is not complete)
        int64_t gatheredUnixMs{ 0 }; // when it was published
        bool building{ false }; // the index keeper is reading more right now
    };

    // What an event reports.
    enum class SessionSearchEventKind
    {
        StateChanged, // the conversation's state changed (starting, ready, ...)
        Asked, // a request was accepted: `text`
        Searching, // the model runs a search, a grep or a read: `text` describes it
        Candidates, // that search returned these sessions (a preview; the model may still narrow them)
        Shown, // the model showed these sessions: `sessionIds`, `entries`, `reasons` (its why per session), `text` = the caption
        Answer, // the request is answered: `text` (also for an interrupted request, with its partial text)
        Failed, // the request or the start failed: `text` says why
        Compacting, // Claude Code compacts the conversation (the request pauses for seconds)
        Reset, // the conversation was thrown away: clear everything shown
        // The model wrote text BEFORE a tool call — normally its plan ("I'll 1. ... 2. ... 3. ...", the system prompt's
        // first Instructional Behavior): `text` is the new block, snapshot.narration all of them so far. A page shows it
        // while the request runs; the Telegram bridge puts it above the answer. Appended LAST: a listener's switch that
        // predates it falls to its default and ignores it.
        Narration,
    };

    // The conversation as a page shows it. One consistent copy (Snapshot()).
    struct SessionSearchSnapshot
    {
        uint64_t epoch{ 1 }; // counts resets; a page drops what belongs to an older epoch
        HarnessState state{ HarnessState::Stopped };
        bool busy{ false }; // a request is being answered (or waits for the process to start)
        uint64_t turns{ 0 }; // requests made in this conversation
        std::wstring question; // the newest request
        std::wstring activity; // what happens now ("Searching ..."); empty at rest
        // True once the model called show in this conversation. An EMPTY shownIds then means
        // "nothing fits" (show an empty list), not "no result yet" (leave the list alone).
        bool hasShown{ false };
        std::vector<std::wstring> shownIds; // full session ids, in the model's order
        // The model's `why` per shown session (SESSIONS.md §9.12): one line of evidence it saw in
        // a read or a grep, index-aligned with shownIds; "" where it gave none. Saved with the
        // shown list, so the evidence comes back after a restart too.
        std::vector<std::wstring> shownReasons;
        std::wstring note; // the model's caption for the shown list
        std::wstring answer; // the newest reply, or the failure text
        bool answerIsError{ false };
        // The NEWEST request's narration: every text block the model wrote before one of its tool calls, in order, joined
        // by line breaks (kSessionSearchMaxNarrationChars at most, the start kept) — its "I'll 1. ... 2. ... 3." plan, and
        // any later "now I'll ..." line. Cleared when a request starts or the conversation is reset; kept after the answer
        // (a surface may show it above the reply). Not persisted: it describes a request that is over after a restart.
        std::wstring narration;
        std::wstring model; // the model that answers (known after the first request)
        int compactions{ 0 };
        HarnessUsage usage;
        // The thinking level the next request runs with (SetThinkingLevel) — never Off
        // (OfferedHarnessThinkingLevel). A page shows it as "thinking <word>" and rotates it on a click.
        HarnessThinkingLevel thinkingLevel{ HarnessThinkingLevel::Low };
        // The model's effort words as its process reported them (HarnessInventory::
        // supportedEfforts); empty until a process answered. The page's rotation skips a level
        // that is not in a non-empty list (NextHarnessThinkingLevel).
        std::vector<std::wstring> supportedEfforts;
        // The newest request's outcome when it ended while NO surface showed the conversation (AiSearchUnseenAtTurnEnd over
        // the listeners' SetListenerShowing flags): what every AI toggle whose own view is off signals — the outline blinking
        // green or red with the unread rings — until it is read (SIDE_PANEL.md §2h "The AI toggle's signals"). None again
        // once any surface shows the conversation, a new request starts (Ask) or the conversation is reset. Not persisted: a
        // restart starts with nothing waiting (the answer itself stays in the conversation's view file).
        AiSearchUnseen unseen{ AiSearchUnseen::None };
    };

    // One event, with the state after it.
    struct SessionSearchEvent
    {
        SessionSearchEventKind kind{ SessionSearchEventKind::StateChanged };
        uint64_t turn{ 0 }; // the request it belongs to; 0 = none
        std::wstring text;
        std::vector<std::wstring> sessionIds; // Candidates / Shown: full ids, in order
        // Shown: the model's `why` per session, index-aligned with sessionIds ("" = none given).
        // Empty for every other kind (a search's candidates carry no evidence yet).
        std::vector<std::wstring> reasons;
        // Candidates / Shown: the index entry of each id the agent knows, in the same order (an id
        // without an entry is left out). A page uses them for rows that are outside its own time
        // window. Their stats.pathsAccessed is EMPTY: only the row facts are carried.
        std::vector<SessionIndexEntry> entries;
        SessionSearchSnapshot snapshot;
    };

    class SessionSearchAgent
    {
    public:
        using Listener = std::function<void(const SessionSearchEvent&)>;

        // Create the agent. Starts no process and reads no session; with options.persist it
        // loads the stored record and the last shown list.
        //   throws — std::invalid_argument for an invalid options.name; std::system_error when
        //            the conversation's worker thread cannot start; std::bad_alloc.
        explicit SessionSearchAgent(SessionSearchAgentOptions options = {});

        // Ends the process. Blocks like Shutdown.
        ~SessionSearchAgent();

        SessionSearchAgent(const SessionSearchAgent&) = delete;
        SessionSearchAgent& operator=(const SessionSearchAgent&) = delete;

        // Register a listener for every event. The registry-token pattern of the engine (Rule
        // #10): keep the token and pass it to RemoveListener when the page goes away.
        //   returns — a non-zero token; 0 for an empty listener (nothing was registered).
        //   throws  — std::bad_alloc.
        uint64_t AddListener(Listener listener);

        // Detach a listener. A stale or 0 token is a no-op. After it returns, the listener is not
        // called again — except by a call that was already running on another thread. Its showing
        // flag (SetListenerShowing) goes with it, so a closing window can never leave the
        // conversation counted as seen by a view that is gone.
        void RemoveListener(uint64_t token) noexcept;

        /// <summary>
        /// Say whether the surface behind a listener SHOWS the conversation now: its AI view is on AND on screen (the side
        /// panel's view in an expanded panel, a Sessions page with its AI search on that no tab covers). The agent reads these
        /// flags when a request ends: with none set, the outcome WAITS (SessionSearchSnapshot::unseen) and every AI toggle
        /// signals it (SIDE_PANEL.md §2h "The AI toggle's signals"). A flag that turns true while an outcome waits clears it —
        /// the user is looking at the answer now — and every listener gets a StateChanged event, so every window's toggles
        /// stop signaling it at once.
        /// </summary>
        /// <param name="token">The listener's token (AddListener); 0 or a token no longer registered does nothing — only a
        /// registered listener can stand for a view that shows the answer.</param>
        /// <param name="showing">True: the surface shows the conversation from now on; false: it does not (its view turned
        /// off, collapsed, covered or closed).</param>
        /// <remarks>
        /// Idempotent: repeating the same value changes nothing and raises no event. Thread-safe (the agent's lock); the event,
        /// when there is one, is raised outside the lock, on the calling thread, like every other Notify. Never throws: a
        /// failure is logged (Rule #18) and the flag keeps its previous value.
        /// </remarks>
        void SetListenerShowing(uint64_t token, bool showing) noexcept;

        // The native claude.exe to run (the engine's claudeExePath). Call it from the UI thread
        // before Prewarm / Ask, and again when the path changes; it is read at each process start.
        //   throws — std::bad_alloc.
        void SetClaudeExePath(std::wstring path);

        // Get ready for a request: start the process and read the session index, both in the
        // background. Call it when the user turns the AI search on. Does nothing when both are
        // already up.
        //   readIndex — false: start the process only. For a caller that is reading the same
        //               sidecar files itself right now (the Sessions page's own gather): two
        //               readers of a transcript that has no sidecar yet both parse it, so the
        //               page calls Prewarm(false) at once and Prewarm(true) when its gather
        //               is done. A request (Ask) reads the index in any case.
        void Prewarm(bool readIndex = true);

        // Ask. The newest request wins: a request that is still running is interrupted.
        //   text           — what the user wrote; an empty text is ignored.
        //   originWindowId — the window whose Sessions page asked ("" = no window: the Telegram topic, a test). The
        //                    tabs server tells the model which window the request came from (asked_from), so it can
        //                    offer that one when it must ask the user to pick a window; it never picks it alone.
        //   returns        — the request's turn id (1, 2, ...); 0 when it was ignored.
        //   throws         — std::bad_alloc.
        uint64_t Ask(std::wstring text, std::wstring originWindowId = {});

        // Stop the running request. The conversation keeps what was said so far.
        void Interrupt();

        // Set how much the model thinks, from the next request on (a request that runs now keeps
        // its level). The running process is changed live, so the conversation keeps its context
        // (HarnessConversation::SetThinking); a process that is not up starts with the level.
        //   level — adaptive thinking at one of the effort levels, Low to Max. Off is taken as Low
        //           (OfferedHarnessThinkingLevel): every request at Off fails on Claude Code
        //           2.1.310, so no caller can turn the search's thinking off.
        // Listeners get a StateChanged event whose snapshot carries the new level, so every
        // window's strip shows it. Setting the level the agent already has does nothing (no event,
        // no log line) — Off while the agent runs at Low included. The caller persists the level
        // (AppSettings::sessionsAiThinkingLevel): the agent keeps it in memory only.
        // Never throws.
        void SetThinkingLevel(HarnessThinkingLevel level) noexcept;

        // Throw the conversation away: the context, the record, the shown list. A fresh process
        // is started when one was up. Listeners get a Reset event with the new epoch.
        void Reset();

        // Free the in-memory session index and stop a background build of it — but ONLY for a
        // private index (an agent made without SessionSearchAgentOptions::catalogKeeper: a test).
        // With the app's shared index it does nothing: that index is the process's, kept for the
        // next search of either conversation (SESSIONS.md §9.13, "searches must never miss": a
        // rebuild after a pause was what made searches answer from a part of the sessions). The
        // callers (a page that stops showing the AI search, the Telegram topic's park) still call
        // it; a build that was stopped continues from where it was: what it indexed is on disk.
        void ReleaseCatalog();

        // End the idle claude.exe `delayMs` from now unless a Prewarm, an Ask or a Reset comes
        // first (HarnessConversation::ParkAfter). Call it together with ReleaseCatalog when no
        // page shows the AI search any more. The conversation is kept: the next process starts
        // with a digest of it, so the delay should be minutes — a user who comes back sooner
        // finds the same process and the model's whole context.
        void ParkProcessAfter(int64_t delayMs);

        // End the process and the worker for good. Blocks until both are gone. Never throws.
        void Shutdown() noexcept;

        // The conversation as it is now.
        //   throws — std::bad_alloc.
        SessionSearchSnapshot Snapshot() const;

        // The index entries of `ids` that the agent's current index holds, in the order asked
        // (pathsAccessed empty, like an event's entries). For a page that opens after a Shown
        // event passed.
        //   throws — std::bad_alloc.
        std::vector<SessionIndexEntry> EntriesFor(const std::vector<std::wstring>& ids) const;

        // ----- diagnostics: what a review of the agent reads (the live test prints all three) -----

        // The conversation's record: every request, every tool call with the arguments the model
        // sent, every tool result (a preview, cut to kHarnessMaxToolResultChars) and every reply,
        // each with the time the harness saw it. It is HOW a request was answered; the events
        // only say what to show.
        //   throws — std::bad_alloc.
        HarnessRecord Record() const;

        // What the hosted process reported about itself: the permission mode in effect, and
        // (after the first request of a process) every tool, tool server, slash command, skill,
        // agent type and plugin its model has (HarnessConversation::Inventory).
        //   throws — std::bad_alloc.
        HarnessInventory Inventory() const;

        // The arguments the next process start uses, without the program name
        // (HarnessConversation::DescribeCommandLine). Starts nothing.
        //   throws — std::bad_alloc.
        std::vector<std::wstring> DescribeCommandLine() const;

        /// <summary>Where the agent's session index stands now (SessionIndexStatus). Reads no file, starts nothing.</summary>
        /// <returns>The status; all zero when no index was ever published (or the database mode, which has none).</returns>
        /// <remarks>Never throws.</remarks>
        SessionIndexStatus IndexStatus() const noexcept;

    private:
        struct Impl;
        std::unique_ptr<Impl> _impl;
    };

    // The process's one agent, created on first use and never destroyed (like the engine: the
    // app ends with TerminateProcess, and the child process is ended by its job object). It
    // takes the open sessions from the shared engine's registry and its start thinking level
    // from settings.json (AppSettings::sessionsAiThinkingLevel, read once, here; a stored "off"
    // runs as low); the claude.exe path is pushed by the pages (SetClaudeExePath).
    //   throws — what the constructor throws, on the first call only.
    // ⚠ Do not call it from the standalone test harness or the CLI: the first call touches
    //   SharedEngine(), which starts the hooks bridge and the observers. Tests construct their
    //   own SessionSearchAgent.
    SessionSearchAgent& SharedSessionSearchAgent();

    /// <summary>
    /// The process's one agent (SharedSessionSearchAgent) when something already created it, else null — it NEVER creates the
    /// agent. For a surface that only FOLLOWS the conversation and must not be the one that starts it: the AI toggles'
    /// signals of a window where nobody used the AI search (SIDE_PANEL.md §2h "The AI toggle's signals") listen only once
    /// another window's AI-on or request created it, because the first creation reads the conversation's record, its view
    /// file and settings.json from disk.
    /// </summary>
    /// <returns>The agent, or null before the first SharedSessionSearchAgent() call of the process returned.</returns>
    /// <remarks>Thread-safe (an atomic load); never throws. The agent is never destroyed, so the pointer stays valid for the
    /// life of the process.</remarks>
    SessionSearchAgent* SharedSessionSearchAgentIfCreated() noexcept;

    /// <summary>The longest narration a snapshot keeps (SessionSearchSnapshot::narration): the plan and a few progress
    /// lines fit; a model that writes pages between its calls is cut, its start (the plan) kept.</summary>
    inline constexpr size_t kSessionSearchMaxNarrationChars = 2000;

    /// <summary>
    /// The window and tab tools over the app's windows (SESSIONS.md §9.14): a census through Engine.h
    /// CollectWindowCensus with each tab's session facts read from the shared registry (one lean SnapshotLiveForCards,
    /// off the UI thread), a resume / fork through RunWindowTool after the request got the session's folder and title
    /// (the registry's record, else the session's own transcript index), a deactivate through RunWindowToolOnHost, and a
    /// focus through ActivateSessionInOtherWindows. Both search conversations of the app use it (the Sessions page's
    /// SharedSessionSearchAgent and the Telegram Search topic's).
    /// </summary>
    /// <returns>The callbacks, every member set except originWindowId (the agent answers that one).</returns>
    /// <exception cref="std::bad_alloc">If the callbacks cannot be allocated.</exception>
    /// <remarks>⚠ App-only, like SharedSessionSearchAgent: the callbacks use SharedEngine(). Every callback blocks its
    /// caller for at most a few seconds (the windows answer on their UI thread) and must never run on a UI thread.</remarks>
    SessionSearchToolset::Callbacks::TabTools MakeEngineTabTools();

    /// <summary>
    /// The profile whose session database an AI search conversation should search, or "" for the page search: the
    /// active profile when the database mode is On AND its service can start (agentmaster-sessiondb.exe with duckdb.dll
    /// beside it, SessionDbServiceInstalled), else "".
    /// </summary>
    /// <param name="databaseModeOn">AppSettings::sessionDbMode == On.</param>
    /// <param name="who">The conversation, for the log line ("sessions-search", "telegram-search").</param>
    /// <returns>The profile directory, or "".</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be allocated.</exception>
    /// <remarks>
    /// The fallback is the point: a build that ships the service without duckdb.dll (every loose layout built before
    /// 2026-10-17, stock or -LayoutDir) cannot start the database, and a conversation handed the database's tools then
    /// answers every request with "the session database is not running". With the page search instead, the AI search
    /// keeps working, and hooks.log says why ([ai-search] ... the session database mode is On, but its service is not
    /// installed).
    /// </remarks>
    std::wstring SearchDatabaseProfileIfUsable(bool databaseModeOn, std::wstring_view who);

    /// <summary>
    /// The folder an AI search conversation's CONVERSATION LOG goes to (SessionSearchAgentOptions::conversationLogDir), or ""
    /// when it must not be written: &lt;profile&gt;\harness\logs in DEBUG MODE — Profiles::IsDevOrDebugPackage(), the one gate of
    /// developer-only features (the dev package always; a release with Settings ▸ About ▸ "Enable Debug Mode", --debug or
    /// AGENTMASTER_DEBUG, from the next start) — else "". Both conversations of the app use it (the Sessions page's and the
    /// Telegram Search topic's).
    /// </summary>
    /// <returns>The folder, or "".</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be allocated (the gate's first call reads the package name).</exception>
    /// <remarks>⚠ App-only: the folder is the ACTIVE profile's (HarnessStateDir); a test passes its own folder instead.</remarks>
    std::wstring SessionSearchLogDirIfDebug();

    /// <summary>
    /// The index entry (title, folder, branch, times, counts) of ONE session by its whole id, read from DISK: its transcript
    /// found where Claude keeps it, then its sidecar index (LoadOrRefreshSessionIndex). For a surface that must show a
    /// session the agent's in-memory index does not hold — the side panel's AI search restoring the conversation's last list
    /// when a window opens, before any search has read the index (SIDE_PANEL.md §2h). EntriesFor answers only from that
    /// index, and reading the whole index just to draw a handful of rows would cost every sidecar file instead of a few.
    /// </summary>
    /// <param name="sessionId">The session's whole id; an empty id answers nullopt.</param>
    /// <returns>The entry, its stats.pathsAccessed emptied (no row shows them, and a session may list up to 512); nullopt when
    /// the transcript is gone or could not be read (the read is logged).</returns>
    /// <exception cref="std::bad_alloc">If the strings cannot be allocated; every other failure is logged and reads as nullopt.</exception>
    /// <remarks>⚠ Blocking file IO: usually one small sidecar read, but a transcript that grew since its sidecar was written
    /// is parsed from the stored offset — seconds for a large one. Call it OFF the UI thread.</remarks>
    std::optional<SessionIndexEntry> LoadSessionIndexEntryById(const std::wstring& sessionId);
}
