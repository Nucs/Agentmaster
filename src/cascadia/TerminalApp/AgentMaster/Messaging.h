// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — Messaging: the fleet in Telegram (MESSAGING.md). The bot runs INSIDE the Agentmaster
// process (D1): this service is FleetLink + the messaging hub + the Telegram connector of the design,
// one per process, created by SharedEngine() and driven by the Settings cog's MESSAGING tab.
//
// What it does, in one paragraph: it keeps one Telegram TOPIC in the bot's private chat for every
// Claude Code TAB of every window whose session is not idle — a new tab (a fresh session, a fork) is
// listed at once, before its first message, and a topic follows its tab to the next conversation (a
// /clear, a /resume, a handover in place) (§5, §21.6) — with the tab's title and color; in each topic it
// shows the conversation as it happens — the prompts, the assistant's remarks (why a tool runs), a
// work-log message per stretch of tool calls, the final reply with sound and everything else silent —
// under a STICKY card that stays the topic's last message and says the state, with Claude Code's own
// recap while it is fresh (§6, §21.5, §21.6); a message typed in a topic is QUEUED as the session's next
// prompt, never a steer, with its status as a reaction on the message (§7.1); `/commands` run the tab's
// actions or go to Claude Code, except the ones that leave no record (§7.2–§7.3); a pinned "Search"
// topic hosts the Sessions page's search agent and brings old sessions back into tabs (§5.4).
//
// Threads (H1 — nothing here ever runs on a UI thread):
//   - the POLL thread: getUpdates long polls; every update is handled on it (the sender is checked
//     first — H3 — and anything from someone but the paired owner is dropped);
//   - the SEND thread: the outbox, paced to Telegram's one-message-per-second-per-chat (§6.6);
//   - the TICK thread (every 1.5 s, or when the registry notifies): the topic sync, the transcript
//     mirror, the cards, the state file, the run marker.
// Every thread body and callback is wrapped (Rule #18); an exception never crosses into the engine.
//
// Window-hosted actions (start a dormant tab, read its screen, mark unread, resume / fork / open a
// session into a tab) go through ServiceHooks, which Engine.cpp wires to the per-window sinks.
//
// Plain C++ (no WinRT, no PCH); the m5 harness compiles Messaging.cpp + Messaging.Inbound.cpp +
// TelegramApi.cpp as LINK dependencies of Engine.cpp and tests the pure core (MessagingModels.h).
// The Search agent is reached through SearchBridge: the implementation that wraps SessionSearchAgent
// (MessagingSearchBridge.cpp) is app-only, because the agent needs the SDK unity file the harness
// does not build; with no factory set, the Search topic answers that search is not available.

#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set> // §21.56: the sessions with a side question running (_btwRunning)
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "AskQuestion.h" // §21.30: Claude's question dialogs answered from Telegram (the card's model, its renders, the decision lines)
#include "InterruptedTurns.h" // HOOKS.md "Interrupted turns": RestartTurnChoice / ForkTurnChoice — the answers the topic's restart and fork questions pass on
#include "MessagingDirectory.h" // the pinned directory's model and renders (§21.16)
#include "MessagingFileLinks.h" // §21.32.4: the file links' pure rules (the link, the session key, the linked set)
#include "MessagingFileServer.h" // §21.32.4: the file links' server, secret and LAN addresses (no Windows header in it)
#include "MessagingStartNote.h" // the start note's facts, kind, sound and text (§21.18)
#include "MessagingModels.h"
#include "MessagingCardEdits.h" // §21.67: which edits are worth a call (the card's facts, the steps, the verdicts, the last gate)
#include "MessagingNewThread.h" // §21.17: the new-thread folder picker (lists, text, buttons, callback data)
#include "MessagingNewThreadWizard.h" // §21.25: the new-thread wizard (create a folder, a model, a window; records + persistence)
#include "MessagingTaps.h" // §21.28: a tapped button's answer, held while its work runs (TapAnswer, TapHold, TapScope)
#include "MessagingSteer.h" // §21.33: /steer, the words sent NOW (the decision, the texts, the prompt, the watch's verdict)
#include "MessagingSessionControl.h" // §21.41 + §21.61: the card's ⎋ Esc, ⏎ Enter and 🌙 Deactivate (the window actions, its decisions, the answers' words and texts)
#include "MessagingEnter.h" // §21.47: /enter, ONE Enter in the terminal (the window action, its decision, the read-back, the answers and texts)
#include "MessagingFromQueue.h" // §21.44: a topic message that waited in the queue (when it waits, the mirror's test, its 🫡)
#include "MessagingQueueTickets.h" // §21.57: queue management from a topic (the tickets, their buttons, the ❌ / ➕ replies, an edit's reading)
#include "MessagingVoiceSlot.h" // §21.65: a voice note is a queued prompt from its arrival (when it gets a slot, the slot and its fill, the texts)
#include "MessagingNote.h" // §21.59: the session's note in Telegram (the prompt's window and its verdicts, /note, the texts)
#include "MessagingRetitle.h" // §21.63: /retitle - the command word, its two reactions and its texts
#include "SessionTitler.h" // §21.63: RequestAiRetitle and AiRetitleOutcome (the titler's answer to a /retitle, _retitleAnswered)
#include "MessagingOutbox.h" // §21.50: the durable outbox's pure core (the journal's lines and fold, the answer table, the classes, lanes, probes)
#include "MessagingOutboxJournal.h" // §21.50: the durable outbox's files (the journal, dead.jsonl, .lock, the flusher)
#include "MessagingStateDb.h" // §21.64: the bot's state store in SQLite (state.db: the head row and one row per topic)
#include "TuiMenus.h" // §21.34: a local command's dialog answered from Telegram (/add-dir: the screen parser, the press, the card)
#include "RemoteLaunch.h"
#include "WindowTabTools.h" // §21.25: WindowCensus (ServiceHooks::windowCensus)
#include "SessionModels.h" // AppSettings, SessionInfo
#include "TelegramApi.h" // TelegramApi + TgResult (the outbox's completion callbacks name TgResult)
#include "VoiceBridge.h" // §21.43: the voice notes' transcriber seam (VoiceBridge, VoiceEngineConfig, VoiceTranscript)

namespace Agentmaster
{
    class SessionRegistry;
    class Scheduler;
    class AskRegistry; // §21.30: the open question dialogs whose hook waits for an answer (HooksBridge.h)
    struct AskEntryInfo; // §21.30: one of them, as AskRegistry::Snapshot shows it (HooksBridge.h)
    namespace StateCompat
    {
        struct ResidueNode; // PERSISTENCE.md §17: what a stored document holds that this build does not understand (StateCompat.h)
    }
}

namespace Agentmaster::Msg
{

    // ===== the Search agent, behind a seam ====================================================

    // One session a search found, as the Search topic lists it.
    struct SearchRow
    {
        std::wstring sessionId;
        std::wstring title; // the best title the agent knows (live tab title, custom, ai, first prompt)
        std::wstring dir; // the session's working directory ("" when unknown)
        int64_t lastActivityMs{ 0 };
        // §21.10 (the evidence cards): what a card and the pick menu show beyond the title.
        std::wstring why; // the model's one line of evidence for this session ("" = it gave none)
        std::wstring branch; // the git branch the session ran on ("" when unknown)
        int64_t createdMs{ 0 }; // when the conversation started (0 when unknown)
        int prompts{ 0 }; // the prompts the user typed in it
    };

    // What the Search agent reports back.
    struct SearchBridgeEvent
    {
        enum class Kind
        {
            Searching, // the model runs a search (text describes it)
            Shown, // the model chose these sessions (rows)
            Answer, // the request is answered (text = the model's sentence); rows = the last Shown
            Failed, // the request failed (text says why)
        };
        Kind kind{ Kind::Answer };
        uint64_t turn{ 0 };
        std::wstring text;
        std::vector<SearchRow> rows;
    };

    // The agent as the service sees it. Every method may be called from the service's threads. Behind it is the
    // process's ONE telegram-search conversation (§21.7): a bridge only attaches the service's sink to it, so a stop and
    // a start of the bot make a new bridge to the same conversation, and destroying a bridge never ends it.
    struct SearchBridge
    {
        virtual ~SearchBridge() = default;
        // Ask; the answer comes through the sink the factory was given. Returns the turn id (0 = ignored).
        virtual uint64_t Ask(std::wstring text) = 0;
        // Throw the conversation away (the Search topic's /clear, /reset and ⊘ Clear): the context, the record and the
        // shown list; the next request starts a fresh conversation. Works on a parked conversation too.
        virtual void Reset() = 0;
        // Free the index and end the idle process after `delayMs` (nothing was asked for a while). The conversation is
        // kept: the next request continues it from its record.
        virtual void Park(int64_t delayMs) = 0;
        // How much the model thinks from the next request on ("off" … "max"; an unknown word reads as high, the Search
        // topic's default). It changes the RUNNING conversation (SessionSearchAgent::SetThinkingLevel), so the cog's
        // level reaches the one process-wide conversation without throwing its context away. Never throws.
        virtual void SetThinkingLevel(std::wstring word) noexcept = 0;
    };

    // Makes a bridge to the process's one Search conversation (the conversation itself is made on first use and never
    // destroyed). thinkingWord = "low" … "max" (AppSettings::messagingSearchThinking), applied to the conversation; a stored
    // "off" runs as low (the agent's OfferedHarnessThinkingLevel: every request at off fails on Claude Code 2.1.310).
    using SearchBridgeFactory = std::function<std::unique_ptr<SearchBridge>(std::function<void(const SearchBridgeEvent&)> sink, std::wstring thinkingWord)>;

    // ===== the launch-model menu, behind a seam (§21.25) =====================================

    /// <summary>
    /// What the new-thread wizard's MODEL step shows (§21.25): the right-click menu's own list — the configured launch models,
    /// then every visible preset as an "@id" target (LaunchPresetsOs.h LaunchMenuEntries) — and whether the user has no preset
    /// at all, in which case the step says where to add one, as the PC's menus offer "Add presets…".
    /// </summary>
    struct LaunchMenuInfo
    {
        std::vector<std::pair<std::wstring, std::wstring>> entries; // {display name, launch target}, the menu's order
        bool offerAddPresets{ false }; // ShouldOfferAddPresets(): the preset list is empty
    };

    /// <summary>
    /// Reads the launch-model menu for a launch-models spec (AppSettings::launchModels). The presets live in app-only code (the
    /// presets file, Windows Credential Manager — LaunchPresetsOs.h, which the m5 harness does not build), so the app layer sets
    /// it (TerminalPage::_InitAgentmasterEngine); with none set the model step offers Default and a typed id only. Called on the
    /// service's poll thread; it must be thread-safe (the presets loader is stamp-cached under its own lock) and may throw
    /// (std::bad_alloc), which the caller contains.
    /// </summary>
    using LaunchMenuSource = std::function<LaunchMenuInfo(const std::wstring& launchModelsSpec)>;

    // ===== the state file (PERSISTENCE.md §16) ==================================================

    /// <summary>
    /// What <see cref="LoadMessagingStateFile"/> made of the bot's state file: the topic map to run with and where it came from.
    /// The Bot API cannot list a forum's topics, so state.json is the ONLY record of which topic belongs to which session; a
    /// start that reads it as empty orphans every topic and makes a new one for each tab.
    /// </summary>
    struct MessagingStateFileLoad
    {
        /// <summary>The state to run with: state.json's, the backup's, or an empty one (a first start, or nothing usable).</summary>
        MessagingState state;
        /// <summary>state.json's bytes (UTF-8) when <see cref="fromFile"/>, for the save's no-op gate; empty otherwise.</summary>
        std::string fileBytes;
        /// <summary>True when the state is state.json's own (read, parsed and understood).</summary>
        bool fromFile{ false };
        /// <summary>True when state.json could not be used and the backup (state.json.prev) was.</summary>
        bool fromPrevious{ false };
        /// <summary>A "[msg] ..." log line when state.json exists but could not be used; empty for a clean read or a missing file.</summary>
        std::wstring note;
    };

    /// <summary>
    /// Loads the Telegram bot's state file the guarded way (PERSISTENCE.md §16). A missing file is a first start (an empty
    /// state). A file that is there but could not be read (a lock past the state-file reader's retries), is not JSON (a torn
    /// write) or is JSON this build does not read falls back to the backup (state.json.prev) and is MARKED for the state-file
    /// guard, so the service's first save keeps a copy of it ("state.json.could-not-read-&lt;stamp&gt;") before replacing it —
    /// it used to read a locked file as "no topics" and save that empty map over it.
    /// </summary>
    /// <param name="stateFile">The state file's full path (&lt;profile&gt;\messaging\telegram\state.json).</param>
    /// <returns>The state to run with, where it came from, and the log line for a file that could not be used.</returns>
    /// <exception cref="std::bad_alloc">The state could not be built.</exception>
    /// <remarks>The reads use the startup retry budget (seconds): it runs once per bot start, off the UI thread.</remarks>
    MessagingStateFileLoad LoadMessagingStateFile(const std::wstring& stateFile);

    /// <summary>
    /// <see cref="LoadMessagingStateFile"/> with an explicit profile folder — the harness's seam (AgentmasterStateDir() is resolved
    /// once per process). Before the read it runs the older-writer repair of the file (PERSISTENCE.md §17,
    /// RepairStateFileWrittenByOlderBuild): a state.json an older Agentmaster saved without members it does not know gets them
    /// back from its shadow (&lt;profile&gt;\shadow\messaging\telegram\state.json), volatile ones excepted.
    /// </summary>
    /// <param name="profileDir">The profile folder that holds <paramref name="stateFile"/> (its shadow lives under it).</param>
    /// <param name="stateFile">The state file's full path.</param>
    /// <returns>As <see cref="LoadMessagingStateFile"/>.</returns>
    /// <exception cref="std::bad_alloc">The state could not be built.</exception>
    MessagingStateFileLoad LoadMessagingStateFileIn(const std::wstring& profileDir, const std::wstring& stateFile);

    /// <summary>
    /// The round trip of the bot's state document (PERSISTENCE.md §17, StateRoundTrip): StateToJson(StateFromJson(disk)) — what
    /// this build makes of a state.json, which tells its save what the file holds that this build would lose.
    /// </summary>
    /// <param name="disk">The parsed file.</param>
    /// <returns>This build's round trip of it (an empty object for a document that is not a state object).</returns>
    /// <exception cref="std::bad_alloc">The document could not be built.</exception>
    json::Value MessagingStateRoundTrip(const json::Value& disk);

    /// <summary>
    /// What <see cref="LoadMessagingStateStoreIn"/> made of the bot's state at a start (MESSAGING.md §21.64): the state to run
    /// with, and the store it lives in — or no store, when this start runs on state.json as before (JSON mode).
    /// </summary>
    struct MessagingStateStoreLoad
    {
        /// <summary>
        /// The state to run with in <c>file.state</c>. In JSON mode the whole state.json load as before (its bytes, where it came
        /// from, its note); with a store only <c>file.state</c> is set.
        /// </summary>
        MessagingStateFileLoad file;
        /// <summary>The open store; null = JSON mode (the store could not be used or made this start: state.json is saved as before).</summary>
        std::unique_ptr<StateDb> db;
        /// <summary>The stored document's residue (PERSISTENCE.md §17): what it holds that this build does not understand; null = none.</summary>
        std::shared_ptr<const StateCompat::ResidueNode> residue;
        /// <summary>
        /// True when this start must save nothing at all: the store is read-only (another process holds it, or a newer build's
        /// format). Writing state.json instead would hand that build an older view to import.
        /// </summary>
        bool saveDisabled{ false };
        /// <summary>True when state.json is a file this start knows readable (the migration's source, or the store's own last
        /// export): only then may the export copy it over state.json.prev.</summary>
        bool jsonReadable{ false };
        /// <summary>The "[msg] ..." log lines of what happened (a migration, an import, a store set aside, a fall-back).</summary>
        std::vector<std::wstring> notes;
    };

    /// <summary>
    /// Opens the bot's state at a start (MESSAGING.md §21.64), in this order:
    /// <list type="number">
    /// <item>An existing state.db is opened. Read-only (another process holds its lock, its format or its document's version is
    /// newer): its state is used and nothing is saved this start. Damaged (the quick check fails, a row is unreadable or not a
    /// state document): it is set aside — renamed to state.db.could-not-read-&lt;stamp&gt; with its WAL, never written over — and
    /// rebuilt from state.json as in 2. Usable: when state.json's size and time differ from the stamp the store recorded at its
    /// last export or import, an older build (a rollback) wrote it since, and it is imported over the store's document (its
    /// older-writer repair first, its backup when it is torn); otherwise the store's document is the state.</item>
    /// <item>No store: state.json (repaired, or its backup) is moved into a new one — written to state.db.migrating in one
    /// durable transaction, read back and compared row by row, checkpointed, renamed into place. state.json stays: it is the
    /// export an older build reads. With no state.json either, an empty store is made (a first start).</item>
    /// <item>Anything that cannot be done leaves this start in JSON mode (no store; state.json saved as before), and the next
    /// start tries again. A state.json that is there but gives nothing usable never becomes a store.</item>
    /// </list>
    /// </summary>
    /// <param name="profileDir">The profile folder (state.json's shadow lives under it).</param>
    /// <param name="stateFile">state.json's full path; the store is state.db beside it.</param>
    /// <returns>The state and the store (MessagingStateStoreLoad).</returns>
    /// <exception cref="std::bad_alloc">The state could not be built.</exception>
    /// <remarks>Runs once per bot start, off the UI thread (the store's quick check reads every page: milliseconds at 1 MB).</remarks>
    MessagingStateStoreLoad LoadMessagingStateStoreIn(const std::wstring& profileDir, const std::wstring& stateFile);

    // ===== what the service needs from the app ================================================

    // Each member may be empty (the test harness): the service then answers "not available".
    struct ServiceHooks
    {
        // A window-hosted action on a session's tab: "start" (start a dormant tab's claude in place, no
        // focus), "screen" (reply with the terminal's visible text), "markunread", "refresh-tags" (repaint
        // the tab's tag badges after a remote tag edit), "refresh-favorite", and §21.34's "menu-screen"
        // (the terminal's last rows, for the dialog a delivered /add-dir opened) and "menu-answer" (press
        // that dialog's option — only after the screen shows it: TuiMenus.h DecideMenuAnswer; its reply is
        // MenuAnswerResultWord), §21.41's "press-esc" (ONE Esc into the terminal: DecideRemoteEsc, replied as a
        // RemoteEscResultWord) and "deactivate" (park the tab: DecideRemotePark, its argument "cut-off-turn" only after
        // the user's "Park now", replied as a RemoteParkResultWord — MessagingSessionControl.h), and §21.47's
        // "press-enter" (ONE Enter, pressed only on a prompt in the box and read back: DecideRemoteEnter, replied in
        // BuildRemoteEnterReply's format up to kRemoteEnterVerifyMs after the request — MessagingEnter.h). `reply` is called by
        // the hosting window with the action's text answer (may be empty); a window that does not host the session
        // calls nothing — so a request that needs an answer guards for none coming (SessionActionAnswer).
        std::function<void(const std::wstring& sessionId, const std::wstring& action, const std::wstring& arg, std::function<void(std::wstring)> reply)> sessionAction;
        // Open a session into a tab in the most recently active window (RemoteLaunch.h): true when a window took the request.
        // §21.23: a host that sets launchAnswered (below) may leave this empty — the service's constructor then builds it on top
        // of launchAnswered (answers dropped), for the code that only asks whether launching is available. The service's own
        // launches go through _askLaunch, which uses launchAnswered whenever it is set, so their answers reach the service.
        std::function<bool(const RemoteLaunchRequest&)> launch;
        // §21.23: the ANSWERED launch (Engine.h RequestLaunchInWindow): true when a window took the request — the reply then
        // comes exactly once, from any thread, possibly before this returns, with the session the tab hosts or why nothing
        // opened; false when no window could take it (no reply follows).
        std::function<bool(const RemoteLaunchRequest&, RemoteLaunchReply)> launchAnswered;
        // The existing cross-window seams: restart a session's connection in place; park its tab.
        // HOOKS.md "Interrupted turns": restartSession carries the topic's answer to "continue the turn you interrupted?"
        // (Uninterrupt / KeepInterrupted) or to "restart interrupted or uninterrupted?" (StopContinuedTurn / LetTurnContinue),
        // and KeepInterrupted for every restart that asks nothing (a running turn cut off with the switch off, an errored
        // session reactivated), so the PC never shows a dialog for a restart the phone asked for.
        std::function<void(const std::wstring& sessionId, RestartTurnChoice turnChoice)> restartSession;
        std::function<void(const std::wstring& sessionId)> deactivateSession;
        // The app's version word for the start note and the run marker (§21.18): "0.6.8.21", "dev 0.0.1.28", "portable
        // 0.7.9.0" (MessagingStartNote.h FormatAppVersionWord; Engine.cpp reads the package identity or the portable stamp).
        // Asked once per start of the bot. Empty, or "", = the note shows no version and the marker carries none.
        std::function<std::wstring()> versionWord;
        // How many open windows have not finished their first-layout restore (Engine::WindowsStillRestoring).
        // While it is above 0, a session that reads live=false may only be waiting for its tab to be re-homed,
        // so the service holds its "closed" topic deletes (the START-UP HOLD, §21.4). Empty = 0.
        std::function<size_t()> windowsRestoring;
        // PERSISTENCE.md §16: whether a live window HOLDS a saved tab of the session — a ref its restore could not bring back
        // (Claude Code not found at this start, a preset that cannot launch) and keeps in its record (Engine::
        // IsSessionHeldByAWindow). Such a session reads live=false only because its tab could not be made, so its "closed"
        // topic delete is held for as long as a window holds the ref: deleteForumTopic would take the topic's whole history.
        // Called on the service's tick thread; must not throw (the service also contains a throw). Empty = nothing is held.
        std::function<bool(const std::wstring& sessionId)> sessionHeld;
        // §21.25: every window's tab strip (Engine.h CollectWindowCensus), waiting at most `timeoutMs` for the slowest window —
        // the new-thread wizard's window step (each window's tab count, newest tab and titles). It BLOCKS until every window
        // answered or the time is up, and must never run on a window's UI thread: the service calls it on a worker thread of
        // its own. Empty = no window step (the launch goes to the engine's choice of window).
        std::function<std::vector<WindowCensus>(uint32_t timeoutMs)> windowCensus;
        // POWERSHELL7.md: why NO session can start on the PC at the moment (it has no PowerShell 7), as whole sentences for a topic;
        // "" = they can. Asked before every start the bot makes (_folderMissingNote), on its own threads. Empty = never blocked.
        std::function<std::wstring()> startBlocked;
        // §21.40: the native claude.exe the engine launches sessions with (Engine::claudeExePath; "" = Claude Code not found), for
        // /status's account and plan usage, which Claude Code prints itself (ClaudeStatusProbe). Called on the poll thread when a
        // report starts (_startClaudeStatusReport hands the path to the report's worker), and (§21.43) on the voice thread for
        // each voice note, whose correction runs it (VoiceCorrect.h). Empty = /status reports no account and no usage ("Claude
        // Code was not found on this PC"), and voice notes go uncorrected.
        std::function<std::wstring()> claudeExe;
    };

    // ===== the service ========================================================================

    // A TapReleaseSink (§21.28) too: a tapped button's last hold tells the service, which then queues the tap's answer
    // (OnTapHoldsGone, private — only a TapHold calls it, through the interface).
    class MessagingService : public std::enable_shared_from_this<MessagingService>, public TapReleaseSink
    {
        /// <summary>
        /// §21.67: the m5 suite's way in (tests/messaging_test_peer.h defines it; no other program does): the card's path from a
        /// change to the outbox and back from the answer runs there without threads, clocks or a network, and so does the voice2text
        /// topic's (§21.66) from a transcript, a tap or a refusal to the message Telegram gets.
        /// </summary>
        friend struct MessagingServiceTestPeer;

    public:
        /// <summary>Creates the service stopped. Apply() starts it when the settings ask for it.</summary>
        /// <param name="registry">The fleet (the topics' input, the queue the prompts go into).</param>
        /// <param name="scheduler">The runner (Pause all, the advance request after a queued prompt).</param>
        /// <param name="profileDir">The active profile: the state file lives in <profile>\messaging\telegram\.</param>
        /// <param name="hooks">The window-hosted seams (ServiceHooks); members may be empty.</param>
        /// <exception cref="std::bad_alloc">If the state cannot be allocated.</exception>
        MessagingService(std::shared_ptr<SessionRegistry> registry, std::shared_ptr<Scheduler> scheduler, std::wstring profileDir, ServiceHooks hooks);
        /// <summary>Stop(). Never throws.</summary>
        ~MessagingService();
        MessagingService(const MessagingService&) = delete;
        MessagingService& operator=(const MessagingService&) = delete;

        /// <summary>
        /// Applies the settings: messagingEnabled with a stored token and a paired owner starts the three
        /// threads (idempotent); disabled, or no token, or no owner stops them. The idle grace and the
        /// Search thinking level apply from the next tick / the next Search process. Called at engine init
        /// and on every Settings save. Never throws: a thread that cannot start is logged and the status
        /// says so.
        /// </summary>
        /// <param name="settings">The settings to apply.</param>
        void Apply(const AppSettings& settings) noexcept;

        /// <summary>
        /// Stops the threads and the long poll (TelegramApi::Abort), flushes nothing that is still queued
        /// (the outbox is in memory; Telegram keeps the user's side 24 h). Idempotent. Never throws.
        /// </summary>
        void Stop() noexcept;

        /// <summary>Is the connector running (threads up)? Any thread.</summary>
        bool Running() const noexcept;

        /// <summary>
        /// The app is closing: its LAST window just closed (Engine.cpp, UnregisterLiveWindowIn). Writes
        /// &lt;profile&gt;\messaging\run.closed with the time, so the next start's note says the run CLOSED instead of "did not
        /// close normally" (MessagingStartNote.h, §21.18). The app ends with TerminateProcess and the engine is never
        /// destroyed, so Stop() never runs at a quit: this is the only moment a clean end can be recorded. A stamp written
        /// while the app goes on (a window set that was empty for a moment) is outdated by the next minute's marker write
        /// and then proves nothing (StartNoteRunClosedCleanly). Does nothing while the bot is not running — there is no
        /// marker of this run for the stamp to be compared with. From the stamp on, the tick does not rewrite the run marker
        /// for kAppClosingMarkerHoldMs (Messaging.cpp): a marker written between the stamp and the process's end would make
        /// a clean quit read as a crash. It then FLUSHES the state file (_saveStateIfDirty, forced): the mirror's progress is
        /// saved only every kStateProgressSaveGapMs, and the next start re-reads every transcript from the saved cursors, so
        /// a cursor lost at a quit would post up to that many seconds of messages twice. Any thread. It runs under the
        /// engine's window mutex, so it never waits for a service lock WITHOUT A BOUND: the flush waits at most
        /// kAppCloseSaveLockWaitMs (250 ms) for each of `_stateSaveMtx` and `_mtx` and is skipped, with a log line, when one
        /// stays held that long; the save itself (serialize + write + flush, tens of ms with 441 topics) runs on the
        /// caller's thread. Never throws: a failed write is logged, and the next note then reads the end as unexpected — the
        /// safe side, since a false "it closed" would hide a crash.
        /// </summary>
        void NoteAppClosing() noexcept;

        /// <summary>
        /// One line for the Settings cog: connected as @bot with N topics, waiting for Threaded Mode, no
        /// token, nobody paired, stopped because another instance polls the bot, … Any thread.
        /// </summary>
        /// <returns>The status text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
        std::wstring StatusText() const;

        /// <summary>
        /// §21.32.4: one line for the cog's FILE LINKS section — off, serving on a port as a station with the links' base and
        /// the linked-file counts, or why the server is not running (a port in use, no secret). Any thread.
        /// </summary>
        /// <returns>The status text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be built.</exception>
        std::wstring FileLinksStatusText() const;

        /// <summary>
        /// §21.32.4: the Windows Credential Manager target of the install's file-link SECRET (the session keys' eight initial
        /// words): "Agentmaster:messaging:telegram-filelinks:&lt;profile folder leaf&gt;". Per profile, like the bot token, so the
        /// release and dev installs never share keys. Deleting the credential makes a new secret at the next start — every
        /// link the bot ever posted then stops working.
        /// </summary>
        /// <param name="profileDir">The profile folder.</param>
        /// <returns>The target name.</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be built.</exception>
        static std::wstring FileLinksCredentialTarget(std::wstring_view profileDir);

        /// <summary>
        /// Sets the factory that makes the Search topic's agent on first use. Called once at engine init by
        /// the app layer (the harness never sets one: the Search topic then says search is not available).
        /// </summary>
        /// <param name="factory">The factory; an empty one removes the current factory.</param>
        void SetSearchFactory(SearchBridgeFactory factory) noexcept;

        /// <summary>
        /// §21.43 (VOICE.md §6): sets the factory of the VOICE NOTES' transcriber (the app's VoiceTranscriber: the session
        /// vocabulary, the engine, the dictionary pass). Called once at engine init by the app layer, BEFORE the first Apply; the
        /// harness sets a fake one or none — with none, a voice note in a topic is answered "voice notes are not available in
        /// this build" and nothing is queued. The transcriber is made at the bot's start and lives until its stop.
        /// </summary>
        /// <param name="factory">The factory; an empty one removes the current factory (from the next start on).</param>
        void SetVoiceFactory(Voice::VoiceBridgeFactory factory) noexcept;

        /// <summary>
        /// §21.43: the voice notes' status line for the cog (the engine, whether its worker runs, the last failure), or "Voice
        /// notes: off" / "…: not available in this build". Any thread. Never throws.
        /// </summary>
        /// <returns>The line.</returns>
        std::wstring VoiceStatusLine() const noexcept;

        /// <summary>
        /// §21.25: sets the source of the launch-model menu the new-thread wizard's model step lists (LaunchMenuSource). Called once
        /// at engine init by the app layer (the harness never sets one: the step then offers Default and a typed model id only).
        /// Any thread. Never throws: a failed store is logged, and the step goes on without the menu.
        /// </summary>
        /// <param name="source">The source; an empty one removes the current source.</param>
        void SetLaunchMenuSource(LaunchMenuSource source) noexcept;

        /// <summary>
        /// §21.30: hands the service the process's QUESTION registry (Engine.cpp, before the first Apply) — the open AskUserQuestion
        /// dialogs whose question hook waits on the ask pipe for an answer. The service wakes its tick on every change of the
        /// registry (its listener), and while the bot runs it is the registry's ACCEPTOR: a question of a live Claude session of
        /// the fleet is taken, shown in the session's topic as a QUESTION CARD and answered from it; while the bot is off every
        /// question is refused at once and stays with the PC. Without a registry (the m5 harness) a question is posted show-only,
        /// as before. Any thread; call it once. Never throws: a failure is logged, and the questions then stay with the PC.
        /// </summary>
        /// <param name="registry">The registry (null removes the current one: its listener and acceptor are cleared).</param>
        void SetAskRegistry(std::shared_ptr<AskRegistry> registry) noexcept;

        // ----- the bot token (Windows Credential Manager; never in a profile file — M4) -----

        /// <summary>The Credential Manager target of a profile's bot token: "Agentmaster:messaging:telegram:<leaf>".</summary>
        /// <param name="profileDir">The profile directory; its last path segment is the key (two installs never share a bot).</param>
        /// <returns>The target name.</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
        static std::wstring TokenCredentialTarget(std::wstring_view profileDir);
        /// <summary>Reads the stored token.</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <returns>The token, or "" when none is stored or Credential Manager refused the read.</returns>
        static std::wstring ReadStoredToken(std::wstring_view profileDir) noexcept;
        /// <summary>Stores (replaces) the token. The cog's Save calls it with a typed token.</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <param name="token">The token; whitespace trimmed; an empty token is refused (use ClearToken).</param>
        /// <returns>True on success; false (logged) when Credential Manager refused.</returns>
        static bool StoreToken(std::wstring_view profileDir, std::wstring_view token) noexcept;
        /// <summary>Removes the stored token (the cog's "Forget token").</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <returns>True when removed or absent; false (logged) on a refusal.</returns>
        static bool ClearToken(std::wstring_view profileDir) noexcept;

        // ----- the SECRETARY bot's token (§21.11; optional; Credential Manager like the topics bot's) -----
        // A second bot, connected to the user's account under Telegram → Settings → Chat Automation, sends the user's
        // turns into the topics bot's chat AS THE USER. Telegram documents exactly this ("a bot connected to a business
        // account … can send messages to other bots used by that business account"; the sending bot needs Bot-to-Bot
        // Communication Mode); a bot posting into its OWN chat on the user's behalf is not documented.

        /// <summary>The Credential Manager target of a profile's secretary bot token: "Agentmaster:messaging:telegram-secretary:&lt;leaf&gt;".</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <returns>The target name.</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be allocated.</exception>
        static std::wstring SecretaryTokenCredentialTarget(std::wstring_view profileDir);
        /// <summary>Reads the stored secretary bot token.</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <returns>The token, or "" when none is stored or Credential Manager refused the read.</returns>
        static std::wstring ReadStoredSecretaryToken(std::wstring_view profileDir) noexcept;
        /// <summary>Stores (replaces) the secretary bot token; a running service restarts its bots at the next Apply.</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <param name="token">The token; whitespace trimmed; an empty token is refused (use ClearSecretaryToken).</param>
        /// <returns>True on success; false (logged) when Credential Manager refused.</returns>
        static bool StoreSecretaryToken(std::wstring_view profileDir, std::wstring_view token) noexcept;
        /// <summary>Removes the stored secretary bot token (the cog's "Forget").</summary>
        /// <param name="profileDir">The profile directory.</param>
        /// <returns>True when removed or absent; false (logged) on a refusal.</returns>
        static bool ClearSecretaryToken(std::wstring_view profileDir) noexcept;

        // The result of a getMe probe (the cog's "Check bot" button, and the service's own start).
        struct BotCheck
        {
            bool ok{ false };
            std::wstring username; // "@ExampleFirstBot"
            bool topicsEnabled{ false }; // User.has_topics_enabled — Threaded Mode on in @BotFather
            bool usersMayCreateTopics{ false }; // User.allows_users_to_create_topics
            std::wstring error; // when !ok
        };
        /// <summary>Calls getMe with a token (a bounded network round trip — call it off the UI thread).</summary>
        /// <param name="token">The token to check.</param>
        /// <returns>The bot's facts, or an error text.</returns>
        static BotCheck CheckBot(std::wstring_view token) noexcept;

    private:
        // ----- lifecycle (Messaging.cpp) -----
        /// <summary>
        /// Starts the bot with `token`: the client(s), the one-poller mutex, the state file, every run-time table cleared or restored
        /// (§21.28: the last run's tapped buttons are marked answered and forgotten — Telegram stopped waiting for them long ago),
        /// the registry observer, then the poll, send and tick threads (and the secretary's poll thread). Never throws: a failure
        /// is logged and the status line says the bot failed to start.
        /// </summary>
        /// <param name="token">The bot token (from Credential Manager).</param>
        void _start(std::wstring token) noexcept;
        void _pollLoop() noexcept;
        /// <summary>
        /// The SECRETARY bot's poll loop (§21.11; its own thread, only when a secretary token is stored): getMe once (the
        /// bot's id — update ids are per bot — and whether Secretary Mode is on for it), then getUpdates for
        /// `business_connection` ONLY (allowed_updates: a business bot would otherwise get every message of the chats it
        /// may access). Each connection update goes to _handleBusinessConnection as the secretary's. A 401 or a 409 ends the
        /// loop (logged; secretary sends stay off). Never throws (Rule #18 inside).
        /// </summary>
        void _secretaryPollLoop() noexcept;
        /// <summary>
        /// The SEND thread: one outbox item per pass, by priority then sequence, paced to the chat's ~1 call/s (kSendGapMs; history
        /// slower, within kHistoryCallsPerMinute), a long 429 parking only its method; the item's `onDone` runs after the call.
        /// §21.28: each pass first queues the answers of the tapped buttons that are due (_answerDueTaps), and an item's callback
        /// runs inside a TapScope of the item's holds, which go with the item at the end of the pass. Never throws (Rule #18
        /// inside: a failed pass is logged and the loop goes on after 0.5 s).
        /// </summary>
        void _sendLoop() noexcept;
        void _tickLoop() noexcept;
        /// <summary>
        /// §21.23: hands `req` to a window (the host's launchAnswered, else its unanswered launch) under `token`, the key its
        /// ANSWER comes back with (_onLaunchAnswered → _settleLaunchAnswers): the caller records its revive or bind with that
        /// token BEFORE it asks, because the answer may come back from another thread before this returns. Takes no lock, and
        /// the answer takes only the answer queue's own; the caller must not hold `_mtx` (no caller does).
        /// </summary>
        /// <param name="req">What to open.</param>
        /// <param name="token">The key the caller recorded its revive or bind under (from _launchTokenSeq).</param>
        /// <returns>True when a window took the request (an answer follows when the host answers); false when none could, or
        /// the host has no launch at all.</returns>
        /// <exception cref="std::bad_alloc">If the request or the reply cannot be copied.</exception>
        bool _askLaunch(const RemoteLaunchRequest& req, uint64_t token);
        /// <summary>
        /// §21.23: a window's answer to the launch recorded under `token` — queued for the tick (_launchAnswers, behind its own
        /// leaf lock) and the tick woken, nothing more: this runs on whichever thread the answer comes from (the window's UI
        /// thread, or the engine's when the window dropped the request), possibly inside _askLaunch's own call. Never throws
        /// (Rule #18 inside: a lost answer leaves the revive or bind to its timeout).
        /// </summary>
        /// <param name="token">The launch's key.</param>
        /// <param name="outcome">The window's answer (RemoteLaunch.h).</param>
        void _onLaunchAnswered(uint64_t token, const RemoteLaunchOutcome& outcome) noexcept;
        /// <summary>
        /// §21.23, tick thread, at the top of every tick: applies the queued launch answers. A new thread's bind that the window
        /// opened is marked answered (the tick binds it once its session is live, _adoptBoundThreads); a refused one leaves at
        /// once — its thread goes back to its folder picker with the messages it held, and the thread is told why. A revive is
        /// told the session the window opened (_sweepRevives settles on exactly that one); a refused revive leaves, and its
        /// thread is told why — after _requestLaunch's own "… into a tab…" line (Revive::announced), so the two never swap
        /// places. Never throws (Rule #18 inside). §21.28: a refusal's notice (and the wizard posted after it) goes inside a scope
        /// of the launch's tap holds — the revive's, or the new thread's (`_bindTapHolds`) — so it answers the tapped button; a new
        /// thread's opened tab lets its holds go, and a revive's are kept for its "Opened …" line.
        /// </summary>
        void _settleLaunchAnswers() noexcept;
        /// <summary>
        /// §21.23, tick thread, once per tick: the revives that waited longer than kRemoteLaunchTimeoutMs leave, each with a line
        /// in its thread — the PC never answered, or the session it opened never came up. Before §21.23 _sweepRevives dropped
        /// them without a word. Never throws (Rule #18 inside).
        /// </summary>
        void _expireRevives() noexcept;
        void _onRegistryNotify(const SessionInfo& s) noexcept;
        void _setStatus(std::wstring text);
        void _log(const std::wstring& line) const noexcept;
        int64_t _nowMs() const noexcept;

        // ----- the state file -----
        /// <summary>
        /// Reads state.json (or its backup state.json.prev when state.json is torn) into `_state` at a bot start, and records the
        /// bytes it read as the file's content (`_lastSavedStateBytes`), so the first save of an unchanged state writes nothing.
        /// </summary>
        /// <remarks>Clears both dirty flags and the backup's refresh stamp (the first save of this start refreshes the backup), and
        /// records whether state.json itself was readable (`_stateFileReadable`: a torn or unknown file is never copied over the
        /// backup).</remarks>
        /// <exception cref="std::bad_alloc">On allocation failure; `_state` is then left as it was.</exception>
        void _loadState();
        /// <summary>
        /// Saves the state file when a save is DUE (StateSaveDue): a structural change within kStateSaveGapMs, the live mirror's
        /// progress alone within kStateProgressSaveGapMs. The file is serialized whole; bytes equal to the last write are not
        /// written at all (no copy, no write, no flush), and the backup copy is refreshed at most once a minute
        /// (StatePrevCopyDue), never from a state.json this run could not read. A failed write marks the state dirty again for
        /// the next tick.
        /// </summary>
        /// <remarks>
        /// Saves are serialized by `_stateSaveMtx`, taken BEFORE `_mtx` (lock order: `_stateSaveMtx` → `_mtx`); a caller must
        /// hold neither. With a `lockWaitMs` of 0 or more (the app-close flush, NoteAppClosing, which runs under the engine's
        /// window mutex) each lock is waited for at most that long, and the save is skipped (logged) when one stays held, so the
        /// caller never depends on a bot thread making progress.
        /// </remarks>
        /// <param name="force">Save now whatever the gaps, if anything is dirty (Stop, the recreation's orphan list, the app's close).</param>
        /// <param name="lockWaitMs">The longest wait for each lock in milliseconds; negative (the default) = wait as long as it takes.</param>
        /// <exception cref="std::bad_alloc">Serializing may fail to allocate; the dirty flags are then already cleared and the next
        /// change sets them again (the file on disk is untouched).</exception>
        /// <exception cref="std::system_error">From std::unique_lock on a lock failure the OS reports (not expected).</exception>
        void _saveStateIfDirty(bool force, int64_t lockWaitMs = -1);
        /// <summary>
        /// Writes the state document as state.json, the guarded way: the file's residue (PERSISTENCE.md §17) and the writer stamp,
        /// the no-op gate (bytes equal to the last write are not written), the backup copy at most once a minute, the state-file
        /// guard, the atomic write, the shadow. JSON mode's save, and the store's EXPORT (§21.64: the file an older build reads).
        /// Caller holds `_stateSaveMtx`.
        /// </summary>
        /// <param name="doc">The document (consumed).</param>
        /// <param name="now">The save's wall clock (the backup copy's gap).</param>
        /// <param name="lockWaitMs">The longest wait for `_mtx` when a failure marks the state dirty again (as _saveStateIfDirty).</param>
        /// <param name="markDirtyOnFailure">True in JSON mode: a failed write marks the state dirty, so the next tick tries again.
        /// False for the export: the store already holds the state, and the export stays due.</param>
        /// <returns>True when state.json now holds the document (written, or already holding exactly these bytes).</returns>
        /// <exception cref="std::bad_alloc">Serializing may fail to allocate (the file on disk is then untouched).</exception>
        bool _writeStateJson(json::Value doc, int64_t now, int64_t lockWaitMs, bool markDirtyOnFailure);

        // ----- the outbox -----
        /// <summary>
        /// §21.12: a turn's PROMPT message as its send answers it — the bot's prompt line (its id from sendMessage, `botLine`
        /// true: its status is an edit of the line), or the user's own message (a prompt sent from the phone: its id is known
        /// at once; one sent as the user by the secretary bot: its id in THIS bot's view comes with the echo, matched by
        /// `echoHash`; `botLine` false: its status is a reaction). An OBJECT shared by the mirror, the send's callback and the
        /// final reply's pre-send hook: the tick works on a COPY of a session's mirror and writes it back, so a field written
        /// by a callback meanwhile would be lost — an object behind a shared pointer is the same in both copies. 0 = not known.
        /// </summary>
        struct PromptRef
        {
            std::atomic<int64_t> id{ 0 };
            std::atomic<bool> botLine{ false };
            std::atomic<uint32_t> echoHash{ 0 };
        };
        /// <summary>
        /// Points `params` at the turn's prompt (reply_parameters, allow_sending_without_reply) when its message id is known by
        /// now and the item names no other reply; otherwise leaves it (the reply goes without a quote). The outbox's pre-send
        /// hook of a final reply (OutItem::beforeSend).
        /// </summary>
        static void _applyReplyRef(json::Value& params, const PromptRef& ref);
        struct OutItem
        {
            SendPriority prio{ SendPriority::New };
            uint64_t seq{ 0 };
            std::wstring key; // non-empty: a newer item with the same key replaces this one (edits)
            std::wstring method;
            json::Value params;
            bool document{ false };
            std::wstring fileName;
            std::string fileBytes;
            bool paced{ true }; // counts against the one-message-per-second budget
            std::function<void(const TgResult&)> onDone; // called on the send thread (may be empty)
            /// <summary>
            /// The order WITHIN one sequence number (the outbox serves by priority, then seq, then subSeq): the chunks of
            /// one message share its seq, and a chunk's fallback (a refused rich part sent again as HTML, a refused HTML
            /// sent again as plain text) takes the slot right after the refused one — so a fallback lands where the
            /// refused message would have, never after the next message.
            /// </summary>
            uint32_t subSeq{ 0 };
            /// <summary>Sent with the SECRETARY bot's client (§21.11): a send as the user through its business connection.</summary>
            bool asSecretary{ false };
            /// <summary>
            /// §21.24: with `document`, the file goes up as a PHOTO (sendPhoto, the multipart field "photo") instead of a document:
            /// the card's 🖼 Screen Image, which the apps show inline and zoomable. Telegram recompresses a photo, so a refused
            /// photo is sent again as a document by the item's onDone (_sendPhoto).
            /// </summary>
            bool photo{ false };
            /// <summary>
            /// §21.42: non-empty = `method` goes as a MULTIPART call (TelegramApi::CallWithFile) with `fileBytes` attached as the part
            /// of this name, which the parameters refer to as "attach://&lt;name&gt;": a rich card post or edit that uploads its new
            /// screenshot ("screen", image/png). Every parameter then goes as a form field (rich_message and reply_markup as their
            /// JSON). Empty = a JSON call (or `document`'s upload). The census counts the item under `method`.
            /// </summary>
            std::wstring uploadField;
            /// <summary>
            /// Called on the send thread right before the call (may be empty): a final reply sets its reply_parameters here, from
            /// the turn's PromptRef — its prompt was queued before it and has answered with its id by the time this item goes
            /// (the send loop makes one call at a time, in order; §21.12).
            /// </summary>
            std::function<void(json::Value&)> beforeSend;
            /// <summary>
            /// §21.28: the tapped buttons whose ANSWER waits for this call — one hold per tap whose handler (or one of its
            /// continuations) queued the item inside its tap scope (_enqueue adds them). The send loop runs `onDone` inside a scope
            /// of these holds, so what the callback queues in turn holds them too, and drops them with the item after the
            /// callback: the last hold of a tap to go lets its answer go. A newer item that replaces this one by its key takes them
            /// over (it carries the change the tap waits for); an item dropped from the outbox lets them go at once.
            /// </summary>
            std::vector<TapHoldRef> tapHolds;
            /// <summary>
            /// §21.50, the DURABLE OUTBOX: the caller's say over the item's class — -1 (the default) lets _enqueue decide by the rule
            /// (OutboxItemIsDurable: a plain post of the conversation), 0 never journals it (a chunk or fallback of a KEYED message: a
            /// card's pieces must not come back after a restart without the card's own bookkeeping), 1 always does.
            /// </summary>
            int durability{ -1 };
            /// <summary>§21.50: decided by _enqueue — the item is journaled (when the journal is open), recovered at every start and
            /// retried until Telegram takes or refuses it. A ⚠ footgun to set by hand: use `durability`.</summary>
            bool durable{ false };
            /// <summary>§21.50: how a transient failure (a 5xx, no answer) is retried (OutboxRetryFor), decided by _enqueue.</summary>
            OutboxRetry retry{ OutboxRetry::Never };
            /// <summary>§21.50: the item's id in the outbox journal (0 = not journaled: not durable, or the journal is closed or a
            /// write failed). Every later record about the item (try / ok / retry / drop) names it.</summary>
            uint64_t journalId{ 0 };
            /// <summary>§21.50: transient failures so far — the back-off's step (OutboxBackoffMs) and the Bounded policy's count.</summary>
            uint32_t attempts{ 0 };
            /// <summary>§21.50: the back-off holds the item until this GetTickCount64 ms (0 = it may go now). While it waits, the later
            /// posts of its thread wait behind it (OutboxLaneBlocks): a reply never lands above its prompt.</summary>
            int64_t notBeforeMs{ 0 };
            /// <summary>§21.50: queued by the live MIRROR's pass (the transcript's content, set by _enqueue from the tick's mirror scope):
            /// a topic made again replays its whole history (§21.9), so such an item is dropped there instead of moved.</summary>
            bool fromMirror{ false };
            /// <summary>§21.50: came back from the journal at this start. It has no callback (`onDone`, `beforeSend` and the fallback
            /// lambdas died with the last run), so the send loop applies its fallback itself (`fallbackHtml`, the plain-text rule).</summary>
            bool recovered{ false };
            /// <summary>§21.50: a RICH message's classic HTML form ("" = none): journaled as the put's `fb`, so a recovered rich message
            /// Telegram refuses goes as this HTML in its place, as its lost callback would have sent it.</summary>
            std::wstring fallbackHtml;
            /// <summary>§21.50: when it was queued (Unix ms; _enqueue stamps it): the census's oldest age, the journal's `at`.</summary>
            int64_t queuedWallMs{ 0 };
        };
        /// <summary>
        /// The Bot API method an outbox item calls, as the traffic census and the flood parking name it: "sendDocument" for a
        /// document upload (its `method` field is not what goes on the wire), else the item's `method`.
        /// </summary>
        /// <param name="item">The outbox item.</param>
        /// <returns>The method name.</returns>
        /// <exception cref="std::bad_alloc">If the name cannot be copied.</exception>
        static std::wstring _outItemMethod(const OutItem& item)
        {
            return item.document ? std::wstring{ item.photo ? L"sendPhoto" : L"sendDocument" } : item.method;
        }
        /// <summary>
        /// Queues an item; an item with no seq yet (0) gets the next one, an item that carries one keeps it (a fallback, a chunk).
        /// A queued item with the same non-empty key is replaced. §21.67: an EDIT that replaces a queued edit takes its place in the
        /// order and the better of their two priorities - it is the same call with a newer text. At the back of the queue instead,
        /// a card that changed every few seconds never got its turn behind a long backlog, and a tapped button's edit fell from an
        /// answer's priority to a card's when the next change replaced it. §21.28: inside a TapScope (a tapped button's handler or a
        /// continuation of its work) the item also gets one hold per tap in scope — the tap's answer then waits until Telegram has
        /// answered this call — and a replaced item hands its holds to its replacement; an answerCallbackQuery item never holds.
        /// </summary>
        /// <param name="item">The item (moved in).</param>
        /// <exception cref="std::bad_alloc">If the item, its holds or the outbox cannot grow (a hold made so far goes, which may
        /// answer a tap early, never late).</exception>
        void _enqueue(OutItem item);
        /// <summary>
        /// §21.67: runs an item's callback with Telegram's answer, or with the last gate's when the call was not worth making. What the
        /// callback queues holds the item's tapped buttons (§21.28); the item's own holds go when it does. Send thread. Never
        /// throws: a throwing callback is logged (Rule #18), and what it would have recorded is found again by its own state machine.
        /// </summary>
        /// <param name="item">The answered item.</param>
        /// <param name="r">The answer.</param>
        void _answerItem(OutItem& item, const TgResult& r) noexcept;
        /// <summary>
        /// §21.67, the LAST GATE's question: does this item only ask for what its message shows already (ShownEdits)? Asked right
        /// before the call, after a late render (OutItem::beforeSend) had its say. Send thread; takes `_mtx`.
        /// </summary>
        /// <param name="item">The item about to go.</param>
        /// <param name="print">Out: the edit's print, for _noteEditAnswered; nullopt for anything the gate does not watch - a post, a
        /// delete, an edit that uploads a file (its bytes are no part of its parameters), a send of the secretary bot.</param>
        /// <returns>True when the call would change nothing: the item is answered "message is not modified" instead.</returns>
        /// <remarks>Never throws: a print that cannot be made is no print, and the edit simply goes.</remarks>
        bool _editChangesNothing(const OutItem& item, std::optional<uint64_t>& print) noexcept;
        /// <summary>
        /// §21.67: what Telegram's answer to an edit says about its message: shown (taken, or "not modified"), or not certain any more
        /// (every other answer but a 429, which leaves the message as it was). Send thread; takes `_mtx`. Never throws: a print that
        /// cannot be kept is forgotten.
        /// </summary>
        /// <param name="item">The item that went.</param>
        /// <param name="print">The print _editChangesNothing gave; nullopt forgets the message when the item was an edit.</param>
        /// <param name="r">The answer.</param>
        void _noteEditAnswered(const OutItem& item, const std::optional<uint64_t>& print, const TgResult& r) noexcept;
        /// <summary>
        /// §21.67: makes what is queued for a topic go FIRST, in its order: every post into the thread, and the delete of a card its
        /// session replaced. A ring (a card re-posted with sound) and a turn's reply go at the head of the queue, so what the topic
        /// was told before them must be lifted too, or it would land below them. A history replay is left alone: it is hundreds of
        /// messages, and it waits for everyone by design.
        /// </summary>
        /// <param name="sessionId">The topic's session (its replaced card's delete).</param>
        /// <param name="threadId">The topic's thread; 0 does nothing.</param>
        /// <exception cref="std::bad_alloc">If a key cannot be built (nothing was lifted then).</exception>
        void _liftThreadPosts(const std::wstring& sessionId, int64_t threadId);
        /// <summary>The next outbox sequence number (for a message whose parts and fallbacks must keep one place). Takes `_mtx`.</summary>
        uint64_t _takeOutSeq();

        // ----- §21.50: the DURABLE OUTBOX (MessagingOutbox.h, MessagingOutboxJournal.h, doc/agentmaster/MESSAGING_OUTBOX.md) -----

        /// <summary>
        /// The facts an item's class is decided by (OutboxItemFacts): its method as the census names it, its key, history, the
        /// secretary's client, a send as the user (business_connection_id), an upload, buttons (reply_markup).
        /// </summary>
        /// <param name="item">The item.</param>
        /// <param name="method">Receives the method name the facts' view points into (keep it alive while the facts are used).</param>
        /// <returns>The facts.</returns>
        /// <exception cref="std::bad_alloc">If the method name cannot be copied.</exception>
        static OutboxItemFacts _outboxFactsOf(const OutItem& item, std::wstring& method);
        /// <summary>The journal's view of an item (its put): ids, order keys, method, parameters, fallback, mirror mark, age.</summary>
        /// <param name="item">A journaled item.</param>
        /// <param name="withParams">Copy the parameters too (a deep copy); false when the caller passes them pre-serialized to
        /// OutboxPutLine (_enqueue, under `_mtx`: no needless copy there).</param>
        /// <returns>The put.</returns>
        /// <exception cref="std::bad_alloc">If the parameters or the fallback cannot be copied.</exception>
        static OutboxPut _outboxPutOf(const OutItem& item, bool withParams = true);
        /// <summary>
        /// Opens the journal at a start and puts what it still holds back into the queue (MESSAGING_OUTBOX.md §6): the lock,
        /// the fold (a torn tail and damaged lines skipped and counted), the bot and chat check (a journal of another token or
        /// owner is discarded, logged), the items rebuilt (recovered: no callbacks; their back-off and thread redirects kept),
        /// the flood hold restored when it is still ahead, then the journal rewritten compact. Called by _start after the state
        /// file is loaded and the queue cleared, before any thread runs. Without a journal (another process holds its lock, the
        /// disk refuses it) the bot runs as before §21.50 — the queue in memory only — and says so in hooks.log.
        /// </summary>
        /// <param name="botHash">The token's hash (TokenHash): the journal's owner.</param>
        /// <exception cref="std::bad_alloc">If memory runs out (the caller's catch logs it; the bot then starts without a journal).</exception>
        void _outboxRecover(const std::wstring& botHash);
        /// <summary>
        /// Journals that a JOURNALED item leaves the queue unsent (a `drop` line): superseded, its topic deleted, replayed in a
        /// topic made again, given up. Nothing for an item that is not journaled, or while no journal is open. Call with `_mtx`
        /// held (it reads `_journal`; the in-run compaction relies on every append outside the send thread's own being under it).
        /// </summary>
        /// <param name="item">The item.</param>
        /// <param name="why">Why, in words (the journal's `why`).</param>
        void _outboxDropLocked(const OutItem& item, std::wstring_view why) noexcept;
        /// <summary>
        /// Puts an item that was taken out for its call back into the queue (a transient failure's back-off, a held thread, a
        /// short 429), unless a newer item with its key replaced it meanwhile: then it is dropped, handing its tap holds over (the
        /// newer one carries the newer change), and its drop is journaled. Call with `_mtx` held.
        /// </summary>
        /// <param name="item">The item (moved in).</param>
        /// <exception cref="std::bad_alloc">If the queue cannot grow (the item is then lost for this run; its journal line keeps it
        /// for the next start).</exception>
        void _requeueLocked(OutItem&& item);
        /// <summary>
        /// The send thread's journal compaction, between two items (none in flight, so every live journaled item is in the queue):
        /// once the journal passes kOutboxCheckpointBytes it is rewritten with the header, the live items' puts (their current
        /// threads), their back-off and the flood hold. Takes `_mtx` for the rewrite (milliseconds: a few live items).
        /// </summary>
        void _outboxCheckpointIfDue() noexcept;
        /// <summary>
        /// Journals Telegram's flood hold as it stands (`flood`, in wall time), so a restart does not call straight into a hold it
        /// forgot. Call with `_mtx` held, after the parking changed (_parkForFlood).
        /// </summary>
        void _journalFloodLocked() noexcept;
        /// <summary>
        /// A RECOVERED item that Telegram refused for good: its fallback, as its lost callback would have sent it — a rich message
        /// as its classic HTML (`fallbackHtml`), an HTML message whose entities Telegram cannot parse as plain text — in its place
        /// (seq, sub + 1). Send thread.
        /// </summary>
        /// <param name="item">The refused item.</param>
        /// <param name="r">Telegram's refusal.</param>
        /// <returns>True when a fallback was queued (the item is then no dead letter).</returns>
        /// <exception cref="std::bad_alloc">If the fallback cannot be built or queued.</exception>
        bool _queueRecoveredFallback(const OutItem& item, const TgResult& r);
        /// <summary>
        /// The tick's care of the HELD threads (MESSAGING_OUTBOX.md §8): probes the due ones (editForumTopic with the topic's own
        /// name and icon — "exists" also puts a drifted title back in sync; at most two probes a tick, through the call slot like
        /// every topic call), releases a thread that exists, and settles a gone one (_settleGoneThread). Tick thread, after
        /// _syncTopics. Never throws (Rule #18 inside: a failed pass leaves the threads held for the next tick).
        /// </summary>
        void _tendHeldThreads() noexcept;
        /// <summary>
        /// A confirmed-gone thread (§8.3): the first time, its session's record is forgotten (so the topic sync makes the topic
        /// again, with its whole history — §21.9's replay), the queued items that replay re-sends (the mirror's, the history's)
        /// are dropped, and the Search topic's thread is cleared when it was that one (_ensureSearchTopic makes it again). Then,
        /// every tick: once the session's topic has a new thread, the thread is REDIRECTED there (journaled `lane`), every item
        /// still queued for it moves over, a silent note opens the new topic, and its posts go; past kTopicGoneWaitMs with no new
        /// topic (the session went idle or closed) its items are given up — each callback hears the refusal.
        /// </summary>
        /// <param name="threadId">The gone thread.</param>
        void _settleGoneThread(int64_t threadId);
        /// <summary>The census line's outbox part (`outbox(queued=… durable=… waiting=… held=… …)`), read under `_mtx`.</summary>
        /// <returns>The part, with a leading space.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring _outboxCensusText();

        // ----- §21.28: a tapped button's answer, held while its work runs (MessagingTaps.h) -----

        /// <summary>
        /// TapReleaseSink: the last hold of `tap` went (its work is done or dropped), so its answer may go. Queues the tap for the
        /// send loop (`_tapsDue`, under the LEAF lock `_tapMtx`) and wakes it; the answer itself is queued there (_answerDueTaps),
        /// never here — this runs on whatever thread let the hold go, possibly with `_mtx` held (an outbox item dropped under it),
        /// and _enqueue takes `_mtx`. Never throws: a tap that cannot be queued (std::bad_alloc, logged) is answered at its hold's
        /// limit instead, since it is still in `_openTaps`.
        /// </summary>
        /// <param name="tap">The tap whose holds count reached 0.</param>
        void OnTapHoldsGone(const std::shared_ptr<TapAnswer>& tap) noexcept override;
        /// <summary>
        /// One new hold for every unanswered tap of the calling thread's TapScope (HoldTapsOfScope with this service as the sink):
        /// what a continuation captures to finish a tap's work on another thread or later, and what an outbox item queued in a
        /// scope keeps (_enqueue). Empty outside a scope — the fleet's own traffic, nearly every call.
        /// </summary>
        /// <returns>The holds (empty outside a scope).</returns>
        /// <exception cref="std::bad_alloc">If a hold cannot be allocated.</exception>
        std::vector<TapHoldRef> _holdTaps();
        /// <summary>
        /// Keeps the taps of the calling thread's scope waiting for the NEXT change of `sessionId`'s sticky card (CardState::tapHolds):
        /// a tapped 🔄 Restart / ▶ Reactivate / 🔧 Resume or a confirmed restart, park or interrupt — whose work happens in the
        /// window and shows on the card as the new state — and a card refresh that cannot change the card yet. Nothing outside a
        /// scope, and nothing for a session without a topic (no card will change: the tap is answered when its other holds go).
        /// Takes `_mtx`: never call it with `_mtx` held.
        /// </summary>
        /// <param name="sessionId">The session whose card the taps wait for.</param>
        /// <exception cref="std::bad_alloc">If a hold or the stash cannot be allocated.</exception>
        void _awaitCardChange(const std::wstring& sessionId);
        /// <summary>
        /// The send loop's look at the taps, once per pass, before it takes `_mtx`: every tap whose last hold went (`_tapsDue`) and
        /// every open tap past its hold's limit gets its answer queued (_answerTap); answered taps leave `_openTaps`. Send thread.
        /// Never throws (Rule #18 inside: a pass that fails leaves the rest to the next pass, and the buttons to Telegram's limit).
        /// </summary>
        void _answerDueTaps() noexcept;
        /// <summary>
        /// Queues `tap`'s answer (answerCallbackQuery) — once: the first of the last hold's release and the hold's limit claims it
        /// (TapAnswer::TryClaimAnswer), every later call does nothing. It carries the handler's toast, or kTapStillWorkingToast when
        /// the limit answers a tap whose work still runs (TapAnswerText). The answer goes ahead of every other item of its priority
        /// (it is no message of the chat, and the button spins until it lands); a refusal (an answer Telegram found too late) is
        /// logged. One "[msg] tap …" line in hooks.log per tap says how long the button was held and why it stopped. Send thread.
        /// </summary>
        /// <param name="tap">The tap.</param>
        /// <param name="byLimit">True when the hold's limit (kTapAnswerHoldMaxMs) answers it, false when its last hold went.</param>
        /// <param name="nowTickMs">GetTickCount64 now (the log's held time).</param>
        /// <exception cref="std::bad_alloc">If the item or the log line cannot be allocated.</exception>
        void _answerTap(const std::shared_ptr<TapAnswer>& tap, bool byLimit, int64_t nowTickMs);
        /// <summary>
        /// The sendMessage items of one HTML text (chunked at Telegram's limit): the buttons and `onDone` ride the LAST chunk,
        /// the reply reference the first, only the last may ring. Chunk i sorts at (`seq`, `subSeqBase` + 2i); a chunk
        /// Telegram refuses as HTML ("can't parse entities") is sent again as plain text in the slot right after it.
        /// </summary>
        /// <param name="chunkRow">§21.54: the session's title row in its CLASSIC render (_titleRowClassic), for EVERY CHUNK AFTER THE
        /// FIRST — each chunk is a message of its own in the chat's "All" view, and the first one has the row already (the caller put
        /// it in `html`). With a row the chunks are cut that much shorter, so a chunk with its row still fits Telegram's limit.
        /// "" (the default) = the chunks as before (the main view, the directory, a thread that is no session's topic).</param>
        std::vector<OutItem> _htmlItems(int64_t threadId, const std::wstring& html, bool silent, SendPriority prio, const std::wstring& key, json::Value replyMarkup, std::function<void(const TgResult&)> onDone, int64_t replyToMessageId, uint64_t seq, uint32_t subSeqBase, std::shared_ptr<PromptRef> replyRef = nullptr, const std::wstring& chunkRow = {});
        /// <summary>
        /// Posts HTML into a topic (chunked at Telegram's limit; the buttons and `onDone` ride the LAST chunk, the
        /// reply reference the first; a refused HTML is re-sent as plain text). `movesCard` (default) stamps the
        /// topic's `lastPostedMs`, which makes the sticky card re-post itself below the new message; the card's own
        /// posts pass false, or the card would chase itself forever.
        /// </summary>
        /// <param name="replyRef">§21.12: reply to the turn's prompt once its message id is known (the first chunk only;
        /// `replyToMessageId` wins when both are given). May be empty.</param>
        /// <param name="picture">§21.42: the card's screenshot, shown as the rich message's last block (_sendTitledRich). Only the
        /// rich form can carry it: a text that goes classic (rich off, past the rich limit, no title tokens) goes without it.
        /// Null (the default) = no picture.</param>
        /// <param name="addTitleRow">§21.54: true (the default) gives a message in a SESSION'S topic that session's title row as its
        /// first line (WithTopicTitleRow with _titleRowToken: a builder's row marker takes it in place; a text that names its topic
        /// already is left as it is; a thread no session owns gets none). false = the caller placed the row itself in a form the
        /// central step cannot see — the question and /add-dir cards write its CLASSIC render after their header, because they are
        /// edited classic — or wants none; a stray marker still goes either way.</param>
        /// <remarks>
        /// §21.15: a text that names a session carries TITLE TOKENS (TgTitleToken). While title chips are wanted
        /// (_titleChipsWanted) and the rich form fits Telegram's rich limit, it goes as ONE rich message whose titles are chips
        /// (_sendTitledRich); otherwise — and as that message's fallback — its classic render (TgRenderTitleTokensClassic: the
        /// §21.13 squares) goes the HTML way described above. A text without tokens goes the HTML way exactly as before.
        /// §21.54: since every message in a session's topic carries its title row (a token), every such message is TITLED: it goes
        /// rich (chip + ⤴) while chips are wanted, and as HTML (the linked title, every chunk with its row) otherwise.
        /// </remarks>
        void _sendText(int64_t threadId, const std::wstring& html, bool silent, SendPriority prio, const std::wstring& key, json::Value replyMarkup, std::function<void(const TgResult&)> onDone, int64_t replyToMessageId = 0, bool movesCard = true, std::shared_ptr<PromptRef> replyRef = nullptr, std::shared_ptr<const CardPicture> picture = nullptr, bool addTitleRow = true);
        /// <summary>
        /// Whether a message that names a session goes as a RICH message whose titles are CHIPS (§21.15): the cog's rich switch
        /// (AppSettings::messagingRichMessages, the same switch as Claude's rich Markdown) is on, and this run has not found the
        /// Bot API without sendRichMessage (a 404 latches _richUnavailable). Any thread (two atomics).
        /// </summary>
        /// <returns>True when titled messages go rich.</returns>
        bool _titleChipsWanted() const noexcept;
        /// <summary>
        /// Queues ONE rich message whose titles are chips (§21.15). `classicHtml` is the same message's classic render: when
        /// Telegram refuses the rich message (RichRefusalWantsFallback — a 400 about the message, or a 404 that latches
        /// _richUnavailable for the run), the classic render goes in its place (the same outbox sequence number, so it lands
        /// where the rich message would have) with the same buttons, reply and `onDone`. The rich message carries the buttons,
        /// the reply reference and `onDone` itself; `key` replaces a queued item with the same key, as for _sendText.
        /// </summary>
        /// <param name="threadId">The topic (0 = the chat's General view).</param>
        /// <param name="richHtml">The rich-message HTML (TgRichHtmlFromClassic of the tokenized text), within kRichMessageMaxChars.</param>
        /// <param name="classicHtml">The classic render of the same text (TgRenderTitleTokensClassic): the fallback.</param>
        /// <param name="silent">No sound.</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key (a card post's "card-post:&lt;session&gt;").</param>
        /// <param name="replyMarkup">The inline keyboard (a non-object = none).</param>
        /// <param name="onDone">Called with Telegram's answer to the message that went (rich, or its fallback's last chunk); may be empty.</param>
        /// <param name="replyToMessageId">The message it replies to (0 = none).</param>
        /// <param name="replyRef">§21.12: reply to the turn's prompt once its id is known; may be empty.</param>
        /// <param name="picture">§21.42: the card's screenshot - its figure block appended to `richHtml` and the photo given in
        /// rich_message.media: a new PNG goes in the same call as a multipart upload (OutItem::uploadField), a held one by its
        /// file_id. A refusal of the message WITH the picture sends it once more WITHOUT it (still rich: the title chip stays) and
        /// counts toward kCardPictureRefusalsToStop; only that send's refusal falls back to the classic render. Null = none.</param>
        /// <exception cref="std::bad_alloc">If an item cannot be allocated.</exception>
        void _sendTitledRich(int64_t threadId, const std::wstring& richHtml, const std::wstring& classicHtml, bool silent, SendPriority prio, const std::wstring& key, json::Value replyMarkup, std::function<void(const TgResult&)> onDone, int64_t replyToMessageId, std::shared_ptr<PromptRef> replyRef, std::shared_ptr<const CardPicture> picture = nullptr);
        /// <summary>
        /// Posts Claude's MARKDOWN into a topic as a RICH message (§21.11, Bot API 10.1: tables, headings, lists and code
        /// render the way Claude wrote them; the HTML conversion has no tables). The text is split into parts that fit
        /// (TgChunkMarkdown) and each part prepared (TgPrepareRichMarkdown). A part Telegram refuses (any 400 that names no
        /// missing chat or thread; a 404 means the Bot API has no rich messages, and none is tried again this run) goes
        /// again as HTML in its own place: `fallbackHtml` for a message of one part, else that part converted. With rich
        /// messages off (AppSettings::messagingRichMessages) or `markdown` empty, `fallbackHtml` goes at once (_sendText).
        /// Only the last part rings and gets `onDone`; the first carries the reply reference; `movesCard` as _sendText.
        /// §21.54: in a session's topic EVERY part carries the session's title row (each part is a message of its own): the rich
        /// part gets it as inline rich HTML (the chip and the ⤴ lift, TgTitleRowRichInline) — in the place of the part's row marker
        /// (a header-led message: MarkdownTitleRowAfterHeader), else as the part's first paragraph — and the part's HTML fallback gets
        /// the same row (WithTopicTitleRow, rendered classic), every one of its chunks too.
        /// </summary>
        /// <param name="threadId">The topic (0 = the chat's General view).</param>
        /// <param name="markdown">Claude's Markdown as written (the caller's own lines escaped with TgMdEscapeText; §21.54: a row
        /// marker on a line of its own where a header-led message wants its row).</param>
        /// <param name="fallbackHtml">The same message as Telegram HTML ("" = TgMarkdownToHtml of the Markdown; §21.54: the row token
        /// already in place, or none — the row then goes first).</param>
        /// <param name="silent">No sound (the last part rings otherwise).</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="onDone">Called with the last part's answer (on the send thread; may be empty).</param>
        /// <param name="replyToMessageId">The message the first part replies to (0 = none).</param>
        /// <param name="movesCard">Stamps the topic's lastPostedMs (the sticky card re-posts below it).</param>
        /// <param name="replyRef">§21.12: reply to the turn's prompt once its message id is known (the first part, and its HTML
        /// fallback). May be empty.</param>
        void _sendRich(int64_t threadId, const std::wstring& markdown, const std::wstring& fallbackHtml, bool silent, SendPriority prio, std::function<void(const TgResult&)> onDone, int64_t replyToMessageId = 0, bool movesCard = true, std::shared_ptr<PromptRef> replyRef = nullptr);
        /// <summary>
        /// Sends plain text into a topic AS THE USER through the Telegram Business connection (the user's "Secretary
        /// mode"; §21.5) — the way a prompt typed at the PC becomes the user's own bubble in the topic. Only valid
        /// once the SECRETARY PROBE found that Telegram accepts such a send into this chat (`businessMode == 1`), or
        /// as the probe itself. `onDone` gets Telegram's answer on the send thread (a refusal is the caller's cue to
        /// fall back to the bot-rendered line). `prio` is the outbox priority: a live prompt goes New; a HISTORY replay's
        /// turn (§21.9) goes History, and its echo-guard entry lives kBackfillStallMs longer (it may wait that long to go).
        /// </summary>
        void _sendAsUser(int64_t threadId, const std::wstring& text, std::function<void(const TgResult&)> onDone, SendPriority prio = SendPriority::New);
        /// <summary>
        /// The SECRETARY ECHO guard (§21.6): true (and the entry consumed) when an incoming message from the owner in
        /// `threadId` carries a text this service sent AS THE USER in the last two minutes. Such a message is the
        /// user's own bubble in the chat, but it is our echo of a prompt typed at the PC — queued again, it would
        /// be sent to claude a second time and come back once more: a loop. Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="threadId">The message's topic.</param>
        /// <param name="text">The message's text.</param>
        /// <returns>True when the message is our echo and must be ignored.</returns>
        bool _takeSecretaryEcho(int64_t threadId, const std::wstring& text);
        /// <summary>
        /// §21.12: an echo of our send AS THE USER (a message of the owner that the secretary bot sent, or that repeats a text
        /// sent as the user) arrived in `threadId` with `messageId` — THIS bot's id of the user's bubble. When it is the topic's
        /// current prompt (its PromptRef waits for an id and its text hash matches), the id is recorded: the turn's status
        /// becomes a reaction on that message, and the turn's final reply quotes it. Any thread; takes `_mtx`.
        /// </summary>
        void _notePromptEcho(int64_t threadId, const std::wstring& text, int64_t messageId);
        /// <summary>Stamps the topic that owns `threadId` as "something newer than the card landed here" (the sticky card's trigger).</summary>
        void _noteTopicPosted(int64_t threadId);
        /// <summary>
        /// Edits a message in place (an edit cannot be split: cut at Telegram's limit). `onDone` gets Telegram's answer on the
        /// send thread (may be empty).
        /// </summary>
        /// <param name="messageId">The message (0 or less = nothing to edit: no call).</param>
        /// <param name="html">The new text: Telegram HTML, with title tokens (§21.15) or without.</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key: a newer edit with the same key replaces a queued one.</param>
        /// <param name="replyMarkup">The inline keyboard (a non-object = none: an edit without one removes the message's).</param>
        /// <param name="onDone">Called with Telegram's answer to the edit that went (the rich one, or its classic fallback).</param>
        /// <param name="onForm">§21.15: called on the send thread with the FORM the message shows after an edit that took (or that
        /// Telegram found unchanged): true = rich, false = classic. Not called when the edit failed otherwise. May be empty.</param>
        /// <param name="picture">§21.42: the card's screenshot for a RICH edit (as _sendTitledRich's): its figure appended and the
        /// photo uploaded in the same call, or reused by file_id. A refused edit WITH it is made once more without it (rich), then
        /// classic. Ignored for a classic edit. Null (the default) = no picture: a rich edit then drops one the message showed.</param>
        /// <remarks>
        /// §21.15: a text with title tokens is edited as a RICH message whose titles are chips while _titleChipsWanted and the rich
        /// form fits — editMessageText turns a classic message into a rich one and back (measured on the dev bot, thread 26785,
        /// messages 909 / 910) — else as its classic render. A rich edit Telegram refuses (RichEditRefusalWantsFallback) is made
        /// again with the classic render, in its own outbox place and without a key, so it never replaces a newer edit queued
        /// meanwhile.
        /// §21.54: an edit knows no thread, so it adds no title row: an edited message's builder puts the row in every text it posts
        /// AND edits (the work log, the "👤 You" status edits, the card), or the edit would drop it. A stray row marker is dropped.
        /// </remarks>
        /// <exception cref="std::bad_alloc">If the item cannot be allocated.</exception>
        void _editText(int64_t messageId, const std::wstring& html, SendPriority prio, const std::wstring& key, json::Value replyMarkup, std::function<void(const TgResult&)> onDone = nullptr, std::function<void(bool)> onForm = nullptr, std::shared_ptr<const CardPicture> picture = nullptr);
        /// <summary>
        /// The CLASSIC editMessageText item of a text without title tokens (§21.15 split it out of _editText, which also builds
        /// the classic fallback of a refused rich edit with it): HTML parse mode, no link previews, the text cut at Telegram's
        /// limit.
        /// </summary>
        /// <param name="messageId">The message.</param>
        /// <param name="html">Telegram HTML without title tokens.</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key.</param>
        /// <param name="replyMarkup">The inline keyboard (a non-object = none).</param>
        /// <returns>The item, without onDone.</returns>
        /// <exception cref="std::bad_alloc">If the item cannot be allocated.</exception>
        OutItem _classicEditItem(int64_t messageId, const std::wstring& html, SendPriority prio, const std::wstring& key, const json::Value& replyMarkup) const;
        /// <summary>
        /// The sendRichMessage item of a titled message (§21.15; §21.42 split it out of _sendTitledRich so a card refused WITH its
        /// picture can be sent again without it in the SAME outbox slot): rich_message.html, the buttons, the reply (a fixed id, or
        /// the turn's PromptRef resolved when the item goes), silence - and with `picture` its figure block and media list, as a
        /// multipart upload when the picture is new (OutItem::uploadField) or a JSON call reusing a held file_id.
        /// </summary>
        /// <param name="threadId">The topic (0 = the chat's General view).</param>
        /// <param name="richHtml">The rich HTML WITHOUT the picture's block (it is appended here when `picture` is set).</param>
        /// <param name="silent">No sound.</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key.</param>
        /// <param name="replyMarkup">The inline keyboard (a non-object = none).</param>
        /// <param name="replyToMessageId">The message it replies to (0 = none).</param>
        /// <param name="replyRef">§21.12: the turn's prompt to reply to once known; may be empty.</param>
        /// <param name="picture">§21.42: the card's screenshot; null = none.</param>
        /// <param name="seq">The outbox sequence number (the message's place in the order).</param>
        /// <param name="subSeq">The slot within it.</param>
        /// <returns>The item, without onDone.</returns>
        /// <exception cref="std::bad_alloc">If the item (or its copy of the picture's bytes) cannot be allocated.</exception>
        OutItem _titledRichItem(int64_t threadId, const std::wstring& richHtml, bool silent, SendPriority prio, const std::wstring& key, const json::Value& replyMarkup, int64_t replyToMessageId, const std::shared_ptr<PromptRef>& replyRef, const CardPicture* picture, uint64_t seq, uint32_t subSeq) const;
        /// <summary>
        /// The rich editMessageText item of a titled text (§21.15; §21.42 split it out of _editText for the same reason as
        /// _titledRichItem): rich_message.html and the buttons - and with `picture` its figure block and media list, uploaded in the
        /// same call when new (Telegram replaces the photo in place, measured), else reused by file_id.
        /// </summary>
        /// <param name="messageId">The message to edit.</param>
        /// <param name="richHtml">The rich HTML WITHOUT the picture's block.</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key.</param>
        /// <param name="replyMarkup">The inline keyboard (a non-object = none).</param>
        /// <param name="picture">§21.42: the card's screenshot; null = none (an edit without it drops one the message showed).</param>
        /// <param name="seq">The outbox sequence number.</param>
        /// <param name="subSeq">The slot within it.</param>
        /// <returns>The item, without onDone.</returns>
        /// <exception cref="std::bad_alloc">If the item (or its copy of the picture's bytes) cannot be allocated.</exception>
        OutItem _richEditItem(int64_t messageId, const std::wstring& richHtml, SendPriority prio, const std::wstring& key, const json::Value& replyMarkup, const CardPicture* picture, uint64_t seq, uint32_t subSeq) const;
        void _react(int64_t messageId, std::wstring_view emoji);
        /// <summary>
        /// Sends a file into a topic as a DOCUMENT (sendDocument, silent, at `prio`): a transcript, a linked file, an All Screen
        /// picture, a photo Telegram would not take as one. §21.54: in a session's topic the caption opens with the session's title
        /// row (TitledCaptionHtml — a caption has no rich form, so the row's classic render: the square and the linked title — and
        /// parse_mode HTML); in any other thread, or with no caption and no row, it goes as before (plain text).
        /// </summary>
        /// <param name="threadId">The topic (0 = the chat's main view).</param>
        /// <param name="fileName">The file's name as Telegram shows it.</param>
        /// <param name="bytes">The file's bytes.</param>
        /// <param name="caption">The caption, plain text ("" = none; cut so that it and its row stay within 1,000 characters).</param>
        /// <param name="prio">The send priority.</param>
        void _sendDocument(int64_t threadId, std::wstring_view fileName, std::string bytes, const std::wstring& caption, SendPriority prio);
        json::Value _buttons(const std::vector<std::vector<std::pair<std::wstring, std::wstring>>>& rows) const;
        /// <summary>
        /// The card's buttons on one page (§21.24 - Main: ⚙ Session, plus 🖼️ while the cards carry pictures (§21.49), plus
        /// 🔄 Restart Session in Error or after an exit, or ▶ Reactivate for a parked tab; Session: ⑂ Fork · 🆕 New Session,
        /// 🔄 Restart Session with 🔧 Resume Session beside it in Error, the card's other buttons of before, 🖼 Screen Image and
        /// ◀ Back). BuildCardButtonRows lays them out; the service's own settings (the All Screen page's ⭐ level, whether 🖼️ shows)
        /// are set here for every caller.
        /// </summary>
        /// <param name="sessionId">The card's session (it goes into every button's data).</param>
        /// <param name="facts">What the labels and the first row depend on (CardButtonFactsFor).</param>
        /// <param name="page">The page to show.</param>
        /// <param name="markupOut">The inline keyboard (Telegram's reply_markup).</param>
        /// <param name="pictureButton">§21.49: whether Main shows 🖼️ - nullopt (every caller but one) = as the settings say
        /// (_cardPictureButtonWanted); a value forces it, so _refreshCard can tell a card whose ONLY change is that button (the
        /// slow upgrade's case) from one that changed.</param>
        /// <returns>Always "" (the keyboard is the output).</returns>
        /// <exception cref="std::bad_alloc">If the keyboard cannot be allocated.</exception>
        std::wstring _cardMarkupFor(const std::wstring& sessionId, const CardButtonFacts& facts, CardPage page, json::Value& markupOut, std::optional<bool> pictureButton = std::nullopt) const;
        /// <summary>
        /// Sends a fresh card at the bottom of the topic, deleting the old card message first when `deleteFirst` is
        /// a message id (the STICKY CARD, §21.5). Marks the record's card "in flight" (-1) until Telegram answers;
        /// a refused send leaves it 0 with `cardPostedMs` = now, and `_refreshCard` tries a new card a minute later.
        /// `ping` sends it WITH SOUND — the notification for a state the user must know about (claude exited, an
        /// Error, a permission prompt; §21.6), which the card itself now says instead of a bot message. `face`
        /// (§21.67: the card's text, facts and place line) is recorded as what the topic shows, once Telegram took the post. The
        /// answer is matched to its topic by THREAD, so a topic carried over to another session meanwhile (a Rekey) still learns its
        /// card's message id - and nothing else: the post showed the old conversation.
        /// `prio` is the outbox priority of the old card's delete and the new card's send: the cards' own (CardEdit) by default;
        /// SendPriority::Final when a tapped button waits for this post (§21.28: a directory dot's re-post, a tap's change that met
        /// a missing card), so the user's wait is not spent behind the fleet's work logs and card edits.
        /// §21.42: `picture` (may be null) is the card's screenshot, carried by the rich post (_sendText -> _sendTitledRich); the
        /// answer records the photo Telegram shows (TopicRecord::cardPictureFileId and its moment and hash) for the next post or
        /// edit to reuse. §21.49: the picture is the one the card already has (CardPictureToCarry: a 🖼️ tap's - or, §21.55, a state
        /// edge's - picture still on its way, else the held photo by its file_id) - a post never reads the screen - and the answer
        /// settles a tap's or an edge's picture it carried (_settleTapPicture: delivered, or dropped with a toast or a log line
        /// that says why).
        /// </summary>
        void _postCard(const std::wstring& sessionId, int64_t threadId, const std::wstring& text, json::Value markup, int64_t deleteFirst, bool ping, const CardFace& face, SendPriority prio = SendPriority::CardEdit, std::shared_ptr<const CardPicture> picture = nullptr);
        /// <summary>
        /// §21.67: records what a topic's card SHOWS, from the answer of the post or edit that put it there: the text's hash and the
        /// place line on the topic's record (saved, so the next start compares against it), the facts and the draft on the card's
        /// state. The one writer of TopicRecord::cardTextHash, cardModel, cardEffort and cardContextK besides the resets. Caller
        /// holds `_mtx` and marks the state dirty.
        /// </summary>
        /// <param name="sessionId">The topic's session now (a Rekey may have moved it since the call was queued).</param>
        /// <param name="t">Its record.</param>
        /// <param name="face">What the card shows.</param>
        /// <exception cref="std::bad_alloc">If the card's state cannot be made or a label copied.</exception>
        void _noteCardShownLocked(const std::wstring& sessionId, TopicRecord& t, const CardFace& face);
        /// <summary>
        /// §21.67: takes a card's edit back out of the outbox, unsent - the card is back at what the topic shows, or a re-post is about
        /// to replace the message. The tapped buttons the edit held are handed over, never dropped in silence: they go on waiting
        /// with the caller's next send, or are answered when the caller lets the holds go. An edit already on the wire cannot be
        /// taken back; its answer then finds that nobody waits for it. Caller holds `_mtx`.
        /// </summary>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="holds">Receives the edit's tap holds.</param>
        /// <returns>True when an edit was still queued.</returns>
        /// <exception cref="std::bad_alloc">If the key or the hold list cannot be allocated.</exception>
        bool _dropCardEditLocked(const std::wstring& sessionId, std::vector<TapHoldRef>& holds);
        /// <summary>
        /// §21.67: a card edit Telegram did not take. The card waits for no answer any more; a REFUSED text (a 4xx) is not sent again
        /// until it changes, since the same call would be refused every 20 s, and a failure that says nothing about the text (no
        /// answer, a 5xx) leaves it due. Send thread; takes `_mtx`.
        /// </summary>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="serial">The edit's number (CardState::queuedSerial); a newer edit's wait is left alone.</param>
        /// <param name="textHash">The text that was refused.</param>
        /// <param name="r">The answer.</param>
        void _noteCardEditFailed(const std::wstring& sessionId, uint64_t serial, uint32_t textHash, const TgResult& r);
        /// <summary>
        /// §21.42: whether card posts and edits carry a picture at all - the one the card has (§21.49: a 🖼️ tap's, or the held photo
        /// by its file_id) - and, since §21.55, whether a state edge takes one by itself: the cog's switch
        /// (AppSettings::messagingCardScreenshots) is on, this run has not stopped them after
        /// kCardPictureRefusalsToStop refusals in a row, titled messages go rich (_titleChipsWanted: the picture is a block of the
        /// rich card, which no classic message can hold) and a window can read screens (ServiceHooks::sessionAction). Any thread
        /// (atomics and a hook set once at construction).
        /// </summary>
        /// <returns>True when cards carry pictures.</returns>
        bool _cardPicturesWanted() const noexcept;
        /// <summary>
        /// §21.49: whether the cards' Main page shows 🖼️ - _cardPicturesWanted WITHOUT the run's refusal stop. The button is part of
        /// every card's keyboard (and of its hash), so whatever decides it re-edits every card when it flips: the cog's switch and
        /// the rich switch are the user's own acts, but the refusal stop flips by itself (and back at the next start), which would
        /// re-edit the whole chat twice. While the pictures are stopped the button stays, and a tap says why nothing happens
        /// (CardPictureTapRefusal::PicturesStopped). Any thread.
        /// </summary>
        /// <returns>True when the cards show 🖼️ (a parked tab's card still does not: BuildCardButtonRows).</returns>
        bool _cardPictureButtonWanted() const noexcept;
        /// <summary>
        /// One picture to draw on the worker (_queueCardPictureRender): a 🖼️ tap's - or a state edge's (§21.55) - screen that
        /// changed since the card's picture. `then` gets the drawn picture with CardPictureRead::Fresh - or `fallback` with
        /// CardPictureRead::Stale when the drawing failed or the card moved on since the read began (its `seq`) - exactly once, on
        /// the worker thread, inside a TapScope of `taps` (none for an edge's read).
        /// </summary>
        struct CardPictureJob
        {
            std::wstring sessionId; // the card's session (the generation check and the log)
            uint64_t seq{ 0 }; // CardState::pictureSeq the tap stamped: a job whose card moved on (a card state made anew) is not drawn
            std::wstring snapshot; // the window's serialized screen (ScreenSnapshot.h)
            uint32_t shotHash{ 0 }; // its CardPictureShotHash
            int64_t shotAtMs{ 0 }; // when it was read
            std::shared_ptr<const CardPicture> fallback; // what `then` gets when nothing is drawn (null: a tap's read has no fallback)
            std::function<void(std::shared_ptr<const CardPicture>, CardPictureRead)> then; // hands the picture to the tap's card
            std::vector<TapHoldRef> taps; // §21.28: the tapped button that waits for its picture
        };
        /// <summary>
        /// §21.49: reads a card's screen for a 🖼️ tap - or, since §21.55, after a state edge (_readEdgePicture) - and settles its
        /// picture, then runs `then` with it - EXACTLY ONCE, with the picture or with null and how the read settled
        /// (CardPictureRead), on the thread that settled it (the hosting window's UI thread, the picture worker, the send loop past
        /// the wait, or the thread that dropped the last copy of an unanswered request). The hosting window reads the screen
        /// ("screen-snapshot"); the rules (PlanCardPicture): a screen that changed since the card's stored picture is drawn on the
        /// worker (Fresh, a PNG to upload), an unchanged one reuses the stored file_id captioned with now (Fresh), no screen (a
        /// parked tab, a terminal not up) is NoScreen, a screen that shows NOTHING (ScreenSnapshotShowsNothing: a claude still
        /// starting) is never drawn (Blank), and no answer within kCardPictureTapWaitMs - or none at all, or a failure - is Stale.
        /// Nothing is sent here: `then` hands a Fresh picture to the card, whose next post or edit carries it (§21.49), and a
        /// tap's toast (or an edge's log line) says why for the rest.
        /// </summary>
        /// <remarks>
        /// ⚠ `then` must be callable from any thread and must not throw past its own catch (it runs in a window's dispatcher item,
        /// a worker thread or a destructor). It runs inside a TapScope of the calling scope's taps (_holdTaps, taken here; none on
        /// the send loop's pass, which starts an edge's read), so what it queues and the toast it sets reach the tapped button
        /// (§21.28). The caller has stamped CardState::pictureSeq for this read; the worker and `then` compare it to drop a read
        /// whose card state was made anew meanwhile. Takes `_mtx` (call it without holding it). Never throws (Rule #18 inside): a
        /// failure at any step still runs `then` (Stale), so a tap is always told, and the card's busy mark is always cleared.
        /// </remarks>
        /// <param name="sessionId">The card's session (its topic's stored picture; the window that hosts its tab reads the screen).</param>
        /// <param name="then">Takes the picture (null = none) and how the read settled.</param>
        /// <param name="what">Whose read this is, as the late-read log line names it ("of a tap", or "after a turn's end" and the
        /// other edges' phrases, §21.55): a static string that outlives the wait (PendingCardPicture keeps the view).</param>
        void _withCardPicture(const std::wstring& sessionId, std::function<void(std::shared_ptr<const CardPicture>, CardPictureRead)> then, std::wstring_view what = L"of a tap") noexcept;
        /// <summary>
        /// §21.42: a 🖼️ tap's read that waits for its picture (_withCardPicture registers it before the screen read), with the
        /// deadline after which it settles as Stale (kCardPictureTapWaitMs, §21.49): a frozen window must not keep the card busy and
        /// the tap's continuation waiting forever. Type-erased because the tap's one-shot continuation lives in Messaging.cpp.
        /// </summary>
        struct PendingCardPicture
        {
            int64_t deadlineTickMs{ 0 }; // GetTickCount64 past which the read settles as Stale
            std::wstring sessionId; // for the log line
            int64_t waitMs{ 0 }; // the wait that ran out (the log line names it)
            std::wstring_view what; // §21.55: whose read ("of a tap", "after a turn's end", ...) - a static string - for the log line
            std::function<bool()> settled; // true once the tap's continuation ran (its picture settled, or a failure ran it)
            std::function<void()> expire; // runs the continuation with no picture (Stale), inside a scope of its taps (a no-op once settled)
        };
        /// <summary>
        /// §21.42: settles every screen read - a 🖼️ tap's or a state edge's (§21.55) - past its kCardPictureTapWaitMs as Stale (no
        /// picture: the card keeps the one it shows, and the tap's toast says so if the tap is still open; one log line each, naming
        /// whose read it was) and forgets the waits that settled. Called at the top of each send-loop pass (at least every 0.5 s);
        /// cheap when nothing waits. Takes only `_pictureMtx` while it sorts; the continuations run outside it. Never throws (Rule
        /// #18 inside).
        /// </summary>
        void _expireCardPictureWaits() noexcept;
        /// <summary>
        /// §21.49: the card's 🖼️ was tapped (the poll thread, inside the tap's scope): the screen of the card's session is read
        /// once - the card the button sits on, found by its message (a /clear moved it to the tab's next session: that one's
        /// screen) - and its picture handed to the card, whose next edit carries it, at an answer's priority and at once (a
        /// picture-only edit when nothing else changed). The tap's button keeps spinning until that edit is in. Refused at once,
        /// with the toast that says why (CardPictureTapRefusal), for a closed session, pictures off or stopped, classic cards, a
        /// parked tab, no card, or a tap whose read or delivery still runs (one at a time per card, kCardPictureTapBusyMs at most) -
        /// a state edge's read included (§21.55: the toast says the screen is being taken, which it is).
        /// </summary>
        /// <remarks>
        /// ⚠ An empty return means the read's outcome sets the toast (from a window's UI thread or the worker, possibly before this
        /// returns) or the picture on the card answers the tap: the caller must then leave the tap alone - an answer("") after it
        /// would wipe that toast (⎋ Esc's rule, _escFromCard). §21.55: a tap that reads takes the place of an edge picture the card
        /// still owes (its read would only take the same screen again a few seconds later); a ring that waits for that edge's
        /// picture waits for the tap's instead.
        /// </remarks>
        /// <param name="sessionId">The session the button's data names.</param>
        /// <param name="messageId">The message the button sits on (0 = unknown: the named session's card).</param>
        /// <returns>The toast of a refusal; "" when the read started.</returns>
        /// <exception cref="std::bad_alloc">If a string or the read's state cannot be allocated.</exception>
        /// <exception cref="std::system_error">If the service's lock cannot be taken.</exception>
        std::wstring _cardPictureFromTap(const std::wstring& sessionId, int64_t messageId);
        /// <summary>
        /// §21.49: Telegram answered a card post or edit that carried a picture: when that picture is the one the card is waiting to
        /// deliver - a 🖼️ tap's, or a state edge's (§21.55) (CardState::tapPicture, matched by identity) - the wait is over -
        /// delivered (_noteCardPictureShown has recorded it: every later post and edit reuses it), or refused or failed (dropped:
        /// the next tap or edge tries again) - and the card's busy mark goes. A tap's failure toast (CardPictureDeliveryText) goes
        /// to the taps in scope: the send loop runs this inside the item's own holds, so the tapped button's answer still carries
        /// it; an edge's failure is a log line only (a tap that happens to wait on the same send asked for something else). A card
        /// the user deleted ("message to edit not found") keeps the picture waiting: the card posted in its place carries it. Any
        /// thread; takes `_mtx`.
        /// </summary>
        /// <param name="sessionId">The card's session (its CardState).</param>
        /// <param name="picture">The picture the answered call carried.</param>
        /// <param name="r">Telegram's answer (for an edit whose rich form was refused: the answer of its retry without the picture).</param>
        void _settleTapPicture(const std::wstring& sessionId, const std::shared_ptr<const CardPicture>& picture, const TgResult& r) noexcept;
        /// <summary>
        /// §21.55: a session's state changed (_onStateEdge, the tick thread, before the edge's own card refresh): the card's picture
        /// follows the edges the user looks at. A turn's end, an Error or a Needs approval (CardPictureEdgeFor) makes the card OWE a
        /// picture, read kCardPictureSettleMs later (_startDueEdgePictures) - when pictures go at all (_cardPicturesWanted) and the
        /// tab shows a screen (its claude started, or an adopted one); when the edge also RINGS (`ping`: a Needs approval, an
        /// Error the topic was not told about) the ring waits for that picture, kCardRingWaitMs at most (the user's pick "Ring with
        /// the picture"). Any other edge clears what the card owed and lets a waiting ring go; a change into Running before the
        /// ring went drops the ring itself (the state it rang for is gone: an approval answered at the PC, an error healed). One
        /// log line per decision that does something.
        /// </summary>
        /// <param name="sessionId">The session (its CardState).</param>
        /// <param name="from">The state before the edge (the mirror's lastState).</param>
        /// <param name="s">The session now (its state, and whether its tab's claude started).</param>
        /// <param name="ping">The edge's card re-post rings (_onStateEdge's decision).</param>
        void _noteCardPictureEdge(const std::wstring& sessionId, SessionState from, const SessionInfo& s, bool ping) noexcept;
        /// <summary>
        /// §21.55, at the top of every send-loop pass (at least every 0.5 s, so a read starts within half a second of its settle -
        /// the tick's 1.5 s would eat a third of the ring's wait): drops the owed edge pictures that waited past
        /// kCardPictureEdgeMaxWaitMs (letting a ring that waited for one go now), then starts the read of ONE due picture when the
        /// chat-wide gap since the last edge's read has passed and Telegram holds no flood pause (CardEdgePictureMayStart) - a
        /// card whose ring waits first, then the one due longest - never on a card a 🖼️ tap's work runs on. Cheap when nothing is
        /// owed (one atomic read). Takes `_mtx` briefly; the read starts outside it (_readEdgePicture). Never throws (Rule #18
        /// inside).
        /// </summary>
        void _startDueEdgePictures() noexcept;
        /// <summary>
        /// §21.55: reads a card's screen for its state edge, the way a 🖼️ tap does (_withCardPicture: the hosting window reads, a
        /// changed screen is drawn on the worker, an unchanged one reuses the card's photo) but with no tap to answer: the picture
        /// becomes the card's waiting picture (CardState::tapPicture with tapPictureFromEdge), and the tick runs at once, so a ring
        /// that waits for it goes with it and a card at rest is edited for it (or left to the re-post that is coming anyway). Not
        /// read - the edge's picture dropped, a ring that waits for it let go - when the session no longer shows the edge's state
        /// (CardPictureEdgeStillHolds), is closed or parked, pictures stopped going, the topic has no card, or a 🖼️ tap's work began
        /// on the card meanwhile. Every outcome is one hooks.log line. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="edge">The edge the picture is owed for (its state is checked again here).</param>
        void _readEdgePicture(const std::wstring& sessionId, CardPictureEdge edge) noexcept;
        /// <summary>
        /// The answer handler every card EDIT gets: Telegram's "message to edit not found" (the user deleted the card on the phone)
        /// makes the topic record - matched by thread and card id, so a Rekey or a newer card meanwhile is left alone - forget its
        /// card, and the next refresh posts a new one at the bottom (cardPostedMs 0 = no failure wait). Any other answer does
        /// nothing here. §21.42 named it (it was inline in _refreshCard), so an edit made later - once its picture settled - could
        /// take it along.
        /// </summary>
        /// <param name="threadId">The card's topic.</param>
        /// <param name="cardMessageId">The card message the edit targets.</param>
        /// <returns>The handler (callable from the send loop's thread; takes `_mtx`).</returns>
        /// <exception cref="std::bad_alloc">If the handler cannot be allocated.</exception>
        std::function<void(const TgResult&)> _cardEditDeletedHandler(int64_t threadId, int64_t cardMessageId);
        /// <summary>
        /// The form handler every card EDIT gets (§21.15): records the form Telegram shows after the edit (TopicRecord::cardRich)
        /// and whether its title links to its topic (§21.17, cardLinked), on the record matched by thread and card id; a rich edit
        /// that went as HTML (refused, or past the rich limit) marks this text refused (CardState::richRefusedHash), so the slow
        /// form upgrade does not retry it until the text changes. §21.42 named it (it was inline in _refreshCard), so an edit made
        /// later - once its picture settled - could take it along. §21.67: it runs only when Telegram took the edit (or answered that
        /// the card shows it already), so it is also where the card's new face becomes what the topic SHOWS (_noteCardShownLocked).
        /// </summary>
        /// <param name="sessionId">The session whose card was edited (the card's state waits for this answer under it).</param>
        /// <param name="threadId">The card's topic.</param>
        /// <param name="cardMessageId">The card message the edit targets.</param>
        /// <param name="face">What the edit puts on the card.</param>
        /// <param name="serial">The edit's number: only the newest edit's answer ends the card's wait (CardState::queuedSerial).</param>
        /// <param name="wantRich">The edit asked for the rich form.</param>
        /// <param name="wantLinked">The edit's title links to its topic (the bot's username was known).</param>
        /// <returns>The handler, given whether the card shows the rich form (callable from the send loop's thread; takes `_mtx`).</returns>
        /// <exception cref="std::bad_alloc">If the handler cannot be allocated.</exception>
        std::function<void(bool)> _cardEditFormHandler(const std::wstring& sessionId, int64_t threadId, int64_t cardMessageId, const CardFace& face, uint64_t serial, bool wantRich, bool wantLinked);
        /// <summary>
        /// §21.42: hands one picture to the drawing worker - one thread, started when a job arrives and ending when the queue is
        /// empty, so taps on several cards draw one picture at a time (~90-185 ms each, never on a UI thread). Any thread; takes
        /// only `_pictureMtx`. A job is never lost: if the worker cannot start, the job's `then` runs here with its fallback.
        /// </summary>
        /// <param name="job">The job (moved in).</param>
        void _queueCardPictureRender(CardPictureJob job) noexcept;
        /// <summary>
        /// §21.42: the drawing worker's loop: takes the jobs one by one, skips a job whose card moved on since its tap (its `then`
        /// gets the fallback at once, which ends that tap's read), draws the rest (ParseScreenSnapshot + RenderScreenSnapshotPng)
        /// and calls each job's `then` inside a TapScope of its taps; ends when the queue is empty. Never throws (Rule #18 inside:
        /// a failed drawing hands the fallback on).
        /// </summary>
        void _runCardPictureWorker() noexcept;
        /// <summary>
        /// §21.42: records what Telegram's answer to a card post or edit WITH a picture shows: the photo's file_id (CardPictureFromMessage)
        /// with the picture's moment and screen hash on the topic whose card this is (found by thread and card message id, so a
        /// Rekey or a newer post meanwhile is not overwritten), and resets the run's refusal count. An answer that shows no photo
        /// changes nothing (TopicRecord::cardPictureFileId keeps the last good picture). Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="threadId">The card's topic.</param>
        /// <param name="cardMessageId">The card message (an edit's id; a post's id comes in the answer itself, so pass 0 for a post).</param>
        /// <param name="picture">The picture the call carried (its moment and hash are recorded).</param>
        /// <param name="r">Telegram's answer.</param>
        void _noteCardPictureShown(int64_t threadId, int64_t cardMessageId, const CardPicture& picture, const TgResult& r) noexcept;
        /// <summary>
        /// §21.42: a card post or edit WITH a picture was refused (RichRefusalWantsFallback): logged with Telegram's words, counted,
        /// and after kCardPictureRefusalsToStop in a row the pictures stop for the run (_cardPicturesStopped) with one log line. The
        /// caller then sends the card once more without the picture. Any thread.
        /// </summary>
        /// <param name="r">Telegram's answer.</param>
        void _noteCardPictureRefused(const TgResult& r) noexcept;
        /// <summary>
        /// §21.42: counts one card picture decision for the traffic census line (`pictures(drawn=N kept=N ..., K KB drawn)`, logged
        /// every kTrafficLogMs with the call census): the bandwidth the pictures cost, measured. Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="kind">A 🖼️ tap's read (§21.49): "tapped" (a read asked), "drawn" (a changed screen drawn, with its bytes),
        /// "reused" (the screen was the card's photo), "noscreen", "blank", "late" (no answer in time), "skipped" (the card moved
        /// on); a card post or edit: "carried" (it carried a tap's new picture), "kept" (the card's photo by its file_id) or "none".</param>
        /// <param name="bytes">The drawn PNG's size (0 for any other kind).</param>
        void _countCardPicture(const wchar_t* kind, size_t bytes) noexcept;
        /// <summary>
        /// Fills a NEW topic record from the session's transcript (§21.6): the transcript path, where the mirror
        /// starts (the end of the file for a session at rest — a topic shows the session from now on; the start of
        /// the turn's own prompt line for one that is mid-turn, so the prompt that made the tab qualify is not lost;
        /// 0 for a session with no transcript yet, whose first lines are all news), and the recap facts read from
        /// the tail of the transcript the session SHOWS (its own, else a fresh fork's source — ResolveClaudeDisplayTranscript).
        /// Reads at most kRecapSeedBytes; never throws (a failure is logged and leaves the mirror at the file's end).
        /// </summary>
        /// <param name="t">The record to fill (sessionId set).</param>
        /// <param name="s">The session (its state picks the cursor; forkParentId the recap's source).</param>
        void _seedFromTranscript(TopicRecord& t, const SessionInfo& s) noexcept;
        /// <summary>
        /// Carries a topic over to the session that now holds its tab (TopicSyncOp::Rekey, §21.6 — a /clear, a
        /// /resume in the tab, a handover in place): the record moves to the new key with a fresh mirror seeded from
        /// the new session's transcript, the topic is renamed when the title differs, one silent line marks the new
        /// conversation, and the card is refreshed. Tick thread.
        /// </summary>
        /// <param name="fromSessionId">The closed session the topic belonged to.</param>
        /// <param name="toSessionId">The session that holds the tab now.</param>
        /// <param name="title">The new session's title.</param>
        void _rekeyTopic(const std::wstring& fromSessionId, const std::wstring& toSessionId, const std::wstring& title);

        // ----- topics = tabs (Messaging.cpp) -----
        /// <summary>
        /// The 🔎 SEARCH topic and the per-start chat set-up, once per tick while topics are on.
        /// - No Search topic (the first connect, or after the user deleted it): creates it with Telegram's 🔎 as its icon and the
        ///   bare name "Search" (§21.46), or as "🔎 Search" without an icon while Telegram refuses that icon in this run. Records
        ///   it, with the thread that has the icon, and posts its intro.
        /// - A Search topic without the icon (made before §21.46, or again by an older build): _setSearchTopicIcon gives it once.
        /// - Once per start: the chat's "/" menu (setMyCommands) and the START NOTE's facts (§21.18: the previous run's marker and
        ///   close stamp, read and removed). Then _pumpStartNote sends the note when it is due.
        /// </summary>
        /// <remarks>
        /// Paced like every topic call: _awaitCallSlot, _handleTickFlood. A refused create is tried again after
        /// kSearchCreateRetryMs, never on every 1.5 s tick (§21.18). Tick thread only: _searchCreateRetryAtMs, _searchIconRetryAtMs,
        /// _searchIconRefused and _startNotePosted are the tick thread's.
        /// </remarks>
        /// <exception cref="std::bad_alloc">A call's parameters, a log line or the start note's facts may fail to allocate; the
        /// tick loop's catch logs it (Rule #18), and the next tick tries again.</exception>
        void _ensureSearchTopic();
        /// <summary>
        /// §21.46: gives an EXISTING Search topic Telegram's 🔎 as its icon and the bare name "Search" (SearchTopicIcon,
        /// SearchTopicName) in one editForumTopic — the user's "have magnifier the icon for search topic"; Telegram Desktop drew
        /// the icon-less "🔎 Search" as a blue "S". Called by _ensureSearchTopic while MessagingState::searchIconThreadId does not
        /// name the current Search topic (one made before §21.46, or again by an older build), so at most once per Search topic
        /// when it works. Telegram's "topic edited" notice comes back from the bot and is deleted like a state rename's.
        /// </summary>
        /// <remarks>
        /// Outcomes: done (or TOPIC_NOT_MODIFIED: it shows them already) → recorded for that thread only, since the user may have
        /// deleted and the bot re-made the topic meanwhile; a 429 → _handleTickFlood, then not before _searchIconRetryAtMs; the icon
        /// refused (TopicIconRefused) → _searchIconRefused for the rest of the run, the old name kept, and the state icons left
        /// alone (a refusal of this one id says nothing about theirs); the topic gone (ThreadNotFound) → forgotten as the start
        /// note forgets it (§21.18), so the next tick makes a new one with the icon; anything else, no answer included → tried
        /// again after kSearchCreateRetryMs. ⚠ Overwrites a name the user gave the Search topic (no Bot API call reads a topic's
        /// name back) — once, the same as every state rename overwrites a session topic's. Tick thread only (the retry time and the
        /// refusal flag are the tick thread's).
        /// </remarks>
        /// <param name="thread">The Search topic's message_thread_id (MessagingState::searchThreadId when the tick read it).</param>
        /// <exception cref="std::bad_alloc">The call's parameters or a log line may fail to allocate; the tick loop's catch logs it
        /// (Rule #18). A throw before the answer is recorded leaves the icon due (a later tick makes the call again, and
        /// TOPIC_NOT_MODIFIED counts as done).</exception>
        void _setSearchTopicIcon(int64_t thread);
        /// <summary>
        /// §21.18: sends the START NOTE when it is due — its first send (the facts gathered by _ensureSearchTopic) or a new
        /// attempt after a failed one (_onStartNoteSent set its time) — into the Search topic, built with this attempt's clock
        /// (BuildStartNoteText: a note that goes out late says so), with sound only for an app launch (StartNoteRings). With
        /// no Search topic yet it waits for a later tick. Tick thread; two atomic loads when nothing is due.
        /// </summary>
        void _pumpStartNote();
        /// <summary>
        /// §21.18: what one send of the start note came back with. Delivered: logged with its message id, done. The Search
        /// topic gone (the user deleted it: "message thread not found"): the topic is forgotten, the next tick makes a new
        /// one, and the note goes there. A failure that can pass (no network, a 5xx, a 429 the send loop's one retry did not
        /// outlast): sent again after a growing wait (30 s doubling, 10 minutes at most), kStartNoteMaxAttempts sends in all.
        /// Any other refusal (a 4xx about the note itself): logged and dropped — sending it again would be refused again.
        /// Send thread (the outbox item's onDone).
        /// </summary>
        /// <param name="threadId">The Search topic the attempt was sent to.</param>
        /// <param name="r">Telegram's answer (for a refused HTML, the answer of its plain-text resend).</param>
        void _onStartNoteSent(int64_t threadId, const TgResult& r);
        void _syncTopics();
        /// <summary>
        /// Makes a session's topic: its ICON the state's (StateTopicIcon, §21.22) and its name TopicDisplayName(state, square,
        /// title, true) — the tab color's square and the title, no glyph (§21.13) — while state icons are wanted
        /// (_stateIconsWanted); else the glyph form (§21.11). The creation color (`icon_color`) is still the tab's: it is what
        /// Telegram shows if the icon is ever removed. A create Telegram refuses for its icon is made again in the glyph form
        /// (and the state icons go off for the run); one refused for its color, without it. Seeded from the transcript (its
        /// history replayed first, §21.9), its card posted. The record keeps the square, the tab-color mode it stands for, the
        /// form and which icon it shows (TopicRecord::nameColor / nameColorMode / stateIcon / stateIconId, §21.46). `verbose` is
        /// the new topic's TopicRecord::verbose (-1 = the default for all; a topic recreated in a mode passes 0 or 1). Tick thread.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="title">Its tab title ("" = the short id).</param>
        /// <param name="colorHex">Its tab color (ResolveSessionColorHex; "" = none: no icon color, no square).</param>
        /// <param name="state">Its state (the icon, or the name's glyph in the glyph form).</param>
        /// <param name="verbose">The topic's own verbose mode.</param>
        /// <remarks>
        /// §21.51: a refused create is never asked again on the next tick. BOT_TOPIC_WRONG_HOME pauses EVERY create of the chat
        /// (_pauseTopicCreates); any other refusal but a 429 delays only this session (_noteTopicCreateRefused,
        /// TopicCreateRetryDelayMs); a success ends a pause and the session's delay (_noteTopicCreateWorked). The caller (the
        /// sync) skips a session whose delay or the chat's pause has not run out.
        /// </remarks>
        void _createTopic(const std::wstring& sessionId, const std::wstring& title, const std::wstring& colorHex, SessionState state, int verbose = -1);
        /// <summary>
        /// Agentmaster §21.51: whether topic creation is PAUSED for the whole chat at `nowMs` (the state's
        /// topicCreatePauseUntilMs). A stamp more than one pause ahead of the clock (a damaged file, a clock set back) is pulled in
        /// to one pause from now, so no file can pause creation for good. Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="nowMs">The wall clock, ms.</param>
        /// <param name="untilMs">Out (optional): when the pause ends (0 when not paused).</param>
        /// <returns>True while every createForumTopic of the chat must wait.</returns>
        bool _topicCreatesPaused(int64_t nowMs, int64_t* untilMs = nullptr);
        /// <summary>
        /// Agentmaster §21.51: PAUSES every createForumTopic of the chat for kTopicCreatePauseMs — the session topics, the Search
        /// topic and a main-view /newsession thread — after Telegram refused one with BOT_TOPIC_WRONG_HOME (`why`), or after a
        /// topic the bot made was gone within kFreshTopicGoneMs. Persisted at once (a restart keeps the pause); the first pause
        /// of an outage is logged and shown in the cog's status line, a later one (the probe refused again) logged once more.
        /// Any thread; takes `_mtx`, then saves the state file outside it.
        /// </summary>
        /// <param name="why">Telegram's words or the reason, for the log and the status line.</param>
        void _pauseTopicCreates(const std::wstring& why);
        /// <summary>
        /// Agentmaster §21.51: a create went through — the chat's pause ends (logged with how long it lasted, the status line
        /// back to "Connected") and the session's own delay is forgotten. Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="sessionId">The session whose topic was made ("" for the Search topic or a /newsession thread).</param>
        void _noteTopicCreateWorked(const std::wstring& sessionId);
        /// <summary>
        /// Agentmaster §21.51: books a REFUSED create of a session's topic: BOT_TOPIC_WRONG_HOME pauses the whole chat
        /// (_pauseTopicCreates); a 429 is the flood logic's (_handleTickFlood) and books nothing here; anything else delays only
        /// this session by TopicCreateRetryDelayMs of its refusals in a row (a 5xx, no answer, a name Telegram rejects). Tick
        /// thread (the session delays are the tick thread's).
        /// </summary>
        /// <param name="sessionId">The session whose topic was refused.</param>
        /// <param name="r">Telegram's answer.</param>
        /// <returns>What happens next, for the caller's one log line ("every create waits until 17:53", "asked again in 15 s",
        /// or "" for a 429).</returns>
        std::wstring _noteTopicCreateRefused(const std::wstring& sessionId, const TgResult& r);
        /// <summary>
        /// Deletes a session's topic with deleteForumTopic and forgets it: the record, the mirror, the card state, the outbox items
        /// queued for it and its history batch. A refusal of Telegram's flood control keeps the record (the sync plans the delete
        /// again after the pause); any other failure drops the record anyway, and a topic already gone is no failure. §21.31: a
        /// topic deleted because its session went IDLE (`reason` "idle", the sync's D25 grace) also joins the main view's idle
        /// notice (_idleNoticePending, told by _flushIdleNotices), with the title and the square its name showed. Tick thread (a
        /// direct call, paced by _awaitCallSlot).
        /// </summary>
        /// <param name="sessionId">The session whose topic goes.</param>
        /// <param name="reason">Why, for the log and the idle notice: "idle", "closed", "not a claude tab", "left its tab", ….</param>
        void _deleteTopic(const std::wstring& sessionId, const std::wstring& reason);
        /// <summary>
        /// PERSISTENCE.md §16 — the WINDOW HOLD: asks the app (ServiceHooks::sessionHeld) whether a live window holds a saved
        /// tab of the session that its restore could not make. The topic sync keeps such a session's "closed" topic instead
        /// of deleting it (deleteForumTopic takes the topic's whole history). Tick thread.
        /// </summary>
        /// <param name="sessionId">The session the sync would delete the topic of.</param>
        /// <returns>
        /// True when a window holds it — and also when the hook threw (logged, Rule #18): "held" only keeps a topic one tick
        /// longer, while a wrong "not held" would delete one. False when no hook is set (the harness) or none holds it.
        /// </returns>
        /// <remarks>Never throws.</remarks>
        bool _sessionHeldByAWindow(const std::wstring& sessionId) const noexcept;
        /// <summary>
        /// Tells the chat's MAIN VIEW which sessions went idle (§21.31, the user's request of 2026-10-19: "send a message in the all
        /// chat that &lt;title&gt; is idle"): once IdleNoticeDue says the collected deletes have settled, ONE silent line names them
        /// all (BuildIdleNoticeHtml), so a burst — an app start lets every expired idle topic go at once — never floods the main
        /// view or the chat's flood budget. The pending entries live in memory only: a quit within the wait (at most
        /// kIdleNoticeMaxWaitMs) loses that line, never anything else. Tick thread, after the topic sync.
        /// </summary>
        /// <param name="nowMs">The clock (Unix ms).</param>
        void _flushIdleNotices(int64_t nowMs);
        /// <summary>
        /// Updates a session's topic in ONE editForumTopic: its ICON to the state's (StateTopicIcon) and its name to
        /// TopicDisplayName(state, square, title, true) while state icons are wanted (§21.22) — a state change then changes only
        /// the icon —, else the glyph form with any state icon the topic shows removed. Records the title, the state, the square,
        /// the form and the icon's id (§21.46: what makes a re-icon after a change of StateTopicIcon's table not due again) (a
        /// refused rename is recorded too, so it is not retried every tick — except a refusal of Telegram's flood
        /// control, a refused ICON, which turns the state icons off for the run and leaves the topic due in the glyph form, and a
        /// call that got NO ANSWER at all, which stays due and is made again at the next tick, §21.29).
        /// The square is ChooseNameColor's: the tab's color once it has held, else the one the name shows. When the TITLE
        /// changed, or the tab's COLOR changed from one square to another under a settled mode, a silent line in the topic says
        /// so (BuildTopicChangeNoticeHtml — the user's "a message like whatsapp does for group chat name changed", §21.13); a
        /// state-only change and a quiet re-square or re-form get none. The card is refreshed after a rename Telegram took.
        /// Tick thread (a direct call, paced by _awaitCallSlot).
        /// </summary>
        /// <remarks>
        /// §21.29 (the user's rule of 2026-10-19): the change line is a rename's ONLY answer (a /rename in the topic posts no reply
        /// of its own), so it is never dropped. A topic whose history is still being replayed HOLDS its line (HoldTopicChangeLine,
        /// persisted in the topic's record), and _pumpBackfill tells it once the replay is done (TakeHeldTopicChangeLine): one line
        /// from the first held change's start to the name the topic shows then. TOPIC_NOT_MODIFIED (the topic shows this name and
        /// icon already) counts as a rename Telegram took, so a rename whose lost answer was made again still tells its line.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="title">The title the name shows from now on.</param>
        /// <param name="state">The state the topic shows (its icon, or its name's glyph in the glyph form).</param>
        void _renameTopic(const std::wstring& sessionId, const std::wstring& title, SessionState state);
        /// <summary>
        /// Whether the topics show their sessions' states as their ICONS (§21.22, TopicRecord::stateIcon) — true until Telegram
        /// refuses a topic icon in this run (TopicIconRefused; then the glyph form, §21.11, until the bot starts again). Any
        /// thread.
        /// </summary>
        /// <returns>True when the state icons are wanted.</returns>
        bool _stateIconsWanted() const noexcept;
        /// <summary>
        /// The topics' states (their icons, §21.22 — or their names' glyphs in the glyph form, §21.11) and color squares
        /// (§21.13), once per tick after the sync: at most one rename (PickNameRename over the sync's facts with
        /// _stateIconsWanted: the states that need the user, then a tab's color change, then the quiet re-squares, re-forms and
        /// §21.46's re-icons) and only while the last minute's calls leave room for its two calls (NameRenameFits), no 429 pause runs
        /// and no long 429 parks editForumTopic, the start-up hold is over and no recreation is under way. A due rename that
        /// finds no room stamps _renameWaitingSinceMs, and the history replay holds until it went (HistoryYieldsToRename):
        /// renames come after the live traffic and BEFORE the replay. Tick thread; never throws (Rule #18 inside).
        /// </summary>
        void _stateNameTick() noexcept;
        /// <summary>
        /// The DIRECTORY (§21.16), once per tick after the names, at most every kDirectoryCheckMs: builds the model — the fleet
        /// counts from the sync's facts and the registry's queues, the dedicated topics (_directoryTopics), every tag of the
        /// session store joined with the open tabs that carry it, and every open Claude tab as a candidate of the Recent activity
        /// section (§21.16.8) — renders it (RenderDirectory, which lists only the tags an open tab carries: the user's "Tags with 0
        /// tabs should not be shown", and at the bottom the ten newest tabs that are not stationary) and does what DecideDirectoryAction
        /// says: POST a new message in the chat's main view and pin it (_onDirectoryPosted, _pinDirectory), or EDIT the one it
        /// has (_editDirectory) when its content or form is not the wanted one and the edit gap has passed. Skipped while the
        /// facts are incomplete (the start-up hold, a recreation), before the session store's start-up warm-up is done (its
        /// first whole read opens every record file), before the bot's username is known (the links need it), and while a
        /// 429 pause runs or a long one parks a method the directory uses. Tick thread; never throws (Rule #18 inside).
        /// </summary>
        void _directoryTick() noexcept;
        /// <summary>
        /// The chat's DEDICATED topics, in the order the directory lists them: 🔎 Search today (its thread, 0 until it is
        /// made; its icon color). A new dedicated topic adds its entry here. Tick thread; takes `_mtx`.
        /// </summary>
        /// <returns>The topics.</returns>
        /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
        std::vector<DirectoryTopic> _directoryTopics() const;
        /// <summary>
        /// Telegram's answer to the directory's POST: a message id makes it THE directory (MessagingState's fields; its form
        /// from the answer — a rich send that fell back to HTML is classic, and that content's rich form counts as refused)
        /// and asks for its pin; a refusal backs off kDirectoryRetryMs. An answer of a send this run already forgot (a stall,
        /// kDirectoryStallMs) is not taken: a message it made after all is deleted, so the chat never holds two directories.
        /// Send thread.
        /// </summary>
        /// <param name="serial">The send's number (_directorySerial when it was queued).</param>
        /// <param name="hash">The content hash of what was sent.</param>
        /// <param name="wantRich">The rich form was asked for.</param>
        /// <param name="r">Telegram's answer (the rich send's, or its classic fallback's).</param>
        void _onDirectoryPosted(uint64_t serial, uint32_t hash, bool wantRich, const TgResult& r);
        /// <summary>
        /// Edits the directory message in place (§21.16): a RICH edit when `wantRich` (a refusal — RichEditRefusalWantsFallback —
        /// is made again with the classic render, in its own outbox place and without a key, so it never replaces a newer
        /// edit), else a classic edit. Keyed "dir:edit": a newer edit replaces a queued one. Tick thread.
        /// </summary>
        /// <param name="messageId">The directory message.</param>
        /// <param name="r">The render.</param>
        /// <param name="wantRich">The form to edit it into.</param>
        /// <param name="serial">The send's number (_directorySerial when it was queued).</param>
        /// <exception cref="std::bad_alloc">If an item cannot be allocated.</exception>
        void _editDirectory(int64_t messageId, const DirectoryRender& r, bool wantRich, uint64_t serial);
        /// <summary>
        /// Telegram's answer to a directory EDIT: taken (or "not modified") records the content and the form the message
        /// shows, and the run's FIRST taken edit is logged with what it lists; "the message is gone"
        /// (DirectoryEditFoundNoMessage — the user deleted it) forgets the message and posts a new one after
        /// kDirectoryRepostGapMs; any other refusal backs off kDirectoryRetryMs. A stale serial is ignored. Send thread.
        /// </summary>
        /// <param name="serial">The edit's number.</param>
        /// <param name="hash">The content hash of what was sent.</param>
        /// <param name="messageId">The message that was edited.</param>
        /// <param name="wantRich">The rich form was asked for.</param>
        /// <param name="r">Telegram's answer.</param>
        /// <param name="shownRich">The form the message shows when the edit took (or was found unchanged).</param>
        /// <param name="what">What the edited render lists (DescribeDirectoryRender), for that first log line.</param>
        /// <exception cref="std::bad_alloc">If a log line cannot be allocated.</exception>
        void _onDirectoryEdited(uint64_t serial, uint32_t hash, int64_t messageId, bool wantRich, const TgResult& r, bool shownRich, const std::wstring& what);
        /// <summary>
        /// Pins the directory message (pinChatMessage, silent; keyed "dir:pin"), once per message and run: a refused pin is
        /// logged and tried again at the next start. Telegram's "pinned a message" note that the pin leaves in the chat is
        /// deleted when it comes back through getUpdates (_handleMessage). Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="messageId">The directory message.</param>
        /// <exception cref="std::bad_alloc">If the item cannot be allocated.</exception>
        void _pinDirectory(int64_t messageId);
        /// <summary>The last sync's facts of one session (tick thread; null when the sync did not list it).</summary>
        const TabFact* _lastFact(const std::wstring& sessionId) const noexcept;
        /// <summary>The tab-color mode the last sync resolved the colors under (the settings' before the first sync). Any thread.</summary>
        TabColorMode _currentColorMode() const noexcept;
        /// <summary>
        /// The color square for a session's title in a message (§21.13, every place a title is printed): TgTitleColorSquare
        /// of its tab color, resolved like the tab (ResolveSessionColorHex under _currentColorMode); a session the registry does
        /// not know (an old one the Search found) wears its folder's color, `dirFallback`, like the Sessions page's chip. Any
        /// thread: it reads dir-colors.json through its cache. Never throws: a failure is logged (Rule #18) and gives "".
        /// </summary>
        /// <param name="s">The session (null = the registry does not know it).</param>
        /// <param name="dirFallback">The working folder of a session the registry does not know ("" = no square).</param>
        /// <returns>The square, or "" (the "Remove colors" mode, nothing known).</returns>
        std::wstring _titleSquare(const SessionInfo* s, const std::wstring& dirFallback = {}) const noexcept;
        /// <summary>
        /// Recreates ONE session's topic in a mode (§21.11, /recreate in the topic): the topic is deleted with its messages and
        /// made again at once with its session's whole history, rendered verbose or not (TopicRecord::verbose = `verbose`).
        /// Tick thread (the requests come from the poll thread through `_recreateOne`).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="verbose">0 = the conversation only, 1 = verbose.</param>
        void _recreateOneTopic(const std::wstring& sessionId, int verbose);
        /// <summary>Whether a topic is verbose now (TopicIsVerbose with the default for all topics). Any thread.</summary>
        bool _topicVerbose(const TopicRecord& t) const noexcept;
        /// <summary>
        /// Starts the RECREATION (§21.8): every session topic's thread moves to MessagingState::orphanThreads (persisted),
        /// the topic map, the mirrors and the cards are cleared, queued work for the old topics is dropped, the layout is
        /// recorded as current, and a silent note in the 🔎 Search topic says what happens. The sync then deletes the
        /// orphans (paced, a few per tick) and, once they are all gone, makes the list again — oldest first, so it
        /// comes out in MOST RECENT order. Tick thread only.
        /// </summary>
        /// <param name="why">Why (logged and named in the note).</param>
        void _recreateTopics(const std::wstring& why);
        /// <summary>
        /// Deletes up to `budget` of the RECREATION's orphan threads (paced), removing each from the list whatever
        /// Telegram answered (a topic already gone is fine; a refusal is logged — a later delete by hand is the user's).
        /// Tick thread only.
        /// </summary>
        /// <param name="budget">At most this many deletes.</param>
        /// <returns>How many were attempted.</returns>
        size_t _deleteOrphanTopics(size_t budget);
        /// <summary>
        /// The HISTORY replay's pump (§21.9), once per tick: while a batch is going out it only waits (ONE batch in the
        /// whole outbox at a time — small memory, a strict order); when the batch's last message was answered it moves that
        /// topic's backfillPos on (a stalled batch, kBackfillStallMs, is dropped and sent again from the old position);
        /// then it picks the next topic with history pending — the highest-ranked in MOST RECENT order first, the sessions
        /// the user cares about now — reads the next window of its transcript (complete turns only), renders it
        /// (RenderHistory) and queues the posts at the History priority (sent only when nothing else is queued, one per
        /// kBackfillGapMs), silent, the user's turns as the user when secretary mode works. It waits while a RECREATION is
        /// still deleting the old topics or making the new list (5 minutes at most), so the replay goes most recent first over
        /// the whole list. When no history is pending after a recreation, it asks for the full re-sort of the list. Tick
        /// thread; never throws (Rule #18 inside).
        /// </summary>
        void _pumpBackfill() noexcept;
        /// <summary>
        /// Keeps Telegram's topic list in the side panel's MOST RECENT order (§21.9, §21.52): after a RECREATION's history
        /// replay (MessagingState::resortWholeList), the whole list (PlanTopicResort — every card is new then, so every delete
        /// works); otherwise, at most once a minute and only when everything is quiet (nothing queued, no replay, no session
        /// running, no topic posted in the last half minute), the fewest re-posts that put the list's TOP kResortTopTopics in
        /// order (PlanTopicResortTop: never more than that, never skipped). The old cards a re-sort replaces are deleted together
        /// at its end (_flushResortDeletes). Never during the start-up hold or a recreation (the order keys are incomplete then).
        /// The re-posts themselves run in the next tick's per-topic pass, one per tick. Tick thread; never throws (Rule #18 inside).
        /// </summary>
        void _resortTick() noexcept;
        /// <summary>
        /// Agentmaster §21.52: deletes the old cards the re-sort replaced (`_resortReplaced`) in as few deleteMessages calls as
        /// possible (PlanCardDeleteBatches: up to kDeleteMessagesMaxIds each; 24 cards = 1 call) — once the re-sort's last re-post
        /// went out (no card waits for its re-post any more), or 5 minutes after the first replaced card, whichever comes first. A
        /// card too old to delete is left (§21.51). Tick thread; never throws (Rule #18 inside: a failed flush leaves the old cards,
        /// whose buttons still work).
        /// </summary>
        void _flushResortDeletes() noexcept;
        /// <summary>
        /// Takes the per-chat pacing slot that the send thread's outbox uses (kSendGapMs), waiting for it, before a
        /// DIRECT call of the tick thread (createForumTopic, deleteForumTopic, editForumTopic) — such calls counted
        /// against the chat's ~1 call/s budget without waiting for it before §21.8 (a recreation makes ~150 calls).
        /// Counts the call in the traffic census.
        /// </summary>
        /// <param name="method">The Bot API method (the census key, and the key the flood parking holds).</param>
        /// <returns>True when the call may go; false when the service is stopping, or when a long 429 parks the method
        /// (_floodParking) — the caller must not make it, and leaves the work for a later tick (Stop aborts only the request
        /// in flight, so a call started now would hold Stop's join for its timeout; a parked method would only collect
        /// another refusal).</returns>
        bool _awaitCallSlot(const wchar_t* method);
        /// <summary>
        /// Brings the topic's STICKY card up to date (§21.5, §21.6): posts it when there is none, re-posts it at the
        /// bottom once newer posts have settled, and otherwise edits it in place when its text changed — never when
        /// the topic already shows that text (TopicRecord::cardTextHash, which survives a restart). `force` skips
        /// the edit gap (a state change, a rename); `ping` asks for a re-post WITH SOUND, kept until it can be sent
        /// (a card post still in flight, or a refused one waiting its minute).
        /// </summary>
        /// <remarks>
        /// §21.15: the card's title is a chip when titled messages go rich (_titleChipsWanted). The comparison hash is taken over
        /// the card's classic render, so it does not move with the form; a card whose text is unchanged but whose FORM is not the
        /// wanted one (TopicRecord::cardRich — every card posted before the chips, or after the rich switch flipped) is re-edited
        /// only when _takeCardFormatSlot gives it the turn: one card per kCardFormatGapMs, within the chat's call budget.
        /// §21.24: the card shows the page its CardState holds (CardPage: Main unless ⚙ Session was tapped), and raising a ping
        /// takes it back to Main, where the state's own action is. `tapped`: the user tapped a button that changes the card itself (its
        /// page), so the edit goes at the priority of an answer to the user (SendPriority::Final) instead of the cards' own, and
        /// the keyboard flips at once even behind a busy outbox.
        /// §21.28: a tapped button that waits for this card's NEXT change (CardState::tapHolds) makes the change go now — past the
        /// edit gap, at the priority of an answer — and the edit or post that carries it holds the tap's answer until Telegram has
        /// answered it. A refresh that cannot change the card yet (a post in flight, a refused post's minute) while a tap is in
        /// scope stashes the tap there (_awaitCardChange), so the change that follows answers it; one that finds the card already
        /// showing this text holds nothing (the tap is answered at once).
        /// §21.42 + §21.49: while the cards carry pictures, every post and edit carries the picture the card has (CardPictureToCarry:
        /// a 🖼️ tap's new picture until a send delivered it, else the held photo by its file_id) - none of them reads the screen.
        /// A tap's picture that no queued post or edit carries yet makes a PICTURE-ONLY edit even when the card's text and buttons
        /// are what it shows: at an answer's priority, holding the tapped button, without moving the card's edit gap. And a card
        /// whose ONLY change is 🖼️ itself (the cog's switch flipped, or the first start of a build that has the button) is re-edited
        /// through the slow upgrade's slot like a form-only change, so adding the button never edits the whole chat in a burst.
        /// §21.67: an edit must be worth its call. What the topic shows is what Telegram answered; while an edit is on its way, the
        /// card is compared with what that edit will show. One still in the outbox is brought up to date in its place (the same
        /// call says the newest), and taken back when the card is again what the topic shows. Any other difference goes by
        /// DecideCardEdit: a changed fact now or after the gap, a ticking context size or a draft being typed only with the next
        /// change, and a difference no fact explains (a restart, a new day, the global pause, a new build's layout) through the slow
        /// lane. A ring goes at the head of the queue, with its topic's earlier posts before it (_liftThreadPosts).
        /// </remarks>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="force">Edit now, past the edit gap.</param>
        /// <param name="ping">Re-post the card with sound (kept until a post can carry it).</param>
        /// <param name="tapped">A button on the card changed it: edit at the priority of an answer.</param>
        /// <param name="known">The session as the caller already copied it (the tick's per-topic pass), so the card is built from
        /// that copy instead of a second full SessionRegistry::Get; nullptr = read the registry now. A copy taken earlier in the
        /// same pass may miss a change made since then; that change reaches the card at the next refresh.</param>
        void _refreshCard(const std::wstring& sessionId, bool force, bool ping = false, bool tapped = false, const SessionInfo* known = nullptr);
        /// <summary>
        /// The SLOW FORM UPGRADE's gate (§21.15): whether the card of `sessionId`, unchanged but shown in the other form, may be
        /// re-edited now. One such edit per kCardFormatGapMs across all topics, none while a 429 pause runs or a long one parks
        /// editMessageText, none while the last minute's calls leave no room for one more under kHistoryCallsPerMinute, and never
        /// for a card whose rich form Telegram refused for this very text (CardState::richRefusedHash). Taking the slot stamps it
        /// and logs how many cards still wait. Takes `_mtx`. §21.49: a card whose only change is its 🖼️ button (`pictureButton`)
        /// takes the same slot - the same one edit per gap across all topics, shared with the form upgrade - and its log line says
        /// so instead of counting the form's cards. §21.67: so does a card whose session did not change, only how it is drawn
        /// (SlowCardEdit::Drawing), and the lane opens kCardSlowEditsOpenMs after the bot's start: a card edited while the start is
        /// still settling is edited twice.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="hash">The card's classic hash (what TopicRecord::cardTextHash holds).</param>
        /// <param name="wantRich">The form wanted (_titleChipsWanted).</param>
        /// <param name="wantLinked">§21.17: whether the card's title should link to its topic (the bot's username is known). A card
        /// that lacks its link is upgraded through this slot too, even when Telegram refused its rich form for this text (the
        /// edit then falls back to the classic form, which carries the link).</param>
        /// <param name="why">What the edit is for (the refused-form rule and the log line's words).</param>
        /// <returns>True when the card is re-edited now.</returns>
        bool _takeCardFormatSlot(const std::wstring& sessionId, uint32_t hash, bool wantRich, bool wantLinked, SlowCardEdit why = SlowCardEdit::Form);
        /// <summary>
        /// The bot's @username WITHOUT the '@' for the topic links of titles (§21.17), "" until this run's first getMe answered.
        /// A copy of `_botUsername` behind its own LEAF lock (`_linkBotMtx`), so every send path can read it whatever its caller
        /// holds: some callers of _sendText / _editText hold `_mtx`, which guards `_botUsername`. Any thread.
        /// </summary>
        /// <returns>The username; "" = no links yet (titles go as copy chips / plain mentions, as before §21.17).</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        std::wstring _linkBot() const;
        /// <summary>
        /// §21.54: rebuilds the THREAD -&gt; TITLE ROW snapshot (`_titleRows`) from the topic records — each session topic's thread,
        /// with its session, the title its record holds and the square its name shows — so every send path can put the session's
        /// title row on a message whatever lock its caller holds. Tick thread: once per tick right after the topic sync and the
        /// name tick (every create, rename, rekey and delete of the tick is in), and once before the first tick. A message sent in
        /// between (a reply on the poll thread) reads the last snapshot: a title renamed this very tick shows from the next one.
        /// </summary>
        /// <remarks>
        /// Takes `_mtx` (to read the records), then `_titleRowsMtx` (to swap the map in) — never both at once, so it must not be
        /// called with `_mtx` held. Its cost is one copy of ~600 short records per 1.5 s tick. Never throws: an allocation failure
        /// keeps the previous snapshot (logged, Rule #18).
        /// </remarks>
        void _refreshTitleRows() noexcept;
        /// <summary>
        /// §21.54: the TITLE ROW token (TopicTitleRow, with the ⤴ lift) of the session whose topic is `threadId`, from the snapshot
        /// `_refreshTitleRows` keeps. "" for a thread that is no session's topic — the main view (0), the 🔎 Search topic, a new
        /// thread still in its wizard — so those messages get no row. Any thread; `_titleRowsMtx` only (a LEAF lock), so a caller may
        /// hold `_mtx`.
        /// </summary>
        /// <param name="threadId">The message's topic.</param>
        /// <returns>The token; "" when no session owns the thread.</returns>
        /// <exception cref="std::bad_alloc">If the token cannot be allocated.</exception>
        std::wstring _titleRowToken(int64_t threadId) const;
        /// <summary>
        /// §21.54: _titleRowToken's row in its CLASSIC render — "🟦 &lt;a href&gt;title&lt;/a&gt;" with the topic link once the bot's
        /// username is known (_linkBot) — for what has no rich form: a caption, a classic-edited card (the question and /add-dir
        /// cards), a chunk after the first of a message that goes as HTML. Any thread; leaf locks only.
        /// </summary>
        /// <param name="threadId">The message's topic.</param>
        /// <returns>The rendered row; "" when no session owns the thread.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring _titleRowClassic(int64_t threadId) const;
        /// <summary>
        /// The thread of a session's topic (§21.17): what a reply that names the session links its title to. Takes `_mtx` — never
        /// call it with `_mtx` held.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>Its topic's message_thread_id; 0 when it has no topic (closed, idle, Codex) — the title then links nowhere.</returns>
        int64_t _threadOf(const std::wstring& sessionId) const;
        std::optional<SessionInfo> _session(const std::wstring& sessionId) const;

        // ----- the mirror (Messaging.cpp) -----
        struct Mirror
        {
            std::wstring pendingText; // assistant text not yet known to be a remark or the final reply
            std::wstring workLog; // the current turn's work-log text (plain, before escaping)
            int64_t workLogMessageId{ 0 };
            int64_t workLogLastEditMs{ 0 };
            bool workLogDirty{ false };
            /// <summary>
            /// The work-log SEGMENT number: a remark posted as its own message closes the segment (the tools that
            /// follow start a new work-log message below the remark, §21.5), and a create that was in flight for
            /// the closed segment must not hand its message id to the new one — its callback compares this.
            /// </summary>
            uint32_t workLogGen{ 0 };
            bool turnOpen{ false };
            SessionState lastState{ SessionState::Idle };
            int64_t lastStateMs{ 0 };
            /// <summary>
            /// One sound per "the session needs you" (§21.6): the turn's question or plan was posted (with sound) —
            /// the NeedsApproval edge that follows rings nothing more; and the card was re-posted with sound for a
            /// NeedsApproval edge (a permission prompt, or the edge seen before the question's line) — the question
            /// posted after it goes out silent. Both clear when the turn runs on or a new one starts.
            /// </summary>
            bool awaitingAnswer{ false };
            bool approvalPinged{ false };
            std::unordered_map<std::wstring, std::wstring> toolNames; // tool_use id -> name (to label a failed result)
            int64_t lastTranscriptCheckMs{ 0 };
            int64_t lastResolveMs{ 0 };
            /// <summary>
            /// PRESSURE_POINTS.md §6 — the follow's change gate (_followTranscript): the transcript the last read was of, whether
            /// that read reached the file's end (no torn line or capped read left behind), the watch's epoch and transcript
            /// sequence taken just before it, and when it stat'ed. While all of them still hold and the watch is healthy, nothing
            /// was written to the file since, and the tick skips its stat — at most kFollowResyncMs apart.
            /// </summary>
            std::wstring followPath;
            bool followCaughtUp{ false };
            uint64_t followSeenEpoch{ 0 };
            uint64_t followSeenTranscriptSeq{ 0 };
            int64_t followLastStatMs{ 0 };
            /// <summary>
            /// §21.12: the current turn's PROMPT (its message id as its send answers; see PromptRef) — the final reply quotes it
            /// and its status follows the turn. Null until the mirror sees a prompt in this run (then rebuilt from the
            /// TopicRecord's persisted promptMessageId).
            /// </summary>
            std::shared_ptr<PromptRef> promptRef;
        };
        /// <summary>
        /// The card's transient state per session, apart from the Mirror on purpose: the tick works on a COPY of a
        /// session's mirror and writes it back, so anything _refreshCard records in the map during that window would
        /// be overwritten (the old lastCardText / lastCardEditMs were, and a card was edited twice). Under `_mtx`.
        /// </summary>
        struct CardState
        {
            int64_t lastEditMs{ 0 }; // when the card was last sent or edited (the edit gap counts from it)
            SessionState lastState{ SessionState::Idle }; // the state the card last showed (a change edits at once)
            bool pingWanted{ false }; // a re-post WITH SOUND is owed (see _refreshCard)
            bool repostWanted{ false }; // a SILENT re-post is owed: the list's re-sort (§21.9) moves this topic up
            // §21.24: the page of buttons the sticky card shows (⚙ Session flips it to Session; ◀ Back and a ping take it back to
            // Main). In memory only, like the rest of this state: after a restart every card shows Main again.
            CardPage page{ CardPage::Main };
            // §21.15: the classic hash (TopicRecord::cardTextHash) of the card text whose RICH form Telegram refused (it went as
            // HTML). The slow form upgrade skips the card while its text is that one, so a refusal is not retried every gap; a
            // changed text tries the rich form again. 0 = none refused.
            uint32_t richRefusedHash{ 0 };
            // §21.28: the tapped buttons whose ANSWER waits for this card's NEXT change — a directory dot (its re-post makes the topic
            // first in the list), a 🔄 Restart / ▶ Reactivate / 🔧 Resume or a confirmed restart, park or interrupt (the card that
            // shows the new state), and a page flip that met a card post in flight (_awaitCardChange). _refreshCard's next edit or
            // post takes them (going at once, at an answer's priority) and holds them until Telegram answered it; a card dropped
            // with its topic lets them go, and the hold's limit answers a tap whose card never changes (kTapAnswerHoldMaxMs).
            std::vector<TapHoldRef> tapHolds;
            // §21.49: the generation of this card's newest 🖼️ read (_cardPictureFromTap; §21.55: or state edge's read,
            // _readEdgePicture). The read is asynchronous (a window reads
            // the screen, the worker draws it), and the drawing worker and the read's continuation compare this number to drop a read
            // whose card moved on. Taken from the service-wide _cardPictureGen: a card state is made anew when its topic is rebound
            // or recreated, and a read of the old one that settles late must never match the new one's number by chance - it would
            // hand an old screen to the new card.
            uint64_t pictureSeq{ 0 };
            // §21.49: when a 🖼️ tap's work began for this card (GetTickCount64 ms; 0 = none runs): its read, its drawing and the card
            // edit that carries its picture. A second tap meanwhile is answered "already taking it" (CardPictureTapBusy) instead of
            // reading and uploading the same screen twice. Cleared when the read brings no picture or when Telegram answered the
            // send that carried it (_settleTapPicture); past kCardPictureTapBusyMs a new tap goes anyway (a send never answered).
            // §21.55: a state edge's read marks the card busy the same way (_readEdgePicture), so a tap meanwhile is told the screen
            // is being taken, and an edge never reads while a tap's work runs (_startDueEdgePictures waits for it).
            int64_t tapPictureSinceTickMs{ 0 };
            // §21.49: the picture a 🖼️ tap took - or, since §21.55, a state edge's read (tapPictureFromEdge) - waiting to be
            // delivered: EVERY post and edit of this card carries it (CardPictureToCarry) until Telegram answers one of them - its
            // answer records the photo the card shows (TopicRecord::cardPictureFileId, reused by every later post and edit) or,
            // refused or failed, drops it (_settleTapPicture matches the answered call's picture by identity). Null = none waiting.
            std::shared_ptr<const CardPicture> tapPicture;
            // §21.49: a post or edit carrying tapPicture is queued already, so _refreshCard makes no picture-only edit for it (a
            // status edit or a re-post decided meanwhile carries it too, and the outbox keeps the newest edit of the card).
            bool tapPictureQueued{ false };
            // §21.55: tapPicture came from a state edge, not a 🖼️ tap: no tap waits for it (no toast; its failure is a log line),
            // its picture-only edit goes at the cards' own priority, and it may wait for a re-post that is coming anyway instead of
            // an edit of its own (CardEdgePictureWaitsForRepost). Cleared with tapPicture.
            bool tapPictureFromEdge{ false };
            // §21.55: when that edge's picture was handed to the card (GetTickCount64 ms; 0 = none): the bound of its wait for the
            // re-post (kCardEdgePictureRepostWaitMs). Cleared with tapPicture.
            int64_t tapPictureReadyTickMs{ 0 };
            // §21.55: the picture this card owes for a state edge - a turn's end, an Error, a Needs approval (CardPictureEdgeFor) - and
            // when its read is due (GetTickCount64 ms; 0 = none owed): kCardPictureSettleMs after the edge, once Claude Code has drawn
            // the state. Set by _noteCardPictureEdge and replaced by the session's next edge (any edge: one that takes no picture
            // clears it); started by _startDueEdgePictures (the chat-wide gap, no flood pause, no 🖼️ tap's work on this card); a
            // 🖼️ tap meanwhile takes its place (_cardPictureFromTap); dropped unread past kCardPictureEdgeMaxWaitMs.
            CardPictureEdge edgePicture{ CardPictureEdge::None };
            int64_t edgePictureDueTickMs{ 0 };
            // §21.55: until when this card's RING - pingWanted's re-post with sound, for a Needs approval or an Error the topic was
            // not told about - waits for the edge's picture (GetTickCount64 ms; 0 = the ring waits for nothing): the user's pick
            // "Ring with the picture" (2026-11-14), so opening the notification shows the state's own screen. kCardRingWaitMs after
            // the edge at most; a read that brings no picture, a picture dropped unread or the session's next edge ends the wait at
            // once (CardRingWaitsForPicture), and a change into Running before the ring went drops the ring itself.
            int64_t ringWaitsUntilTickMs{ 0 };
            // §21.67: the newest EDIT of this card that Telegram has not answered yet - what it puts on the card (textHash 0 = none
            // waits), its number (an older edit's late answer must not end a newer one's wait), the form it asks for, and when it was
            // queued (kCardEditAnswerStallMs: an answer that never comes is forgotten). While one waits, the card is compared with
            // THIS face: it is what the topic will show.
            CardFace queued;
            uint64_t queuedSerial{ 0 };
            bool queuedRich{ false };
            bool queuedLinked{ false };
            int64_t queuedAtTickMs{ 0 };
            // §21.67: the facts and the draft the shown card stands for: recorded with every answered post and edit; before the
            // first of a run, what the card's first look found - so what differs then came with the restart, not from the session
            // (0 when the topic's record knows no text: the card is another conversation's, and any facts are a change).
            uint32_t shownFacts{ 0 };
            uint32_t shownDraft{ 0 };
            // §21.67: the last look: the wanted text's hash and its facts (rendered again only when the text moved; 0 = no look yet),
            // and the draft's words with the moment they last changed (0 = before the first look: they have stood still).
            uint32_t seenHash{ 0 };
            uint32_t seenFacts{ 0 };
            uint32_t seenDraft{ 0 };
            int64_t draftSinceTickMs{ 0 };
            // §21.67: the same for the context size (thousands of tokens): how long it has stood still (kCardContextSettleMs).
            int64_t seenContextK{ 0 };
            int64_t contextSinceTickMs{ 0 };
            // §21.67: the text Telegram refused for good (a 4xx): not sent again until the card says something else. 0 = none.
            uint32_t refusedHash{ 0 };
            // §21.67: since when newer messages sit below the card (GetTickCount64 ms; 0 = none do): how long its edits have been
            // waiting for the re-post that replaces it (kCardEditRepostWaitMs).
            int64_t behindSinceTickMs{ 0 };
        };
        void _followTranscript(const std::wstring& sessionId, TopicRecord& topic, Mirror& m, const SessionInfo& s);
        void _applyItems(const std::wstring& sessionId, TopicRecord& topic, Mirror& m, const std::vector<TopicItem>& items, const SessionInfo& s);
        void _flushWorkLog(const std::wstring& sessionId, TopicRecord& topic, Mirror& m, bool force);
        /// <summary>Posts the assistant text gathered since the last tool call as ITS OWN silent message and rolls the work log, so the topic reads remark → tools → remark → … → reply (§21.5).</summary>
        void _postRemark(const std::wstring& sessionId, TopicRecord& topic, Mirror& m);
        /// <summary>
        /// Closes the turn with a message: the work log is finished, `html` is posted — with sound unless `sound` is
        /// false (D5 / M12: a turn's ONE message with sound; §21.6 posts an interrupt, or the text before an exit or an
        /// Error whose card rings instead, silently) — and the turn's work-log state is reset. With `markdown` (§21.11:
        /// Claude's own text) the message goes as a RICH message, `html` its fallback (_sendRich).
        /// </summary>
        void _postFinal(const std::wstring& sessionId, TopicRecord& topic, Mirror& m, const std::wstring& html, const std::wstring& why, bool sound = true, const std::wstring& markdown = {});
        /// <summary>Closes the turn WITHOUT a message (claude exited or failed with nothing more to say): the work log is finished and its state reset.</summary>
        void _endTurnQuietly(const std::wstring& sessionId, TopicRecord& topic, Mirror& m);
        void _appendWorkLog(Mirror& m, const std::wstring& line);
        /// <summary>
        /// §21.12, once per tick and topic: brings the LAST prompt's status up to the session's state (PromptTurnStatusFor) —
        /// an edit of the bot's prompt line, or a reaction on the user's own message — once its message id is known and the
        /// new state has held kPromptStatusSettleMs (an Error shows at once). Syncs the record's id from the mirror's
        /// PromptRef (or rebuilds the PromptRef from the record after a restart). Tick thread.
        /// </summary>
        void _updatePromptStatus(TopicRecord& topic, Mirror& m, const SessionInfo& s);
        /// <summary>Shows `status` on the topic's last prompt (an edit of our line, or a reaction on the user's message; None removes it) and records it. Tick thread.</summary>
        void _showPromptStatus(TopicRecord& topic, PromptTurnStatus status);
        void _onStateEdge(const std::wstring& sessionId, TopicRecord& topic, Mirror& m, const SessionInfo& s);
        void _syncReactions(const SessionInfo& s);

        // ----- inbound (Messaging.Inbound.cpp) -----
        void _handleUpdate(const json::Value& update) noexcept;
        /// <summary>
        /// One message (or one edit) of the owner's private chat with the bot, routed by where it was written: the bot's own
        /// service messages (a rename notice and the directory's pin note are deleted), a sender other than the paired owner
        /// (dropped), what the bot itself sent as the user (secretary mode — never a new prompt), a thread the user created (its
        /// §21.17 picker), a rename of a session's topic, a text-less message, /search-tab and /search from any thread (§21.19),
        /// the 🔎 Search topic, a session's topic (an edit replaces a still-queued prompt), the main view (the help line), a
        /// recreation's old topic, and any other thread (held for a new session, _holdForNewThread). A thread that is a
        /// session's topic but still has its new-thread bind is being bound by the tick right now: its message joins the bind
        /// behind the messages it holds (an edit replaces one there), so the session gets them in the order the user wrote them.
        /// Poll thread; called through _handleUpdate, which catches what it throws.
        /// </summary>
        /// <param name="msg">The Telegram Message object.</param>
        /// <param name="edited">True for an edited_message update.</param>
        /// <param name="fromVoiceLane">§21.43: true when the TICK hands over a message a voice lane held (it waited behind a voice
        /// note of its thread); it then skips the voice lanes, so it is never held a second time.</param>
        /// <exception cref="std::bad_alloc">If memory runs out (the registry, the held lists and the outbox copy what they
        /// keep); a handler it routes to may throw the same.</exception>
        void _handleMessage(const json::Value& msg, bool edited, bool fromVoiceLane = false);
        /// <summary>
        /// A tapped inline button (a callback_query update): a stateless Search button, a Search pick, a directory dot, a new
        /// thread's picker, a card verb ("c:&lt;verb&gt;:&lt;session&gt;") or a single-use token ("t:…"), each carried out on the
        /// session's state NOW. §21.28: the tap's ANSWER (answerCallbackQuery — the end of the button's loading indicator, and its
        /// toast) is HELD while what the tap set off runs: the handler runs inside a TapScope of its own hold, so every outbox item
        /// it queues holds the answer until Telegram answered that call, the continuations it starts carry the tap along, and the
        /// handler's `answer(text)` only sets the toast. The answer goes when the last hold goes, or at the hold's limit
        /// (kTapAnswerHoldMaxMs); a tap from anyone but the paired owner is answered at once ("This bot is private."). Poll thread;
        /// called through _handleUpdate, which catches what it throws (the hold goes with the stack, and the answer then carries
        /// the toast set so far).
        /// </summary>
        /// <param name="cq">The Telegram CallbackQuery object.</param>
        /// <exception cref="std::bad_alloc">If memory runs out (the tap, its holds, the handler's replies).</exception>
        void _handleCallback(const json::Value& cq);
        /// <summary>
        /// A message in a session's topic: an Agentmaster /command runs, a refused one is answered, anything else is queued as the
        /// session's next prompt (a message older than kBacklogAgeMs is asked about first, D2).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="held">§21.17: the message was HELD by a new thread's picker and is handed over now that the session is up —
        /// it was read live when it came, so it is never asked about as backlog, however long the folder pick took.</param>
        void _handleTopicMessage(const std::wstring& sessionId, const json::Value& msg, int64_t threadId, bool held = false);
        /// <summary>
        /// A message in the 🔎 Search topic, read by the topic's own rules (§21.7, ClassifySearchTopicMessage): /clear and /reset
        /// clear THIS conversation, a fleet command runs, a session's or Claude Code's command is answered (this conversation is
        /// not a session), and anything else is a REQUEST asked of the Search agent (_askSearch). A request or a clear sent while
        /// Agentmaster was closed (D2, IsBacklogUpdate) is answered, never carried out unasked — judged by the message's date, or,
        /// for a VOICE NOTE's transcript (§21.43), when the note ARRIVED (its "am_voice_live" mark), so a slow transcription (a
        /// first worker start loads its model) never turns a live spoken search into backlog. Poll thread for a typed message;
        /// tick thread for a voice note's transcript and for a message that waited behind one in the topic's lane. Never called
        /// for an edit (an edited request is not asked again).
        /// </summary>
        /// <param name="msg">The Telegram message (a voice note's carries its transcript as the text).</param>
        /// <param name="threadId">The Search topic's thread.</param>
        /// <exception cref="std::bad_alloc">If a reply or the request cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the Search agent's factory throws when the agent cannot be made
        /// (_ensureSearchBridge); the caller logs it (Rule #18) and the next message tries again.</exception>
        void _handleSearchMessage(const json::Value& msg, int64_t threadId);
        /// <summary>
        /// Queues a message of a session's topic as a REMOTE prompt (D30: next in line — before the runner's own planned prompts,
        /// after earlier remote ones — and sent whatever the runner's mode), reacts ✍ on the user's message and starts a dormant
        /// tab so the queue can deliver. §21.34: a "/add-dir &lt;path&gt;" is WATCHED from here (_watchAddDir: its dialog becomes a
        /// card in the topic), and a bare "/add-dir" is refused with its usage line instead (a path input nobody here can fill).
        /// Poll thread, or the tick thread (a new thread's hand-over, a voice note's transcript).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="text">The prompt as it goes to the session.</param>
        /// <param name="messageId">The user's Telegram message (its reactions, the replies' quote, QueuedPrompt::remoteSource); 0 for
        /// a prompt the service writes itself (§21.25.9: a new thread's extra-folder /add-dir) — reactions then go nowhere
        /// (_react ignores 0) and replies quote nothing.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="fromBacklog">True when a backlog question's [Queue] queues it (the log says so).</param>
        /// <param name="addDirOption">§21.25.9: for a "/add-dir &lt;path&gt;", the dialog's option to press as soon as the dialog shows
        /// (1 for this session, 2 remember it) — chosen in a new thread's ➕ message before the session existed, so nobody is asked
        /// again and no 60 s default runs; 0 (the default) asks on the card as before. Ignored for any other text.</param>
        /// <param name="queuedId">§21.57.7: receives the new prompt's id when it was queued (a ➕ re-queue's own post becomes its ticket);
        /// nullptr (the default) = not wanted.</param>
        /// <param name="voiceSlotId">§21.65: the SLOT a voice note was given at its arrival ("" = none, the default): the words then
        /// FILL that prompt (_fillVoiceSlot — its place, id and ticket stay, a ⚡ Steer tapped meanwhile runs) instead of queueing a
        /// new one, and a slot that left the queue meanwhile is never queued again by this call.</param>
        /// <returns>True when the prompt went into the queue (or filled its slot); false when the session is closed, the text was
        /// refused (each answered in the topic), or the slot is gone.</returns>
        /// <exception cref="std::bad_alloc">If the prompt, a reply or a log line cannot be allocated.</exception>
        bool _queueRemotePrompt(const std::wstring& sessionId, const std::wstring& text, int64_t messageId, int64_t threadId, bool fromBacklog, int addDirOption = 0,
                                std::wstring* queuedId = nullptr, const std::wstring& voiceSlotId = {});
        /// <summary>
        /// Runs an Agentmaster /command in a session's topic — typed, or a card button that names one (§21.24) — and replies in the
        /// topic (a refused or unknown one says why). §21.28: called from a tapped button, it runs inside the tap's scope, so its
        /// replies hold the button's answer; the commands whose answer comes later carry the tap along — /screen and /screenimage
        /// in the window's reply (and the drawing's worker), /forksession and /newsession in their launch's revive.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="cmd">The command (name and arguments).</param>
        /// <param name="msg">The command message (its id: a reply quotes it); an empty object for a button.</param>
        /// <param name="threadId">The topic.</param>
        /// <exception cref="std::bad_alloc">If a reply, a request or a hold cannot be allocated.</exception>
        void _runSessionCommand(const std::wstring& sessionId, const RemoteCommand& cmd, const json::Value& msg, int64_t threadId);
        void _runSearchCommand(const RemoteCommand& cmd, const json::Value& msg, int64_t threadId);
        void _reply(int64_t threadId, const std::wstring& html, bool sound = false, json::Value markup = json::Value{}, int64_t replyTo = 0);
        void _sendHelp(int64_t threadId, bool searchTopic);
        std::wstring _tokenFor(std::wstring kind, std::wstring sessionId, std::wstring payload, int64_t ttlMs);
        // An action token's lifetime in hours as milliseconds (the backlog question lives 2 h, a confirm 1 h).
        static int64_t kTokenTtlMsFor(int hours) noexcept;
        void _sweepTokens();
        /// <summary>
        /// /sendnow and the /queue list's ▶ Send next now: the Manager's Send-now recipe for the session's FIRST waiting prompt —
        /// the delete check for a phone message (§21.57.6), the Sent mark committed to the store, then the one send seam
        /// (SessionRegistry::SubmitPrompt), rolled back to Pending with a line when it is not accepted. §21.65: when that first
        /// prompt is a voice note whose words are still being transcribed, nothing is marked or sent — its steer is remembered
        /// instead (_steerQueuedPrompt), so it goes the moment its words are in, and the reply says so. Poll thread.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="threadId">The topic (every answer is a reply there).</param>
        /// <exception cref="std::bad_alloc">If a reply or a record cannot be allocated.</exception>
        void _sendnow(const std::wstring& sessionId, int64_t threadId);
        /// <summary>
        /// /steer (§21.33): the words go into the session's input box NOW — the Manager's Send now with a new prompt, so a running
        /// turn takes them in at its next step — when DecideSteer says Send; otherwise (a tab whose claude is not started, one whose
        /// claude ended, a menu on the terminal) they wait FIRST in the queue, the reply says why, and a dormant tab is started.
        /// The prompt is a remote one (BuildSteerPrompt: its status is a reaction on the /steer message — ⚡ sending, 👨‍💻 taken,
        /// ✍ queued) placed before every waiting prompt (SteerInsertIndex). A send the delivery gate declines at once goes back to
        /// the queue and is answered at once; one the hosting window declines later is told by _sweepSteers. A /steer older than
        /// kBacklogAgeMs (written while Agentmaster was closed) is asked about like a plain message (D2), unless a new thread HELD
        /// it. Poll thread (from _handleTopicMessage; _runSessionCommand keeps a branch for any other path).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="words">The words after /steer (ParseRemoteCommand's args).</param>
        /// <param name="msg">The /steer message (its id: the reaction and the replies; its date: the backlog rule); an empty object
        /// when no message stands behind it.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="held">The message was held by a new thread's picker (§21.17): it is never backlog.</param>
        /// <exception cref="std::bad_alloc">If the prompt, a reply or a reaction cannot be allocated.</exception>
        void _steerRemotePrompt(const std::wstring& sessionId, const std::wstring& words, const json::Value& msg, int64_t threadId, bool held);
        /// <summary>
        /// §21.33, once per tick and topic (right after _syncReactions): looks at each steer this service SENT to the session
        /// (_steers) and acts on its outcome (ClassifySteerWatch). Words the hosting window put back in the queue get ✍ on their
        /// message and ONE line that says why (SteerDeclinedNoticeHtml over the facts the decline left); a watch that is taken,
        /// resolved, gone or expired is dropped without a word (the reactions and the delivery's own lines speak for those). Any
        /// OTHER session's watch past kSteerWatchMaxMs is dropped too: a session whose topic is gone is swept by no tick any more,
        /// and _steers must not keep its watches for the rest of the run. Tick thread.
        /// </summary>
        /// <param name="s">The session (the tick's snapshot).</param>
        /// <exception cref="std::bad_alloc">If a notice cannot be allocated.</exception>
        void _sweepSteers(const SessionInfo& s);

        // ----- §21.57: queue management from a topic (Messaging.Queue.cpp) -----

        /// <summary>
        /// §21.57.4, once per tick and topic (after _sweepSteers): keeps the topic's QUEUE TICKETS in step with the queue. A waiting
        /// phone prompt that has to wait (DecideTicketWhy) gets a ticket — a reply under its message, or a post of its words when the
        /// message went with an older topic —, every live ticket is re-rendered when its place or reason changed, and a ticket whose
        /// prompt left the waiting set ends (picked up: deleted; failed: the notice with 🔁 Retry · 🗑 Dismiss; removed anywhere:
        /// "Removed" with ↩ Undo; merged; deleted in Telegram). Tickets of OTHER sessions in this thread (a /clear's old conversation)
        /// are rendered from their own session's record. Also queues the ➕ posts the send thread answered (_againPending). Tick
        /// thread (a tap calls it for one topic through _syncTicketsOf).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="s">The session (the tick's snapshot).</param>
        /// <exception cref="std::bad_alloc">If a record, a render or an outbox item cannot be allocated.</exception>
        void _syncTickets(const std::wstring& sessionId, int64_t threadId, const SessionInfo& s);
        /// <summary>
        /// §21.57: _syncTickets for one session NOW, with a fresh registry read — what a tap calls after it changed the queue, so the
        /// numbers of every ticket follow at once (the tap's answer then waits for those edits, §21.28). Nothing when the session
        /// has no topic. Any thread but under no lock.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <exception cref="std::bad_alloc">If the read or a render cannot be allocated.</exception>
        void _syncTicketsOf(const std::wstring& sessionId);
        /// <summary>
        /// §21.57.4: renders ONE ticket record and sends what changed — a post (its message id comes back on the send thread), an
        /// edit, or a delete — or nothing when the render's hash is what the message shows. The render is computed outside the lock
        /// and committed only when the record's generation is still the one it read (a newer change renders itself). An ended
        /// ticket whose last render is in is forgotten. Any thread but under no lock.
        /// </summary>
        /// <param name="promptId">The ticket's prompt.</param>
        /// <param name="s">The session whose queue holds the prompt (nullptr = its record is gone: the ticket ends as Gone).</param>
        /// <param name="tapPriority">True from a tap (the answer's priority: the button's spinner waits for it); false from the tick.</param>
        /// <exception cref="std::bad_alloc">If the render or an outbox item cannot be allocated.</exception>
        void _renderTicket(const std::wstring& promptId, const SessionInfo* s, bool tapPriority);
        /// <summary>
        /// §21.57.9 fix 3: a phone prompt FAILED (a lost send, a refused delivery): its ticket becomes the failure notice with
        /// 🔁 Retry · 🗑 Dismiss, or — a prompt that had no ticket — a new notice is recorded for the tick to post as a reply under
        /// its message (today's 👎 line, with the two buttons and without the /sendnow advice that sent another prompt). Tick thread
        /// (_syncReactions).
        /// </summary>
        /// <param name="s">The session (its runner's mode goes into the notice).</param>
        /// <param name="q">The failed prompt.</param>
        /// <param name="threadId">The session's topic.</param>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        void _failTicket(const SessionInfo& s, const QueuedPrompt& q, int64_t threadId);
        /// <summary>
        /// §21.57.5: a tapped QUEUE button ("pq:&lt;verb&gt;:&lt;id&gt;[:&lt;arg&gt;]", ParseQueueCallback) — ⚡ Steer, 🗑 Delete, ⏫ Move Up,
        /// 🔗 Merge ↑ and its ✅ / ✕, ↩ Undo, 🔁 Retry, 🗑 Dismiss, and the /queue list's ✖ and ▶ Send next now. Each acts on the queue
        /// as it is NOW (a prompt that is gone answers so). Poll thread, inside the tap's scope (its edits hold the answer).
        /// </summary>
        /// <param name="data">The button's data.</param>
        /// <param name="threadId">The thread the button sits in.</param>
        /// <param name="messageId">The message the button sits on (the /queue list is edited in place).</param>
        /// <returns>The tap's toast ("" = none).</returns>
        /// <exception cref="std::bad_alloc">If a reply, a render or a hold cannot be allocated.</exception>
        std::wstring _onQueueTap(const std::wstring& data, int64_t threadId, int64_t messageId);
        /// <summary>
        /// §21.57.7: a REPLY made of an X alone (❌ … x) or a plus alone (➕ +) in a session's topic — the X removes the replied-to waiting
        /// message (its prompt, through a ticket, a voice note's echo or the message itself), the plus queues the replied-to
        /// message's prompt again as the bot's "👤 You · ➕ again" post. The user's gesture reply is deleted when it acted. Poll thread
        /// (_handleTopicMessage, before a question card's text: a lone ❌ is never a question's answer).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the message was a gesture (answered here, never queued); false for any other message.</returns>
        /// <exception cref="std::bad_alloc">If a reply or a post cannot be allocated.</exception>
        /// <remarks>§21.69: the X on a file that is LINKED to a waiting message takes only that file out of the prompt; the plus on one
        /// queues the message it is linked to again, with its files.</remarks>
        bool _takeQueueReply(const std::wstring& sessionId, const json::Value& msg, int64_t threadId);
        /// <summary>
        /// §21.57.7, §21.69: what a reply to this message points at: the message itself, the prompt whose ticket it is, and the message it
        /// stands for (a voice note's 🎤 echo stands for the note, a picture of an album for the one that is the prompt's). QueueReplyMeans
        /// compares the answer with a queued prompt. Under `_mtx`.
        /// </summary>
        /// <param name="messageId">The message replied to (0 or less: the answer matches no prompt).</param>
        /// <returns>The target.</returns>
        /// <exception cref="std::bad_alloc">If the prompt's id cannot be copied.</exception>
        QueueReplyTarget _queueReplyTargetLocked(int64_t messageId) const;
        /// <summary>
        /// §21.57.5 ⚡ Steer: /steer's path for a prompt that already WAITS — DecideSteer on the session's facts, the delete check,
        /// the prompt first in the queue and marked Sent, SubmitPrompt with its own id, the steer watch (_steers) so a later decline
        /// is told once. A tab that is not running, an ended claude or an open menu keep it FIRST in the queue (the toast says why).
        /// §21.65: a voice note whose words are still being transcribed (its slot) is not moved and not sent: the steer is
        /// REMEMBERED (_voiceSteers) and runs the moment the words fill the slot (_fillVoiceSlot calls this again then) — the user's
        /// "as if I pressed steer right after the transcription"; its ticket says so meanwhile.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The waiting prompt.</param>
        /// <param name="threadId">The topic (the watch's notice goes there).</param>
        /// <param name="sentNow">Receives true when the words were handed to the session's input box now (the "⚡ Sent now." path),
        /// false for every other outcome (kept first, refused, remembered for a slot); nullptr (the default) = not wanted.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If a record or a log line cannot be allocated.</exception>
        std::wstring _steerQueuedPrompt(const std::wstring& sessionId, const std::wstring& promptId, int64_t threadId, bool* sentNow = nullptr);
        /// <summary>
        /// §21.57.5 🗑 Delete (and ❌, the /queue list's ✖): takes a waiting prompt out of the queue, takes the ✍ off its messages, and
        /// turns its ticket into "Removed" with ↩ Undo for kQueueUndoWindowMs (the prompt as it was is kept for that long).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The prompt.</param>
        /// <param name="how">What removed it, for the log ("the ticket's Delete", "a reply ❌", "the /queue list").</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the snapshot or a log line cannot be allocated.</exception>
        std::wstring _removeQueuedPrompt(const std::wstring& sessionId, const std::wstring& promptId, const wchar_t* how);
        /// <summary>
        /// §21.57.5 ↩ Undo: puts a removed prompt back where it was (before the prompt that followed it, else first among the phone's),
        /// its ✍ and its ticket with it — within the window, and only into a session that is still open.
        /// </summary>
        /// <param name="promptId">The removed prompt.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the prompt or a log line cannot be allocated.</exception>
        std::wstring _undoQueuedRemove(const std::wstring& promptId);
        /// <summary>§21.57.5 ⏫ Move Up: swaps a waiting prompt with the waiting prompt above it (the PC's Move up); every ticket follows.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The prompt.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If a log line cannot be allocated.</exception>
        std::wstring _moveQueuedUp(const std::wstring& sessionId, const std::wstring& promptId);
        /// <summary>
        /// §21.57.5 🔗 Merge ↑ and its preview: `confirm` false shows the PREVIEW on the ticket (the merged text, ✅ Merge · ✕ Cancel);
        /// true merges into the prompt the preview showed (`upperPrefix`, the first 8 characters of its id) — refused when the order
        /// changed or either one no longer waits. The merged prompt keeps the upper one's place and both messages as its parts.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The lower prompt (the ticket's).</param>
        /// <param name="confirm">False = show the preview; true = merge.</param>
        /// <param name="upperPrefix">The preview's upper prompt (confirm only).</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the merged text or a log line cannot be allocated.</exception>
        std::wstring _mergeQueued(const std::wstring& sessionId, const std::wstring& promptId, bool confirm, const std::wstring& upperPrefix);
        /// <summary>§21.57.5 🔁 Retry: a failed phone prompt's words are queued again as a NEW prompt (same messages), first among the phone's.</summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The failed prompt.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the prompt or a log line cannot be allocated.</exception>
        std::wstring _retryFailedPrompt(const std::wstring& sessionId, const std::wstring& promptId, int64_t threadId);
        /// <summary>
        /// §21.57.6: the check a phone prompt passes right before the auto-advance (and ⚡ Steer, /sendnow) sends it: one reaction call
        /// per message of the prompt (✍ → ⚡); "message to react not found" means the user deleted it — the deleted part, or the
        /// whole prompt, leaves the queue and its ticket goes. Any other answer, a flood pause or no answer within
        /// kPreSendCheckTimeoutMs keeps the prompt. Runs on the scheduler's thread (Scheduler::SetRemotePreSendCheck) or the poll
        /// thread, under no lock; counted in _preSendChecksInFlight, and never touches `_api` once Stop began.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="prompt">A copy of the prompt about to be sent.</param>
        /// <returns>True = send it (alive, or unknown); false = the queue changed (decide again): the prompt left it, or goes on without
        /// the deleted part.</returns>
        /// <remarks>§21.68, §21.69: a file of the prompt whose copy is not on the PC is fetched here, one that was linked while the check ran
        /// included. Files whose words were deleted never go alone: they wait in the topic again (_dropWaitAgain).</remarks>
        bool _remotePreSendCheck(const std::wstring& sessionId, const QueuedPrompt& prompt) noexcept;
        /// <summary>
        /// §21.57.5: the /queue list's text and buttons for a session (BuildQueueListHtml / BuildQueueListButtons): every waiting
        /// prompt with its keycap, the phone's with why they wait.
        /// </summary>
        /// <param name="s">The session.</param>
        /// <param name="html">Receives the text.</param>
        /// <param name="markup">Receives the inline keyboard (a Null value when nothing waits).</param>
        /// <exception cref="std::bad_alloc">If the text or the buttons cannot be allocated.</exception>
        void _queueListParts(const SessionInfo& s, std::wstring& html, json::Value& markup);
        /// <summary>The session whose topic is this thread ("" = none: the Search topic, a new thread, a gone topic). Takes `_mtx`.</summary>
        /// <param name="threadId">The thread.</param>
        /// <returns>The session id, or "".</returns>
        /// <exception cref="std::bad_alloc">If the id cannot be copied.</exception>
        std::wstring _sessionOfThread(int64_t threadId);
        /// <summary>
        /// §21.57.9 fix 1: records where a phone prompt's ✍ went (its session and messages), so the reaction sync can take it off
        /// when the prompt vanishes from the queue. Takes `_mtx`.
        /// </summary>
        /// <param name="promptId">The prompt.</param>
        /// <param name="sessionId">Its session.</param>
        /// <param name="messageIds">Its messages (PromptMessageIds).</param>
        /// <exception cref="std::bad_alloc">If the entry cannot be allocated.</exception>
        void _noteReactedWhere(const std::wstring& promptId, const std::wstring& sessionId, std::vector<int64_t> messageIds);
        /// <summary>Deletes one message of the chat (deleteMessage at `prio`, keyed by `key` when not empty). A refusal is ignored.</summary>
        /// <param name="messageId">The message (0 or less: nothing).</param>
        /// <param name="prio">The outbox priority.</param>
        /// <param name="key">"" or the replacement key (a ticket's, so its queued edit is replaced by the delete).</param>
        /// <exception cref="std::bad_alloc">If the item cannot be allocated.</exception>
        void _deleteChatMessage(int64_t messageId, SendPriority prio, const std::wstring& key);
        /// <summary>
        /// REACTIVATE (§21.5, §21.6): a parked tab's claude is started in place; a session in Error, or one whose
        /// claude exited (Done), is restarted (the same conversation resumes in the same tab; with
        /// CLAUDE_CODE_RESUME_INTERRUPTED_TURN a cut-off turn goes on by itself). A running session is left alone.
        /// The card's ▶ Reactivate and 🔧 Resume Session (§21.24) buttons show the outcome as the button's toast (nothing is
        /// posted in the thread, which is the conversation); `/reactivate` replies with it. §21.28: from a tapped button (inside its
        /// scope), a start or a restart keeps the button busy until the card shows the result (_awaitCardChange).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The outcome, plain text (one sentence).</returns>
        /// <exception cref="std::bad_alloc">If the outcome text or a hold cannot be allocated.</exception>
        std::wstring _reactivate(const std::wstring& sessionId);
        /// <summary>
        /// FOLDER_GATE.md (THE MISSING-FOLDER GATE, Telegram's half): why a start of the session would fail — the PC has no
        /// PowerShell 7 (ServiceHooks::startBlocked, asked first), or its working folder was moved, renamed or deleted — in plain
        /// words for the topic; "" when nothing is known to stand in the way.
        /// The poll thread never blocks on an offline share: the folder is asked through SharedFolderProber (a bounded wait),
        /// and only a quick "not a folder" is read again exactly (ProbeWorkingFolder: an access refusal is not "missing").
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The reason, plain text (whole sentences, the folder named), or "".</returns>
        /// <remarks>Never throws: a failure is logged (Rule #18) and reads "" (the start goes on, as before the gate).</remarks>
        std::wstring _folderMissingNote(const std::wstring& sessionId) const noexcept;
        /// <summary>
        /// FOLDER_GATE.md: starts a dormant tab for the phone (the "start" session action), unless its folder is missing — then the
        /// tab stays dormant and the topic is told why, at most once per session in ten minutes (every waiting message would
        /// otherwise repeat it). Replaces the bare "start" call of every place that starts a tab so its queue can deliver.
        /// </summary>
        /// <param name="sessionId">The session whose tab should start.</param>
        /// <param name="where">The calling path, for the log line.</param>
        /// <returns>True when the start was asked of the window; false when the folder is missing (nothing started).</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated (the callers' own try blocks catch it).</exception>
        bool _startDormantTab(const std::wstring& sessionId, const wchar_t* where);
        /// <summary>
        /// A directory DOT's tap (§21.16.7): puts the tab's topic FIRST in Telegram's thread list — the way into a topic on
        /// Telegram Android, which opens no topic from a link. It asks the tick for a silent re-post of the topic's sticky card
        /// (`CardState::repostWanted`, the re-sort's own mechanism: the next per-topic pass deletes the card and sends it again,
        /// two calls), which makes the card the topic's newest message: Telegram orders a bot chat's topics by their last
        /// message, and Android's "All" view adds "Continue last thread ›" under the chat's last message when it is in a topic.
        /// It also records the topic for `_frontHeld` (via `_frontRequests`), so the quiet re-sort does not move it back. A
        /// topic whose history is still being replayed keeps its card above the history until the replay is in: the move waits
        /// for that, and the toast says so. A second tap on the same dot within kFrontTapGapMs only answers. Runs on the poll
        /// thread; takes `_mtx` and wakes the tick. §21.28: the dot stays busy until the re-post is in (its holds wait in
        /// CardState::tapHolds for that post); a dot whose topic still replays its history, and a double tap, are answered at once.
        /// </summary>
        /// <param name="threadId">The topic's thread id, from the dot's callback data (ParseDirectoryFrontCallbackData).</param>
        /// <returns>The toast, plain text (DirectoryFrontAnswer, or why nothing moves).</returns>
        /// <exception cref="std::bad_alloc">If memory runs out (it passes through _handleCallback to _handleUpdate, whose guard
        /// logs it; the tap then gets no toast and nothing moves).</exception>
        std::wstring _bringTopicToFront(int64_t threadId);
        /// <summary>
        /// /search-tab (§21.19; also /search_tab, the "/" menu's spelling — kSearchTabCommands — and a bare /search, which has
        /// nothing to ask): takes the user to the 🔎 Search topic from
        /// any thread. Telegram gives a bot no way to switch the app's open view, so it does what the directory's dot does for
        /// a tab (§21.16.7): it makes the Search topic the chat's NEWEST message — Telegram lists a bot chat's topics by their
        /// last message, so Search is then FIRST in the thread list on every app (one tap opens it), and Telegram Android's
        /// "All" view puts "Continue last thread ›" under it. Two calls, in this order:
        ///   1. the command message itself is DELETED (a bot may delete the user's messages in its private chat): it is a
        ///      move, not content, and left where it was typed it would be that thread's newest message — in a session's
        ///      topic its sticky card would then be re-posted below it a few seconds later, which puts THAT topic back on
        ///      top. A delete Telegram refuses (too old, already gone) is logged and changes nothing else;
        ///   2. one SILENT line is posted in the Search topic — the user is at the phone and asked for it.
        /// With no Search topic yet (the first connect is still making it, or it is being made again after the user
        /// deleted it, §21.18), it answers in the thread the command was typed in and deletes nothing. Poll thread.
        /// </summary>
        /// <param name="fromThreadId">The thread the command was typed in (0 = the chat's main view, "All").</param>
        /// <param name="messageId">The command message's id (0 = unknown: nothing to delete).</param>
        /// <returns>True when the command LEFT the thread it was typed in (its delete was queued and the line went to the Search
        /// topic); false when it was answered where it was typed (no Search topic yet). §21.25: a new thread whose only message
        /// was the command is then empty, and _handleMessage deletes it (_abortUntouchedNewThread).</returns>
        /// <exception cref="std::bad_alloc">If memory runs out (it passes through _handleMessage to _handleUpdate, whose guard
        /// logs it; the command then stays where it was typed and nothing moves).</exception>
        bool _jumpToSearchTopic(int64_t fromThreadId, int64_t messageId);
        /// <summary>
        /// /search &lt;words&gt; typed in any thread but the Search topic (§21.19, kSearchCommand): SENDS the search there. The
        /// command message is deleted where it was typed (_deleteCommandMessage, for the reason _jumpToSearchTopic gives), the
        /// words are posted in the Search topic as the user's line, naming the session's topic they came from
        /// (BuildRelayedSearchLineHtml), and asked of the Search agent there (_askSearch: "Searching…", then the answer with
        /// sound, D5) — so the Search topic is also the chat's newest thread, first in the list. Not done, with the reason
        /// answered where the command was typed and nothing deleted: with no Search topic yet, and for a message older than
        /// the backlog limit (D2: a search sent while Agentmaster was closed is answered, never run unasked — the Search
        /// topic's own rule for a request). Poll thread.
        /// </summary>
        /// <param name="fromThreadId">The thread the command was typed in (0 = the chat's main view, "All").</param>
        /// <param name="msg">The command message (its id, its date).</param>
        /// <param name="words">The search words (SearchCommandWords; not empty).</param>
        /// <returns>True when the command LEFT the thread it was typed in (deleted there, the request posted in the Search topic);
        /// false when it was answered where it was typed (no Search topic yet, or a backlog message). §21.25: as for
        /// _jumpToSearchTopic, a new thread left empty by it is deleted.</returns>
        /// <exception cref="std::bad_alloc">If memory runs out (it passes through _handleMessage to _handleUpdate, whose guard
        /// logs it; the search is then not sent, and the command stays where it was typed).</exception>
        bool _relaySearchRequest(int64_t fromThreadId, const json::Value& msg, const std::wstring& words);
        /// <summary>
        /// §21.19: queues the delete of a command message the user typed (a bot may delete the user's messages in its private
        /// chat): /search-tab and /search are moves to the Search topic, not content, and left where they were typed they would
        /// be that thread's newest message — in a session's topic its sticky card would then be re-posted below them, putting
        /// that topic back on top of the thread list. Final, so it never waits behind the fleet's other traffic. A refusal (a
        /// message too old, already gone) is only logged. Any thread.
        /// </summary>
        /// <param name="messageId">The message to delete (0 or less = nothing to do).</param>
        /// <param name="what">The command's name for the log ("/search-tab", "/search").</param>
        /// <exception cref="std::bad_alloc">If the outbox item cannot be allocated.</exception>
        void _deleteCommandMessage(int64_t messageId, const wchar_t* what);
        /// <summary>
        /// A `business_connection` update: the user connected, edited or removed a bot under Telegram → Settings → Chat
        /// Automation (H3: the connecting user must be the paired owner). `viaSecretary`: it came to the SECRETARY bot
        /// (§21.11), whose client then sends as the user; else to the topics bot. A disconnect of the bot that does NOT
        /// hold the stored connection changes nothing (the user moved the connection to the other bot).
        /// </summary>
        void _handleBusinessConnection(const json::Value& bc, bool viaSecretary = false);
        /// <summary>
        /// /verbose (§21.11): in a session topic (`sessionId` non-empty) shows and sets that topic's mode — "on", "off",
        /// "default", or buttons; in the 🔎 Search topic the DEFAULT for all topics (AppSettings::messagingVerbose, written
        /// to settings.json and applied at once). A change applies to the messages that come from now on; /recreate redoes a
        /// topic's history in a mode. Poll thread.
        /// </summary>
        void _runVerboseCommand(const std::wstring& sessionId, const std::wstring& args, int64_t threadId);
        /// <summary>Sets one topic's mode (-1 default, 0 off, 1 on) and replies in its topic. Poll thread.</summary>
        void _setTopicVerbose(const std::wstring& sessionId, int verbose, int64_t threadId);
        /// <summary>
        /// Sets the default mode for all topics (settings.json read-modify-write, then live) and replies in `threadId` — no
        /// reply when it is negative (a recreation of all topics in a mode says it in its own line). Poll thread.
        /// </summary>
        void _setDefaultVerbose(bool verbose, int64_t threadId);
        /// <summary>The SECRETARY PROBE: one send as the user into the Search topic; its answer decides `businessMode` and is reported there.</summary>
        void _probeSecretary();
        void _wake(const std::wstring& sessionId, bool pin);
        void _setPinned(const std::wstring& sessionId, bool pinned);
        /// <summary>
        /// Opens a session into a tab of the most recently active window (resume / fork / a new session) and tells the thread how
        /// it goes: "… into a tab…" once a window took the request, then (§21.23) the window's ANSWER — "Opened …" when the
        /// session it opened is live (_sweepRevives), or why nothing opened (_settleLaunchAnswers), or, after
        /// kRemoteLaunchTimeoutMs without either, that the PC never answered (_expireRevives). The revive is recorded under the
        /// launch's token BEFORE the request goes out (the answer may come back from another thread at once). Poll thread.
        /// §21.28: called from a tapped button, the revive carries the tap (Revive::tapHolds), so the button stays busy until the
        /// "Opened …" line or the window's refusal is in the thread (or until the hold's limit).
        /// </summary>
        /// <param name="req">The request (a Resume or Fork without a folder gets the registry's, else the transcript's).</param>
        /// <param name="threadId">The thread to reply in (a session's topic, or the 🔎 Search topic).</param>
        /// <exception cref="std::bad_alloc">If the request, the revive or a reply cannot be allocated.</exception>
        void _requestLaunch(RemoteLaunchRequest req, int64_t threadId);
        /// <summary>
        /// Settles every revive whose launch the window ANSWERED with `s` (§21.23: Revive::openedId — the fork's new session, a
        /// fresh resume's new id, the resumed session itself) once `s` is live: pins it when asked, holds it in Waiting for you so
        /// its topic appears, says "Opened …" in the revive's thread, and forgets the revive. A revive with no answer yet waits
        /// (_expireRevives tells its thread when the wait runs out). Before §21.23 a revive matched the request's own id or
        /// folder, and a /forksession or /newsession in a live session's topic, or 🔎 Search's Fork of a live session, settled on
        /// the SOURCE (§21.21). Tick thread. §21.28: the "Opened …" line is posted inside a scope of the revive's tap holds, so a
        /// tapped launch button is answered once that line is in.
        /// </summary>
        /// <param name="s">A session the tick looked at (a topic's, or the one an answer named).</param>
        /// <exception cref="std::bad_alloc">If the matched copies or the reply cannot be allocated.</exception>
        void _sweepRevives(const SessionInfo& s);
        /// <summary>
        /// The card's ⚙ Session and ◀ Back (§21.24): shows `page` on the message the button sits on. On the topic's sticky card
        /// the page is remembered (CardState::page, so a re-post keeps it) and the card is edited through _refreshCard (its
        /// hash covers the buttons); on any other message - a /status copy of the card - only that message's buttons change.
        /// §21.28: the tapped button stays busy until that edit is in (or the one that follows a card post in flight).
        /// </summary>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="messageId">The message the tapped button sits on.</param>
        /// <param name="page">The page to show.</param>
        void _showCardPage(const std::wstring& sessionId, int64_t messageId, CardPage page);
        /// <summary>
        /// The card's ⑂ Fork and 🆕 New Session (§21.24): the topic's /forksession and /newsession with no model - a fork, or a
        /// fresh session in the session's folder, opened as a background tab - through the commands' own path (their replies go in
        /// the thread, so the button and the typed command never differ). §21.28: no toast — the button stays busy until the thread
        /// says how the launch went ("… into a tab…", then "Opened …" or why not: _requestLaunch's revive carries the tap), and a
        /// toast that said "Forking it…" would only show up after the fact.
        /// </summary>
        /// <param name="sessionId">The card's session (the fork's source; the folder of the new session).</param>
        /// <param name="fork">True for ⑂ Fork, false for 🆕 New Session.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>The toast: always "" (the thread's lines are the answer).</returns>
        /// <exception cref="std::bad_alloc">If the command or a reply cannot be allocated.</exception>
        std::wstring _launchFromCard(const std::wstring& sessionId, bool fork, int64_t threadId);
        /// <summary>
        /// The card's 🔄 Restart Session (§21.24): the topic's /restartsession. A session at rest is restarted at once (the same
        /// conversation resumes in its tab) and the toast says so; while a turn runs, the restart asks first in the thread (the
        /// turn would be cut off), exactly as /restartsession does, and the toast points at that question. A PARKED tab (its claude
        /// never started: restored, deactivated) is started in place, as ▶ Reactivate does — the window's own restart refuses a
        /// connection that never started (`_restartPaneConnection`'s guard: an AV otherwise), so a restart there did nothing.
        /// §21.28: the button stays busy until the card shows the restarted (or started) session (_awaitCardChange), or until the
        /// question is in the thread.
        /// </summary>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>The toast, one plain sentence.</returns>
        /// <exception cref="std::bad_alloc">If the toast, a reply or a hold cannot be allocated.</exception>
        std::wstring _restartFromCard(const std::wstring& sessionId, int64_t threadId);
        /// <summary>
        /// The card's ⎋ Esc (§21.41): ONE Esc key into the session's terminal, at once - no question (the button is the key, and the
        /// next message undoes what it did). What the service can refuse alone is answered here as the toast (a closed session, a
        /// parked tab, an exited claude, a Codex session, a second Esc within kRemoteEscGapMs); everything else goes to the hosting
        /// window (_pressEscRemote), which judges it again on its UI thread and presses, and whose answer becomes the toast.
        /// </summary>
        /// <remarks>
        /// ⚠ An empty return means "the window's answer sets the toast": the caller must NOT answer the tap itself then - the
        /// window's reply runs on its own UI thread, possibly before this returns, and an answer("") after it would wipe its toast.
        /// §21.28: the button stays busy until the window answered, and - when a turn was in flight - until the card shows it
        /// stopped (_awaitCardChange).
        /// </remarks>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="threadId">The topic (unused by a card tap's outcome, which is a toast; kept for the shared path).</param>
        /// <returns>The toast of a refusal decided here; "" when the request went to the window.</returns>
        /// <exception cref="std::bad_alloc">If the record, the toast or the request cannot be allocated.</exception>
        std::wstring _escFromCard(const std::wstring& sessionId, int64_t threadId);
        /// <summary>
        /// The card's 🌙 Deactivate (§21.41): parks the tab (claude stops, the tab keeps its place) through the hosting window
        /// (_deactivateRemote), whose answer becomes the toast. While a turn is in flight it parks nothing: /deactivate's question
        /// goes into the thread (the turn would be cut off), and the toast points at it - as 🔄 Restart Session does. A closed
        /// session, an adopted shell tab and a parked tab are answered here.
        /// </summary>
        /// <remarks>
        /// ⚠ As for _escFromCard: an empty return means the window's answer sets the toast, and the caller must not answer the tap.
        /// </remarks>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="threadId">The topic (where the question goes while a turn is in flight).</param>
        /// <returns>The toast decided here (a refusal, or the pointer at the question); "" when the request went to the window.</returns>
        /// <exception cref="std::bad_alloc">If the record, the toast, the question or the request cannot be allocated.</exception>
        std::wstring _deactivateFromCard(const std::wstring& sessionId, int64_t threadId);
        /// <summary>
        /// §21.41: claims the session's next Esc against kRemoteEscGapMs (RemoteEscTooSoon on the monotonic clock) and stamps it, so a
        /// double tap - or a tap right after a confirmed /interrupt - cannot write the two quick Esc presses that open Claude Code's
        /// Rewind menu. The stamp goes in BEFORE the request leaves (a second tap can arrive before the window's answer) and is
        /// taken back when the window wrote nothing (_releaseEscPress), so a refused Esc never blocks the retry it invites.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>True when the Esc may be asked for now; false inside the previous one's window (nothing stamped).</returns>
        /// <exception cref="std::bad_alloc">If the stamp's entry cannot be allocated.</exception>
        /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
        bool _claimEscPress(const std::wstring& sessionId);
        /// <summary>§21.41: takes a claimed Esc's stamp back (the window wrote nothing, or nobody answered). Never throws: a failure is logged and the stamp then expires by itself after kRemoteEscGapMs.</summary>
        /// <param name="sessionId">The session.</param>
        void _releaseEscPress(const std::wstring& sessionId) noexcept;
        /// <summary>
        /// §21.41: the shared Esc of the card's ⎋ Esc and a confirmed /interrupt - sends kPressEscAction to the windows; the one that
        /// hosts the tab judges it (DecideRemoteEsc), writes ONE Esc and answers, and _onEscAnswered reports it: as the tapped
        /// button's toast for the card, as a line in the topic for /interrupt. When no window answers at all (every window's copy of
        /// the reply goes without a call: no window hosts the tab), the reply's guard reports kRemoteEscUnansweredText the same way.
        /// The caller has claimed the press (_claimEscPress).
        /// </summary>
        /// <remarks>
        /// §21.28: the reply and its guard carry the holds of the calling scope's taps (the card's ⎋ Esc, or /interrupt's "Interrupt
        /// now"), so the tapped button stays busy until the outcome is in; a typed command has no tap.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic (the line of a typed /interrupt goes there).</param>
        /// <param name="fromCard">True for the card's ⎋ Esc (the outcome is the toast), false for /interrupt (a line in the topic).</param>
        /// <param name="stateAtTap">The session's state when the user asked (the outcome's wording, and whether the card is awaited).</param>
        /// <exception cref="std::bad_alloc">If the request, its reply or its guard cannot be allocated.</exception>
        void _pressEscRemote(const std::wstring& sessionId, int64_t threadId, bool fromCard, SessionState stateAtTap);
        /// <summary>
        /// §21.41: the window's answer to an Esc request, on THAT window's UI thread (inside a scope of the request's taps): the toast
        /// or the line (RemoteEscOutcomeText), the stamp taken back when nothing was written, the card awaited when a turn was in
        /// flight and the Esc went (§21.28), and the [nav] line. Never throws: a failure is logged (Rule #18), and the tap is then
        /// answered with what was set so far.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="fromCard">As _pressEscRemote's.</param>
        /// <param name="stateAtTap">As _pressEscRemote's.</param>
        /// <param name="result">What the window did (ParseRemoteEscResult of its word).</param>
        /// <param name="taps">The request's tap holds (each tap's toast is set through them).</param>
        void _onEscAnswered(const std::wstring& sessionId, int64_t threadId, bool fromCard, SessionState stateAtTap, RemoteEscResult result, const std::vector<TapHoldRef>& taps) noexcept;
        /// <summary>
        /// The card's ⏎ Enter (§21.61; the user's pick of 2026-11-25, "The raw key, exactly like Esc"): ONE Enter key into the
        /// session's terminal, at once - no question, whatever the screen shows (a prompt is submitted, an open menu or dialog gets
        /// its highlighted option picked). What the service can refuse alone is answered here as the toast: a closed session, a
        /// parked tab, an exited claude, a Codex session, a tab waiting at the conversation hold's gate (an Enter there would start
        /// a second claude: _conversationHoldWaiting), a second Enter within kRemoteEnterKeyGapMs. Everything else goes to the
        /// hosting window (_pressEnterKeyRemote), which judges it again on its UI thread, reads what the key meets, presses, and
        /// answers - its answer becomes the toast.
        /// </summary>
        /// <remarks>
        /// ⚠ An empty return means "the window's answer sets the toast": the caller must NOT answer the tap itself then - the
        /// window's reply runs on its own UI thread, possibly before this returns, and an answer("") after it would wipe its toast.
        /// §21.28: the button stays busy until the window answered, and - when the key met a prompt or a Needs-approval dialog -
        /// until the card shows what came of it (RemoteEnterKeyAwaitsCard, _awaitCardChange). Not /enter (§21.47, _enterRemote):
        /// that typed command presses only on a prompt in the box; this card button has no typed twin.
        /// </remarks>
        /// <param name="sessionId">The card's session.</param>
        /// <param name="threadId">The topic (unused by the outcome, which is a toast; passed on like ⎋ Esc's).</param>
        /// <returns>The toast of a refusal decided here; "" when the request went to the window.</returns>
        /// <exception cref="std::bad_alloc">If the record, the hold file's read, the toast or the request cannot be allocated.</exception>
        /// <exception cref="std::system_error">If the stamp's mutex cannot be locked (_claimEnterKeyPress).</exception>
        std::wstring _enterKeyFromCard(const std::wstring& sessionId, int64_t threadId);
        /// <summary>
        /// §21.61: claims the session's next ⏎ Enter against kRemoteEnterKeyGapMs (RemoteEnterKeyTooSoon on the monotonic clock) and
        /// stamps it, so a double tap stays ONE key - a second Enter right behind the first would press into whatever the first one
        /// opened (a multi-step dialog's next step). The stamp goes in BEFORE the request leaves (a second tap can arrive before the
        /// window's answer) and is taken back when the window wrote nothing (_releaseEnterKeyPress), so a refused Enter never blocks
        /// the retry it invites. Its own stamp, apart from ⎋ Esc's: an Esc then an Enter are two keys the user chose.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>True when the Enter may be asked for now; false inside the previous one's window (nothing stamped).</returns>
        /// <exception cref="std::bad_alloc">If the stamp's entry cannot be allocated.</exception>
        /// <exception cref="std::system_error">If the mutex cannot be locked.</exception>
        bool _claimEnterKeyPress(const std::wstring& sessionId);
        /// <summary>§21.61: takes a claimed ⏎ Enter's stamp back (the window wrote nothing, or nobody answered). Never throws: a failure is logged and the stamp then expires by itself after kRemoteEnterKeyGapMs.</summary>
        /// <param name="sessionId">The session.</param>
        void _releaseEnterKeyPress(const std::wstring& sessionId) noexcept;
        /// <summary>
        /// §21.61: sends kPressEnterKeyAction to the windows; the one that hosts the tab judges it (DecideRemoteEnterKey), reads what
        /// the key meets (only for the toast), writes ONE Enter and answers, and _onEnterKeyAnswered sets the tapped button's toast.
        /// When no window answers at all (every window's copy of the reply goes without a call: no window hosts the tab), the reply's
        /// guard sets kRemoteEnterKeyUnansweredText and takes the stamp back. The caller has claimed the press (_claimEnterKeyPress).
        /// </summary>
        /// <remarks>
        /// §21.28: the reply and its guard carry the holds of the calling scope's tap (the card's ⏎ Enter), so the button stays busy
        /// until the outcome is in.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic (passed to the outcome's teller; a toast needs none).</param>
        /// <param name="stateAtTap">The session's state when the user tapped (the toast's wording, and whether the card is awaited).</param>
        /// <exception cref="std::bad_alloc">If the request, its reply or its guard cannot be allocated.</exception>
        void _pressEnterKeyRemote(const std::wstring& sessionId, int64_t threadId, SessionState stateAtTap);
        /// <summary>
        /// §21.61: the window's answer to a ⏎ Enter request, on THAT window's UI thread (inside a scope of the request's taps): the toast
        /// (RemoteEnterKeyOutcomeText - what the key met, or why nothing was pressed), the stamp taken back when nothing was written,
        /// the card awaited when the key met something the card will show (RemoteEnterKeyAwaitsCard, §21.28), and the [nav] line.
        /// Never throws: a failure is logged (Rule #18), and the tap is then answered with what was set so far.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="stateAtTap">As _pressEnterKeyRemote's.</param>
        /// <param name="answer">What the window did and what the key met (ParseRemoteEnterKeyReply of its reply).</param>
        /// <param name="taps">The request's tap holds (each tap's toast is set through them).</param>
        void _onEnterKeyAnswered(const std::wstring& sessionId, int64_t threadId, SessionState stateAtTap, const RemoteEnterKeyAnswer& answer, const std::vector<TapHoldRef>& taps) noexcept;
        /// <summary>
        /// §21.62 (the user's pick of 2026-11-25, "Telegram card"): the card's 🔁 Restart now (`now` true) and ✋ Stop (`now` false) -
        /// sends kAutoRestartNowAction / kAutoRestartStopAction to the windows; the one that hosts the tab runs its planned automatic
        /// restart at once (the wait skipped; a hold still holds) or stops it for this error (no restart, no toast at the PC), and
        /// answers with an AutoRestartControlResultWord that becomes the tapped button's toast. A tap the service can answer alone
        /// (a closed session, no plan on the record any more: a stale card) is answered here, with no round trip.
        /// </summary>
        /// <remarks>
        /// §21.28: the reply and its guard carry the holds of the tap, so the button stays busy until the window answered - and,
        /// when it acted, until the card's edit (the plan's line goes) is in. When no window answers at all (none hosts the tab),
        /// the guard sets the Failed toast. Stateless like every card verb: the window judges the session's CURRENT plan.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic (passed to the outcome's teller; a toast needs none).</param>
        /// <param name="now">True for 🔁 Restart now, false for ✋ Stop.</param>
        /// <returns>The toast when the service answered alone; empty when the window's answer sets it (the caller must then leave
        /// the tap alone: an answer("") after the window's reply would wipe its toast).</returns>
        /// <exception cref="std::bad_alloc">If the request, its reply or its guard cannot be allocated.</exception>
        /// <exception cref="std::system_error">If a mutex cannot be locked.</exception>
        std::wstring _autoRestartFromCard(const std::wstring& sessionId, int64_t threadId, bool now);
        /// <summary>
        /// §21.41: the shared park of the card's 🌙 Deactivate and /deactivate (typed at rest, or its "Park now") - sends
        /// kDeactivateAction to the windows (with kDeactivateCutOffTurnArg only when the user confirmed cutting a turn off); the one
        /// that hosts the tab judges it (DecideRemotePark), parks through the tab menu's own path and answers, and _onParkAnswered
        /// reports it as the toast (card) or a line (typed). No window answering is reported as kRemoteParkUnansweredText.
        /// </summary>
        /// <remarks>
        /// Before §21.41, /deactivate parked through ServiceHooks::deactivateSession, which reports nothing, and its line said
        /// "Parked" whatever the window did (an adopted tab and a held input box are refused there silently). It stays the fallback
        /// for a host that sets no sessionAction.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="cutOffTurn">True after the user confirmed that a turn in flight may be cut off ("Park now").</param>
        /// <param name="fromCard">True for the card's 🌙 Deactivate (the outcome is the toast), false for /deactivate (a line).</param>
        /// <exception cref="std::bad_alloc">If the request, its reply or its guard cannot be allocated.</exception>
        void _deactivateRemote(const std::wstring& sessionId, int64_t threadId, bool cutOffTurn, bool fromCard);
        /// <summary>
        /// §21.41: the window's answer to a park request, on that window's UI thread (inside a scope of the request's taps): the toast
        /// or the line (RemoteParkOutcomeText), the card awaited after a park (§21.28: until it shows ▶ Reactivate), and - when a turn
        /// started between the tap and the park (TurnRunning) - /deactivate's question in the thread instead. Never throws (Rule #18).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="fromCard">As _deactivateRemote's.</param>
        /// <param name="result">What the window did (ParseRemoteParkResult of its word).</param>
        /// <param name="taps">The request's tap holds.</param>
        void _onParkAnswered(const std::wstring& sessionId, int64_t threadId, bool fromCard, RemoteParkResult result, const std::vector<TapHoldRef>& taps) noexcept;
        /// <summary>
        /// §21.41: tells the user what came of an action a window carried out for the bot (⎋ Esc, 🌙 Deactivate and their typed
        /// commands): as the tapped button's TOAST for a card button - set on every tap of `taps`, whose holds keep those taps
        /// unanswered until the caller lets them go, so the answer carries it - or as a silent LINE in the topic for a typed command.
        /// </summary>
        /// <remarks>
        /// A card tap whose holds are empty (its hold's limit passed before the request left) gets no toast: its answer went already,
        /// with kTapStillWorkingToast. Setting a toast from a continuation is safe: TapAnswer guards it with its own mutex.
        /// </remarks>
        /// <param name="threadId">The topic (a typed command's line goes there).</param>
        /// <param name="fromCard">True for a card button (the toast), false for a typed command (the line).</param>
        /// <param name="text">The outcome, plain text (escaped here for the line).</param>
        /// <param name="taps">The request's tap holds.</param>
        /// <exception cref="std::bad_alloc">If the toast or the line cannot be allocated.</exception>
        void _tellRemoteOutcome(int64_t threadId, bool fromCard, const std::wstring& text, const std::vector<TapHoldRef>& taps);
        /// <summary>
        /// /enter (§21.47): ONE Enter pressed in the session's terminal, so the prompt that sits unsent in its input box at the PC is
        /// submitted as if the user pressed Enter there. What the service can refuse alone is answered here, as a reply to the
        /// /enter message: words after the command (the usage line: they would be dropped, and /steer is the way to send words now),
        /// an /enter written while Agentmaster was closed (the backlog rule: never pressed later, unless a new thread HELD it), a
        /// closed session, a parked tab or an exited claude, a Codex session, a host with no window round trip. Everything else
        /// goes to the hosting window (_pressEnterRemote), which reads the box, presses only on a prompt, and reads it back. Poll
        /// thread (from _handleTopicMessage, which knows `held`; _runSessionCommand keeps a branch for any other path). Logs one
        /// [nav] outcome per path.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="cmd">The command as read (its args must be empty).</param>
        /// <param name="msg">The /enter message (its id: every reply answers it; its date: the backlog rule); an empty object when no
        /// message stands behind it (a date of 0 is never backlog).</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="held">The message was held by a new thread's picker (§21.17): it is never backlog.</param>
        /// <exception cref="std::bad_alloc">If a reply, the record or the request cannot be allocated.</exception>
        void _enterRemote(const std::wstring& sessionId, const RemoteCommand& cmd, const json::Value& msg, int64_t threadId, bool held);
        /// <summary>
        /// §21.47: sends kPressEnterAction to the windows; the one that hosts the tab decides on its UI thread (DecideRemoteEnter),
        /// presses ONE Enter only on a prompt in the box, reads the box back (RemoteEnterVerify) and replies - up to
        /// kRemoteEnterVerifyMs after the request, from its own UI thread - and _onEnterAnswered posts the outcome. When no window
        /// answers at all (every window's copy of the reply goes without a call: no window hosts the tab), the reply's guard
        /// (SessionActionAnswer) posts kRemoteEnterUnansweredText instead, so an /enter is never left unanswered.
        /// </summary>
        /// <remarks>
        /// A typed command has no tap, so no tap hold rides on the request (§21.28 holds a tapped button's answer; /enter has no
        /// button). The window holds the delivery gate (kDeliveryGateEnterTag) from right before the press until the read-back ends,
        /// so the outcome is the box's own, never another delivery's typing.
        /// </remarks>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic (the outcome's line goes there).</param>
        /// <param name="replyTo">The /enter message the line answers (0 = none).</param>
        /// <param name="stateAtAsk">The session's state when the user sent /enter (the outcome's wording: a running turn holds a
        /// submitted prompt until its next step).</param>
        /// <exception cref="std::bad_alloc">If the request, its reply or its guard cannot be allocated.</exception>
        void _pressEnterRemote(const std::wstring& sessionId, int64_t threadId, int64_t replyTo, SessionState stateAtAsk);
        /// <summary>
        /// §21.47: the window's answer to an /enter, on THAT window's UI thread: reads the reply (ParseRemoteEnterReply: an unknown
        /// word reads as Failed, never as a press), posts the outcome as a silent reply to the /enter message (RemoteEnterOutcomeHtml)
        /// and logs the [nav] outcome. Never throws: a failure is logged (Rule #18), and the topic then gets no line - an Enter the
        /// window pressed stands, and the card's next state shows what Claude Code did with it.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="replyTo">As _pressEnterRemote's.</param>
        /// <param name="stateAtAsk">As _pressEnterRemote's.</param>
        /// <param name="reply">The window's reply, raw (parsed here, inside the containment).</param>
        void _onEnterAnswered(const std::wstring& sessionId, int64_t threadId, int64_t replyTo, SessionState stateAtAsk, const std::wstring& reply) noexcept;
        /// <summary>
        /// HOOKS.md "Interrupted turns" — the restart question, asked IN THE TOPIC (the PC shows no dialog for a restart the
        /// phone asked for). When the session's active branch ends in a turn the USER interrupted and a rewind would let Claude
        /// Code continue it (PlanInterruptRewindForSession == Rewind), posts "⏸ You interrupted …" with three single-use buttons,
        /// worded like every restart and fork question (2026-11-06): ⏸ Restart interrupted (token restart-keep →
        /// KeepInterrupted), ▶ Restart uninterrupted (restart-uninterrupt → Uninterrupt) and Cancel.
        /// Their handlers restart with the answer through ServiceHooks::restartSession. /restartsession at rest and the card's 🔄
        /// Restart Session ask here; a restart of a RUNNING turn (confirm-restartsession, or the third question below) and
        /// ▶ Reactivate of an errored or exited session never do (nothing the user interrupted).
        /// </summary>
        /// <param name="sessionId">The session to restart.</param>
        /// <param name="s">Its record (the title for the question).</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the question was posted (the caller restarts nothing now); false when there is nothing to ask.</returns>
        /// <exception cref="std::bad_alloc">If the question cannot be allocated.</exception>
        bool _askUninterruptBeforeRestart(const std::wstring& sessionId, const SessionInfo& s, int64_t threadId);
        /// <summary>
        /// HOOKS.md "Interrupted turns" — the THIRD question (the user's request of 2026-11-06), asked IN THE TOPIC: a restart of
        /// a session in the middle of a turn that the restarted claude would continue by itself (AssessRestartContinuation —
        /// the turn runs right now and the restart's shutdown cuts it, or the resumed tail continues; with
        /// CLAUDE_CODE_RESUME_INTERRUPTED_TURN on where the session runs) posts "🔄 … is in the middle of a turn" with ⏸ Restart
        /// interrupted (token restart-interrupted → RestartTurnChoice::StopContinuedTurn: the PC's stop watch locks the tab and
        /// presses ONE Esc when the turn runs), ▶ Restart uninterrupted (restart-uninterrupted → LetTurnContinue) and Cancel.
        /// /restartsession (at rest, and in place of its "the turn is cut off" confirm for a running turn) and the card's 🔄
        /// Restart Session ask here, AFTER _askUninterruptBeforeRestart had nothing to ask; ▶ Reactivate never does (it starts
        /// the session again on purpose, a cut-off turn going on by itself), nor does a Codex session. Situation B (2026-11-06;
        /// AppSettings::resumeApiErrorTurns): a turn that died on an API error gets the same buttons with the error quoted (their
        /// tokens carry the payload "api-error", for the tap's reply) — both take the error back with the switch set for the
        /// restarted claude; Restart interrupted then stops the continuation with the stop watch's ONE Esc, so a regular
        /// interrupt replaces the error (the user's rule of 2026-11-06). Situation D (a cut-off turn hidden under rows a resume
        /// waits at, ApiErrorRewind.h's THE BURIED TURN) is asked as a plain unfinished turn, naming what the user ran over it.
        /// The hosting window re-plans and applies whichever situation it finds.
        /// </summary>
        /// <param name="sessionId">The session to restart.</param>
        /// <param name="s">Its record (the title, its state, its folder and fork source for the assessment).</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the question was posted (the caller restarts nothing now); false when the restart may go on at once
        /// (nothing would continue, the switch is off, a parked tab, a Codex session).</returns>
        /// <exception cref="std::bad_alloc">If the question cannot be allocated.</exception>
        bool _askRestartTurnBeforeRestart(const std::wstring& sessionId, const SessionInfo& s, int64_t threadId);
        /// <summary>
        /// HOOKS.md "Interrupted turns" — the fork question, asked IN THE TOPIC for a fork the phone asked for (/forksession,
        /// the card's ⑂ Fork, the Search topic's ⑂ pick). When a fork of `req.sessionId` would continue the source's turn by
        /// itself (AssessForkContinuation — the source's tail or its live state, with CLAUDE_CODE_RESUME_INTERRUPTED_TURN on),
        /// posts "Fork a session in the middle of a turn?" with ⏸ Fork interrupted (token fork-interrupted), ▶ Fork uninterrupted
        /// (fork-uninterrupted) and Cancel. A tap rebuilds the request with the answer (RemoteLaunchRequest::forkTurn) and sends
        /// it through _requestLaunch, so the window forks with the answer (an Interrupted fork arms its stop watch there).
        /// Situation B (2026-11-06; AppSettings::resumeApiErrorTurns): a source whose turn died on an API error gets the same two
        /// buttons with its own tokens and the error quoted — both take the error back in the source's transcript and start the
        /// fork at once: fork-take-back-and-continue ("Fork uninterrupted": ForkTurnChoice::TakeBackAndContinue) lets it carry
        /// on, fork-take-back-and-interrupt ("Fork interrupted": TakeBackAndInterrupt) adds the stop watch, so a regular
        /// interrupt replaces the error. Situation C (2026-11-06): a source whose turn the USER interrupted gets the pair too —
        /// fork-take-back-and-continue ("Fork uninterrupted": the interrupt taken back) and fork-keep-interrupt ("Fork
        /// interrupted": a plain fork that waits at the interrupt). Situation D: a source whose cut-off turn is hidden is asked
        /// in the plain words above, with B's two tokens (both answers take back what hides it, for the fork).
        /// </summary>
        /// <param name="req">The fork request (dir already resolved).</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the question was posted; false when the fork may go on at once (Uninterrupted).</returns>
        /// <exception cref="std::bad_alloc">If the question cannot be allocated.</exception>
        bool _askForkTurnBeforeLaunch(const RemoteLaunchRequest& req, int64_t threadId);
        /// <summary>
        /// The second half of 🖼 Screen Image and /screenimage (§21.24), called with the hosting window's answer on ITS UI thread:
        /// parses the snapshot (ScreenSnapshot.h) and draws it as a PNG on a worker thread of its own (ScreenImage.h - ~90 to
        /// ~185 ms of drawing for a 200 x 60 to 300 x 80 screen, measured; never on a UI thread), then sends the picture into
        /// the topic (_sendPhoto). At most kScreenImageMaxRenders pictures are drawn at once; a request past that is answered in
        /// the thread instead. §21.28: the worker takes the holds of the calling scope's taps (a tapped 🖼 Screen Image, through the
        /// window's reply) and sends inside a scope of them, so the button stays busy until the photo or the line is in.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The topic the picture goes to.</param>
        /// <param name="snapshot">The window's answer: the serialized snapshot, or "" when the screen could not be read.</param>
        void _startScreenImage(const std::wstring& sessionId, int64_t threadId, std::wstring snapshot);
        /// <summary>
        /// 📜 All Screen and /allscreen (§21.39): the session's WHOLE conversation drawn from its transcript as tall pictures in
        /// Claude Code's look (ConversationImage.h), sent into the topic as PNG documents in order - a document keeps every pixel,
        /// where Telegram would shrink a tall photo to 2,560 px and refuse one past 10,000 px of width + height. Everything runs
        /// on a worker thread of its own: reading the transcript (and the chain it continues) and drawing take seconds for a
        /// long conversation (~5 s for a 95 MB transcript in 6 parts, measured). Each part is queued as soon as it is drawn, so
        /// the first one is on its way while the rest are drawn.
        /// </summary>
        /// <param name="sessionId">The session (it is marked in `_conversationImageSessions` by the caller, and unmarked here when the work ends).</param>
        /// <param name="threadId">The topic the pictures go to.</param>
        /// <param name="transcript">The transcript to draw (the caller resolved it: a never-messaged fork passes its source's).</param>
        /// <param name="turnsLevel">The TurnsLevel's numeric value (TranscriptTurns.h: stable) - how much of each turn is drawn.</param>
        /// <param name="editDiffs">§21.39 "File diffs": true = every file change drawn as a diff whatever the level (the picker's
        /// checked box, /allscreen's "diffs"); false = the level's own default. It shows in the captions and the files' names.</param>
        /// <param name="lastTurnOnly">§21.39 "Last Turn": true = only the conversation's newest turn is drawn (the picker's second
        /// box, /allscreen's "last"; the user's request of 2026-10-29); false = the whole conversation. The captions then say "last
        /// turn" instead of "conversation", the files start "last-turn-", and the thread's lines name the last turn.</param>
        /// <returns>
        /// The outcome for the command's [nav] line: "ok" (the worker runs), "busy" (another conversation is being drawn: the
        /// thread was told to ask again) or "failed" (the thread could not start: logged, the thread told). On every outcome but
        /// "ok" the session is unmarked here.
        /// </returns>
        /// <remarks>
        /// At most kConversationImageMaxRenders conversations are drawn at once, process-wide: a long one holds hundreds of MB while
        /// it is read and drawn (a 95 MB transcript peaked at ~315 MB of commit, measured). A request past that, or a second one for
        /// a session whose pictures are still being drawn, is answered in the thread.
        /// §21.28: the worker carries the calling scope's taps (a tapped 📜 All Screen) and queues every part inside a scope of them,
        /// so the button stays busy until the last picture - or the line saying why there is none - is in.
        /// </remarks>
        const wchar_t* _startConversationImage(const std::wstring& sessionId, int64_t threadId, const std::wstring& transcript, int turnsLevel, bool editDiffs, bool lastTurnOnly);
        /// <summary>
        /// Sends a picture into a topic as a PHOTO (sendPhoto, silent, at `prio`); when Telegram refuses it as a photo (a size
        /// it will not take as one, a picture it cannot read), the same bytes go again as a document, in its place.
        /// §21.54: in a session's topic the caption opens with the session's title row (TitledCaptionHtml: its classic render, the
        /// caption escaped below it, parse_mode HTML); elsewhere it stays plain text, as before. The document fallback gets the
        /// original caption and adds the same row itself (_sendDocument).
        /// </summary>
        /// <param name="threadId">The topic (0 = the chat's main view).</param>
        /// <param name="fileName">The file's name (screen-TITLE.png).</param>
        /// <param name="bytes">The PNG.</param>
        /// <param name="caption">The caption, plain text (cut so that it and its row stay within 1,000 characters).</param>
        /// <param name="prio">The send priority.</param>
        void _sendPhoto(int64_t threadId, std::wstring fileName, std::string bytes, std::wstring caption, SendPriority prio);

        // ----- §21.17: a thread the user opens starts a new session; §21.25: through the wizard (Messaging.Inbound.cpp) -----
        /// <summary>
        /// The owner created a thread (forum_topic_created) that no session owns. A name the user gave it (is_name_implicit
        /// false) is kept — it becomes the session's title — and the picker is posted at once, before any message. A thread
        /// Telegram named (the user only typed a message, which arrives right after) gets its picker with that message
        /// (_holdForNewThread): one post, not a post and an edit. §21.25: the record is persisted with the state file from
        /// here on (a restart resumes the wizard). Poll thread.
        /// </summary>
        /// <param name="threadId">The new thread.</param>
        /// <param name="msg">The service message (its forum_topic_created carries the name and is_name_implicit).</param>
        void _onUserThreadCreated(int64_t threadId, const json::Value& msg);
        /// <summary>
        /// A message in a thread no session owns (and not the Search topic): read by the thread's WIZARD (§21.25,
        /// ApplyNewThreadText) — a lone folder path is a folder choice at every step, a model id at the model steps ("/model
        /// &lt;id&gt;", or one word after ✏ Specify…), a window number at the window step; a choice re-posts the picker below the
        /// message (the user looks at the bottom of the thread). Anything else is HELD for the new session (at most
        /// kNewThreadHeldMax messages) and goes to it in order once it is up. The picker is posted with the first held message
        /// when the thread has none yet (a thread made before §21.17). An edit replaces the held message's text. A thread whose pick is
        /// already launching holds the message for the launch, and so does a thread whose bind is handing its messages over to
        /// the new topic (_handleMessage sends such a thread's message here). A thread whose bind has become its topic since the
        /// caller looked gets the message as that topic's (_handleTopicMessage) — the binds and the topics are read in one lock
        /// scope, and a bind leaves its list only after its topic is recorded, so a just-bound topic never gets a picker. Poll
        /// thread.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="edited">True for an edited_message update.</param>
        void _holdForNewThread(int64_t threadId, const json::Value& msg, bool edited);
        /// <summary>
        /// §21.69: the thread a message written in the chat's "All" view belongs to because it REPLIES to words that opened a thread. Those
        /// words lie in "All", in no thread (Telegram for Android sends them so, §21.48), and so does a reply to them: without this, a picture
        /// sent as a reply would open a second new session instead of going with the words it answers. Under `_mtx`; poll thread.
        /// </summary>
        /// <param name="msg">The message (one that names a thread, or replies to nothing, belongs where it says).</param>
        /// <returns>The thread: its wizard, its bind or its topic is still there. 0 = none; the message is read where it was written.</returns>
        /// <remarks>The message is remembered as moved, like the words it answers (NewThreadOpenerFollow::Remember). An album follows its first
        /// item that named the reply, since Telegram need not repeat it on each.</remarks>
        /// <exception cref="std::bad_alloc">If the memory of moved messages cannot grow.</exception>
        int64_t _movedReplyThreadLocked(const json::Value& msg);
        /// <summary>
        /// Shows the thread's wizard at its current step (§21.25, BuildNewThreadView): posts the picker, or edits it in place when
        /// it is up (a page change, one more held message, a step reached by a button). The folder lists are built on first use
        /// at the folder step (BuildNewThreadLists over the registry's PlaceSamples, the machine's temp roots left out, every
        /// listed folder probed with a bound). A window step whose census is not running (a restored record, a lost answer)
        /// starts one (_collectNewThreadWindows). An edit Telegram answers "message not found" (the user deleted the picker)
        /// posts a new one; "thread not found" (the user deleted the thread) drops the record. Takes `_mtx` for the state and
        /// releases it before the send. Poll thread, or a census worker.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="repost">True: delete the picker and post it again at the BOTTOM of the thread — after a choice the user
        /// TYPED (a folder, a model id, a window number), which sits below the picker. False: edit in place.</param>
        /// <remarks>§21.25.9: from the model step on, the thread also has the ➕ MESSAGE, which must stand ABOVE the picker. A picker
        /// shown there while no ➕ message is posted is reposted, and the ➕ message posted first (one priority, one order in the
        /// outbox); every render also lets the ➕ message follow the step (_showNewThreadAddMessage: inert at the folder steps).</remarks>
        void _showNewThreadPicker(int64_t threadId, bool repost = false);
        /// <summary>
        /// §21.25.9: shows the thread's ➕ MESSAGE as its add flow stands (BuildNewThreadAddView): posts it, or edits it in place —
        /// only when its render differs from the one last queued (NewThreadViewKey), so following the picker costs no call. Nothing
        /// is posted at the folder steps (the message first appears with the model step); a posted one turns inert there. Its add
        /// picker's lists are the folder step's, built here when the folder was typed (_buildNewThreadListsNow). An edit Telegram
        /// answers "message not found" (the user deleted it) posts a new one; "thread not found" drops the record. Takes `_mtx` for
        /// the state and releases it before the send. Poll thread, or a census worker.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="repost">True: delete it and post it again at the bottom — after a choice the user TYPED (the caller then
        /// reposts the picker below it). False: edit in place.</param>
        void _showNewThreadAddMessage(int64_t threadId, bool repost = false);
        /// <summary>
        /// §21.25.9: checks an EXTRA folder for the ➕ message with a BOUND on the wait, exactly as the session's folder is checked
        /// (ResolveNewThreadFolderBounded: a list pick's probe, a typed path's case-insensitive walk on a worker), then
        /// ApplyNewThreadAddFolderResolved — /add-dir's three options for an addable folder, the reason otherwise — and a render of
        /// the ➕ message (reposted with the picker below it for a TYPED path, which sits below both).
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="path">The folder (a list entry, or the path the user typed).</param>
        /// <param name="typed">True when the user typed it.</param>
        /// <param name="replyTo">The typed message (0 = a button).</param>
        /// <returns>The toast for a button: "" when the three options are up, the reason when not.</returns>
        /// <exception cref="std::bad_alloc">If a string cannot be allocated.</exception>
        std::wstring _checkNewThreadAddFolder(int64_t threadId, const std::wstring& path, bool typed, int64_t replyTo);
        /// <summary>
        /// The folder lists a new thread's pickers show (§21.17; the ➕ message's add picker too, §21.25.9): BuildNewThreadLists
        /// over the registry's PlaceSamples (every session, archived ones included), the machine's temp roots left out, every
        /// listed folder probed with a BOUND (FolderProbe.h — a UNC path unprobed, the others each kNewThreadListProbeEachMs and
        /// all together kNewThreadListProbeBudgetMs at most). Call it WITHOUT `_mtx`: it copies the registry and waits on probes.
        /// </summary>
        /// <returns>The two lists.</returns>
        /// <exception cref="std::bad_alloc">If the lists cannot be allocated.</exception>
        NewThreadLists _buildNewThreadListsNow();
        /// <summary>
        /// §21.25.9, at a new thread's bind: queues "/add-dir &lt;path&gt;" for each extra folder its ➕ message added, in order and
        /// AHEAD of the held messages (the caller hands those over after this), each watched with the option the user chose as its
        /// preset (_queueRemotePrompt's addDirOption) — so the session reads the folders before its first prompt, and Claude Code
        /// itself adds each one (and, for a remembered one, writes its own settings). A refusal is logged; the rest still go.
        /// Tick thread.
        /// </summary>
        /// <param name="sessionId">The new session (live, its topic recorded).</param>
        /// <param name="threadId">Its topic (the user's thread).</param>
        /// <param name="folders">The folders, taken out of the bind (each sent once).</param>
        void _queueNewThreadExtraFolders(const std::wstring& sessionId, int64_t threadId, const std::vector<NewThreadExtraFolder>& folders) noexcept;
        /// <summary>
        /// A tap on a picker button (ParseNewThreadCallbackData), read by the thread's wizard (§21.25, ApplyNewThreadButton) and
        /// carried out (_applyNewThreadOutcome): a pager arrow edits the folder step to its page; a pager's page label changes
        /// nothing and answers which page it is; a folder is checked (_checkNewThreadFolder) and leads to the model step; Create
        /// makes a typed folder (_createNewThreadFolder); a model leads to the window step (_collectNewThreadWindows); a window
        /// launches (_launchNewThread); ✖ Cancel deletes the thread (_abortNewThread). §21.25.9: a button of the ➕ message (the same
        /// "nt:" data) runs its add flow (ApplyNewThreadAddButton), and the log names the extra folder a tap added or took off. A
        /// button of an earlier step answers so and changes nothing; a button of a picker this service holds no record of (already
        /// launched, cancelled) answers that a message in the thread brings a new picker. Takes `_mtx` for the record. Poll thread.
        /// </summary>
        /// <param name="action">The button's action.</param>
        /// <param name="threadId">The thread the picker sits in (the callback's message).</param>
        /// <returns>The button's toast, plain text ("" = none).</returns>
        std::wstring _onNewThreadAction(const NewThreadAction& action, int64_t threadId);
        /// <summary>
        /// §21.25: carries out what the wizard decided (NewThreadOutcome) for the thread — render, check a folder, create one, enter
        /// the model step, collect the windows, launch, abort, or answer; §21.25.9: render the ➕ message, or check an extra folder
        /// for it. The one dispatcher for a button (its toast is the return value) and a typed message (`replyTo` set: a reply
        /// quotes it, a render re-posts the picker below it — and a ➕ render the ➕ message, then the picker below it). A Hold is the
        /// caller's (it owns the message). Poll thread, or a census worker (a window step skipped by its census launches here).
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="out">What the wizard decided.</param>
        /// <param name="replyTo">The user's message that made the choice (0 = a button, or a census answer).</param>
        /// <returns>The toast for a button (plain text, "" = none); ignored for a typed message.</returns>
        /// <exception cref="std::bad_alloc">If a reply or an outbox item cannot be allocated.</exception>
        std::wstring _applyNewThreadOutcome(int64_t threadId, const NewThreadOutcome& out, int64_t replyTo);
        /// <summary>
        /// §21.25: checks a chosen folder with a BOUND on the wait (the poll thread must never hang on a slow folder,
        /// §21.17.4): a list pick through SharedFolderProber (exists, gone, no answer); a TYPED path through the full
        /// case-insensitive resolution (ResolveNewThreadFolder over the real file system, on a worker thread of its own) — an
        /// existing folder in its disk spelling, a missing one that can be made (the CreateFolder step), or why not. Then
        /// ApplyNewThreadFolderResolved, the model step's choices when the folder is chosen, and a render.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="path">The folder (a list entry, or the path the user typed).</param>
        /// <param name="typed">True when the user typed it (a missing folder may then be created).</param>
        /// <param name="replyTo">The typed message (0 = a button): the picker is re-posted below it.</param>
        /// <returns>The toast for a button: "" when the step moved on, the reason when it did not.</returns>
        /// <exception cref="std::bad_alloc">If a string cannot be allocated.</exception>
        std::wstring _checkNewThreadFolder(int64_t threadId, const std::wstring& path, bool typed, int64_t replyTo);
        /// <summary>
        /// §21.25, the CreateFolder step's ✓: makes the folder the user typed — every missing level, outermost first
        /// (CreateDirectoryW on a worker thread, waited for at most kNewThreadCreateWaitMs) — and goes on to the model step in
        /// it; a refusal stays at the step with Windows' reason. A level made by someone else meanwhile counts as made.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="path">The folder to make (NewThreadWizard::createPath).</param>
        /// <returns>The toast: "Created …", or why not.</returns>
        /// <exception cref="std::bad_alloc">If a string cannot be allocated.</exception>
        std::wstring _createNewThreadFolder(int64_t threadId, const std::wstring& path);
        /// <summary>
        /// §21.25: enters the thread's MODEL step with the choices the right-click menu shows now (the launch-menu source over
        /// the settings' launch models, BuildNewThreadModelChoices) and the model last typed in a "Specify a model" prompt
        /// (LoadLastSpecifiedModel). No render: the caller renders. Takes `_mtx` for the record only; the menu and the model
        /// list are read outside it. §21.58: with `allowTimedPick` (a folder was just chosen) the bot's running model timer may
        /// choose the model at once (ApplyNewThreadModelTimer) — the caller then collects the windows instead of rendering; a kept
        /// preset that is gone ends the timer (logged) and the step asks. A refused launch's comeback passes false: a timer never
        /// retries a refusal (the wizard's autoPicksOff says the same once it went through ReturnNewThreadToStep).
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="allowTimedPick">The bot's model timer may take the step (only on the way forward from the folder).</param>
        /// <returns>True when the model timer chose the model (the wizard is at the window step); false when the step asks.</returns>
        bool _enterNewThreadModelStep(int64_t threadId, bool allowTimedPick = false);
        /// <summary>
        /// §21.25: the window step's list. Marks the step "looking at the windows" with a new census serial, renders it, and
        /// asks every window for its strip on a WORKER thread (ServiceHooks::windowCensus blocks up to kNewThreadCensusTimeoutMs;
        /// the poll thread never waits for a window). The answer, with the registry's facts per tab, becomes the step's list
        /// (_applyNewThreadWindows). With no census hook the step is skipped at once (the engine's choice of window). §21.28: the
        /// worker carries the tapped model button along and applies the answer inside a scope of its holds, so the button stays
        /// busy until the window step (or the launch it skips to) is in the thread.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="replyTo">The typed message that chose the model (0 = a button): the picker is re-posted below it.</param>
        void _collectNewThreadWindows(int64_t threadId, int64_t replyTo);
        /// <summary>
        /// §21.25: a census answer reaches the thread's window step: stale (another census was asked since, the step moved on,
        /// the record is gone) — dropped; else ApplyNewThreadWindows decides: render the list, or launch at once (one window, or
        /// none answered). Any thread (the census worker).
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="serial">The census's serial (NewThreadWizard::windowsSerial when it was asked).</param>
        /// <param name="plan">The windows and their default (BuildNewThreadWindowPlan).</param>
        void _applyNewThreadWindows(int64_t threadId, uint64_t serial, NewThreadWindowPlan plan);
        /// <summary>
        /// Starts the thread's NEW SESSION with every choice of its wizard (§21.17, §21.25, BuildNewThreadLaunchPlan): a fresh Claude
        /// tab in the background of the CHOSEN window (or the engine's choice), right after the anchor tab, with the chosen model,
        /// under a session id minted here and recorded in `_threadBinds` BEFORE the launch so the tick can bind the thread to the
        /// session the moment it is live (_adoptBoundThreads). A line in the thread says what is opening (§21.25.9: with the extra
        /// folders the ➕ message added, which the bind sends as /add-dir); the picker and the ➕ message are deleted.
        /// No window to take it (the chosen one closed since the census) puts the wizard back at the step that can fix it. §21.23:
        /// the window ANSWERS the launch — a refusal sends the thread back to the wizard at once, with the messages it held and the
        /// reason (_settleLaunchAnswers). §21.28: a tapped wizard button stays busy until that answer — its holds wait in
        /// `_bindTapHolds` under the launch's token, recorded in the bind's own lock scope.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="replyTo">The user's message that made the last choice by typing (0 = a button or a census answer): the
        /// "Opening …" line quotes it. §21.23: that line goes out BEFORE the launch, so the window's answer, which the tick may
        /// post a moment later from another thread, can never land above it.</param>
        /// <returns>The toast for a button (plain text; the opening line, or why nothing opened).</returns>
        /// <exception cref="std::bad_alloc">If the bind or a reply cannot be allocated.</exception>
        std::wstring _launchNewThread(int64_t threadId, int64_t replyTo);
        /// <summary>
        /// §21.25, the user's rule — "If the creation process aborts in any way, the new topic needs to be deleted": removes the
        /// thread's wizard and DELETES the thread (deleteForumTopic, queued; every queued item for it dropped first). When the
        /// thread held messages, a silent line in the chat's main view keeps what the user wrote there (they go with the thread).
        /// A delete Telegram refuses is logged, and the picker message is deleted instead. Any thread; takes `_mtx`.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="why">Why, for the log and the main-view line ("cancelled", "nothing was chosen for a day", …).</param>
        /// <param name="cancelled">True for the user's ✖ Cancel (the main-view line says "cancelled"); false for an abandoned one.</param>
        /// <returns>True when a record was there (and the delete is queued); false when the thread had none.</returns>
        /// <exception cref="std::bad_alloc">If the outbox items or the line cannot be allocated.</exception>
        bool _abortNewThread(int64_t threadId, const std::wstring& why, bool cancelled);
        /// <summary>
        /// §21.25: deletes a new thread that holds NOTHING the user wrote — no held message and no picker yet (an implicit-named
        /// thread whose first and only message was a /search command, which went to the Search topic): the creation never
        /// started, and the empty thread is its leftover. A thread with a picker or held messages is left as it is. Any thread.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="why">Why, for the log.</param>
        void _abortUntouchedNewThread(int64_t threadId, const std::wstring& why);
        /// <summary>
        /// §21.25, tick thread, every tick (cheap: a scan under `_mtx`): a wizard nobody used for kNewThreadPickerIdleMs is aborted
        /// (_abortNewThread: its thread is deleted); and once after a start, when the windows have finished restoring (the
        /// start-up hold ended), a restored wizard that was waiting for its windows asks them again.
        /// </summary>
        void _newThreadsTick();
        /// <summary>
        /// §21.25: the owner renamed a thread that is still a wizard (no session yet) or whose launch is under way: the name is the
        /// coming session's title (the picker shows it), and a launch under way takes it at its bind (_adoptBoundThreads renames
        /// the session to it). The name without the service's decoration (StripTopicNameDecoration); an empty one changes nothing.
        /// Poll thread.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="name">The new name as Telegram reports it.</param>
        /// <returns>True when the thread was a wizard's or a launch's (handled); false otherwise.</returns>
        bool _onNewThreadRenamed(int64_t threadId, const std::wstring& name);

        // ----- §21.48: a new session from anywhere — the opener Telegram Android leaves in "All", /newsession in every thread ------
        /// <summary>
        /// §21.48: opens a THREAD for a new session at the user's word in the chat's main view or the 🔎 Search topic — /newsession,
        /// or (the main view) words written there that Telegram did not put in a thread of their own — and starts its wizard
        /// there, as a thread the user opens does (§21.17 / §21.25). The thread is created through the outbox
        /// (createForumTopic, the answer's priority), so this returns at once; when Telegram answers, the thread gets its wizard
        /// record (an implicit name: the session's title comes from its folder), what it starts with is done on a worker
        /// (_startOpenedNewThread: the picker's lists probe folders, a folder argument is walked — the send loop must not wait for
        /// either), and a silent line where it was asked names the thread, with a link to it. A refusal is answered there.
        /// </summary>
        /// <param name="args">/newsession's arguments ("" for none, and for words that open a thread): a folder (quoted when it has
        /// spaces) and a model to pre-pick (ParseNewSessionArgs).</param>
        /// <param name="msg">The user's message (its id is quoted by the line where it was asked; with `holdMessage`, its copy is
        /// what the thread holds).</param>
        /// <param name="fromThread">Where it was asked: 0 = the main view, else the Search topic's thread or (§21.66) the voice2text
        /// topic's — the refusals are answered there, and the logs name which.</param>
        /// <param name="holdMessage">True: the message's WORDS open the thread — it is named after them (NewThreadNameForMessage),
        /// and holds them as the session's first prompt, remembered as moved (their edits go there, and no reply inside the thread
        /// quotes them). False: /newsession — the thread is named kNewSessionThreadName and holds nothing.</param>
        /// <param name="more">§21.68: the rest of an album `msg` opens, held behind it in the same thread.</param>
        /// <exception cref="std::bad_alloc">If the outbox item cannot be allocated.</exception>
        void _openNewSessionThread(const std::wstring& args, const json::Value& msg, int64_t fromThread, bool holdMessage, const std::vector<json::Value>& more = {});
        /// <summary>
        /// §21.48, a worker started by _openNewSessionThread's answer: what a thread the service just opened starts with — the
        /// message it holds (_holdForNewThread on a copy that names the thread and carries kNewThreadMovedKey: the 👀, the picker
        /// counting it), or /newsession's arguments (_newSessionInThread: a folder and a model pre-picked), or the plain picker.
        /// </summary>
        /// <param name="threadId">The thread Telegram made.</param>
        /// <param name="args">/newsession's arguments ("" = none).</param>
        /// <param name="held">The main-view message the thread takes (a Null value = none).</param>
        /// <param name="more">§21.68: the rest of an album `held` opens, held behind it.</param>
        /// <exception cref="std::bad_alloc">If a copy or a send cannot be allocated (the worker logs it, Rule #18).</exception>
        void _startOpenedNewThread(int64_t threadId, const std::wstring& args, const json::Value& held, const std::vector<json::Value>& more = {});
        /// <summary>
        /// §21.48: /newsession in a thread no session owns — the WIZARD itself, never a message held for the session (before, it was
        /// held like words and replayed at the bind as the new topic's own /newsession, which opened a SECOND session). A bare one
        /// shows the wizard where it stands: posted when the thread has no picker yet, else posted again below the command (where
        /// the user looks). A folder argument is taken as a typed folder at any step (ApplyNewThreadText: checked case-insensitively,
        /// a missing one offered for creation), and a model after it is taken once the folder step went through (the model step
        /// checks the id as when it is typed there). A thread Telegram named after the command ("/newsession") is renamed
        /// kNewSessionThreadName first — the temporary name the session's title replaces at the bind. A thread with no record gets
        /// one (the caller made it). Poll thread, or _startOpenedNewThread's worker.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="args">The command's arguments (ParseNewSessionArgs).</param>
        /// <param name="replyTo">The command's message (0 = none): a reply about a bad folder quotes it, and a choice re-posts the
        /// picker below it. The outbox drops the quote of a message that is not in the thread (_dropQuoteOfMovedMessage).</param>
        /// <param name="renameImplicit">True: rename an untouched thread Telegram named after the command (the user opened it with
        /// /newsession); false for a thread the service named itself.</param>
        /// <exception cref="std::bad_alloc">If a reply or an outbox item cannot be allocated.</exception>
        void _newSessionInThread(int64_t threadId, const std::wstring& args, int64_t replyTo, bool renameImplicit);
        /// <summary>
        /// §21.48: whether a thread no session owns holds NOTHING the user made — a wizard record with no held message, no picker yet
        /// (an implicit-named thread gets its picker with its first held message) and no name the user gave it: the thread Telegram
        /// opened for the one message being read now. The test _abortUntouchedNewThread applies before it deletes such a thread.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <returns>True for such a thread; false for a thread with no record, or one the user has begun to use.</returns>
        bool _newThreadUntouched(int64_t threadId);
        /// <summary>
        /// §21.48: runs a command of the chat's MAIN VIEW (kMainViewFleetCommands) and answers in the main view: /help and /start get
        /// the main view's own help (_sendMainHelp; before §21.48 they got the 🔎 Search topic's, which read as "this is the Search
        /// topic" in "All"), the others run as the Search topic runs them (_runSearchCommand with thread 0). Also used for such a
        /// command that came in a thread Telegram opened for it (the caller deletes that thread after).
        /// </summary>
        /// <param name="cmd">The command (IsMainViewFleetCommand is true for it).</param>
        /// <param name="msg">The message (its id is quoted by /status's account report; the caller strips the id when the message
        /// goes with its thread).</param>
        /// <exception cref="std::bad_alloc">If an answer cannot be allocated.</exception>
        void _runMainViewCommand(const RemoteCommand& cmd, const json::Value& msg);
        /// <summary>
        /// §21.48: the MAIN VIEW's help — what writing in "All" does (a new thread for a new session, the words its first prompt),
        /// /newsession, the fleet commands it runs, and the /search pair. A session's topic and the Search topic keep their own
        /// (_sendHelp).
        /// </summary>
        /// <param name="threadId">Where it goes (0 = the main view).</param>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        void _sendMainHelp(int64_t threadId);
        /// <summary>
        /// §21.48: gives a new thread a temporary NAME (editForumTopic through the outbox) — kNewSessionThreadName for a thread
        /// Telegram named after a "/newsession" message. The bind renames the thread to the session's title like every topic; the
        /// "topic renamed" notice this leaves is deleted with the bot's own (_handleMessage). A refusal only logs: the thread keeps
        /// Telegram's name until the bind.
        /// </summary>
        /// <param name="threadId">The thread.</param>
        /// <param name="name">The name.</param>
        /// <exception cref="std::bad_alloc">If the outbox item cannot be allocated.</exception>
        void _renameNewThread(int64_t threadId, const std::wstring& name);
        /// <summary>
        /// §21.48, the send loop, right before each call: a reply INSIDE a thread never quotes a message the service MOVED into that
        /// thread (the opener Telegram Android leaves in "All", a main-view message a thread the service opened took) — the message
        /// is not in the thread, and a reply to a message of another topic is one Telegram may refuse outright (its
        /// allow_sending_without_reply does not apply across topics) or place by the quoted message instead. So the call's
        /// reply_parameters are dropped when they name a remembered moved message (NewThreadOpenerFollow::MovedThreadOf) and the
        /// call targets a thread; a reply in the main view, where such a message sits, keeps its quote. Contains every failure
        /// (Rule #18): the call then goes as it was.
        /// </summary>
        /// <param name="params">The call's parameters (changed in place).</param>
        void _dropQuoteOfMovedMessage(json::Value& params) noexcept;
        /// <summary>
        /// Binds each picked thread to its session once the session is LIVE (§21.17, tick thread, before the sync's plan so the
        /// plan never makes the session a topic of its own): the thread becomes the session's topic (a TopicRecord with the
        /// user's thread id, seeded like a created topic), is renamed like every topic (_renameTopic: the state, the color
        /// square, the title), gets its card, and receives the held messages as if they had been sent in the topic (the first
        /// one is the session's first prompt) — §21.25.9: AFTER "/add-dir &lt;path&gt;" for each extra folder its ➕ message added
        /// (_queueNewThreadExtraFolders, the dialog answered with the option chosen there), taken out of the bind in the lock
        /// scope that takes its messages, so each goes once. The bind stays in `_threadBinds` until the topic is recorded and every message it
        /// holds is handed over: what the user writes meanwhile joins it and reaches the session after the earlier messages, in
        /// order (the record and the bind's messages change hands in one lock scope, and the bind leaves only in a scope that
        /// finds it empty). The first name's color is resolved fresh from the session's record, as a created topic's is, and
        /// becomes the sync's settled fact, so a folder color the tab's first paint persisted after the sync's dir-colors
        /// snapshot causes no second rename. A session at rest is held in "Waiting for you" (like a revive) so its topic
        /// outlasts the idle grace, and a tab that has not started yet is started. A bind whose session never came up within
        /// kNewThreadBindTimeoutMs is dropped, and the thread is told. §21.23: a launch the window REFUSED never waits that long
        /// (_settleLaunchAnswers sends the thread back to its picker at once), so the timeout says what is left — the PC never
        /// answered, or the tab opened and the session never came up (ThreadBind::answered) — and the messages the bind held
        /// wait in the thread's picker record for the next pick instead of being dropped. §21.25: the timeout puts the thread
        /// back into its WIZARD (NewThreadStepAfterRefusal: the window step, or the model step when that was skipped) and shows
        /// it; a launch restored from the state file waits while the windows restore (its session may only be waiting to be
        /// re-homed); and a name the user gave the thread while the launch ran is the session's title (renamed at the bind).
        /// §21.28: it also drops the tap holds of every launch whose bind is gone (`_bindTapHolds`), so that map never grows.
        /// </summary>
        /// <param name="byId">The sync's live sessions (SnapshotLiveForCards), by id.</param>
        /// <param name="colorMode">The tab color mode of the sync.</param>
        /// <param name="inStartupHold">§21.25: the sync's start-up hold (windows still restoring their tabs): no bind times out
        /// meanwhile — its deadline starts over when the hold ends.</param>
        void _adoptBoundThreads(const std::unordered_map<std::wstring, std::shared_ptr<const SessionInfo>>& byId, TabColorMode colorMode, bool inStartupHold);
        /// <summary>
        /// The owner renamed a session's topic in Telegram (forum_topic_edited): the session takes the name as its title, without
        /// the state glyph and color square the service shows before it (StripTopicNameDecoration) — like /rename, so the tab,
        /// the Manager and the topic follow (the sync renames the topic back to the decorated form and posts its change line). A
        /// name that strips to nothing, or to the title the session has, changes nothing. Poll thread.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="name">The new name as Telegram reports it.</param>
        void _onUserTopicRenamed(const std::wstring& sessionId, int64_t threadId, const std::wstring& name);
        void _askSearch(const std::wstring& text, int64_t threadId);
        void _onSearchEvent(const SearchBridgeEvent& ev) noexcept;
        /// <summary>
        /// Posts a Search answer (§21.7): the model's sentence, the sessions of THIS request as numbered rows (each with
        /// where it stands now), one PICK button per row and a "⊘ Clear" button — with sound, the answer being the
        /// request's final message. Every listed row is remembered for the picks (`_searchRowInfo`).
        /// </summary>
        /// <param name="ev">The Answer event; its rows are the request's last shown list (empty when it showed none).</param>
        void _postSearchResults(const SearchBridgeEvent& ev);
        /// <summary>
        /// Makes the bridge to the Search conversation when this start of the bot has none yet (the factory set by the app
        /// at engine init). Poll thread (a message or a button); takes `_mtx`.
        /// </summary>
        /// <param name="threadId">Where to say so when there is no search in this build, or it could not start.</param>
        /// <returns>True when `_search` exists now.</returns>
        bool _ensureSearchBridge(int64_t threadId);
        /// <summary>
        /// CLEARS the Search conversation (the user's one action on it, §21.7 — the Sessions page's crossed circle): the
        /// agent forgets the context and deletes its record and shown list, and a silent line in the topic marks where
        /// the next request starts fresh. Works before any search of this run (the bridge is made for it, so a record left
        /// by an earlier run is cleared too) and on a parked conversation. Poll thread.
        /// </summary>
        /// <param name="threadId">The Search topic (where the line goes).</param>
        /// <param name="replyTo">The /clear message to answer, or 0 (a button).</param>
        void _clearSearch(int64_t threadId, int64_t replyTo);
        /// <summary>
        /// A PICK of a Search answer's row (§21.7): posts the ACTION MENU of that session as a reply to the answer — its
        /// title, folder and last activity as the answer listed them (else the registry's record, else the short id),
        /// where it stands NOW, and the buttons that fit there (§21.38, SearchPickMenuRows: ▶ Resume for a closed session,
        /// ▶ Activate for a tab whose claude is not running, ⏰ Wake for an idle tab, 💬 Go to topic for one with a topic;
        /// ⑂ Fork and ✕ Cancel always; no 📌 variant, the user's "Remove the pin overloads") as single-use tokens (M5) that
        /// carry the row number, folder and title. An open session is never offered ▶ Resume ("open it": the user's "but we
        /// already exist"). Silent (a menu is no final message). Poll thread.
        /// </summary>
        /// <param name="pick">The pick read from the button.</param>
        /// <param name="threadId">The Search topic.</param>
        /// <param name="answerMessageId">The answer message the pick button sits on (the menu replies to it); 0 = none.</param>
        void _showSearchPick(const SearchPick& pick, int64_t threadId, int64_t answerMessageId);
        /// <summary>
        /// Carries out a tapped action of a Search pick's menu, on the session's CURRENT state (it may have changed since
        /// the menu). ▶ Resume, ▶ Activate and ⏰ Wake all make the session usable from here, by its state now: a closed one
        /// is opened into a background tab (D27); a tab whose claude does not run — deactivated, restored and never entered,
        /// or exited — gets it started in place (_reactivate: no focus change on the PC; an exited claude is started again in
        /// the same conversation), then an Idle or exited one is held in Waiting for you so its topic appears (§21.38); an
        /// idle tab is woken; one with its topic already only says so. None of them pins (a session is pinned in its own
        /// topic). 💬 Go to topic puts its topic first in the thread list (_bringTopicToFront); Fork forks it into a new tab,
        /// never pinned (no fork-and-pin, the user's rule); Cancel deletes the menu. The menu message loses its buttons and
        /// keeps the choice and its outcome. Poll thread.
        /// </summary>
        /// <param name="kind">The token's kind: one of the kSearchPick* kinds (IsSearchPickActionKind).</param>
        /// <param name="sessionId">The picked session.</param>
        /// <param name="payload">The token's payload: "&lt;row number&gt;\n&lt;folder&gt;\n&lt;title&gt;".</param>
        /// <param name="threadId">The Search topic.</param>
        /// <param name="menuMessageId">The menu message the button sits on (edited or deleted); 0 = none.</param>
        /// <exception cref="std::bad_alloc">If a text, a token or a request cannot be allocated (the callback handler logs it, Rule #18).</exception>
        void _onSearchPickAction(const std::wstring& kind, const std::wstring& sessionId, const std::wstring& payload, int64_t threadId, int64_t menuMessageId);
        void _appNote(const std::wstring& html, bool sound);

        // ----- data -----
        std::shared_ptr<SessionRegistry> _registry;
        std::shared_ptr<Scheduler> _scheduler;
        std::wstring _profile;
        ServiceHooks _hooks;

        // ----- §21.32.4: the Telegram FILE LINKS (Messaging.Files.cpp) -----
        // Three locks, always taken in this order and never the other way round:
        //   `_filesLifeMtx` serializes the server's start and stop (Apply on the UI thread vs the bot's _start / Stop) and owns
        //       `_filesBotUp`; it is held while a server stops (up to 5 s), so only the lifecycle takes it — never the status
        //       line, the tick's quick paths, a connection thread or the mirror;
        //   `_filesSaveMtx` orders the writes of filelinks.json (a snapshot taken later is never overwritten by an older one);
        //   `_filesMtx` guards every other _files* member, the server POINTER included (written under both it and
        //       `_filesLifeMtx`). The server's connection threads take it (the authorizer), so a server is never stopped while
        //       it is held, and no file or network I/O happens under it.
        mutable std::mutex _filesMtx;
        std::mutex _filesLifeMtx;
        std::mutex _filesSaveMtx;
        bool _filesBotUp{ false }; // between _filesStart and _filesStop: only then may a server run (guarded by `_filesLifeMtx`)
        FileLinkMode _filesMode{ FileLinkMode::Off }; // the settings' mode
        std::wstring _filesStation; // the normalized station ("homepc")
        uint16_t _filesPort{ 0 }; // the server's port
        std::wstring _filesLanPick; // the cog's dropdown pick ("" = the first LAN address)
        std::wstring _filesHostedBase; // the hosted base ("" = https://example.com)
        std::vector<std::wstring> _filesExcluded; // the excluded folders' keys (ParseFileLinkExcludedFolders)
        std::vector<FileLinkUrlChoice> _filesLanChoices; // the LAN URLs, read at the server's start (the "lan" mode's fallback base)
        std::array<uint32_t, 8> _filesIv{}; // the session keys' eight initial words (from the secret)
        bool _filesSecretReady{ false }; // `_filesIv` holds the install's secret
        FileLinkStore _filesStore; // the linked set
        bool _filesStoreLoaded{ false }; // filelinks.json was read in this process
        bool _filesDirty{ false }; // the linked set changed since the last save
        int64_t _filesSavedMs{ 0 }; // when it was last saved
        int64_t _filesPrunedMs{ 0 }; // when expired links were last dropped
        int64_t _filesStatsLoggedMs{ 0 }; // when the last summary line was logged
        uint64_t _filesLinksMade{ 0 }; // links made since that line
        uint64_t _filesLinksKept{ 0 }; // file links kept as Claude wrote them since that line
        std::map<std::string, std::wstring> _filesHashToSession; // key -> session (the authorizer's lookup)
        std::map<std::wstring, std::string> _filesSessionHash; // session -> key (computed once per station and secret)
        std::shared_ptr<FileLinkServer> _filesServer; // the server while it runs (shared so the status line can read its counts)
        std::wstring _filesServerError; // why the server is not running, for the status line ("" = it runs, or file links are off)
        int64_t _filesServerTriedMs{ 0 }; // the last start attempt: a failed one is tried again a minute later (a port in use)
        int64_t _filesLanReadMs{ 0 }; // when `_filesLanChoices` was last read (again every 30 minutes while the "lan" mode serves)
        std::atomic<int> _filesUploadsInFlight{ 0 }; // "Send as file" reads in progress (at most two at once)
        /// <summary>A "📤 Send as file" offer of /download: the button carries only its number (callback data is 64 bytes at most).</summary>
        struct FileUploadOffer
        {
            std::wstring sessionId;
            std::wstring path;
            int64_t madeMs{ 0 };
        };
        std::map<uint64_t, FileUploadOffer> _filesOffers; // offer number -> offer (the newest 200 kept)
        uint64_t _filesNextOffer{ 1 };
        bool _filesDevInstall{ false }; // the AgentmasterDev package: the dev defaults (homepc-dev, port 32595)

        // ----- §21.43: VOICE NOTES (Messaging.Voice.cpp; VOICE.md §6) -----
        // `_voiceMtx` guards every _voice* member below and is a LEAF lock (no call out of this section is made while it is
        // held). The transcriber is SHARED: the voice thread transcribes through its copy while Apply (any thread) configures it
        // and Stop kills its engine, so neither waits for a note in flight.

        /// <summary>One voice note waiting for (or in) the voice thread.</summary>
        struct VoiceJob
        {
            uint64_t seq{ 0 }; // its lane item's number (the arrival order)
            std::wstring sessionId; // the topic's session ("" for a note in the Search topic)
            // §21.43: a note in the 🔎 Search topic — no session; _voiceRun gives the transcriber the fleet's folders and tab
            // titles as its vocabulary instead (VOICE.md §5.6). Said explicitly: an empty sessionId must never be read as it.
            bool forSearch{ false };
            // §21.66: a note in the 🎤 voice2text topic — no session either: the same fleet vocabulary as a Search note (_voiceRun),
            // and its transcript is POSTED as one of the topic's texts (_voiceTextPost), or changes one (_takeVoiceTextReply). Never set
            // together with forSearch.
            bool forText{ false };
            int64_t threadId{ 0 };
            int64_t messageId{ 0 }; // the voice note's message (the reply quotes it; the queued prompt's reactions land on it)
            std::wstring fileId; // Telegram's file_id (getFile names the download)
            int64_t durationSec{ 0 }; // Telegram's duration (sizes the engine's timeout)
            int64_t fileSize{ 0 }; // Telegram's file_size (0 = unknown)
            std::wstring kind; // "voice" | "audio" | "video_note"
        };

        /// <summary>§21.68: one file of a batch being taken (DropBatch::items).</summary>
        struct DropItem
        {
            DropFile file; // its ids, its name and the copy's path
            int64_t size{ 0 }; // Telegram's size (0 = unknown)
            bool settled{ false }; // downloaded or failed: nothing more to do
            std::wstring why; // why it could not be taken ("" = it is in, or still to come)
        };
        /// <summary>
        /// §21.68: the files of ONE message or album while they are downloaded. Shared by its lane item, the drop thread and an edit of its
        /// caption, all under `_voiceMtx`; once `ready` only the tick has it.
        /// </summary>
        struct DropBatch
        {
            int64_t threadId{ 0 }; // its topic
            std::wstring album; // media_group_id ("" = one message)
            std::vector<DropItem> items; // in arrival order
            std::wstring words; // the caption's words ("" = none yet)
            bool steer{ false }; // the caption was "/steer …"
            json::Value message; // the message that stands for the batch: the one with the words, else the first
            int64_t closeAtMs{ 0 }; // an album takes more items until then (GetTickCount64; 0 = one message, closed at once)
            int64_t quietMs{ 0 }; // how far each new item moves closeAtMs on
            bool late{ false }; // §21.69: it replies to a message Claude has already: the notice of the waiting file says so
            bool ready{ false }; // closed, and every file settled: the tick may deliver it
        };

        /// <summary>
        /// One item of a thread's lane: a voice note (pending until its transcript is in), dropped files (`drop`: pending until they are
        /// downloaded, §21.68), or a message held behind one (a file too, when what it replies to may still be in the lane: §21.69).
        /// </summary>
        struct VoiceLaneItem
        {
            std::shared_ptr<DropBatch> drop; // §21.68: the files this item waits for (null for a voice note and a held message)
            uint64_t seq{ 0 };
            bool isVoice{ false };
            bool done{ false }; // a voice item's transcript (or failure) is in
            bool edited{ false }; // a held message that arrived as an edit
            bool liveAtArrival{ true }; // the voice note was no backlog when it ARRIVED (a slow transcription never makes it one)
            // §21.17: a new thread HELD it until its session came up (the hand-over put it here): it is read as a held message —
            // _handleTopicMessage(…, held = true): live however long the folder pick took, never a question card's — and a held
            // plain message goes straight to the topic, never through _handleMessage again.
            bool held{ false };
            // §21.43: a voice note of the 🔎 Search topic — its transcript is read as a search typed there
            // (_handleSearchMessage), never queued for a session; false for every held plain message (those go through
            // _handleMessage again, which finds the Search topic by their thread).
            bool forSearch{ false };
            // §21.66: a voice note of the 🎤 voice2text topic — its transcript is posted back as a text with its buttons
            // (_voiceTextPost), or, when the note replies to a text, says what to change in it (_takeVoiceTextReply); never read as a
            // prompt or a search. False for every held plain message (those go through _handleMessage again, which finds the
            // voice2text topic by their thread).
            bool forText{ false };
            std::wstring sessionId; // "" for a Search note
            json::Value msg; // the update's message (a voice item's is read again with the transcript as its text)
            Voice::VoiceTranscript result; // a done voice item's outcome
            // §21.65: the note's SLOT — the queued prompt that holds its place from its arrival ("" = no slot: the note goes the old
            // way, through its thread's lane). A note with a slot is kept in `_voiceSlots`, never in a lane: it is in the queue
            // already, so nothing the user sends after it has to wait behind it (the queue keeps the order; the user's pick).
            std::wstring slotPromptId;
            int64_t threadId{ 0 }; // §21.65: a slot item's thread (a lane item's is its lane's key)
        };

        mutable std::mutex _voiceMtx;
        std::condition_variable _voiceCv; // wakes the voice thread: a job queued, or the stop
        std::thread _voiceThread;
        Voice::VoiceBridgeFactory _voiceFactory; // set once by the app layer (SetVoiceFactory)
        std::shared_ptr<Voice::VoiceBridge> _voice; // the transcriber between _voiceStart and _voiceStop
        Voice::VoiceEngineConfig _voiceConfig; // the settings' engine configuration (Apply)
        bool _voiceOn{ true }; // AppSettings::messagingVoiceEnabled
        bool _voiceEcho{ true }; // AppSettings::voiceEchoTranscript: the transcript is posted under the note before it is read
        bool _voiceStopping{ false }; // the voice thread's stop flag (separate from `_stop`: _voiceStop runs before the others)
        std::deque<VoiceJob> _voiceJobs; // FIFO across every topic: one engine, one note at a time
        std::map<int64_t, std::deque<VoiceLaneItem>> _voiceLanes; // thread → its lane (exists while it holds anything)
        uint64_t _voiceSeq{ 0 }; // the last lane item number
        // §21.65: the notes that have a SLOT in their session's queue, in arrival order, until their transcript is in and read (or
        // fails). Kept apart from the lanes ON PURPOSE: a lane holds every later message of its thread, and a note with a slot must
        // not — the queue keeps its order. The tick delivers each one as it is done (_voiceDeliverSlot); _voiceStop gives up the
        // ones still pending and takes their slots out of the queues.
        std::deque<VoiceLaneItem> _voiceSlots;

        // ----- §21.68: dropped files. Under `_voiceMtx` like the lanes they sit in, and stopped by `_voiceStopping` with the voice thread. -----
        std::condition_variable _dropCv; // wakes the drop thread: a file to download, an item for an album, or the stop
        std::thread _dropThread;
        std::deque<std::shared_ptr<DropBatch>> _dropBatches; // the batches not ready yet, in arrival order
        std::deque<std::wstring> _dropRefusedAlbums; // albums refused under their first item: the rest is taken without a word (the newest 20)
        /// <summary>
        /// An album gathered until it is quiet, where all of it must be there before anything can be done with it: in the main view (ONE
        /// thread is opened for it) and in the 🎤 voice2text topic (its files are linked to one text, or its caption makes one: §21.69).
        /// </summary>
        struct GatheredAlbum
        {
            std::wstring album; // its media_group_id
            int64_t threadId{ 0 }; // the voice2text topic (0 = the main view)
            std::vector<json::Value> messages; // its messages, in order
            int64_t closeAtMs{ 0 }; // when it is complete (GetTickCount64)
        };
        std::vector<GatheredAlbum> _dropGathered;
        /// <summary>
        /// §21.69: an album whose first item was LINKED to a waiting prompt. Its other items come as messages of their own, and Telegram need
        /// not say on each of them what the album replies to: they follow the first.
        /// </summary>
        struct LinkedAlbum
        {
            std::wstring album; // its media_group_id
            int64_t threadId{ 0 }; // the topic (a media_group_id says nothing about the chat's other threads)
            std::wstring promptId; // the prompt it is linked to
            int64_t behind{ 0 }; // the prompt's message it stands behind (LinkDropToPrompt's repliedTo)
            int64_t partId{ 0 }; // the part it is (RemotePromptPart::messageId; 0 = none yet: its first item could not be taken)
        };
        std::deque<LinkedAlbum> _dropLinkedAlbums; // the newest 20: each is needed only for the second its items take to come
        // Tick thread only: nothing is left of the files whose download the last stop cut off (_dropResume).
        bool _dropResumed{ false };

        mutable std::mutex _mtx; // guards everything below not marked atomic; never held across a network call
        uint64_t _dropSerial{ 0 }; // §21.68: the last WaitingDrop::serial given
        std::condition_variable _tickCv;
        std::condition_variable _sendCv;
        std::atomic<bool> _stop{ false };
        std::atomic<bool> _running{ false };
        std::thread _pollThread;
        std::thread _sendThread;
        std::thread _tickThread;
        std::unique_ptr<TelegramApi> _api;
        void* _tokenMutex{ nullptr }; // the machine-wide one-poller-per-token mutex (M7); HANDLE as void*
        /// <summary>
        /// The SECRETARY bot (§21.11), only when its token is stored: its client (made at _start, reset at Stop after the
        /// threads are joined; the send loop uses it for OutItem::asSecretary), its poll thread, its one-poller mutex, its
        /// id from getMe (0 until known) and name, and the FNV hash of the token the service started with (a cog Save
        /// with another token restarts the service).
        /// </summary>
        std::unique_ptr<TelegramApi> _secretaryApi;
        std::thread _secretaryThread;
        void* _secretaryMutex{ nullptr };
        std::atomic<int64_t> _secretaryBotId{ 0 };
        std::wstring _secretaryUsername; // under `_mtx`
        std::wstring _secretaryProblem; // under `_mtx`: why the secretary bot does not work ("" = no known problem)
        std::wstring _secretaryTokenHash; // "" = no secretary token at the start
        std::atomic<bool> _secretaryOn{ false }; // the secretary's client exists (StatusText reads it from any thread)

        int64_t _ownerId{ 0 }; // the paired Telegram user (AppSettings::messagingTelegramOwnerId)
        std::atomic<int64_t> _idleGraceMs{ 10 * 60 * 1000 };
        // Under `_mtx` (§21.31): the sessions whose topics left the list because they went idle and the main view's idle notice has
        // not named yet (_deleteTopic adds, _flushIdleNotices takes them all at once). In memory only.
        std::vector<IdleNoticeEntry> _idleNoticePending;
        std::wstring _searchThinkingWord{ L"high" };
        /// <summary>
        /// §21.11: the default mode of the topics (AppSettings::messagingVerbose), whether Claude's Markdown goes as rich
        /// messages (AppSettings::messagingRichMessages), and — set once a send found the Bot API without them (a 404) —
        /// that rich messages are not available this run.
        /// </summary>
        std::atomic<bool> _defaultVerbose{ false };
        std::atomic<bool> _richMessages{ true };
        std::atomic<bool> _richUnavailable{ false };
        /// <summary>
        /// Tick thread: the last sync's facts (the state glyph renames read them, _stateNameTick). `_renameNoticeFailures`
        /// (any thread) counts the deletes of Telegram's "topic renamed" notices that were refused in a row — three stop
        /// the deletes, which would only cost calls.
        /// </summary>
        std::vector<TabFact> _lastFacts;
        std::atomic<int> _renameNoticeFailures{ 0 };
        /// <summary>
        /// §21.22: Telegram refused a topic ICON in this run (TopicIconRefused, read by _createTopic and _renameTopic), so the
        /// topics show their states as name glyphs again (_stateIconsWanted is false) until the bot starts again — _start clears
        /// it, and the next run tries the icons once more (one refused call per run when Telegram keeps refusing). Any thread.
        /// </summary>
        std::atomic<bool> _stateIconRefused{ false };
        /// <summary>
        /// §21.13, the tab colors the topic names follow. Tick thread: `_colorSince` is each live session's color as the last
        /// sync resolved it and since when it holds (0 = since its first sight in this run, which reads as settled) — the
        /// TabFact::colorSinceMs the name renames wait on; `_colorModeSeen` is the tab-color mode of the last sync (-1 = no sync
        /// yet) and `_colorModeChangedMs` when a sync saw it change (0 = not in this run), which keeps the re-colors of a mode
        /// switch quiet (NoticeOldSquare, kColorModeSettleMs). `_colorMode` is the same mode for the poll thread's replies
        /// (_titleSquare; -1 = no sync yet: they read the settings).
        /// </summary>
        std::unordered_map<std::wstring, std::pair<std::wstring, int64_t>> _colorSince;
        int _colorModeSeen{ -1 };
        int64_t _colorModeChangedMs{ 0 };
        std::atomic<int> _colorMode{ -1 };
        /// <summary>
        /// The single-topic recreations the user confirmed (§21.11; the poll thread queues, the tick runs them): session id
        /// and mode (0 the conversation only, 1 verbose). Under `_mtx`.
        /// </summary>
        std::deque<std::pair<std::wstring, int>> _recreateOne;
        std::atomic<bool> _topicsEnabled{ false };
        int64_t _lastGetMeMs{ 0 };
        /// <summary>
        /// The bot's own Telegram user id, from getMe; 0 until the first getMe of this run has answered. It is the
        /// poll loop's IDENTITY GATE (no getUpdates before the bot is known, so a state file written for ANOTHER
        /// bot can be reset first — update ids are per bot) and the sender test that keeps the bot's own service
        /// messages (the topics it creates, the cards it pins) out of the "not the paired owner" log.
        /// </summary>
        std::atomic<int64_t> _botId{ 0 };
        std::wstring _botUsername;
        /// <summary>
        /// §21.17: `_botUsername` again, for the title links (_linkBot), behind `_linkBotMtx` — a LEAF lock: nothing else is taken
        /// while it is held, so a send path can read it with `_mtx` held by its caller. Written where `_botUsername` is.
        /// </summary>
        mutable std::mutex _linkBotMtx;
        std::wstring _linkBotName;
        /// <summary>
        /// §21.54: what a TITLE ROW names — one session topic's session, the title its record holds (TopicRecord::title) and the
        /// square its name shows (TopicRecord::nameColor). A value in `_titleRows`.
        /// </summary>
        struct TitleRowFacts
        {
            std::wstring sessionId;
            std::wstring title;
            std::wstring square;
        };
        /// <summary>
        /// §21.54: the THREAD -&gt; TITLE ROW snapshot (_refreshTitleRows writes it, _titleRowToken / _titleRowClassic read it), behind
        /// `_titleRowsMtx` — a LEAF lock like `_linkBotMtx`: nothing else is taken while it is held, so a send path reads it with
        /// `_mtx` held by its caller (some callers of _sendText hold it). ⚠ A data member of MessagingService: a build that brings it
        /// must purge (CLAUDE.md, Building FAST #5).
        /// </summary>
        mutable std::mutex _titleRowsMtx;
        std::unordered_map<int64_t, TitleRowFacts> _titleRows;
        std::wstring _status;
        std::wstring _stateFile;
        MessagingState _state;
        /// <summary>
        /// A STRUCTURAL change of `_state` is not saved yet (saved within kStateSaveGapMs): anything the next start cannot
        /// learn again (a topic made, rekeyed or deleted, a card's message id, an offset, a bind). Guarded by `_mtx`.
        /// </summary>
        bool _stateDirty{ false };
        /// <summary>
        /// Only PROGRESS changed since the last save: the live mirror's cursors, recap facts and prompt lines
        /// (CopyBackTopicProgress), a work log's new id, a topic's posted clock (_noteTopicPosted) and its card's stored hash —
        /// what costs at most a repeated post or edit when lost at an unexpected end. Saved within kStateProgressSaveGapMs, or
        /// with the next structural change. ⚠ Mark a change here only when losing its last kStateProgressSaveGapMs is harmless;
        /// anything that would orphan a message or a topic is structural. Guarded by `_mtx`.
        /// </summary>
        bool _stateProgressDirty{ false };
        int64_t _lastStateSaveMs{ 0 };
        /// <summary>
        /// One state-file writer at a time (_saveStateIfDirty): the tick, Stop, the recreation and the app-close flush. Taken
        /// before `_mtx`, never after it. Guards `_lastSavedStateBytes`, `_lastPrevCopyMs` and `_stateFileReadable`.
        /// </summary>
        std::mutex _stateSaveMtx;
        /// <summary>
        /// The bytes state.json holds as far as this run knows (the last write, or what _loadState read): a save that would write
        /// the same bytes writes nothing. ~0.5 MB with 441 topics. Guarded by `_stateSaveMtx`.
        /// </summary>
        std::string _lastSavedStateBytes;
        /// <summary>When a save last refreshed state.json.prev (0 = not yet in this bot start). Guarded by `_stateSaveMtx`.</summary>
        int64_t _lastPrevCopyMs{ 0 };
        /// <summary>
        /// state.json is a file this run could READ (_loadState parsed it) or wrote itself: only then may a save copy it over the
        /// backup. After a start that found it torn (and took the backup) or unknown, the backup is kept until a good write.
        /// Guarded by `_stateSaveMtx`.
        /// </summary>
        bool _stateFileReadable{ false };
        /// <summary>
        /// §21.64: the bot's state store (state.db: the head row and one row per topic, a save writing only the changed rows);
        /// null in JSON mode (this start could not use or make it: state.json is saved as before). Opened by _loadState, closed by
        /// Stop. Guarded by `_stateSaveMtx`.
        /// </summary>
        std::unique_ptr<StateDb> _stateDb;
        /// <summary>
        /// §21.64: what the stored document holds that this build does not understand (PERSISTENCE.md §17), put back into every
        /// write; after a write, what that write carried. Null = nothing. Guarded by `_stateSaveMtx`.
        /// </summary>
        std::shared_ptr<const StateCompat::ResidueNode> _stateDbResidue;
        /// <summary>§21.64: this start saves nothing at all (the store is read-only: another process's, or a newer build's). Guarded by `_stateSaveMtx`.</summary>
        bool _stateSaveDisabled{ false };
        /// <summary>§21.64: the store changed since state.json was last exported (the export is skipped otherwise). Guarded by `_stateSaveMtx`.</summary>
        bool _stateExportDirty{ false };
        /// <summary>§21.64: when state.json was last exported from the store (0 = not yet in this start: the first change exports). Guarded by `_stateSaveMtx`.</summary>
        int64_t _lastStateExportMs{ 0 };
        uint64_t _registryObserver{ 0 };
        bool _tickRequested{ false };
        int64_t _lastMarkerMs{ 0 };
        bool _startNotePosted{ false };
        /// <summary>
        /// §21.18, the START NOTE. `_botStarts` counts the starts of the bot in this process (_start; only the first, at the
        /// app's launch, rings — ClassifyStartNote). `_versionWord` is the app's version word, read once per start
        /// (ServiceHooks::versionWord); the run marker and the note carry it — written by _start before the threads run, so
        /// the threads read it without a lock. `_startNote` holds the facts _ensureSearchTopic gathered (tick thread only).
        /// `_startNoteState` is where the note stands (kStartNote… in Messaging.cpp), `_startNoteRetryAtMs` when a note whose
        /// send failed goes again and `_startNoteAttempts` how many sends it took: atomics, since the send thread's answer
        /// (_onStartNoteSent) moves them while the tick thread reads them.
        /// </summary>
        size_t _botStarts{ 0 };
        std::wstring _versionWord;
        StartNoteFacts _startNote;
        std::atomic<int> _startNoteState{ 0 };
        std::atomic<int64_t> _startNoteRetryAtMs{ 0 };
        std::atomic<int> _startNoteAttempts{ 0 };
        /// <summary>
        /// §21.18: when the app's last window closed (NoteAppClosing, any thread; 0 = not closing). While it is younger than
        /// kAppClosingMarkerHoldMs the tick writes no run marker, so the close stamp stays the run's newest sign of life.
        /// </summary>
        std::atomic<int64_t> _appClosingAtMs{ 0 };
        /// <summary>
        /// §21.18, tick thread only: a refused creation of the Search topic is asked for again only from this time on
        /// (kSearchCreateRetryMs) — the start note re-creates a Search topic the user deleted, and a refusal that lasts must
        /// not become a createForumTopic call on every tick.
        /// </summary>
        int64_t _searchCreateRetryAtMs{ 0 };
        /// <summary>
        /// §21.46, tick thread only: a Search topic icon edit that failed for a passing reason (a 429, no answer, another refusal)
        /// is tried again only from this time on (kSearchCreateRetryMs later), never on every 1.5 s tick. Reset at every start.
        /// </summary>
        int64_t _searchIconRetryAtMs{ 0 };
        /// <summary>
        /// §21.46, tick thread only: Telegram refused the Search topic's 🔎 icon in this run (TopicIconRefused), so the Search topic
        /// is made — and kept — as "🔎 Search" without an icon until the next start, which tries once more. Separate from
        /// _stateIconRefused: one refused id must not send every session topic back to the glyph form.
        /// </summary>
        bool _searchIconRefused{ false };
        /// <summary>
        /// How many mirrored sessions have a turn open (counted by the tick loop each pass). The work log's edit
        /// gap grows with it (`kWorkLogEditGapMs` × 1 at one turn, ~2 s × N at N turns), so N busy sessions never
        /// ask for more than ~0.5 edit/s between them: the chat's whole budget is ~1 call/s (kSendGapMs).
        /// </summary>
        std::atomic<size_t> _openTurns{ 0 };
        /// <summary>
        /// Outbound API calls since the last traffic line, by method (plus "429" for pacing refusals), under `_mtx`;
        /// the tick loop logs and clears them every `kTrafficLogMs` (`[msg] traffic (10 min): …`), the one place the
        /// chat's real call rate can be read — Telegram's flood limit is per chat and its penalty was 21 minutes.
        /// </summary>
        std::map<std::wstring, uint32_t> _trafficByMethod;
        /// <summary>
        /// The editMessageText calls of the same census by WHAT they edit — "card", "prompt" (a §21.12 status), "worklog", or
        /// "other" (from the outbox item's key) — under `_mtx`, logged and cleared with the census as `edits(card=N …)`. Edits
        /// draw on the chat's flood budget like messages, and one earned a 6542 s retry_after (2026-10-17) with no way to tell
        /// from the log which kind had piled up; not counted in the line's call total (the census counts each call once).
        /// </summary>
        std::map<std::wstring, uint32_t> _editsByKind;
        /// <summary>
        /// §21.67: the edits that did NOT go since the last traffic line, by why, under `_mtx`; logged and cleared with the census as
        /// `spared(…)`: "same" the last gate's (an edit that would have changed nothing), "withdrawn" a card's queued edit taken
        /// back because the card was again what the topic shows, or because a re-post replaced it. A growing "same" says that some
        /// caller asks for the same thing twice.
        /// </summary>
        std::map<std::wstring, uint32_t> _editsSpared;
        /// <summary>§21.67: what every message this run edited shows (the last gate), under `_mtx`. Cleared at every start of the bot and
        /// when the token names another bot (another chat, other message ids).</summary>
        ShownEdits _shownEdits;
        /// <summary>§21.67: numbers the card edits (CardState::queuedSerial), under `_mtx`. Never reset: an answer still on its way when
        /// the bot restarts must not match an edit of the new run.</summary>
        uint64_t _cardEditSerial{ 0 };
        int64_t _lastTrafficLogMs{ 0 };
        /// <summary>
        /// The topic list's ORDER keys (§21.8), refreshed by every sync from the live sessions: session id ->
        /// (MostRecentSortKeyMs, title). The tick works through the topics in the REVERSE of the list's order (the
        /// lowest-ranked first), so posts queued in one pass — replies, card re-posts — leave the highest-ranked topic
        /// on top. Tick thread only.
        /// </summary>
        std::unordered_map<std::wstring, std::pair<int64_t, std::wstring>> _orderKeys;
        /// <summary>
        /// A RECREATION is under way (tick thread only): set by _recreateTopics, cleared — with one summary line — when
        /// the orphans are gone and the sync has no topic left to make. `_recreatedCount` counts the topics it made.
        /// </summary>
        bool _recreating{ false };
        size_t _recreatedCount{ 0 };
        /// <summary>
        /// The user confirmed `/recreate` in the 🔎 Search topic (the poll thread sets it); the tick's next sync runs the
        /// RECREATION — after the start-up hold, never while one is under way.
        /// </summary>
        std::atomic<bool> _recreateRequested{ false };
        /// <summary>
        /// The history replay's batch in flight (§21.9), under `_mtx` (the send thread's answers count it down): the topic,
        /// where its window ended (`consumedTo`, committed to the topic only when `inFlight` reached 0), the day of its last
        /// turn, and a sequence number so an answer of a dropped batch never counts down the next one.
        /// </summary>
        struct BackfillBatch
        {
            bool active{ false };
            uint64_t seq{ 0 };
            std::wstring sessionId;
            int64_t threadId{ 0 };
            int64_t consumedTo{ 0 };
            int64_t dayKey{ 0 };
            size_t inFlight{ 0 };
            size_t posts{ 0 };
            int64_t startedMs{ 0 };
            size_t failed{ 0 }; // answers that were refusals (logged once per batch, with the first one's reason)
            std::wstring firstFailure;
            int64_t lastAnswerMs{ 0 }; // the batch's newest answer (WallMs): the stall guard counts from it, not from the start
        };
        BackfillBatch _backfill;
        uint64_t _backfillSeq{ 0 };
        /// <summary>
        /// Tick thread: the history messages queued per topic (the "history in" line names the count; erased then), and for
        /// the whole replay of this run (`_replayPosts` messages into `_replayTopics` topics — the summary after a
        /// recreation).
        /// </summary>
        std::unordered_map<std::wstring, size_t> _backfillPostsBy;
        size_t _replayPosts{ 0 };
        size_t _replayTopics{ 0 };
        /// <summary>
        /// Tick thread: when the running RECREATION started (or resumed at a start). The replay waits for the recreation's
        /// new list, but not past kRecreateListWaitMs — a topic Telegram keeps refusing to make must not hold every history.
        /// </summary>
        int64_t _recreateStartedMs{ 0 };
        /// <summary>
        /// Tick thread: a recreation's history replay is under way — when the last topic's history is in, the whole list is
        /// re-sorted (`_resortFull`). §21.52: set at a start only when the state says a recreation still owes that re-sort
        /// (MessagingState::resortWholeList) — no longer whenever some topic's replay is pending, which re-sorted the whole list
        /// after a restart whose replay posted nothing (2026-11-04: 501 cards).
        /// </summary>
        bool _backfillAfterRecreation{ false };
        bool _resortFull{ false };
        int64_t _lastResortMs{ 0 };
        /// <summary>
        /// §21.52, guarded by `_mtx` (a re-post can run in a tap's card refresh on the poll thread): the old cards this re-sort
        /// replaced, deleted together by _flushResortDeletes (one deleteMessages per up to 100) instead of one deleteMessage each;
        /// `_resortReplacedSinceMs` is when the first one was added (0 = none waits). Cleared at a start and a recreation; lost
        /// with a quit (those cards stay, their buttons working, like a card too old to delete).
        /// </summary>
        std::vector<ReplacedCard> _resortReplaced;
        int64_t _resortReplacedSinceMs{ 0 };
        /// <summary>
        /// §21.51, tick thread only: one session's DELAY after refused creates of its topic (not a chat-wide refusal): how many in
        /// a row, and when the sync may ask again (TopicCreateRetryDelayMs). In memory only: a restart asks once more at once.
        /// </summary>
        struct TopicCreateDelay
        {
            /// <summary>Refused creates in a row.</summary>
            int failures{ 0 };
            /// <summary>The wall clock (ms) before which the sync does not ask for this session's topic.</summary>
            int64_t nextAtMs{ 0 };
        };
        std::unordered_map<std::wstring, TopicCreateDelay> _createDelays;
        /// <summary>
        /// Tick thread: the re-sort's re-posts still to make, lowest-ranked first. `_resortTick` releases ONE per tick, and
        /// only while the call window has room for its two calls (the old card's delete and the new card's send): a full
        /// re-sort is ~2 calls per topic, and all at once — ~60 calls a minute for 48 topics — is over the chat's flood
        /// budget. A re-post queued later can never overtake one queued before it (one priority, the outbox's order).
        /// </summary>
        std::deque<std::wstring> _resortQueue;
        std::unordered_set<std::wstring> _runningIds; // tick thread: the sessions the last sync saw Running (no re-sort while any runs)
        /// <summary>
        /// §21.16.7, tick thread only: the topics the user put FIRST with a directory dot — session id -> the session's order key
        /// (`_orderKeys`' MostRecentSortKeyMs) at the tap. The quiet re-sort leaves such a topic out of the list it puts in MOST
        /// RECENT order while that key is unchanged, so it does not re-post up to kResortTopTopics other cards a minute later to
        /// push the topic back to its rank — which would undo the user's move. The session's next turn changes the key (a turn
        /// boundary), and from then on the topic is ordered like any other. Cleared with the re-sort's state (a start, a bot
        /// change, a recreation); a session whose topic is gone drops out at the next re-sort pass.
        /// </summary>
        std::unordered_map<std::wstring, int64_t> _frontHeld;
        /// <summary>
        /// The START-UP HOLD on "closed" topic deletes (MESSAGING.md §21.4). `_startedMs` is when this run's
        /// service started; while the start is younger than `kStartupCloseHoldMinMs`, and while any registered
        /// window is still restoring (`ServiceHooks::windowsRestoring`, capped at `kStartupCloseHoldCapMs`), a topic
        /// whose session has not yet been seen live in this run is kept, because at an app start every session
        /// reads live=false until its window re-homes its tabs — without the hold the first tick after a swap
        /// deleted all 47 topics and the next minute re-created 38; a fixed 120 s hold still churned the 16 tabs
        /// re-homed after it (2026-10-16). `_seenLive` holds the ids seen live inside the hold (tick thread only,
        /// cleared under `_mtx` at _start and dropped when the hold ends); `_startupHoldLogged` makes the "N
        /// topic(s) kept" line one per start, `_startupHoldOpen` the "hold ended" line.
        /// </summary>
        int64_t _startedMs{ 0 };
        std::unordered_set<std::wstring> _seenLive;
        bool _startupHoldLogged{ false };
        bool _startupHoldOpen{ false };
        /// <summary>
        /// PERSISTENCE.md §16 — the WINDOW HOLD on "closed" topic deletes: how many topics the last tick kept because a window
        /// holds a saved tab of their session (`ServiceHooks::sessionHeld`). Unlike the start-up hold it has no time limit —
        /// a held session stays held until its tab exists again or its window closes — so its log line is written when this
        /// count CHANGES, not once per start (the plan re-asks every tick). Tick thread only.
        /// </summary>
        size_t _windowHeldClosesLogged{ 0 };
        /// <summary>
        /// The SECRETARY PROBE is due (a business connection arrived, or one was stored with no verdict yet) and
        /// waits for the Search topic to exist; the tick loop runs it. `_secretaryFailures` counts consecutive
        /// refused sends as the user once the probe said yes — three in a row turn the mode off again (-1), so a
        /// permission the user revoked does not cost a refused call per prompt.
        /// </summary>
        std::atomic<bool> _probeWanted{ false };
        std::atomic<int> _secretaryFailures{ 0 };
        /// <summary>
        /// The texts sent AS THE USER (secretary mode) in the last two minutes, per topic: the echo guard's memory
        /// (_takeSecretaryEcho). FNV-1a 32 of the trimmed text. Under `_mtx`.
        /// </summary>
        struct SecretaryEcho
        {
            int64_t threadId{ 0 };
            uint32_t hash{ 0 };
            int64_t expiresMs{ 0 };
        };
        std::vector<SecretaryEcho> _secretaryEchoes;

        std::deque<OutItem> _outbox;
        uint64_t _outSeq{ 0 };
        int64_t _lastSendMs{ 0 };
        /// <summary>
        /// §21.50, the DURABLE OUTBOX's journal: open from _start's recovery (_outboxRecover) until Stop closes it; null while the
        /// bot is stopped, and for a run whose journal could not be opened (the queue is then in memory only, as before §21.50).
        /// The POINTER is read and written under `_mtx` only (a window's reply may queue an item on a UI thread while Stop closes
        /// it); a copy taken under the lock is used outside it. Every APPEND happens under `_mtx` or on the send thread for the
        /// item it holds — the in-run compaction (_outboxCheckpointIfDue, send thread, under `_mtx`) relies on that.
        /// </summary>
        std::shared_ptr<OutboxJournal> _journal;
        /// <summary>§21.50: the last journal id given (under `_mtx`); a recovery starts it above the journal's highest id.</summary>
        uint64_t _outboxNextId{ 0 };
        /// <summary>§21.50: the journal's owner — the token's hash — for the header a compaction writes (set at the recovery).</summary>
        std::wstring _outboxBot;
        /// <summary>
        /// §21.50: the threads whose posts are HELD because Telegram said "message thread not found" (MESSAGING_OUTBOX.md §8), by
        /// thread id, under `_mtx`: Probing (the tick probes them), Gone (they wait for the topic made again) and Released
        /// (remembered for kTopicReleaseMemoryMs to count releases). Run memory: a restart's first refusal holds a thread again.
        /// </summary>
        std::map<int64_t, HeldThread> _heldThreads;
        /// <summary>§21.50: gone thread → the thread of its topic made again (under `_mtx`; also restored from the journal's `lane`
        /// lines): every item queued later for a gone thread — a callback's capture, a stale record copy — goes to the new one.</summary>
        std::map<int64_t, int64_t> _threadRedirects;
        /// <summary>§21.50: the circuit breaker over the send loop's transient failures (under `_mtx`; GetTickCount64 ms).</summary>
        OutboxBreaker _outboxBreaker;
        // §21.50: the census's outbox counters since the bot's start, all under `_mtx` (the 10-minute traffic line shows them).
        /// <summary>Items the start recovered from the journal.</summary>
        uint64_t _outboxRecovered{ 0 };
        /// <summary>Of the recovered items, those cut off mid-call (a `try` with no outcome): sent again — Telegram may show them twice.</summary>
        uint64_t _outboxResent{ 0 };
        /// <summary>Transient failures (5xx, no answer) that were backed off instead of lost.</summary>
        uint64_t _outboxRetries{ 0 };
        /// <summary>Journaled items Telegram refused in every form: written to dead.jsonl.</summary>
        uint64_t _outboxDead{ 0 };
        /// <summary>Threads held after a "message thread not found".</summary>
        uint64_t _outboxHolds{ 0 };
        /// <summary>Gone threads whose items moved to their topic made again.</summary>
        uint64_t _outboxRemade{ 0 };
        /// <summary>When a back-off was last logged (GetTickCount64 ms): one line per kOutboxRetryLogGapMs, the census counts the rest.</summary>
        int64_t _outboxRetryLoggedMs{ 0 };
        /// <summary>§21.50: a failed journal write was logged this run (one line; the census counts every failure). Reset at _start.</summary>
        std::atomic<bool> _journalFailureLogged{ false };
        /// <summary>§21.50, send thread only: no compaction is tried before this GetTickCount64 ms (10 minutes after a failed one, so a
        /// rename a reader keeps refusing is not retried on every pass of the send loop).</summary>
        int64_t _outboxCheckpointRetryMs{ 0 };
        /// <summary>§21.50, tick thread only: when an IDLE topic's delete last said it waits for its queued messages (one line per
        /// session per kIdleDeleteWaitLogMs).</summary>
        std::unordered_map<std::wstring, int64_t> _idleDeleteWaitLoggedMs;
        /// <summary>
        /// §21.28, the tapped buttons whose answer is not sent yet, behind their OWN leaf lock `_tapMtx` — a hold can go on any
        /// thread, also one that holds `_mtx` (OnTapHoldsGone), so nothing is ever taken while `_tapMtx` is held: `_mtx` before
        /// `_tapMtx`, never the other way round. ⚠ These lists keep TAPS, never a TapHold: a hold that went while `_tapMtx` is
        /// held would call OnTapHoldsGone, which takes `_tapMtx` again (a std::mutex: a self-deadlock). `_openTaps`: every tap from its arrival until it is answered (the hold's limit
        /// reads it). `_tapsDue`: the taps whose last hold went, for the send loop to answer. `_tapAnswersDue` wakes the send loop
        /// (its wait reads it; a wake-up lost to the race between its check and the store costs one wait, at most 0.5 s).
        /// </summary>
        std::mutex _tapMtx;
        std::vector<std::shared_ptr<TapAnswer>> _openTaps;
        std::vector<std::shared_ptr<TapAnswer>> _tapsDue;
        std::atomic<bool> _tapAnswersDue{ false };
        /// <summary>
        /// The CALL WINDOW (§21.9), under `_mtx`, GetTickCount64 ms: when each call into the chat of the last 60 s was made
        /// (the send loop's items and the tick's direct calls alike). A HISTORY message goes only while it holds fewer than
        /// kHistoryCallsPerMinute: Telegram's flood budget for this chat drains near the documented group limit of 20
        /// messages a minute — the first replay, ~27 a minute for 11 minutes, earned a 429 (live, 2026-10-16 23:59:54).
        /// </summary>
        std::deque<int64_t> _recentCallsMs;
        /// <summary>When the last 429 came (GetTickCount64 ms; 0 = none this run): history waits kHistoryFloodPauseMs after it, live traffic does not.</summary>
        int64_t _floodAtMs{ 0 };
        /// <summary>
        /// The LONG-FLOOD PARKING (MessagingModels.h FloodParking), under `_mtx`: a 429 whose retry_after is above
        /// kFloodParkAfterSec parks only the refused method (the send loop serves the other methods' items, and the tick's
        /// direct topic calls skip a parked method until a later tick); a second method refused meanwhile parks every method.
        /// Before 2026-10-17 the thread that met the 429 slept the whole retry_after — 6542 s once, with nothing sent.
        /// </summary>
        FloodParking _floodParking;
        /// <summary>
        /// The same parking for the SECRETARY bot's sends (§21.11: items with OutItem::asSecretary go out with its client), under
        /// `_mtx`: its flood control is that bot's own, so its 429s never park — nor escalate to — this bot's methods.
        /// </summary>
        FloodParking _secretaryFloodParking;
        /// <summary>
        /// When a due topic rename first found the call window full (GetTickCount64 ms; 0 = no rename waits), under `_mtx`. Set
        /// and cleared by _stateNameTick; while set (at most kNameRenameHoldMaxMs) the send loop holds HISTORY items, so the
        /// window drains and the rename goes before the replay (HistoryYieldsToRename) — without it the replay kept the window
        /// full for hours and no topic name followed its session's state.
        /// </summary>
        int64_t _renameWaitingSinceMs{ 0 };
        /// <summary>
        /// When the SLOW FORM UPGRADE (§21.15, _takeCardFormatSlot) last re-edited a card whose text was unchanged (GetTickCount64
        /// ms; 0 = none this run), under `_mtx`: the next such edit waits kCardFormatGapMs, so turning title chips on (the first
        /// start of this build, or the rich switch) converts the cards one at a time instead of editing every card at once —
        /// 47 cards edited together earned a 429 with a 21-minute retry_after (2026-10-16).
        /// </summary>
        int64_t _lastCardFormatEditMs{ 0 };
        /// <summary>
        /// A title token reached the outbox unrendered (§21.15 belt in _enqueue: rendered classic there) — logged once per run,
        /// since it means a send path that bypasses _sendText / _editText.
        /// </summary>
        std::atomic<bool> _titleTokenLeakLogged{ false };
        /// <summary>
        /// The DIRECTORY's run-time state (§21.16; what the message shows is persisted in MessagingState). Tick thread:
        /// `_directoryCheckedMs`, when the last check ran (WallMs; 0 = none this run). Under `_mtx`: `_directoryInFlight` — a post
        /// or an edit waits for its answer (since `_directoryInFlightSinceMs`, the stall clock), so no second one is queued;
        /// `_directorySerial` numbers the sends, so an answer of a send that a stall made the service forget is recognized;
        /// `_directoryLastSendMs` — when the last send was queued (the edit gap); `_directoryNotBeforeMs` — a refusal's back-off
        /// (0 = none); `_directoryRichRefusedHash` — the content whose rich form Telegram refused (DirectoryShown); and
        /// `_directoryPinTried` — this run asked to pin the current message already. All reset at each start (_start).
        /// </summary>
        int64_t _directoryCheckedMs{ 0 };
        bool _directoryInFlight{ false };
        int64_t _directoryInFlightSinceMs{ 0 };
        uint64_t _directorySerial{ 0 };
        int64_t _directoryLastSendMs{ 0 };
        int64_t _directoryNotBeforeMs{ 0 };
        uint32_t _directoryRichRefusedHash{ 0 };
        bool _directoryPinTried{ false };
        // The first edit of a run is logged (the later ones only when they fail): the directory may be edited every two minutes.
        bool _directoryEditLogged{ false };
        /// <summary>
        /// Parks `method` for a long 429 (ParkForFlood under `_mtx`) and logs what is held until when (a local clock time). Takes
        /// `_mtx`.
        /// </summary>
        /// <param name="method">The refused method.</param>
        /// <param name="retryAfterSec">Telegram's retry_after (above kFloodParkAfterSec).</param>
        /// <param name="secretary">True for a send of the SECRETARY bot (parks in _secretaryFloodParking, never this bot's methods).</param>
        /// <exception cref="std::bad_alloc">If the parking or the log line cannot grow.</exception>
        void _parkForFlood(const std::wstring& method, int retryAfterSec, bool secretary = false);
        /// <summary>
        /// Telegram's verdict on one call made on the TICK thread (a topic create / delete / rename): a long 429 parks the
        /// method (_parkForFlood) and returns at once; a short one waits it out here, stop-aware. Either way the history replay
        /// pauses (_noteFlood). Anything but a 429 returns at once. A topic call that met a 429 is NOT retried here: its
        /// caller leaves it for a later tick.
        /// </summary>
        /// <param name="method">The method that was called.</param>
        /// <param name="r">Its answer.</param>
        /// <returns>True when the answer was a 429 (the call did not happen).</returns>
        bool _handleTickFlood(const std::wstring& method, const TgResult& r);
        /// <summary>Records one call in the call window and drops what is older than a minute. Caller holds `_mtx`.</summary>
        /// <param name="tickMs">GetTickCount64 at the call.</param>
        void _noteCallLocked(int64_t tickMs);
        /// <summary>A 429: the history replay pauses (logged once per 429). Takes `_mtx`.</summary>
        /// <param name="method">The refused method (for the log line).</param>
        /// <param name="retryAfterSec">Telegram's retry_after.</param>
        void _noteFlood(const std::wstring& method, int retryAfterSec);

        std::unordered_map<std::wstring, Mirror> _mirrors;
        std::unordered_map<std::wstring, CardState> _cards; // session id -> its card's transient state (CardState)
        std::unordered_map<std::wstring, PromptStatus> _reacted; // prompt id -> the status its Telegram message shows
        /// <summary>
        /// §21.33: the steers this service SENT and still watches (prompt id -> SteerWatch), until _sweepSteers learns their
        /// outcome. Written by the poll thread (_steerRemotePrompt), read and pruned by the tick (_sweepSteers); guarded by `_mtx`.
        /// Cleared with _reacted at a start and at a change of bot (a watch names a message of the old chat).
        /// </summary>
        std::unordered_map<std::wstring, SteerWatch> _steers;

        // ----- §21.57: queue management from a topic (Messaging.Queue.cpp; all guarded by `_mtx` unless noted) -----

        /// <summary>
        /// §21.57.4: the QUEUE TICKETS by prompt id — the bot's line under each waiting phone message and what it shows now
        /// (QueueTicket: its message, phase, hash). Loaded from state.json at a start (MessagingState::queueTickets) and written back
        /// at every save; created and rendered by _syncTickets (tick) and the queue's taps (poll thread). A ticket's record goes
        /// once its last render is in (a reply that ended is deleted; an ended own post keeps its words).
        /// </summary>
        std::map<std::wstring, QueueTicket> _tickets;
        /// <summary>
        /// §21.57.4: the change counter of each ticket's RECORD (prompt id -> generation; transient). Every change of a record (a
        /// phase, a merge, an edit stamp) bumps it; a render computed outside the lock is committed only when the generation it
        /// read is still current, so the tick and a tap never overwrite each other's newer render with an older one.
        /// </summary>
        std::unordered_map<std::wstring, uint64_t> _ticketGen;
        /// <summary>§21.57.4: a ticket whose post or edit failed waits until this wall-clock ms before it is tried again (prompt id -> ms; transient).</summary>
        std::unordered_map<std::wstring, int64_t> _ticketRetryAtMs;
        /// <summary>
        /// §21.57.4: prompts that get NO ticket for the rest of the run (transient): the user deleted the ticket's message in
        /// Telegram (its edit answered "message to edit not found") — posting it again would fight the user.
        /// </summary>
        std::unordered_set<std::wstring> _ticketSuppressed;
        /// <summary>One prompt as ↩ Undo puts it back (§21.57.5): the session, the prompt as it was, the prompt that followed it, and until when.</summary>
        struct QueueUndo
        {
            std::wstring sessionId; // the session whose queue it left
            QueuedPrompt prompt; // the prompt as it was (its id, words, parts, stamps)
            std::wstring beforeId; // the waiting prompt that followed it ("" = it was the last)
            int64_t untilMs{ 0 }; // the window's end (wall-clock ms)
        };
        /// <summary>§21.57.5: what ↩ Undo can put back, by prompt id (in memory only: a restart within the window loses Undo).</summary>
        std::unordered_map<std::wstring, QueueUndo> _queueUndo;
        /// <summary>The last copy _syncTickets saw of a waiting phone prompt (§21.57.5): its session, the prompt, the waiting prompt after it.</summary>
        struct TicketSeen
        {
            std::wstring sessionId; // the session whose queue held it
            QueuedPrompt prompt; // the prompt as it was
            std::wstring nextId; // the waiting prompt that followed it ("" = it was the last)
        };
        /// <summary>
        /// §21.57.5: the last copy _syncTickets SAW of each waiting phone prompt (prompt id -> TicketSeen), so a removal made
        /// anywhere — the PC's Delete, /unqueue, an older /queue list's ✖ — still offers ↩ Undo with the prompt as it was. Pruned once
        /// the prompt no longer waits and its ticket (if any) has left the live phases.
        /// </summary>
        std::unordered_map<std::wstring, TicketSeen> _ticketSeen;
        /// <summary>
        /// §21.57.6: the ⚡ the delete check put on a phone prompt's messages (prompt id -> wall-clock ms). The reaction sync puts the
        /// ✍ back when the prompt is still Pending kSendingMarkRevertMs later (its send was declined), and forgets it once the
        /// prompt is no longer Pending.
        /// </summary>
        std::unordered_map<std::wstring, int64_t> _sendingMarks;
        /// <summary>§21.57.6: the messages the delete check found ALIVE (message id -> wall-clock ms), reused for kPreSendCheckReuseMs.</summary>
        std::unordered_map<int64_t, int64_t> _aliveChecks;
        /// <summary>Where a phone prompt's ✍ went (§21.57.9 fix 1): the session, and every message of the prompt (all its parts').</summary>
        struct ReactedWhere
        {
            std::wstring sessionId; // the session whose queue holds the prompt
            std::vector<int64_t> messageIds; // the user's messages that show the prompt's status
        };
        /// <summary>
        /// §21.57.9 fix 1: the phone prompts that show ✍, by prompt id. The reaction sync walks the queue, so a prompt REMOVED from it
        /// (🗑, ❌, /unqueue, the PC's Delete) was never visited again and kept its ✍ for good; these entries name the messages a
        /// prompt that vanished must take the ✍ off. Erased once the prompt's status shows as sent or failed, or it vanished.
        /// </summary>
        std::unordered_map<std::wstring, ReactedWhere> _reactedWhere;
        /// <summary>
        /// §21.57.7: a voice note's 🎤 ECHO -> the note (echo message id -> note message id), so a ❌ or ➕ reply to the echo acts on
        /// the note's prompt. Recorded by the echo's send (_voiceDeliver); bounded (the oldest entries go past kVoiceEchoNotesMax).
        /// </summary>
        std::map<int64_t, int64_t> _voiceEchoNotes;
        /// <summary>The most echo -> note pairs _voiceEchoNotes keeps (a ❌ or ➕ reply to an older echo finds no note and is answered so).</summary>
        static constexpr size_t kVoiceEchoNotesMax = 400;
        /// <summary>§21.65: a ⚡ Steer tapped on a voice note while its words were still being transcribed (its slot).</summary>
        struct VoiceSteer
        {
            std::wstring sessionId; // the session whose queue holds the slot
            int64_t threadId{ 0 }; // the topic the tap came from (the steer's watch and a deferred notice go there)
            int64_t armedMs{ 0 }; // when it was tapped (wall-clock ms; the log says how long the words took after it)
        };
        /// <summary>
        /// §21.65: the steers waiting for their note's words, by the slot's prompt id. Set by ⚡ Steer (and /sendnow, ▶ Send next now)
        /// on a slot; taken by the fill, which runs the steer at that moment (the user's "as if I pressed steer right after the
        /// transcription"); erased when the slot is given up or removed. In memory only, like the slot itself.
        /// </summary>
        std::unordered_map<std::wstring, VoiceSteer> _voiceSteers;
        /// <summary>§21.65: a note's outcome that came while its slot was OUT of the queue (removed with ↩ Undo still possible).</summary>
        struct VoiceLate
        {
            std::wstring sessionId; // the session whose queue held the slot
            bool ok{ false }; // the transcription succeeded (`text` = the words) or failed (`text` = the reason)
            std::wstring text; // the words, or the failure's reason
            int64_t untilMs{ 0 }; // dropped after this (the Undo window it could serve is over)
        };
        /// <summary>
        /// §21.65: the outcomes kept for ↩ Undo, by the slot's prompt id (_noteVoiceLate, _resolveVoiceSlotLate). Without them an
        /// Undo after the words came in would put back a slot no transcript will ever fill — a prompt the scheduler holds the queue
        /// on for good. Pruned by the voice tick past `untilMs`. In memory only.
        /// </summary>
        std::unordered_map<std::wstring, VoiceLate> _voiceLate;
        /// <summary>
        /// §21.65: the first voice tick of this bot run has swept the tickets a run before left transcribing (_sweepLostVoiceTickets).
        /// Reset by _voiceStart (a stop and a start in one process sweep again); atomic because _voiceStart and the tick may run on
        /// different threads.
        /// </summary>
        std::atomic<bool> _voiceLostTicketsSwept{ false };
        /// <summary>A ➕ re-queue whose post is in (§21.57.7): the tick queues it as the session's prompt (never the send thread).</summary>
        struct AgainPost
        {
            std::wstring sessionId; // the session it is queued for
            int64_t threadId{ 0 }; // the topic
            int64_t messageId{ 0 }; // the bot's post that stands for the user's message
            std::wstring words; // the prompt's words
            std::wstring baseHtml; // the post's own text (its ticket's base)
        };
        /// <summary>§21.57.7: the ➕ posts the send thread has answered and the tick has not queued yet.</summary>
        std::vector<AgainPost> _againPending;
        /// <summary>
        /// §21.57.6: the delete checks running on the scheduler's thread (atomic; no lock). Stop clears the scheduler's hook, ends
        /// every Telegram call in flight (TelegramApi::Shutdown), then waits for this to reach 0 before it frees `_api`: a check runs
        /// on a thread Stop does not join.
        /// </summary>
        std::atomic<int> _preSendChecksInFlight{ 0 };

        std::unordered_map<std::wstring, int64_t> _dirty; // session ids the registry notified since the last tick (-> ms)
        /// <summary>
        /// §21.16.7, under `_mtx`: the topics a directory DOT put first, not yet seen by the tick — session id -> when the tap
        /// came (WallMs). The poll thread writes it (_bringTopicToFront); the tick folds it into `_frontHeld` at its next
        /// re-sort pass, because the order key it records there (`_orderKeys`) is the tick thread's alone.
        /// </summary>
        std::unordered_map<std::wstring, int64_t> _frontRequests;
        /// <summary>
        /// §21.16.7, under `_mtx`: the last dot tap per THREAD (WallMs). A second tap on the same dot within kFrontTapGapMs is
        /// answered without a second re-post: one double tap must not cost four calls of the chat's flood budget.
        /// </summary>
        std::unordered_map<int64_t, int64_t> _frontTapMs;

        struct Token
        {
            std::wstring kind;
            std::wstring sessionId;
            std::wstring payload;
            int64_t expiresMs{ 0 };
        };
        std::unordered_map<std::wstring, Token> _tokens;
        uint64_t _tokenSeq{ 0 };

        /// <summary>
        /// Under `_mtx`: a launch _requestLaunch asked for, until the session it opened is live (_sweepRevives), the window refused
        /// it (_settleLaunchAnswers) or kRemoteLaunchTimeoutMs ran out (_expireRevives). §21.23: recorded BEFORE the request goes
        /// out, under the launch's token; the window's answer fills in what it opened.
        /// </summary>
        struct Revive
        {
            uint64_t launchToken{ 0 }; // §21.23: the key the launch's answer comes back with (_askLaunch)
            bool announced{ false }; // §21.23: _requestLaunch posted its "… into a tab…" line — a refusal may now be posted after it
            bool answered{ false }; // §21.23: the window answered that a tab hosts the session (openedId)
            std::wstring openedId; // §21.23: the session the window opened: the one the revive settles on, and no other
            bool alreadyOpen{ false }; // §21.23: a resume of a session that was open already (nothing new opened)
            bool fresh{ false }; // §21.23: a NEW conversation opened in place of the asked one (no transcript to continue)
            RemoteLaunchRequest req;
            int64_t requestedMs{ 0 };
            int64_t threadId{ 0 }; // where to report
            // §21.28: a tapped ⑂ Fork / 🆕 New Session / ▶ Resume whose answer waits for this launch's outcome in the thread — the
            // "Opened …" line (_sweepRevives) or the window's refusal (_settleLaunchAnswers posts it inside a scope of these
            // holds). The revive's end lets them go; the hold's limit answers a slower launch.
            std::vector<TapHoldRef> tapHolds;
        };
        std::vector<Revive> _revives;
        // §21.24: the pictures of screens being drawn right now (_startScreenImage's worker threads) - at most
        // kScreenImageMaxRenders at once, each one ~90 to ~185 ms of drawing (measured for a 200 x 60 to 300 x 80 screen).
        std::atomic<int> _screenImageRenders{ 0 };
        // §21.24, under `_mtx`: when each session's screen picture was last asked for (WallMs). A second request within
        // kScreenImageTapGapMs asks nothing new: a double tap must not draw and send two pictures on the chat's call budget.
        std::unordered_map<std::wstring, int64_t> _screenImageTapMs;
        // §21.41, under `_mtx`: when each session's last Esc was asked for (GetTickCount64, monotonic; _claimEscPress), so two never
        // land within kRemoteEscGapMs - a quick double Esc on an empty box opens Claude Code's Rewind menu. An entry is taken back
        // when the window wrote nothing (_releaseEscPress); at most one per session ever escaped, like _screenImageTapMs.
        std::unordered_map<std::wstring, int64_t> _escPressMs;
        // §21.61, under `_mtx`: when each session's last ⏎ Enter (the card's raw key) was asked for (GetTickCount64, monotonic;
        // _claimEnterKeyPress), so two never land within kRemoteEnterKeyGapMs - a double tap's second Enter would press into
        // whatever the first one opened. Taken back when the window wrote nothing (_releaseEnterKeyPress), like _escPressMs, and
        // kept apart from it (an Esc then an Enter are two keys the user chose).
        // ⚠ A data member of MessagingService: a build over older intermediates must purge (Building FAST #5).
        std::unordered_map<std::wstring, int64_t> _enterKeyPressMs;
        // §21.42: the cards' screenshots - the cog's switch (AppSettings::messagingCardScreenshots, set by Apply), the refusals of a
        // card WITH a picture in a row (a picture that goes through resets it), and the stop for the rest of the run after
        // kCardPictureRefusalsToStop of them (_noteCardPictureRefused).
        std::atomic<bool> _cardPictures{ true };
        std::atomic<int> _cardPictureRefusals{ 0 };
        std::atomic<bool> _cardPicturesStopped{ false };
        // §21.42: the pictures waiting to be drawn (_queueCardPictureRender) and whether the one worker thread that draws them runs
        // (it starts with the first job and ends when the queue is empty). Under `_pictureMtx`, a LEAF lock: never taken while
        // `_mtx` is held, and nothing else is taken while it is held.
        std::mutex _pictureMtx;
        std::deque<CardPictureJob> _pictureJobs;
        bool _pictureWorkerRunning{ false };
        // §21.42, under `_pictureMtx`: the 🖼️ taps' reads that wait for their picture, each with its deadline
        // (_expireCardPictureWaits settles a late one as Stale: no picture).
        std::vector<PendingCardPicture> _pendingCardPictures;
        // §21.42, under `_mtx`: the card picture decisions since the last traffic census line (§21.49's kinds: the taps' tapped /
        // drawn / reused / noscreen / blank / late / skipped, the sends' carried / kept / none) and the bytes drawn - the bandwidth
        // the pictures cost, logged with the call census (_countCardPicture).
        std::map<std::wstring, uint32_t> _cardPicturesByKind;
        uint64_t _cardPictureBytes{ 0 };
        // §21.42, under `_mtx`: the last generation handed to a card's 🖼️ read (CardState::pictureSeq). One counter for every card,
        // so a generation never repeats in a run - not across a card state made anew for the same session either. §21.55: a state
        // edge's read takes its generation from the same counter.
        uint64_t _cardPictureGen{ 0 };
        // §21.55, under `_mtx`: when the last state edge's screen read started (GetTickCount64 ms; 0 = none this run) - the chat-wide
        // gap between two such reads (kCardPictureEdgeGapMs), so a burst of turn ends never becomes a burst of uploads.
        int64_t _lastEdgePictureTickMs{ 0 };
        // §21.55: some card MAY owe an edge picture (CardState::edgePictureDueTickMs != 0). Set when one is owed (_noteCardPictureEdge,
        // under `_mtx`), cleared by the send loop's pass when its walk finds none (_startDueEdgePictures, under `_mtx`), and read
        // first, without the lock: the pass costs one atomic read while nothing is owed - the common case, every half second.
        std::atomic<bool> _edgePicturesMaybeOwed{ false };
        // §21.39: the conversations being drawn right now (_startConversationImage's worker threads) - at most
        // kConversationImageMaxRenders at once. Its own count, not _screenImageRenders: one conversation takes seconds and hundreds of
        // MB, and it must not hold back the quick screen pictures and question previews that share that one.
        std::atomic<int> _conversationImageRenders{ 0 };
        // §21.39, under `_mtx`: the sessions whose conversation pictures are being drawn. A second 📜 All Screen for one of them
        // is answered "already being drawn" instead of drawing and sending the whole conversation twice; the worker removes the
        // session when it ends (pictures sent, or the reason why not posted).
        std::unordered_set<std::wstring> _conversationImageSessions;
        // §21.39: 📜 All Screen's default level (a TurnsLevel's value; AppSettings::messagingAllScreenLevel, read by Apply - Full
        // unless the cog says another): what a bare /allscreen draws, and the level the card's ALL SCREEN page marks with ⭐
        // (_cardMarkupFor). Atomic: Apply writes it (engine init, a cog Save) while the poll thread and the card renders read it.
        std::atomic<int> _allScreenLevel{ static_cast<int>(kAllScreenDefaultLevel) };

        /// <summary>
        /// §21.17, under `_mtx`: a thread the user opened that no session owns yet, and its PICKER — since §21.25 its WIZARD
        /// (MessagingNewThreadWizard.h NewThreadRecord: the step, the answers, the folder lists and the model / window choices it
        /// showed, the held messages). PERSISTED with the state file (MessagingState::newThreads, written by _saveStateIfDirty,
        /// read at _start), so a restart resumes the wizard and its picker's buttons still map to what they showed. Every change
        /// to a record sets `_stateDirty`. Before §21.25 it was in memory only and a restart forgot it.
        /// </summary>
        using NewThread = NewThreadRecord;
        std::map<int64_t, NewThread> _newThreads; // thread id -> its wizard
        /// <summary>
        /// §21.17, under `_mtx`: a wizard's launch, waiting for its session to be live (MessagingNewThreadWizard.h NewThreadBind)
        /// — the session id the launch was given (RemoteLaunchRequest::newSessionId), the thread it becomes the topic of, the title
        /// it was given ("" = the folder-derived default), the user's messages to hand over, and (§21.25) the wizard it launched
        /// with, which a refused or timed-out launch goes back to. The tick binds it (_adoptBoundThreads) and keeps it here, as
        /// the thread's hand-over queue, until the topic is recorded and every held message has been handed over: a thread that
        /// has a topic and a bind is being bound right now, and its new messages join `held`. PERSISTED like `_newThreads` (its
        /// launch token and answer are not: no answer survives a restart, so a restored bind waits for its session, or times out).
        /// </summary>
        using ThreadBind = NewThreadBind;
        std::vector<ThreadBind> _threadBinds;
        /// <summary>
        /// §21.48, under `_mtx`: the FOLLOW of the thread the user opened last (Telegram for Android sends the message that opened a
        /// thread from "All" without the thread's id: _handleMessage takes a thread-less message stamped within seconds of the
        /// creation as that thread's), and the memory of every message moved into a thread (edits routed there, quotes of it
        /// dropped inside the thread: _dropQuoteOfMovedMessage). Started by _onUserThreadCreated; reset at _start (its moved
        /// messages refilled from the wizards' persisted held messages) and when the bot changes.
        /// </summary>
        NewThreadOpenerFollow _openerFollow;
        /// <summary>§21.69, under `_mtx`: the last ALBUM that _movedReplyThreadLocked took to a thread, and that thread. Its other items come
        /// within a second.</summary>
        std::pair<std::wstring, int64_t> _movedReplyAlbum;
        /// <summary>§21.25, under `_mtx`: the last census serial handed out (NewThreadWizard::windowsSerial; 0 is never one).</summary>
        uint64_t _censusSerial{ 0 };
        /// <summary>
        /// §21.25, tick thread only: a start restored wizards from the state file, and the ones waiting for their windows (a census
        /// lost to the stop) ask again once the start-up hold has ended (_newThreadsTick).
        /// </summary>
        bool _newThreadsResumePending{ false };
        /// <summary>§21.25, under `_mtx`: the launch-model menu's source (SetLaunchMenuSource); empty = Default and a typed id only.</summary>
        LaunchMenuSource _launchMenuSource;
        /// <summary>§21.25, under `_mtx`: AppSettings::launchModels as the last Apply had it — the spec the model step's menu reads.</summary>
        std::wstring _launchModelsSpec;
        /// <summary>§21.25, under `_mtx`: AppSettings::model as the last Apply had it — what the model step's Default stands for.</summary>
        std::wstring _settingsModel;
        /// <summary>
        /// §21.58, under `_mtx`: the bot's TIMED PICKS (MessagingNewThreadWizard.h NewThreadAutoPicks) — the model kept for every new
        /// session and the window step skipped, each until its timer runs out. Set by a model / window choice made with a ⏱ chip
        /// (NewThreadOutcome::modelTimerMs / windowTimerMs), ended by ⏹ or a kept preset that is gone, read by the model step's
        /// entry (ApplyNewThreadModelTimer), the census answer (ApplyNewThreadWindowsTimed) and every picker render. PERSISTED with
        /// the state file (MessagingState::newThreadAutoPicks: running timers only), read at _start. Every change sets `_stateDirty`.
        /// </summary>
        NewThreadAutoPicks _autoPicks;
        /// <summary>
        /// AI_TITLES.md: AppSettings::aiTitleTelegramSessions as the last Apply had it — whether a session the phone starts is named
        /// by AI at its first prompt; the wizard's folder step says so in its title line. Atomic: Apply writes it, the renders read it.
        /// </summary>
        std::atomic<bool> _aiTitleTelegram{ true };
        uint64_t _launchTokenSeq{ 0 }; // §21.23, under `_mtx`: the last launch token handed out (0 is never one)
        /// <summary>
        /// §21.28, under `_mtx`: a new thread's launch (_launchNewThread) by its launch token -> the holds of the tapped wizard
        /// button that started it (a model or a window). Kept beside the bind, not in it: a bind is persisted (NewThreadBind,
        /// MessagingNewThreadWizard.h), a hold is a moment of this run. The window's answer ends it (_settleLaunchAnswers: an
        /// opened tab lets the holds go, a refusal posts its notice and the wizard again inside a scope of them); so does a
        /// launch no window took, and an entry whose bind is gone (_adoptBoundThreads drops those every tick).
        /// </summary>
        std::unordered_map<uint64_t, std::vector<TapHoldRef>> _bindTapHolds;
        /// <summary>
        /// §21.23: one window's answer to a launch of this service, waiting for the tick (_settleLaunchAnswers).
        /// </summary>
        struct LaunchAnswerItem
        {
            uint64_t token{ 0 }; // the launch's key (Revive::launchToken / ThreadBind::launchToken)
            RemoteLaunchOutcome outcome; // the window's answer
            int64_t atMs{ 0 }; // WallMs when it came: a refusal whose revive never says it announced itself goes out after 5 s anyway
        };
        // §21.23: the launch answers not applied yet, behind their OWN leaf lock — an answer comes from any thread (a window's
        // UI thread, the engine's), possibly inside _askLaunch's call, so it must not need `_mtx`. `_launchAnswersPending` wakes
        // the tick (its wait reads it with `_tickRequested`): a wake-up lost to the race between the two costs one tick, 1.5 s.
        std::mutex _launchAnswerMtx;
        std::vector<LaunchAnswerItem> _launchAnswers;
        std::atomic<bool> _launchAnswersPending{ false };

        SearchBridgeFactory _searchFactory;
        std::unique_ptr<SearchBridge> _search;
        /// <summary>
        /// The rows the Search answers of this run listed, by session id (title, folder, last activity as the answer
        /// showed them): what a stateless PICK opens its menu with, and the folder and title a Resume / Fork hands to the
        /// launch (a session Agentmaster never managed has no other source for its title). `_searchRowOrder` is the
        /// insertion order for the cap (kSearchRowMemory, the oldest go first). Not persisted: after a restart a pick
        /// falls back to the registry's record, else the short id, and the launch reads the folder from the transcript.
        /// Under `_mtx`.
        /// </summary>
        std::unordered_map<std::wstring, SearchRow> _searchRowInfo;
        std::deque<std::wstring> _searchRowOrder;
        int64_t _searchLastUsedMs{ 0 };
        bool _searchParked{ true };

        // ===== §21.30: Claude's QUESTIONS answered from Telegram (Messaging.Questions.cpp; AskQuestion.h, HooksBridge.h) =====
        //
        // An AskUserQuestion dialog at the PC runs Agentmaster's question hook beside it (ClaudeSpawn.cpp BuildAskHookScript); its
        // request reaches `_asks` over the ask pipe, and the tick turns it into the QUESTION CARD: ONE managed message in the
        // session's topic that shows the questions with their options, previews and notes, and takes the answer — an option, the
        // user's own words, a note, or "Chat about this" — composed exactly as the PC composes it (AskQuestion.h), and edited as
        // the user goes. The card's own WATCH reads the transcript for the dialog's result: the phone's answer confirmed, or the
        // PC's answer, which RELEASES the hook ("{}"), since Claude Code does not end a hook whose dialog the PC answered.

        /// <summary>How a dialog ended in the transcript: its tool result carried answers (or none, without an error), or an error.</summary>
        enum class QuestionResult
        {
            Answered, // an answer (from the phone or the PC) — `toolUseResult.answers`, or a result without an error
            Rejected, // an error result: "Chat about this", Esc at the PC, or a refusal of the answer
            TimedOut, // Claude Code's own idle timeout resolved it (`toolUseResult.afkTimeoutMs`): nobody answered
        };
        /// <summary>
        /// One question card: one open — or recently finished — dialog and its message. Under `_mtx`; a pointer to one
        /// (_findQuestionCardLocked) is valid only while the lock is held.
        /// </summary>
        struct QuestionCard
        {
            uint64_t askId{ 0 }; // the AskRegistry request the decision goes to
            std::wstring key; // the callback key ([0-9a-z]{10}, random): a button of another card, or of an earlier run, never acts on this one
            std::wstring sessionId;
            int64_t threadId{ 0 }; // the topic the card is in
            int64_t messageId{ 0 }; // the card's message: 0 = none (not posted, refused, or deleted), -1 = its post is in flight
            int64_t postFailedMs{ 0 }; // when the last post was refused (an open card posts again kAskRepostAfterFailureMs later)
            AskCardModel model; // the questions, the user's choices, the question the card shows, the phase
            std::wstring signature; // AskQuestionsSignature: the transcript's question item of the same dialog has this text
            json::Value toolInput; // the call's input as the request carried it: the allow decision's base
            std::wstring toolUseId; // the transcript's tool_use id of the dialog, once known (the watch, or the mirror's question item)
            std::wstring transcriptPath; // the request's transcript_path: what the card's watch reads
            int64_t watchOffset{ -1 }; // where the watch reads on (-1 = not started: its first read looks back kAskWatchSeedBytes)
            int64_t lastWatchMs{ 0 }; // when the watch last read
            bool resultSeen{ false }; // the transcript showed the dialog's result: the watch stops
            int64_t openedMs{ 0 }; // when the request arrived (the registry's clock)
            int64_t sentMs{ 0 }; // when the phone's decision was handed to the hook
            int64_t noTopicSinceMs{ 0 }; // when the card found its session without a topic (0 = it has one)
            bool sound{ true }; // the first post rings — the session's one "needs you" sound (§21.6); a re-post never does
            std::shared_ptr<PromptRef> replyRef; // the turn's prompt: the first post replies to it (§21.12)
            uint64_t version{ 1 }; // bumped by every change of what the card shows
            uint64_t sendingVersion{ 0 }; // the version the edit on its way rendered (its beforeSend)
            uint64_t shownVersion{ 0 }; // the version Telegram last took (a post or an edit): a newer version wants another edit
            AskTextTarget writePromptFor{ AskTextTarget::None }; // what the ForceReply prompt asks for
            int64_t writePromptMessageId{ 0 }; // the ✍️ / 📝 ForceReply prompt (0 = none, -1 = in flight); deleted when it is done
            std::map<int64_t, std::wstring> held; // messages the "answer or next prompt?" question holds: message id -> text
            bool pictureDrawing{ false }; // the current question's previews are being drawn (one picture at a time per card)
            bool decided{ false }; // a decision or a release went to the registry: nothing more goes to the hook
            int64_t finishedMs{ 0 }; // when the card left Open / Sending for good (0 = not yet); forgotten kAskCardKeepMs later
            // §21.30 "Your words in full": TgPagesHash of the continuation messages already posted under the card (BuildAskCardText's
            // `more`: a final outcome's words past the card's budget); 0 = none. Every edit renders the card again and gets the
            // same pages (the split's budget never moves). The hash makes the pages go once, and again only if the words change.
            uint64_t morePostedHash{ 0 };
        };
        /// <summary>
        /// A question the mirror met that no card shows yet: it waits kAskPairWaitMs for its hook's request, then is posted as the
        /// show-only message ("answer it at the PC", with why). A card made meanwhile from a request of the same session and
        /// content takes it over (its sound, its tool_use id, its reply). Under `_mtx`.
        /// </summary>
        struct PlainQuestion
        {
            std::wstring sessionId;
            std::wstring toolUseId;
            std::wstring signature; // the question item's text (AskQuestionsSignature's form)
            std::wstring html; // the show-only message
            bool sound{ true };
            int64_t seenMs{ 0 };
            std::shared_ptr<PromptRef> replyRef;
        };
        /// <summary>What a tap, a typed text or the tick decided about a card, carried out by _applyQuestionEffects outside `_mtx`.</summary>
        struct QuestionEffects
        {
            std::wstring key; // the card ("" = none)
            bool edit{ false }; // the card's text or buttons changed: edit its message
            bool post{ false }; // post the card (anew: its topic changed, or its last post was refused)
            uint64_t askId{ 0 }; // the request the decision or the release goes to
            std::string decisionLine; // non-empty: hand this decision to the hook (AskRegistry::Answer)
            std::wstring releaseWhy; // non-empty: release the hook ("{}": the dialog stays with the PC), for this reason
            AskTextTarget writePrompt{ AskTextTarget::None }; // post the ForceReply prompt that asks for this
            std::vector<int64_t> deleteMessages; // the bot's own transient messages to delete (a write prompt, an "answer or prompt?")
            int64_t reactTo{ 0 }; // the user's message whose text the card took: a 👌 on it
            std::wstring logLine; // one hooks.log line ("" = none)
            std::wstring navLine; // one [nav] line for a decision the user made ("" = none)
        };

        // ===== §21.43: VOICE NOTES (Messaging.Voice.cpp; VOICE.md §6) ======================================================
        //
        // A voice note (or an audio file, or a round video note) in a session's topic is DOWNLOADED and TRANSCRIBED on the voice
        // thread, then read exactly like the text it says (_handleTopicMessage: a queued prompt, an answer to an open question
        // card, a backlog question). A note in the 🔎 Search topic is transcribed the same way with the FLEET's names as its
        // vocabulary (it has no session; VOICE.md §5.6) and read as a search typed there (_handleSearchMessage). Its thread's
        // later messages wait behind it in a LANE, so the session — or the search — gets them in the order the user wrote them;
        // the tick hands a lane's items over as each becomes ready (a transcript arrived, or a plain message whose voice notes
        // ahead of it are done). Lock order: `_voiceMtx` is a LEAF — nothing is called while it is held. The job and lane item
        // types are declared with the members they shape (VoiceJob, VoiceLaneItem, below `_files*`).

        /// <summary>
        /// _handleMessage, for every message of the owner before it is read as text: takes a VOICE NOTE (or audio, video note) where
        /// a typed message of its thread would go (MessagingVoice.h, DecideVoiceNoteRoute) — a session's topic: the voice thread's
        /// queue and the thread's lane; the 🔎 Search topic: the same, with no session (VoiceJob::forSearch: the fleet's names
        /// are its vocabulary, and its transcript is read as a search); a thread no session owns yet (one the user opened, e.g.
        /// by writing in "All"): HELD by its new-thread wizard (_holdForNewThread), untranscribed until the session is up so ITS
        /// vocabulary reads it; a topic whose bind still hands over: held by the bind. It answers a note that cannot be read (the
        /// main view, a recreated topic's old thread, voice notes off, no transcriber, too large) — a held note is asked that at
        /// ARRIVAL too, so it never waits through a folder pick to fail — and HOLDS any other message whose thread's lane is not
        /// empty (an edit replaces the held message it edits), the Search topic's included. Poll thread; also the tick thread,
        /// for the hand-over (`heldByNewThread`).
        /// §21.65: a session's note whose transcript would be read as a PROMPT (DecideVoiceSlot, at its arrival: live, no note
        /// prompt and no question card waiting, an open session) gets a SLOT in the queue at once (_queueVoiceSlot) and goes to
        /// `_voiceSlots`, not to its thread's lane — so the messages after it are NOT held: they are queued behind its slot at once.
        /// </summary>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="sessionId">The session whose topic the thread is ("" = none: the Search topic, a new thread, the main view).</param>
        /// <param name="threadId">The message's thread.</param>
        /// <param name="bindHandingOver">The thread's new-thread bind still hands its messages over (§21.17).</param>
        /// <param name="edited">The update is an edit (an edited note is never read again; a held copy takes the edit).</param>
        /// <param name="heldByNewThread">§21.17: the hand-over (_adoptBoundThreads) gives back a message the new thread HELD — a
        /// note is then transcribed with the new session's vocabulary and read as a held message (VoiceLaneItem::held), and a
        /// plain message that must wait behind such a note keeps that reading in the lane. False for a message as it arrives.</param>
        /// <returns>True when the message was taken (queued, held or answered): the caller reads it no further. False only for a
        /// plain message no lane holds.</returns>
        /// <exception cref="std::bad_alloc">If the queue, the lane or a reply cannot be allocated.</exception>
        bool _voiceTake(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool bindHandingOver, bool edited, bool heldByNewThread = false);
        /// <summary>
        /// Holds a message behind whatever its thread's lane still waits for; the tick reads it in its turn (_voiceTick). For everything that is
        /// no voice note: a typed message (_voiceTake), and a dropped file whose reply may be about something the lane still holds (§21.69).
        /// Poll thread; also the tick thread, for a hand-over.
        /// </summary>
        /// <param name="msg">The message. An EDIT replaces the held copy of its message; one that is not held is left to the caller.</param>
        /// <param name="sessionId">The session whose topic the thread is ("" = none).</param>
        /// <param name="threadId">Its thread (0, the main view, has no lane).</param>
        /// <param name="edited">The update is an edit.</param>
        /// <param name="heldByNewThread">A new thread held it: it keeps that reading when its turn comes (VoiceLaneItem::held).</param>
        /// <returns>True when it is held (or its held copy took the edit); false when the lane is empty: the caller reads it now.</returns>
        /// <exception cref="std::bad_alloc">If the lane cannot grow.</exception>
        bool _holdInLane(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool edited, bool heldByNewThread);
        /// <summary>
        /// Apply: takes the voice settings (on/off, the echo, the engine's configuration) and hands them to a running transcriber.
        /// Any thread (the cog's Save). Never throws.
        /// </summary>
        /// <param name="settings">The settings being applied.</param>
        void _voiceApply(const AppSettings& settings) noexcept;
        /// <summary>_start: makes the transcriber (the factory's) and starts the voice thread. Never throws.</summary>
        void _voiceStart() noexcept;
        /// <summary>
        /// Stop, BEFORE the other threads are joined: kills the engine (a note in flight fails fast), joins the voice thread, drops
        /// the queue and the lanes (logged: their notes and held messages are not read). Never throws.
        /// </summary>
        void _voiceStop() noexcept;
        /// <summary>The voice thread: one job at a time, FIFO across every topic; the transcriber's idle tick between jobs.</summary>
        void _voiceLoop() noexcept;
        /// <summary>
        /// One job: getFile, the download into &lt;profile&gt;\messaging\telegram\voice\, the transcriber, the file deleted. The
        /// transcriber gets the job's session (its folder and title shape the vocabulary) or, for a 🔎 Search job, the fleet's
        /// folders and open tabs' titles, read from the registry's lean snapshots now (VOICE.md §5.6).
        /// </summary>
        /// <param name="job">The job.</param>
        /// <returns>The transcript or the failure; never throws.</returns>
        Voice::VoiceTranscript _voiceRun(const VoiceJob& job) noexcept;
        /// <summary>
        /// The tick: hands over every lane's ready items in order (a done voice note: its echo, then its text read like a typed
        /// message — a Search note's as a search; a held message: _handleMessage again — or, one a new thread held, straight to
        /// its topic as a held message), and drops an empty lane. Tick thread: a Search note's search is ASKED from here
        /// (_askSearch; SearchBridge's methods are safe from any of the service's threads). §21.69: the held items of one ALBUM are handed
        /// over together. Taken in turn, the first would go into the lane again to be downloaded, and the rest would find its album closed.
        /// Never throws.
        /// </summary>
        void _voiceTick() noexcept;
        /// <summary>
        /// One done voice item: the failure answered, or the transcript echoed and read like the message it says — by
        /// _handleTopicMessage for a session's note, by _handleSearchMessage for a 🔎 Search note (VoiceLaneItem::forSearch).
        /// </summary>
        /// <param name="threadId">Its thread.</param>
        /// <param name="item">The item.</param>
        void _voiceDeliver(int64_t threadId, VoiceLaneItem& item) noexcept;

        // ----- §21.65: a voice note is a queued prompt from its arrival (Messaging.Voice.cpp, Messaging.Inbound.cpp) -----

        /// <summary>
        /// §21.65: gives a note that ARRIVED a SLOT in its session's queue — MakeVoiceSlotPrompt at D30's place (after the phone's
        /// earlier messages, before the runner's own and the left-over ones), the §21.44 "waited" stamp when something is ahead of
        /// it — and starts a dormant tab so the session is up when the words come. The note keeps its 👀 (no ✍ until the words are
        /// in: the user's pick); its ticket is posted by the next tick, at once. Nothing when the session closed meanwhile. Poll
        /// thread, or the tick thread (a new thread's hand-over). Takes no service lock while it calls the registry.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="noteMessageId">The voice note's message.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>The slot's prompt id, or "" when no slot was made (the session is gone or closed).</returns>
        /// <exception cref="std::bad_alloc">If the prompt or a log line cannot be allocated.</exception>
        std::wstring _queueVoiceSlot(const std::wstring& sessionId, int64_t noteMessageId, int64_t threadId);
        /// <summary>
        /// §21.65: the transcript of a note with a slot FILLS it — _queueRemotePrompt's path for such a note (its one funnel, so a
        /// bare "/add-dir" is still refused with its usage line and "/add-dir &lt;path&gt;" is watched): the words become the slot's
        /// text (FillVoiceSlotPrompt; its id, place and ticket stay), ✍ replaces the note's 👀, the "waited" stamp is taken if
        /// something holds it now, a dormant tab is started, the scheduler is asked to advance — and a ⚡ Steer tapped while it was
        /// transcribed runs NOW, exactly as if tapped this moment (_steerQueuedPrompt); when that steer cannot send at once, a
        /// silent reply under the note says why (the tap's toast is long gone). Poll or tick thread, under no service lock.
        /// </summary>
        /// <param name="sessionId">The session whose queue holds the slot (the one the note was sent to).</param>
        /// <param name="slotId">The slot's prompt id.</param>
        /// <param name="text">The prompt's words (the topic's reading of the transcript).</param>
        /// <param name="messageId">The voice note's message.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the slot was filled; false when it is no longer a waiting slot (removed meanwhile) or the text was
        /// refused (a bare /add-dir, answered in the topic) — the caller then gives the slot up or keeps the words for ↩ Undo.</returns>
        /// <exception cref="std::bad_alloc">If a reply, the reaction or a log line cannot be allocated.</exception>
        bool _fillVoiceSlot(const std::wstring& sessionId, const std::wstring& slotId, const std::wstring& text, int64_t messageId, int64_t threadId);
        /// <summary>
        /// §21.65: GIVES UP a note's slot: takes it out of its session's queue when it is still a waiting slot, forgets its remembered
        /// steer and its reaction records (so the reaction sync never takes a reaction off the note that another reading set), and —
        /// with `endTicket` — ends its ticket as Gone (deleted at the next tick). The scheduler is asked to advance (a prompt behind
        /// it may go now). §21.69: files that were linked to the note wait in the topic for other words (_dropWaitAgain). Any thread, under
        /// no service lock.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="slotId">The slot's prompt id.</param>
        /// <param name="endTicket">True: the ticket ends now (a failed transcription, words read as something else). False: the
        /// ticket is left Live for the next start to tell the user (_voiceStop: the tick no longer runs).</param>
        /// <returns>True when a waiting slot was taken out of the queue.</returns>
        /// <exception cref="std::bad_alloc">If the read cannot be allocated.</exception>
        bool _dropVoiceSlot(const std::wstring& sessionId, const std::wstring& slotId, bool endTicket);
        /// <summary>
        /// §21.65: a note whose slot LEFT the queue while it was transcribed (🗑 Delete, a ❌ reply, the /queue list's ✖, the PC's
        /// Delete) got its outcome: its words — or its failure — are kept for ↩ Undo (until kQueueUndoWindowMs from now), never
        /// queued by themselves, so an Undo puts back a prompt with words instead of a slot no transcript will ever fill. Then
        /// _resolveVoiceSlotLate checks once more: an Undo may have put the slot back between this delivery's look and now.
        /// </summary>
        /// <param name="slotId">The slot's prompt id.</param>
        /// <param name="sessionId">Its session.</param>
        /// <param name="ok">The transcription succeeded (`text` holds the words) or failed (`text` holds the reason).</param>
        /// <param name="text">The words, or the failure's reason.</param>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        void _noteVoiceLate(const std::wstring& slotId, const std::wstring& sessionId, bool ok, const std::wstring& text);
        /// <summary>
        /// §21.65: settles a slot that is BACK in its queue (↩ Undo) while its note's outcome came when it was out of it
        /// (_voiceLate): the words fill it (read like an edit of a waiting message: a command that would be refused gives the slot
        /// up), a failure gives it up with the usual "could not transcribe" reply. Called after every Undo of a slot and after every
        /// late outcome; whichever comes second does the work, and one taker only (the record is taken under `_mtx`). Nothing when
        /// no outcome waits, or the slot is not back. Any thread, under no service lock.
        /// </summary>
        /// <param name="slotId">The slot's prompt id.</param>
        /// <exception cref="std::bad_alloc">If a read, a reply or a log line cannot be allocated.</exception>
        void _resolveVoiceSlotLate(const std::wstring& slotId);
        /// <summary>
        /// §21.65, once per bot run at its first voice tick: a ticket that still shows "🎤 transcribing…" from a run before (its
        /// record says so, QueueTicket::transcribing) stands for a note whose slot was lost with that run — slots are never saved and
        /// the voice job lived in memory. Each one ends as Gone (deleted at the next render), the note's stale 👀 comes off, and the
        /// usual "could not transcribe … send it again" reply goes under the note, while its thread is still a session's topic.
        /// Tick thread.
        /// </summary>
        void _sweepLostVoiceTickets() noexcept;
        /// <summary>
        /// §21.65: the 🎤 echo under a voice note (the transcript, with "⚠️ not corrected: …" when the correction failed), posted
        /// silently quoting the note, with its id recorded for the note (a ❌ or ➕ reply to the echo acts on the note's prompt).
        /// The one echo of both deliveries (_voiceDeliver, _voiceDeliverSlot). §21.30 "Your words in full": the transcript is never
        /// cut. A long one goes on in more messages (BuildVoiceEchoPages), each quoting the note with its id recorded the same way.
        /// Tick thread.
        /// </summary>
        /// <param name="threadId">The note's thread.</param>
        /// <param name="noteMessageId">The note's message.</param>
        /// <param name="r">The transcript.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _postVoiceEcho(int64_t threadId, int64_t noteMessageId, const Voice::VoiceTranscript& r);
        /// <summary>
        /// §21.65: one done note that has a SLOT. A failure gives the slot up (its ticket deleted, the usual reply under the note); a
        /// slot that left the queue while it was transcribed keeps the outcome for ↩ Undo (_noteVoiceLate) and is never queued again
        /// by itself; otherwise the echo, then the transcript read by _handleTopicMessage with the slot's mark (kVoiceSlotMessageKey:
        /// the readings decided at the note's arrival are skipped, a plain prompt FILLS the slot) — and a slot still waiting after that
        /// reading (the words were a /btw, a command, a refused one) is given up. Tick thread.
        /// </summary>
        /// <param name="threadId">The note's thread.</param>
        /// <param name="item">The done item.</param>
        void _voiceDeliverSlot(int64_t threadId, VoiceLaneItem& item) noexcept;

        // ----- §21.68: FILES dropped in a topic (Messaging.Drop.cpp; the pure half: MessagingDrop.h) -----
        //
        // A document, a photo, a video or a captioned audio file is DOWNLOADED on the drop thread into %TEMP%, then read as the TEXT it
        // stands for: its caption with an @-mention of the copy (_handleTopicMessage: a queued prompt, a /steer, an open question card's
        // answer, a backlog question). While it is downloaded it sits in its topic's LANE like a voice note without a slot (§21.43), so a
        // message sent after it waits behind it and the session gets both in order. A file without a caption WAITS for the user's next
        // plain message (MessagingState::waitingDrops). Lock order: the batches live under `_voiceMtx` (a leaf), the records under `_mtx`.
        //
        // A file sent as a REPLY to a message that still waits is LINKED to it instead (§21.69, _dropLink): it becomes a part of that prompt at
        // once, waits for nothing itself, and is downloaded meanwhile (_dropFetchAhead). In the 🎤 voice2text topic it is linked to the TEXT it
        // replies to (_dropInVoiceText → Messaging.VoiceText.cpp).

        /// <summary>
        /// _dropTake's first step: an item of an ALBUM (messages that share a media_group_id) whose first item is being taken joins that
        /// batch, so an album is ONE prompt.
        /// </summary>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="file">Its file.</param>
        /// <param name="threadId">Its thread.</param>
        /// <returns>True when it was taken: it joined, or its album was refused as a whole (answered once, under its first item).</returns>
        /// <exception cref="std::bad_alloc">If the item or a log line cannot be allocated.</exception>
        bool _dropJoinAlbum(const json::Value& msg, const DroppedFile& file, int64_t threadId);
        /// <summary>
        /// _handleMessage, for every message of the owner: takes a dropped FILE where a typed message of its thread would go
        /// (DecideDropRoute): linked to the waiting message or the voice2text text it replies to (§21.69), downloaded now, held by a new
        /// thread's wizard or bind, opening a new session's thread from the main view, or refused. The caption is read FIRST
        /// (ReadDropCaption), so a caption no file can go with is refused before any download. ⚠ Asked BEFORE _voiceTake, which holds any
        /// other message behind whatever its thread's lane still waits for. Poll thread; also the tick thread, for a hand-over, a file that
        /// waited in the lane and the files a stop left behind.
        /// </summary>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="sessionId">The session whose topic the thread is ("" = none).</param>
        /// <param name="threadId">The message's thread (0 = the main view).</param>
        /// <param name="bindHandingOver">The thread's new-thread bind still hands its messages over (§21.17).</param>
        /// <param name="edited">The update is an edit: see _dropEdited.</param>
        /// <param name="heldByNewThread">A new thread held it until its session came up: never a backlog question, and a longer wait for the
        /// rest of its album (kDropHeldAlbumQuietMs).</param>
        /// <param name="fromLane">Its turn in the lane has come (it was held there, _dropLink): it is not held again, and one that is
        /// downloaded now goes to the lane's FRONT, before everything that waited behind it.</param>
        /// <returns>True when the message was taken or answered. False for a message without a file — and for an edit whose new caption
        /// the caller reads like any edited message (the queued prompt, or "already sent").</returns>
        /// <exception cref="std::bad_alloc">If the batch, a reply or a log line cannot be allocated.</exception>
        bool _dropTake(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool bindHandingOver, bool edited, bool heldByNewThread = false, bool fromLane = false);
        /// <summary>What became of a file sent as a reply (_dropLink).</summary>
        enum class DropLinked
        {
            No, // it replies to nothing that waits: a file like any other
            Late, // the same, but it was meant for a message Claude has already: the notice of the waiting file says so
            Done, // linked, or held in the lane until what it replies to has been read
        };
        /// <summary>
        /// §21.69: LINKS a file to the message it replies to, while that one still waits in the session's queue (a voice note that is being
        /// transcribed included): the file and its caption become a part of the prompt (LinkDropToPrompt), and its message wears 🤝. An
        /// album is one part. A reply to something the thread's lane still holds waits there for its turn.
        /// </summary>
        /// <param name="msg">The file's message.</param>
        /// <param name="file">Its file. One a bot may not download is told so; its caption still goes with the prompt.</param>
        /// <param name="sessionId">The session (its topic is <paramref name="threadId"/>).</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="heldByNewThread">A new thread held it (kept when it waits in the lane).</param>
        /// <param name="fromLane">Its turn in the lane has come: it is not held again.</param>
        /// <returns>Done: nothing is left to do with it. Otherwise the caller takes it as a file of its own.</returns>
        /// <remarks>
        /// A caption that is a command (/steer, a skill of Claude Code's) is a prompt of its own, whatever it replies to: in the middle of
        /// another prompt it would be plain words. Nothing is linked to a waiting /add-dir: its argument is a folder. Poll or tick thread,
        /// under no service lock (it calls the registry).
        /// </remarks>
        /// <exception cref="std::bad_alloc">If the record, the part or a log line cannot be allocated.</exception>
        DropLinked _dropLink(const json::Value& msg, const DroppedFile& file, const std::wstring& sessionId, int64_t threadId, bool heldByNewThread, bool fromLane);
        /// <summary>A dropped file's record: its ids, its name, and where its temporary copy goes (_dropPathFor).</summary>
        /// <param name="msg">The message that carried it.</param>
        /// <param name="f">The file.</param>
        /// <param name="eyes">DropFile::eyes: its message wears a mark of the bot's that has to come off one day.</param>
        /// <returns>The record.</returns>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        DropFile _dropFileOf(const json::Value& msg, const DroppedFile& f, bool eyes) const;
        /// <summary>
        /// Remembers files a prompt now names (MessagingState::dropFiles), so that they can be fetched when it goes, and downloads the ones that
        /// are not on the PC in the background, with no place in any lane: the prompt they belong to need not wait for them. One that is not in
        /// by then, or failed, is fetched by _dropFetchMissing, which also tells the user when it cannot be. ⚠ Call it BEFORE the prompt that
        /// names the files can be sent. Any thread, under no service lock.
        /// </summary>
        /// <param name="files">The files (none = nothing happens).</param>
        /// <exception cref="std::bad_alloc">If a record or the batch cannot be allocated.</exception>
        void _dropFetchAhead(const std::vector<DropFile>& files);
        /// <summary>
        /// Puts downloaded files among the ones that wait in a topic for the user's words (WaitingDrop); _dropTick posts their notice.
        /// Takes `_mtx`.
        /// </summary>
        /// <param name="threadId">The topic.</param>
        /// <param name="sessionId">Its session.</param>
        /// <param name="files">The files (not empty).</param>
        /// <param name="words">Words that came with them: they wait for the user's OK then, not for a message ("" = none).</param>
        /// <param name="failed">Files that could not be taken, as "name: why": said once, by the notice.</param>
        /// <param name="late">One of them replied to a message Claude has already: said once, by the notice.</param>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        void _dropPutWaiting(int64_t threadId, const std::wstring& sessionId, const std::vector<DropFile>& files, const std::wstring& words, const std::vector<std::wstring>& failed, bool late);
        /// <summary>
        /// §21.69: files whose words are gone (the user deleted the message in Telegram, a voice note could not be transcribed) wait for other
        /// words in the session's topic, wearing 👀 again. Their own captions, if any, wait with them for the user's OK. Nothing happens when
        /// the session has no topic any more. Any thread, under no service lock.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="parts">The prompt's parts that are left (only linked ones count).</param>
        /// <exception cref="std::bad_alloc">If the records or the reaction cannot be allocated.</exception>
        void _dropWaitAgain(const std::wstring& sessionId, const std::vector<RemotePromptPart>& parts);
        /// <summary>Gathers an album whose items must all be there first (GatheredAlbum); _dropTick goes on with it once no more came.</summary>
        /// <param name="album">Its media_group_id.</param>
        /// <param name="threadId">The voice2text topic (0 = the main view).</param>
        /// <param name="msg">One of its messages.</param>
        /// <exception cref="std::bad_alloc">If the message cannot be kept.</exception>
        void _dropGatherAlbum(const std::wstring& album, int64_t threadId, const json::Value& msg);
        /// <summary>
        /// §21.69: a file sent in the 🎤 voice2text topic. It waits behind a voice note that is still being transcribed (it may reply to that very
        /// note, whose text is not there yet), an album is gathered first, and then _takeVoiceTextFiles links it. Which text it replies to is
        /// read now, as the user SAW it (kVoiceTextRepliedToKey): the text may move while the file waits. Poll or tick thread.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <param name="fromLane">Its turn in the lane has come.</param>
        /// <exception cref="std::bad_alloc">If the message cannot be kept.</exception>
        void _dropInVoiceText(const json::Value& msg, int64_t threadId, bool fromLane);
        /// <summary>
        /// An EDIT of a file's message: another file in it is answered (an edit cannot change a file that is here); a new caption becomes
        /// the words of a file still being downloaded, or — when the file WAITS for words — the prompt itself, sent on now. One that waits
        /// for an OK (a file sent with it could not be taken) gets the new words and goes on waiting.
        /// </summary>
        /// <param name="msg">The edited message.</param>
        /// <param name="file">Its file.</param>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the edit is done with; false when the caption still has to be read as an edit of a queued prompt.</returns>
        /// <exception cref="std::bad_alloc">If a reply cannot be allocated.</exception>
        bool _dropEdited(const json::Value& msg, const DroppedFile& file, const std::wstring& sessionId, int64_t threadId);
        /// <summary>A file sent in the chat's main view: it opens a new session's thread that holds it; an album is gathered first, or each of its files would open one.</summary>
        /// <param name="msg">The Telegram message.</param>
        /// <exception cref="std::bad_alloc">If the message cannot be kept.</exception>
        void _dropInMainView(const json::Value& msg);
        /// <summary>The drop thread: clears the copies of before the PC's start, then downloads one file at a time and closes each album after its quiet time.</summary>
        void _dropLoop() noexcept;
        /// <summary>
        /// Downloads one file (getFile, then the bytes) with a few tries: a dropped connection, a 5xx or a short 429 is tried again, a
        /// refusal is not. Never takes the chat's paced call slot: getFile sends nothing to the chat. Drop thread, or a send's check.
        /// </summary>
        /// <param name="fileId">Telegram's file_id.</param>
        /// <param name="tries">How often at most.</param>
        /// <param name="bytes">Receives the file.</param>
        /// <returns>Why it failed ("" = it is in): no markup, no full stop.</returns>
        std::wstring _dropFetch(const std::wstring& fileId, int tries, std::string& bytes) noexcept;
        /// <summary>
        /// Deletes the temporary copies written before Windows last started (the user's "after restart delete"). One a prompt still waits
        /// with is no exception: it is fetched again when that prompt goes (_dropFetchMissing). Drop thread, once per bot start.
        /// </summary>
        void _dropSweepCopies() noexcept;
        /// <summary>Tick: one lane's downloaded batch: read as its text, put among the waiting files, or its failure answered.</summary>
        /// <param name="threadId">Its topic.</param>
        /// <param name="item">The lane item (VoiceLaneItem::drop is set and ready).</param>
        void _dropDeliver(int64_t threadId, VoiceLaneItem& item) noexcept;
        /// <summary>
        /// After a start, until nothing of it is left (_dropResumed): the files whose download the last stop cut off are taken again, each
        /// as soon as its session has its tab back — every session reads closed until its window is restored. Tick thread.
        /// </summary>
        /// <exception cref="std::bad_alloc">If a record or a batch cannot be allocated; the tick's catch logs it, and the next tick goes on.</exception>
        void _dropResume();
        /// <summary>
        /// Every tick, last: the files a stop cut off (_dropResume); a gathered album opens its thread, or is linked to its voice2text text;
        /// files whose topic was made again follow it; and the waiting files' notices are posted (one per topic, below the newest file). Tick
        /// thread.
        /// </summary>
        void _dropTick() noexcept;
        /// <summary>
        /// Adds a message's file to a batch: a file over the bots' limit settles at once with its reason, a caption gives the batch its
        /// words, and an album stays open for its quiet time again. Under `_voiceMtx`.
        /// </summary>
        /// <param name="b">The batch.</param>
        /// <param name="msg">The message.</param>
        /// <param name="f">Its file.</param>
        /// <param name="path">Where its copy goes (_dropPathFor, asked before the lock).</param>
        /// <exception cref="std::bad_alloc">If the item cannot be allocated.</exception>
        static void _dropAddLocked(DropBatch& b, const json::Value& msg, const DroppedFile& f, std::wstring path);
        /// <summary>
        /// Records a message whose file is about to be downloaded, so the next start takes it again if a stop comes first. ⚠ BEFORE the
        /// drop thread can see its batch: recorded after it, a message already delivered could be sent a second time at the next start.
        /// </summary>
        /// <param name="threadId">Its topic.</param>
        /// <param name="msg">The Telegram message.</param>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        void _dropNotePending(int64_t threadId, const json::Value& msg);
        /// <summary>Forgets those records: the files are in (or could not be taken), or the message joined no batch after all.</summary>
        /// <param name="messageIds">The messages.</param>
        void _dropForgetPending(const std::vector<int64_t>& messageIds);
        /// <summary>Where a file's temporary copy goes: %TEMP%\agentmaster\&lt;this profile's tag&gt;\&lt;SafeDropFileName&gt;.</summary>
        /// <param name="messageId">The message that carried it.</param>
        /// <param name="f">The file.</param>
        /// <returns>The path.</returns>
        /// <exception cref="std::bad_alloc">If the path cannot be allocated.</exception>
        std::wstring _dropPathFor(int64_t messageId, const DroppedFile& f) const;
        /// <summary>
        /// Does a file keep this topic in the list — one that waits there for the user's words, or is still being downloaded? Such a topic
        /// never leaves as idle (_deleteTopic), however long the user takes: the file, and the notice that says it is in, would go with it.
        /// Under `_mtx`.
        /// </summary>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when it must stay.</returns>
        bool _dropHoldsTopicLocked(int64_t threadId) const;
        /// <summary>Takes a waiting files' notice out of the chat; one too old for a bot to delete (48 h) loses its buttons instead.</summary>
        /// <param name="noticeId">The notice (0 or less: nothing to do — one still on its way is deleted by its own answer).</param>
        /// <param name="postedMs">When it was posted.</param>
        /// <exception cref="std::bad_alloc">If the call cannot be queued.</exception>
        void _endDropNotice(int64_t noticeId, int64_t postedMs);
        /// <summary>Takes the files that wait in a topic: the record goes, its notice leaves the chat, the 👀 come off.</summary>
        /// <param name="threadId">The topic.</param>
        /// <param name="wordless">Only files that wait for the user's WORDS: ones that came with their words wait for ▶, never for a message.</param>
        /// <returns>The files, or nullopt when none (of that kind) wait.</returns>
        /// <exception cref="std::bad_alloc">If a delete or an edit cannot be allocated.</exception>
        std::optional<WaitingDrop> _takeWaitingDrop(int64_t threadId, bool wordless);
        /// <summary>
        /// The message that waiting files wait for: plain words, or a /steer. It takes them: their mentions follow its words. A command
        /// passes by, so /queue or /status never uses the files up.
        /// </summary>
        /// <param name="text">The message's text.</param>
        /// <param name="threadId">Its topic.</param>
        /// <returns>The text with the files; nullopt when none wait or the message is not for them.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::optional<std::wstring> _joinWaitingDrop(const std::wstring& text, int64_t threadId);
        /// <summary>A tap on the waiting files' notice: ▶ queues them as a prompt of their own (with their words, when they have some), 🗑 forgets them and deletes the copies.</summary>
        /// <param name="data">kDropCallbackSend or kDropCallbackForget.</param>
        /// <param name="threadId">The topic the button sits in.</param>
        /// <param name="messageId">The notice.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the prompt or the toast cannot be allocated.</exception>
        std::wstring _onDropTap(const std::wstring& data, int64_t threadId, int64_t messageId);
        /// <summary>
        /// Just before a phone prompt is sent (_remotePreSendCheck): every dropped file it names whose copy is gone (a PC restart, a cleaned
        /// TEMP) is downloaded again to the same place. One that cannot be is told in the topic; the prompt goes either way, as Claude says
        /// what it could not open. Blocks for the download: the copy is nearly always there, and then this is one file check.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="prompt">The prompt about to go.</param>
        /// <exception cref="std::bad_alloc">If a reply cannot be allocated.</exception>
        void _dropFetchMissing(const std::wstring& sessionId, const QueuedPrompt& prompt);

        // ----- §21.66: the 🎤 VOICE2TEXT topic (Messaging.VoiceText.cpp; its pure half: MessagingVoiceText.h) -----
        // A dedicated topic like 🔎 Search: a voice note there comes back as TEXT (its words and nothing else), with a row of buttons under
        // it: ⬆️ ⬇️ move, 🔗 merge, 📋 copy, ✏️ 📝 edit, 🚀 a new session with it, ❌ delete. A TYPED message is a voice note that needs no
        // transcribing: a text at once ("note" means either one below). A REPLY to a text is about that text: a typed one is added to it, a
        // voice note says what to change. No text the bot posts there carries the 🎤 (WithoutMicrophone; the owner's rule of 2026-12-23). The
        // topic, its texts and the look of the buttons live in MessagingState (voiceText*), under `_mtx` like the rest.
        //
        // Three rules hold it together. (1) What a message must show is worked out, never remembered: BuildVoiceTextView says it, and
        // _voiceTextShow edits the message whenever that differs from what Telegram confirmed. (2) The list is the order the texts shall
        // stand in: a message out of its place is posted again at the end (_voiceTextPostAgain), and the old ones leave together at the end
        // of the run (_voiceTextSweep), so the topic shows no wrong order on the way. (3) A step between two messages (a move, a merge, 🚀)
        // changes the records only once Telegram has taken it, with both texts `busy` meanwhile — a message the user deleted is found out
        // only by a call's refusal, and words must never sit in a record of a message that is not there.

        /// <summary>
        /// §21.66, every tick (right after _ensureSearchTopic): keeps the 🎤 voice2text topic in existence while voice notes are on
        /// (AppSettings::messagingVoiceEnabled — a topic where every note is refused would only clutter the list). No topic yet (a
        /// first start with this build, another bot, or one found gone) → createForumTopic with its name, its 🎤 icon and its violet
        /// creation color (the icon refused → made without it), then the topic's opening message. A topic the state names → ONCE per
        /// bot start an editForumTopic with its own name and icon, voice notes on or off (what is typed there is a text without them, and
        /// _voiceTextSync waits for this check): ok or TOPIC_NOT_MODIFIED = it is there (a name the user changed is put back); "message
        /// thread not found" twice, kVoiceTextGoneProbeGapMs apart = the user deleted it: forgotten with its records, and the next tick
        /// with voice notes on makes a new one — the owner's "next time you launch it will auto create itself as it's missing". A topic
        /// deleted while the app runs is found by the outbox's own probes (a held post) and forgotten in _settleGoneThread. Texts not
        /// posted yet survive all of it (ForgetPostedVoiceTexts) and go into the topic made next.
        /// </summary>
        /// <remarks>
        /// Paced like every topic call (_awaitCallSlot, _handleTickFlood), and never while creates of the chat are paused (§21.51). A
        /// refused or unanswered call is tried again after kVoiceTextRetryMs, never on every 1.5 s tick. Tick thread only: the
        /// _voiceText* retry, check and refusal members are the tick thread's.
        /// </remarks>
        /// <exception cref="std::bad_alloc">A call's parameters or a log line may fail to allocate; the tick loop's catch logs it
        /// (Rule #18), and the next tick tries again.</exception>
        void _ensureVoiceTextTopic();
        /// <summary>What every text's look depends on besides its record: /words, and whether ✏️ can fill the input box. Call it under `_mtx`.</summary>
        /// <returns>The look.</returns>
        VoiceTextLook _voiceTextLookLocked() const noexcept;
        /// <summary>
        /// Something about the texts changed: the next tick compares every message with what it should show (_voiceTextSync), and runs now
        /// instead of at its period. Call it under `_mtx`, and notify `_tickCv` after the lock.
        /// </summary>
        void _voiceTextTouchLocked() noexcept;
        /// <summary>
        /// Writes the state NOW, not at the tick's pace: called before every call that makes the chat show other words, takes words out of it,
        /// or gives a message a look the next start would not expect (a question, an unfolded text, the ✅, the words of /words). A crash right
        /// after such a call then finds, at the next start, records that know what every message should show. Without it the chat and the
        /// records could part for good (a move whose first half was in): 🚀 would send words the user does not see, or send them twice.
        /// </summary>
        /// <remarks>Only the store's changed rows are written (the whole state.json follows at its own pace): a few ms, and a tap is rare.
        /// Never under `_mtx`; `_voiceTextShowMtx` may be held.</remarks>
        /// <exception cref="std::bad_alloc">If the document cannot be allocated.</exception>
        void _voiceTextSaveNow();
        /// <summary>
        /// §21.66: a done voice2text note's words, or a typed message's, become a TEXT: recorded at the end of the list and posted
        /// (_voiceTextPostEntry), silent, quoting the note. Words that are all white space get VoiceTextNoWordsHtml instead. Posted whatever
        /// the 🎤 echo switch says: the text is the topic's whole point. Tick thread for a voice note (_voiceDeliver), poll thread for a typed
        /// message (_takeVoiceTextTyped); `_mtx` not held.
        /// </summary>
        /// <param name="threadId">The note's thread. When it is no longer the voice2text topic (one made again since), the words are
        /// posted there without buttons: the new topic's list does not know them.</param>
        /// <param name="noteMessageId">The note's message (the text quotes it).</param>
        /// <param name="text">The words (the transcript, and the note's caption after it; or what was typed, TypedVoiceTextWords).</param>
        /// <param name="correctionError">Why the correction failed ("" = it ran, or was not asked for): it follows in a message of its own
        /// (VoiceTextNotCorrectedHtml), so it is never copied with the words.</param>
        /// <param name="files">§21.69: files the text starts with (its caption's, or the loose one its words reply to); they wear 🤝 from now
        /// on. Posted without buttons, a text has none.</param>
        /// <exception cref="std::bad_alloc">If a page, the record or a log line cannot be allocated.</exception>
        void _voiceTextPost(int64_t threadId, int64_t noteMessageId, const std::wstring& text, const std::wstring& correctionError, const std::vector<DropFile>& files = {});
        /// <summary>
        /// Posts the message of a text that has none: a new one, one a restart cut off, or one whose message the user deleted while its new
        /// words were on their way. Its record goes to the end of the list, as its message goes to the end of the topic. Nothing happens
        /// for a text that has a message, or whose post is on its way.
        /// </summary>
        /// <param name="noteMessageId">The text, by its note.</param>
        /// <exception cref="std::bad_alloc">If the post cannot be allocated (the text is then still to be posted).</exception>
        void _voiceTextPostEntry(int64_t noteMessageId);
        /// <summary>
        /// Telegram's answer to a text's post (send thread). Taken → the record has its message, and the text above it gets its ⬇️. Refused
        /// as it is (a 400) → the words go up alone, without buttons, and the record goes: never the words lost for the buttons' sake.
        /// Anything else → it is posted again after kVoiceTextRestMs. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="noteMessageId">The text, by its note.</param>
        /// <param name="hash">What was posted (VoiceTextViewHash).</param>
        /// <param name="base">The words that were posted (VoiceTextBase): words that changed meanwhile are still to be shown.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextPosted(int64_t noteMessageId, uint32_t hash, uint32_t base, const TgResult& r) noexcept;
        /// <summary>
        /// §21.66, every tick (right after _ensureVoiceTextTopic): the words that waited for a step's end are applied, a question or an
        /// unfolded text whose time is over ends, a move that something cut off goes on (a text out of its place is posted again, the messages
        /// that are to leave are taken away), a text without a message is posted, and ONE message that does not show what it should is
        /// edited, the newest first. That is how a neighbor's ⬆️ ⬇️ follow, /words reaches every text, and a text an earlier build posted
        /// gets today's look. Nearly every tick it is one comparison (`_voiceTextLookAtMs`).
        /// </summary>
        /// <remarks>
        /// Only once this start's check found the topic (`_voiceTextChecked`), and the edits behind every post and answer in the outbox
        /// (SendPriority::WorkLogEdit): what a tap asked for is edited by the tap itself. Tick thread only.
        /// </remarks>
        /// <exception cref="std::bad_alloc">If a view or an edit cannot be allocated; the tick loop's catch logs it (Rule #18).</exception>
        void _voiceTextSync();
        /// <summary>
        /// Edits ONE text's message to what it should show now; nothing when it shows that, or that very edit is on its way. Queued in the
        /// caller's tap scope, so a tapped button spins until the change is in (§21.28). A question or an unfolded text, which no record holds,
        /// is preceded by a save; a caller that changed the record saves it itself, before this. Any thread, `_mtx` not held.
        /// </summary>
        /// <param name="messageId">The text's message (0 = it has none yet: nothing to edit).</param>
        /// <param name="prio">Final for what the user asked for, WorkLogEdit for what follows by itself.</param>
        /// <param name="endsStep">The edit is the last part of a step: the text stays busy until Telegram answers it. False: a busy text is
        /// left alone, as its step shows it.</param>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated (the message is then edited by a later tick).</exception>
        void _voiceTextShow(int64_t messageId, SendPriority prio, bool endsStep = false);
        /// <summary>
        /// Telegram's answer to a text's edit (send thread). Taken, or "not modified" → that is what the message shows. "Message to edit not
        /// found" → the user deleted it: the text goes, unless its words were never shown (_voiceTextGoneLocked). Any other 400 → the look
        /// is never asked for again, and words that nothing shows are posted in a message of their own. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="messageId">The text's message.</param>
        /// <param name="hash">What the edit asked for.</param>
        /// <param name="base">The words it carried (VoiceTextBase).</param>
        /// <param name="endsStep">See _voiceTextShow.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextShown(int64_t messageId, uint32_t hash, uint32_t base, bool endsStep, const TgResult& r) noexcept;
        /// <summary>
        /// A text's message is gone from the chat. Words the chat showed go with it: deleting the message is the user's way to throw the text
        /// away. Words it never showed (VoiceTextWords::unseen) are kept and posted again. Call it under `_mtx`.
        /// </summary>
        /// <param name="messageId">The message.</param>
        void _voiceTextGoneLocked(int64_t messageId) noexcept;
        /// <summary>Ends a step that did not go through: the texts are free again, and what they should show is looked at anew.</summary>
        /// <param name="messageIds">The step's messages.</param>
        void _voiceTextFree(std::initializer_list<int64_t> messageIds) noexcept;
        /// <summary>§21.66: a tap on a text's button. Poll thread, inside the tap's scope.</summary>
        /// <param name="data">The callback data (kVoiceTextCallbackPrefix).</param>
        /// <param name="threadId">The thread the button sits in (logged).</param>
        /// <param name="messageId">The text's message.</param>
        /// <returns>The tap's toast (what a later answer finds may replace it: _toastScopeTaps).</returns>
        /// <exception cref="std::bad_alloc">If what the tap asked for cannot be allocated.</exception>
        std::wstring _onVoiceTextTap(const std::wstring& data, int64_t threadId, int64_t messageId);
        /// <summary>
        /// ⬆️ / ⬇️: the text and its neighbor trade places. Near the end of the list (VoiceTextMovePosts) the upper of the two is posted again
        /// below the other (_voiceTextPostAgain): every text goes on answering its own voice note, and the message under the finger still
        /// holds the text it held, so a second ⬆️ moves the same one on. Further up the two messages trade their words, by an edit of each.
        /// </summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="up">⬆️; false = ⬇️.</param>
        /// <param name="attempt">0 for a tap, more for a retry past neighbors found deleted (kVoiceTextNeighborTriesMax).</param>
        /// <returns>The toast.</returns>
        /// <remarks>The first call is always about the NEIGHBOR's message (its copy for a ⬆️ that posts, else an edit of it): only Telegram can
        /// tell whether the user deleted it, and a move past a message that is gone would look like no move at all. The tapped one is there:
        /// it was just tapped.</remarks>
        /// <exception cref="std::bad_alloc">If the plan or the call cannot be allocated.</exception>
        std::wstring _voiceTextMove(int64_t messageId, bool up, int attempt);
        /// <summary>Telegram's answer to a move's first edit (send thread, in the tap's scope). Never throws (Rule #18 inside).</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="neighborId">The neighbor's message, which the edit was for.</param>
        /// <param name="up">⬆️; false = ⬇️.</param>
        /// <param name="attempt">See _voiceTextMove.</param>
        /// <param name="posts">The messages trade places (only a ⬇️ asks by an edit then): the tapped text is posted again next. False: the
        /// words do, and the tapped message gets the neighbor's next.</param>
        /// <param name="hash">What the edit asked for.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextMoveEdited(int64_t messageId, int64_t neighborId, bool up, int attempt, bool posts, uint32_t hash, const TgResult& r) noexcept;
        /// <summary>
        /// Posts a text AGAIN at the end of the topic, silent, answering its own voice note, with the buttons of its new place: a copy of its
        /// message, so a text the user deleted never comes back (VoiceTextCopySourceGone). The old message goes with the others of the move
        /// (_voiceTextSweep).
        /// </summary>
        /// <param name="messageId">The text's message.</param>
        /// <param name="passedId">A tap's move: the message of the neighbor it goes below. The caller has made both texts `busy`, and their
        /// records trade places with the answer. 0 = a text further down that follows (the list has it in its place already:
        /// FirstVoiceTextToPostAgain): nothing happens when a step has taken it meanwhile.</param>
        /// <param name="up">A tap's ⬆️: `passedId` is the tapped message. False: `messageId` is.</param>
        /// <param name="attempt">See _voiceTextMove.</param>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated (the texts are free again then).</exception>
        void _voiceTextPostAgain(int64_t messageId, int64_t passedId, bool up, int attempt);
        /// <summary>
        /// Telegram's answer to that copy (send thread; a tap's in its scope). Taken → the record has the new message, a tap's two texts trade
        /// places, all of it is saved; then the next text below goes down the same way, or, after the last one, all the old messages go
        /// (_voiceTextSweep). "Message to copy not found" → the user deleted it: the text goes (_voiceTextGoneLocked), and a ⬆️ goes on past
        /// it. Any other refusal → a tap's move did not happen, and its toast says so; a text further down keeps the place the chat shows (a
        /// 400 is the same next time), or is tried again after a rest. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="messageId">The message that was copied.</param>
        /// <param name="passedId">See _voiceTextPostAgain.</param>
        /// <param name="up">See _voiceTextPostAgain.</param>
        /// <param name="attempt">See _voiceTextMove.</param>
        /// <param name="shown">What the new message shows (VoiceTextViewHash); 0 when it is not certain which words the copy took: the tick
        /// edits it then.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextPostedAgain(int64_t messageId, int64_t passedId, bool up, int attempt, uint32_t shown, const TgResult& r) noexcept;
        /// <summary>
        /// 🔗: the tapped text's words go to the end of the text above it, on a new line, by one edit of that one; then the tapped message
        /// leaves (_voiceTextSweep). Poll thread for a tap, the send thread for a retry past a text found deleted.
        /// </summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="attempt">See _voiceTextMove.</param>
        /// <returns>The toast for the plan.</returns>
        /// <exception cref="std::bad_alloc">If the plan, the edit or a log line cannot be allocated.</exception>
        std::wstring _voiceTextMerge(int64_t messageId, int attempt);
        /// <summary>Telegram's answer to a merge's edit (send thread, in the tap's scope). Never throws (Rule #18 inside).</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="aboveId">The message merged into.</param>
        /// <param name="merged">The merged words the edit carried.</param>
        /// <param name="attempt">See _voiceTextMove.</param>
        /// <param name="hash">What the edit asked for.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextMergeEdited(int64_t messageId, int64_t aboveId, const std::wstring& merged, int attempt, uint32_t hash, const TgResult& r) noexcept;
        /// <summary>
        /// Queues a step's edit of one message; its text is busy, so nothing else edits that message meanwhile. Call it with
        /// `_voiceTextShowMtx` held, `_mtx` not. A failure to queue frees both texts and goes on to the caller.
        /// </summary>
        /// <param name="tappedId">The step's other text (freed when the edit cannot be queued).</param>
        /// <param name="editedId">The message to edit.</param>
        /// <param name="view">What it shall show.</param>
        /// <param name="onDone">Told Telegram's answer.</param>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated.</exception>
        void _voiceTextStepEdit(int64_t tappedId, int64_t editedId, const VoiceTextView& view, std::function<void(const TgResult&)> onDone);
        /// <summary>
        /// 📋 of a long text: its message shows it whole, in typewriter letters, for kVoiceTextUnfoldMs or until the next tap. One that no
        /// single message holds is posted whole below, over several messages.
        /// </summary>
        /// <param name="messageId">The tapped message.</param>
        /// <returns>The toast: tap the words.</returns>
        /// <exception cref="std::bad_alloc">If the edit or the pages cannot be allocated.</exception>
        std::wstring _voiceTextCopy(int64_t messageId);
        /// <summary>Puts a question, or the list of its files, under a text in place of its buttons, or takes it away (`ask` None).</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="ask">What to show.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated.</exception>
        std::wstring _voiceTextAsk(int64_t messageId, VoiceTextAsk ask);
        /// <summary>§21.69: a file's ✖ in the list 📎 opened: the file is taken off its text, and the 🤝 off its message, which stays. The list
        /// stays open for the next one while there are files.</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="fileMessageId">The message that brought the file (ParseVoiceTextUnlink).</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated.</exception>
        std::wstring _voiceTextUnlink(int64_t messageId, int64_t fileMessageId);
        /// <summary>The yes to ❌: the text is forgotten and its message deleted (_voiceTextSweep). The voice note stays, and so do the messages of
        /// its files; those of a text that was never sent lose their 🤝.</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the delete cannot be allocated (the text is forgotten all the same, and its message goes later).</exception>
        std::wstring _voiceTextDelete(int64_t messageId);
        /// <summary>↩ / ↪: the words before the last change come back, or the change does.</summary>
        /// <param name="messageId">The tapped message.</param>
        /// <returns>The toast.</returns>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated.</exception>
        std::wstring _voiceTextUndo(int64_t messageId);
        /// <summary>
        /// 🚀: a new thread is opened, the words are posted there as the user's (VoiceTextPromptHtml), and that post becomes the new
        /// session's first prompt in the thread's own wizard (folder, model, window). The text's files go with it (§21.69): the prompt names
        /// their temporary copies, whose download starts now. The text stays and becomes ✅; tapped again, it asks first.
        /// </summary>
        /// <param name="messageId">The tapped message.</param>
        /// <param name="again">The user answered yes to "again?".</param>
        /// <returns>The toast.</returns>
        /// <remarks>The text is busy until its thread stands: a second tap in that moment would open a second session.</remarks>
        /// <exception cref="std::bad_alloc">If the create cannot be allocated.</exception>
        std::wstring _voiceTextSend(int64_t messageId, bool again);
        /// <summary>Telegram's answer to 🚀's createForumTopic (send thread, in the tap's scope): the words are posted there. Never throws (Rule #18 inside).</summary>
        /// <param name="messageId">The text's message.</param>
        /// <param name="prompt">The prompt: the words, and the mentions of the text's files behind them (AddDropMentions).</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextThreadMade(int64_t messageId, const std::wstring& prompt, const TgResult& r) noexcept;
        /// <summary>
        /// Telegram's answer to the words' post in the new thread (send thread, in the tap's scope): the thread holds that message for its
        /// session (_holdForNewThread, on a worker: its picker looks at every folder), and the text turns ✅, knowing that post: a file linked to
        /// the text a moment later still finds it (_linkToSentPrompt). Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="messageId">The text's message.</param>
        /// <param name="threadId">The new thread.</param>
        /// <param name="prompt">The prompt, as _onVoiceTextThreadMade had it.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextPromptPosted(int64_t messageId, int64_t threadId, const std::wstring& prompt, const TgResult& r) noexcept;
        /// <summary>
        /// 📝: a message whose keyboard, below the input box, opens the editor page with the text (VoiceTextSheetUrl). Telegram lets only a
        /// page opened that way answer the bot. One stands at a time.
        /// </summary>
        /// <param name="messageId">The tapped message.</param>
        /// <returns>The toast: where the button is, or that the text is too long for it.</returns>
        /// <exception cref="std::bad_alloc">If the message cannot be allocated.</exception>
        std::wstring _voiceTextSheet(int64_t messageId);
        /// <summary>
        /// The editor page's answer (a web_app_data message, which Telegram puts in the main view): the words go to their text. When they
        /// cannot be used they are posted in the topic, since that service message shows none of them. Poll thread.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <exception cref="std::bad_alloc">If the change cannot be allocated.</exception>
        void _onVoiceTextSheetData(const json::Value& msg);
        /// <summary>Deletes the message that carries the editor's button, and Telegram takes the button away with it.</summary>
        /// <exception cref="std::bad_alloc">If the delete cannot be allocated.</exception>
        void _endVoiceTextSheet();
        /// <summary>
        /// §21.66: a message TYPED in the voice2text topic: an edit that ✏️ began (ReadVoiceTextBoxEdit); /words and /icons; /newsession,
        /// which opens a new session's thread (§21.48); any other command gets VoiceTextHelpHtml. Everything else is WORDS: a text of their
        /// own, or added to the one they reply to (_takeVoiceTextTyped). Poll thread, or the tick handing back a message that waited behind a
        /// voice note.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <exception cref="std::bad_alloc">If the reply cannot be allocated.</exception>
        void _handleVoiceTextMessage(const json::Value& msg, int64_t threadId);
        /// <summary>
        /// The text an edit from the input box is about: the one its marker names, or, when the marker did not survive, the one its words are
        /// clearly most like (ClosestVoiceText); that one can only mean the text as it is now. Takes `_mtx`.
        /// </summary>
        /// <param name="edit">The edit (isEdit).</param>
        /// <returns>The text's note and the words the edit was made from (VoiceTextBase); note 0 when no text is clearly meant.</returns>
        /// <exception cref="std::bad_alloc">If the words cannot be compared.</exception>
        std::pair<int64_t, uint32_t> _voiceTextOfEdit(const VoiceTextBoxEdit& edit) const;
        /// <summary>An edit from the input box: its text is found by the marker, or by its words when the marker did not survive.</summary>
        /// <param name="edit">The edit.</param>
        /// <param name="length">The message's length (one at Telegram's limit was cut in two by the app).</param>
        /// <param name="messageId">The user's message (deleted once its words are used).</param>
        /// <param name="threadId">The voice2text topic: every answer goes there.</param>
        /// <param name="from">Box, or Elsewhere for a message outside the topic (nothing in the topic can quote that one).</param>
        /// <param name="openedThread">The thread that message opened (0 = none): deleted once its words are safe.</param>
        /// <exception cref="std::bad_alloc">If the change or the answer cannot be allocated.</exception>
        void _takeVoiceTextBoxEdit(const VoiceTextBoxEdit& edit, size_t length, int64_t messageId, int64_t threadId, VoiceTextChangeFrom from, int64_t openedThread);
        /// <summary>
        /// §21.66.8: what belongs to the voice2text topic though it was written OUTSIDE it. ✏️ fills the input box of the view it was tapped
        /// in, and the chat's "All" view shows the texts too: what is sent from there opens a thread of its own (§21.48), so the edit would
        /// start a new session with "@bot …" as its prompt. Its marker says whose words it changes, wherever it comes in. /words and /icons
        /// typed in "All" are taken as well. The thread such a message opened is deleted, as /help's is. Poll thread, `_mtx` not held.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <param name="text">Its text.</param>
        /// <param name="threadId">Where it was written (0 = the chat's main view).</param>
        /// <param name="newThread">No session and no dedicated topic owns that thread.</param>
        /// <returns>True when it was taken; false for every other message.</returns>
        /// <exception cref="std::bad_alloc">If the change or an answer cannot be allocated.</exception>
        /// <remarks>Only a WHOLE marker counts here: no app and no user writes one by themselves, while a message that merely starts with the
        /// bot's name may well be the first words of a new session.</remarks>
        bool _takeVoiceTextElsewhere(const json::Value& msg, const std::wstring& text, int64_t threadId, bool newThread);
        /// <summary>/words and /icons: the look of every text's buttons, saved before the first message changes by it. The messages follow by the
        /// tick, the newest first. Any thread, `_mtx` not held.</summary>
        /// <param name="words">Words beside the signs; false = the signs alone.</param>
        void _setVoiceTextButtons(bool words);
        /// <summary>
        /// §21.66: WORDS typed in the voice2text topic, read as a voice note that is transcribed already (the owner, 2026-12-26): no Claude ever
        /// sees them. A plain message is a text of its own, at once, and stays, as a voice note does (_voiceTextPost). A REPLY to a text adds
        /// its words to that text as 🔗 would, and its message goes, since the text says them now (_voiceTextChange, Append). A microphone at
        /// the start is no part of the words (TypedVoiceTextWords); a message that holds nothing else is told so. Poll thread, or the tick
        /// handing back a message that waited behind a voice note.
        /// </summary>
        /// <param name="msg">The message (what it replies to is read from it: _voiceTextRepliedTo).</param>
        /// <param name="typed">Its words, as ParseRemoteCommand read them (Text).</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <remarks>No typed word is ever dropped: a reply whose text is gone, or would grow too long, and one to a message of the bot that is
        /// no text of the list, is a text of its own with the reason under it. Words that reply to a file no text has take it along
        /// (_voiceTextQuotedFile).</remarks>
        /// <exception cref="std::bad_alloc">If the text, the change or an answer cannot be allocated.</exception>
        void _takeVoiceTextTyped(const json::Value& msg, const std::wstring& typed, int64_t threadId);
        /// <summary>
        /// §21.69: FILES sent in the voice2text topic (one message, or a whole album). Sent as a reply to a text they are LINKED to it, and their
        /// caption is added to its words as a typed reply's is; without one, a caption becomes a text of its own that has the files. A caption
        /// that is ✏️'s edit changes the text it was made from. A file with neither is told how to be linked: nothing keeps it. Poll or tick
        /// thread, `_mtx` not held.
        /// </summary>
        /// <param name="messages">The messages, in order (not empty; each knows what it replies to, _voiceTextRepliedTo).</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <remarks>Nothing is downloaded here: Telegram keeps the files, and 🚀 fetches them. The messages themselves are never deleted: the chat
        /// is where the user sees the pictures.</remarks>
        /// <exception cref="std::bad_alloc">If the change, the text or an answer cannot be allocated.</exception>
        void _takeVoiceTextFiles(const std::vector<json::Value>& messages, int64_t threadId);
        /// <summary>
        /// §21.69: the file a message replies to, when that is a message of the user's own that no text has: words that answer a picture sent a
        /// moment ago become a text with it.
        /// </summary>
        /// <param name="msg">The message (its reply_to_message carries the quoted one whole).</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <returns>The file, or nullopt when it quotes none that a bot may download.</returns>
        /// <exception cref="std::bad_alloc">If the record cannot be allocated.</exception>
        std::optional<DropFile> _voiceTextQuotedFile(const json::Value& msg, int64_t threadId) const;
        /// <summary>
        /// The text a message of the topic REPLIES to, by its message, by one it has just left (MessagingState::voiceTextLeaving), or by the
        /// note it came from: its note, which stays the same wherever a move takes the text. For a message that had to wait, the text it
        /// replied to when it came (kVoiceTextRepliedToKey), even if that one is gone by now: the caller tells the user so.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <returns>The text's note; 0 when it replies to no text the bot keeps.</returns>
        int64_t _voiceTextRepliedTo(const json::Value& msg, int64_t threadId);
        /// <summary>
        /// "Say the change": a VOICE NOTE that REPLIES to a text or to the note it came from. Claude changes the text by it
        /// (_runVoiceTextRewrite), one instruction after the other; the note wears ✍ meanwhile and 👌 once the text has changed. (A typed reply
        /// is no instruction: _takeVoiceTextTyped.)
        /// </summary>
        /// <param name="msg">The note's message (what it replies to is read from it: _voiceTextRepliedTo).</param>
        /// <param name="words">What it says: the transcript, and its caption after it.</param>
        /// <param name="threadId">The voice2text topic.</param>
        /// <returns>False when it replies to no text the bot keeps, or says nothing: the caller goes on with it.</returns>
        /// <exception cref="std::bad_alloc">If the job cannot be allocated.</exception>
        bool _takeVoiceTextReply(const json::Value& msg, const std::wstring& words, int64_t threadId);
        /// <summary>Starts the worker that changes texts by their owner's words, when jobs wait and none runs. Never throws (Rule #18 inside).</summary>
        void _pumpVoiceTextRewrites() noexcept;
        /// <summary>One "say the change" that waits for its turn.</summary>
        struct VoiceTextRewrite
        {
            int64_t noteMessageId{ 0 }; // the text, by its note
            std::wstring instruction;
            int64_t messageId{ 0 }; // the user's message
            int64_t threadId{ 0 };
        };
        /// <summary>Changes one text by its owner's words (VoiceBridge::Rewrite; blocks for the model). The worker's thread. Never throws (Rule #18 inside).</summary>
        /// <param name="job">The job.</param>
        void _runVoiceTextRewrite(const VoiceTextRewrite& job) noexcept;
        /// <summary>New words for a text.</summary>
        struct VoiceTextChange
        {
            int64_t noteMessageId{ 0 }; // the text, by its note
            uint32_t base{ 0 }; // the words they were made from (VoiceTextBase); 0 for a typed reply, whose words go to the text's end whatever it says
            std::wstring words;
            int64_t messageId{ 0 }; // the user's message: one change each, so it also names the change while it waits in line
            VoiceTextChangeFrom from{ VoiceTextChangeFrom::Box };
            int64_t openedThread{ 0 }; // Elsewhere: the thread that message opened. It goes only once the words are used or posted: a
                                       // desktop's message lies in it, and while the words wait for a step they are nowhere else
            std::vector<DropFile> files; // Files (§21.69): what is linked to the text; `words` is their caption, `base` 0 unless that is ✏️'s edit
            std::vector<json::Value> messages; // Files: the messages that brought them, for a prompt 🚀 has made of the text already
                                               // (_linkToSentPrompt); empty when one of them could not be taken
        };
        /// <summary>
        /// Gives a text new words (ChangeVoiceTextWords), adds a typed reply's to it (AppendVoiceTextWords), or links files to it
        /// (LinkVoiceTextFiles), and shows them. The message that carried those very words (✏️, 📝, a typed reply) is deleted then: the text says
        /// them now. An instruction ("say the change") stays, with 👌, and so does a file. While a step has the text, the words wait for its end
        /// in line (`_voiceTextChanges`), and later ones for the same text behind them. Words that cannot be used are never dropped in silence:
        /// the topic says why, and shows them when nothing else in the chat does (VoiceTextMessageStays); a typed reply's become a text of their
        /// own. Any thread, `_mtx` not held.
        /// </summary>
        /// <param name="change">The words: new ones, or a copy of ones that wait in line, brought back by the tick (_voiceTextSync).</param>
        /// <exception cref="std::bad_alloc">If the edit or the answer cannot be allocated.</exception>
        void _voiceTextChange(VoiceTextChange change);
        /// <summary>§21.69: how a text stood when files were linked to it (_voiceTextChange, under one lock).</summary>
        struct VoiceTextLinked
        {
            bool known{ false }; // the text was there
            VoiceTextChangeResult result{ VoiceTextChangeResult::MovedOn }; // what LinkVoiceTextFiles said (a known text)
            int64_t threadId{ 0 }; // the voice2text topic
            int64_t textMessageId{ 0 }; // the text's message
            // The prompt 🚀 had made of it BEFORE the files came (VoiceTextWords' members of the same names; 0 = never sent).
            int64_t sentMs{ 0 };
            int64_t sentThreadId{ 0 };
            int64_t sentMessageId{ 0 };
            // The text right AFTER: what it must still be to be called sent again, and the prompt 🚀 would make of it now (a sent one only).
            uint32_t base{ 0 };
            size_t files{ 0 };
            std::wstring prompt;
        };
        /// <summary>
        /// The second half of a change that brought FILES: the text's message shows them (📎), theirs wears 🤝, and the prompt 🚀 has made of the
        /// text already gets them too while it still waits; otherwise the topic says that 🚀 has to be tapped once more. Files that could not be
        /// linked are told why, and their caption becomes a text of its own that has them. Any thread, `_mtx` not held.
        /// </summary>
        /// <param name="change">The change (from == Files).</param>
        /// <param name="was">How its text stood.</param>
        /// <exception cref="std::bad_alloc">If the edit or the answer cannot be allocated.</exception>
        void _voiceTextFilesDone(const VoiceTextChange& change, const VoiceTextLinked& was);
        /// <summary>
        /// §21.69: files linked to a text AFTER its 🚀 go to the prompt 🚀 made of it, while that one still waits: in its thread's wizard, in the
        /// bind that hands it over, or in the queue of the session it started (_dropLink). Any thread, `_mtx` not held.
        /// </summary>
        /// <param name="threadId">The new session's thread (0 = the text was never sent).</param>
        /// <param name="promptMessageId">The message there that shows the sent words.</param>
        /// <param name="messages">The files' messages (none = nothing to do: false).</param>
        /// <param name="html">What that message shows from now on, the files named, while its thread still waits for its session (Telegram HTML).
        /// In a session's queue the prompt's ticket names them.</param>
        /// <returns>True when every file is with the prompt; false when Claude has it already, or its thread is gone.</returns>
        /// <exception cref="std::bad_alloc">If a copy of a message or the edit cannot be allocated.</exception>
        bool _linkToSentPrompt(int64_t threadId, int64_t promptMessageId, const std::vector<json::Value>& messages, const std::wstring& html);
        /// <summary>
        /// §21.66: takes every message that is to leave (MessagingState::voiceTextLeaving: a merged or deleted text's, the old ones of texts
        /// posted again) out of the chat, all of them in one call. The voice notes stay. One past Telegram's 48 hours is emptied instead
        /// (_voiceTextEmpty). ⚠ The caller has put them on the list and SAVED the state: the records must not name a message that is gone.
        /// Queued in the caller's tap scope. Any thread, `_mtx` not held.
        /// </summary>
        /// <exception cref="std::bad_alloc">If a call cannot be allocated (the next tick asks again).</exception>
        void _voiceTextSweep();
        /// <summary>Asks Telegram to delete messages: one by deleteMessage, more by one deleteMessages.</summary>
        /// <param name="messageIds">The messages (at most kDeleteMessagesMaxIds; none = nothing happens).</param>
        /// <exception cref="std::bad_alloc">If the call cannot be allocated.</exception>
        void _voiceTextTakeAway(std::vector<int64_t> messageIds);
        /// <summary>
        /// Telegram's answer to that delete (send thread). Gone, or gone already → off the list. Several refused together → asked for one by one,
        /// since one that may not be deleted refuses them all. One refused → it is emptied. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="messageIds">The messages the call named.</param>
        /// <param name="r">Telegram's answer.</param>
        void _onVoiceTextTakenAway(const std::vector<int64_t>& messageIds, const TgResult& r) noexcept;
        /// <summary>A message that should leave and that a bot cannot delete: its words and its buttons go, and a short line says why it is empty
        /// (VoiceTextLeftHtml). That is the last thing done about it, whatever Telegram answers.</summary>
        /// <param name="messageId">The message.</param>
        /// <exception cref="std::bad_alloc">If the edit cannot be allocated.</exception>
        void _voiceTextEmpty(int64_t messageId);
        /// <summary>Messages have left the chat: off the list.</summary>
        /// <param name="messageIds">The messages.</param>
        void _voiceTextLeft(const std::vector<int64_t>& messageIds) noexcept;
        /// <summary>
        /// §21.66: sets `text` as the toast of every tap the calling thread's scope holds (TapAnswer::SetToast) — how an edit's answer,
        /// on the send thread, tells the tapped button what happened. Nothing outside a scope. Never throws.
        /// </summary>
        /// <param name="text">The toast.</param>
        void _toastScopeTaps(const std::wstring& text) noexcept;
        /// <summary>
        /// The transcriber of this bot run, made and set up now when there is none yet (§21.43: the app layer may set its factory after the
        /// bot started, so the first use makes it). Takes `_voiceMtx`.
        /// </summary>
        /// <returns>The transcriber; null while the bot stops, or in a build that has none.</returns>
        /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
        std::shared_ptr<Voice::VoiceBridge> _voiceBridgeNow();

        /// <summary>§21.66, tick thread: a refused or unanswered create of the voice2text topic is tried again only from this time on.</summary>
        int64_t _voiceTextCreateRetryAtMs{ 0 };
        /// <summary>§21.66, tick thread: the start's check of an existing voice2text topic is tried again only from this time on.</summary>
        int64_t _voiceTextCheckRetryAtMs{ 0 };
        /// <summary>
        /// §21.66, under `_mtx`: the texts are next compared with what they show at this time — 0 after a change (_voiceTextTouchLocked),
        /// else when the next question or unfolded text ends (INT64_MAX = nothing to wait for).
        /// </summary>
        int64_t _voiceTextLookAtMs{ 0 };
        /// <summary>§21.66, under `_mtx`: the tick posts and edits no text before this time, set by a refusal that says nothing about the message
        /// itself (kVoiceTextRestMs). Every start sets it back to 0.</summary>
        int64_t _voiceTextRestUntilMs{ 0 };
        /// <summary>§21.66, under `_mtx`: the LINE of new words for texts that a step had when they came, in the order they came in; the tick
        /// brings them back (_voiceTextSync), and _voiceTextChange takes each out in the very lock that uses it, so nothing gets ahead of it. In
        /// memory only: a stop in that second loses them, and the user's message is still in the chat.</summary>
        std::vector<VoiceTextChange> _voiceTextChanges;
        /// <summary>
        /// §21.66: held while one text's view is worked out AND its edit queued. Two threads that did that side by side could queue the older
        /// view last, and it would replace the newer one (one outbox key per message). Taken before `_stateSaveMtx` (a save may come first) and
        /// `_mtx`, never under either.
        /// </summary>
        std::mutex _voiceTextShowMtx;
        /// <summary>§21.66: guards the two members below. A LEAF lock.</summary>
        std::mutex _voiceTextRewriteMtx;
        std::deque<VoiceTextRewrite> _voiceTextRewrites; // the "say the change" jobs, in order
        bool _voiceTextRewriting{ false }; // their worker runs
        /// <summary>
        /// §21.66: the bot's INLINE MODE is on (getMe's supports_inline_queries), so ✏️ cannot fill the input box (VoiceTextLook::inputBox).
        /// Written by the tick's getMe, read wherever a view is built.
        /// </summary>
        std::atomic<bool> _botInlineMode{ false };
        /// <summary>
        /// §21.66, tick thread: this bot start has checked the voice2text topic the state names (it is there), or made it — no more
        /// checks until the next start (_start clears it).
        /// </summary>
        bool _voiceTextChecked{ false };
        /// <summary>
        /// §21.66, tick thread: how many "message thread not found" answers the start's check got in a row — the second, at least
        /// kVoiceTextGoneProbeGapMs after the first, forgets the topic. Any other answer, and every start, sets it back to 0.
        /// </summary>
        int _voiceTextGoneAnswers{ 0 };
        /// <summary>
        /// §21.66, tick thread: Telegram refused the 🎤 icon in this run (TopicIconRefused), so the topic is made — and checked —
        /// without one until the next start, which tries again. Separate from the state icons' and the Search topic's refusals: a
        /// refusal of one id says nothing about the others.
        /// </summary>
        bool _voiceTextIconRefused{ false };
        /// <summary>
        /// §21.65: may a note that arrives now get a slot — is a NOTE PROMPT (§21.59) open for this session in this thread? Read
        /// without side effects (the prompt's own reading, _takeNoteText, claims it). Takes `_notesMtx` (a leaf).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="threadId">The thread the note came in.</param>
        /// <returns>True when a note prompt waits there.</returns>
        bool _noteWindowOpenIn(const std::wstring& sessionId, int64_t threadId) const;
        /// <summary>
        /// §21.65: may a note that arrives now get a slot — is a QUESTION CARD (§21.30) open for this session? Read without side
        /// effects (the card's own reading, _takeQuestionText, takes a message). Takes `_mtx`.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>True when the session has an open card.</returns>
        bool _questionCardOpenFor(const std::wstring& sessionId) const;

        // ===== §21.32.4: the Telegram FILE LINKS (Messaging.Files.cpp) =====================================================

        /// <summary>
        /// Apply: takes the FILE LINKS settings (mode, station, port, the LAN pick, the hosted base, the excluded folders) and,
        /// while the bot runs, starts, stops or moves the server to match. Any thread. Never throws (Rule #18 inside).
        /// </summary>
        /// <param name="settings">The settings being applied.</param>
        void _filesApply(const AppSettings& settings) noexcept;
        /// <summary>
        /// _start: reads the linked set (filelinks.json) and, with file links on, the install's secret (made on first use) and
        /// starts the server. Called before the threads start. Never throws: a failure leaves file links off for this run, with
        /// the reason in the cog's status line and hooks.log.
        /// </summary>
        void _filesStart() noexcept;
        /// <summary>Stop, after the threads are joined: stops the server and saves the linked set. Never throws.</summary>
        void _filesStop() noexcept;
        /// <summary>
        /// The tick: saves the linked set when it changed (at most every 10 s), prunes expired links hourly, and logs one summary
        /// line of the links made every 10 minutes. Tick thread. Never throws.
        /// </summary>
        /// <param name="nowMs">Now (unix ms).</param>
        void _filesTick(int64_t nowMs) noexcept;
        /// <summary>
        /// Rewrites the file links in Claude's own text (Text and Plan items; never the user's prompts, which the mirror matches
        /// against the queue) before the mirror or the history replay renders them: each file:/// link to an existing, linkable
        /// file gets its download link, and the file joins the session's linked set. A no-op with file links off. Never throws:
        /// a failure keeps the items as they were (Claude's original links).
        /// </summary>
        /// <param name="sessionId">The items' session.</param>
        /// <param name="items">The items, rewritten in place.</param>
        void _filesRewriteItems(const std::wstring& sessionId, std::vector<TopicItem>& items) noexcept;
        /// <summary>
        /// The download link of one file for one session, or nothing when it may not be linked (missing, a folder, a secret, an
        /// excluded folder, not a drive path). Adds the file to the session's linked set (or refreshes its time).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="winPath">The file.</param>
        /// <param name="base">The links' base ("https://example.com" or a LAN URL).</param>
        /// <returns>The URL, or nullopt to keep the original link.</returns>
        /// <exception cref="std::bad_alloc">If the strings or the store cannot grow.</exception>
        std::optional<std::wstring> _filesLinkFor(const std::wstring& sessionId, const std::wstring& winPath, const std::wstring& base);
        /// <summary>
        /// The server's authorizer (a connection thread): 200 for a request whose key is one of this install's session keys and
        /// whose path that session linked (not expired, still linkable); 404 with the reason otherwise. Never throws.
        /// </summary>
        /// <param name="target">The parsed request.</param>
        /// <returns>The decision.</returns>
        FileServeDecision _filesAuthorize(const FileLinkTarget& target) noexcept;
        /// <summary>
        /// Starts, stops or restarts the server so it matches the settings (on with a mode, on its port) while the bot is up
        /// (`_filesBotUp`); reads the install's secret first when it is not read yet. A port that cannot be bound, or a secret
        /// Credential Manager refuses, leaves the server off with the reason in the status line (tried again by the tick a minute
        /// later). Serialized by `_filesLifeMtx`; a server is stopped OUTSIDE `_filesMtx` (its connection threads take that lock).
        /// Never throws.
        /// </summary>
        void _filesReconcileServer() noexcept;
        /// <summary>
        /// /download &lt;path&gt; in a session's topic: the file (absolute, or relative to the session's folder) answered with its
        /// download link — through the same checks as a rewritten link, the file added to the linked set — and a "📤 Send as
        /// file" button that uploads it from the PC (at most 50 MB, any type). Poll thread.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="s">Its snapshot (the folder a relative path is resolved in).</param>
        /// <param name="args">What followed /download.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="replyTo">The /download message (the answer quotes it; 0 = none).</param>
        /// <returns>The outcome word for the [nav] line ("ok", "refused:...", "usage").</returns>
        /// <exception cref="std::bad_alloc">If the reply cannot be built.</exception>
        std::wstring _filesDownloadCommand(const std::wstring& sessionId, const SessionInfo& s, const std::wstring& args, int64_t threadId, int64_t replyTo);
        /// <summary>
        /// A "📤 Send as file" tap ("dl:&lt;offer&gt;"): reads the offered file again (still there, still linkable, at most 50 MB)
        /// and sends it as a document into the topic. Poll thread.
        /// </summary>
        /// <param name="data">The callback data.</param>
        /// <param name="threadId">The topic the button sits in.</param>
        /// <returns>The tap's toast.</returns>
        /// <exception cref="std::bad_alloc">If the file or the texts cannot be held.</exception>
        std::wstring _filesOnTap(const std::wstring& data, int64_t threadId);
        /// <summary>
        /// A session's key, computed once per station and secret and mapped back to the session (the authorizer's lookup). The
        /// caller holds `_filesMtx` and has checked `_filesSecretReady`.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The 64-hex key.</returns>
        /// <exception cref="std::bad_alloc">If the maps cannot grow.</exception>
        std::string _filesHashForLocked(const std::wstring& sessionId);
        /// <summary>
        /// Forgets every computed key and computes one for each session of the linked set — after the station or the secret
        /// changed, and after the set was read or pruned — so the authorizer knows every session that has a live link, also the
        /// ones no message of this run linked yet. The caller holds `_filesMtx`; a no-op until the secret is read.
        /// </summary>
        /// <exception cref="std::bad_alloc">If the maps cannot grow (they are then partial: a link of a session missing from them
        /// answers 404 until its next link or the next rehash).</exception>
        void _filesRehashLocked();
        /// <summary>Writes filelinks.json when the linked set changed (or always, when forced). Never throws.</summary>
        /// <param name="force">True at Stop: write whatever changed, without the 10 s gap.</param>
        void _filesSaveStore(bool force) noexcept;

        /// <summary>
        /// _start: forgets the last run's cards (their buttons answer "no longer open here") and becomes the question registry's
        /// ACCEPTOR. Called before the threads start, while `_running` is still false — the acceptor refuses until the bot runs.
        /// </summary>
        /// <exception cref="std::bad_alloc">If the acceptor cannot be stored (the caller's catch logs it; questions then stay with the PC).</exception>
        void _questionsStart();
        /// <summary>
        /// Stop, after the threads are joined: drops the acceptor and RELEASES every open request — while the bot is off nothing
        /// can show or answer a question, so the PC keeps each dialog (the helper prints nothing and ends). Never throws.
        /// </summary>
        void _questionsStop() noexcept;
        /// <summary>
        /// The acceptor (an ask worker thread): a question is taken while the bot runs with topics on, from a live Claude session
        /// the registry knows (only those can have a topic). Never throws: anything unexpected refuses, and the PC answers.
        /// </summary>
        /// <param name="sessionId">The hook payload's session_id.</param>
        /// <returns>True to take the question.</returns>
        bool _acceptsAsk(const std::wstring& sessionId) const noexcept;
        /// <summary>
        /// The tick's question pass, after the per-topic mirror pass: every new request becomes a card in its session's topic (one
        /// whose session has no topic is waited for kAskNoTopicReleaseMs, then released); every card's watch reads its dialog's
        /// result, and the card follows its request (gone at the PC), its topic (made again: the card is posted anew), and its
        /// confirmation clock; finished cards are forgotten kAskCardKeepMs after their outcome; the plain questions whose wait
        /// ended are posted show-only. Tick thread. Never throws (Rule #18 inside: the next tick tries again).
        /// </summary>
        void _questionsTick() noexcept;
        /// <summary>
        /// Makes the card of a new request and posts it: it takes over a plain question of the same session and content (its
        /// sound and tool_use id), else takes the sound from the session's mirror and marks the mirror as waiting for an answer, so
        /// the NeedsApproval edge that follows rings nothing more (§21.6). Tick thread.
        /// </summary>
        /// <param name="entry">The request as the registry shows it.</param>
        /// <param name="req">The parsed request (ParseAskRequestLine; at least one question).</param>
        /// <param name="threadId">The session's topic.</param>
        /// <exception cref="std::bad_alloc">If the card cannot be stored.</exception>
        void _openQuestionCard(const AskEntryInfo& entry, AskRequest req, int64_t threadId);
        /// <summary>
        /// One card's turn in the tick: its watch (the transcript read since the last turn: the dialog's tool_use id and its result),
        /// its request's state (gone at the PC before an answer from here; a write that failed), its session's end (no longer live:
        /// the hook is released at once), its confirmation clock (kAskConfirmTimeoutMs), its topic (made again, or gone), and a
        /// refused post tried again. Tick thread.
        /// </summary>
        /// <param name="key">The card's key.</param>
        /// <param name="entry">Its request in this tick's registry snapshot (null = not in the registry any more).</param>
        /// <param name="now">The tick's clock (WallMs).</param>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        void _tickQuestionCard(const std::wstring& key, const AskEntryInfo* entry, int64_t now);
        /// <summary>
        /// Applies the dialog's RESULT to a card (the watch's, or the mirror's answer item — whichever reads it first; the second
        /// finds `resultSeen`): an open card becomes "answered at the PC" (with the answer) or "closed at the PC", and its hook is
        /// released; a card whose phone answer was on its way is confirmed (or, for an error, closed: Claude Code did not take
        /// it); a card closed on the request's side learns that the PC answered it. Call with `_mtx` held.
        /// </summary>
        /// <param name="c">The card.</param>
        /// <param name="result">Answered, Rejected, or TimedOut (Claude Code's own idle timeout resolved the dialog: the card says
        /// nobody answered in time, with what was selected before it, and releases the hook).</param>
        /// <param name="answerText">The answer as the transcript recorded it (the mirror's answer item text; "" when none).</param>
        /// <param name="now">The clock.</param>
        /// <param name="fx">Out: the release, the edit and the log line it wants.</param>
        /// <param name="timeoutMs">TimedOut: Claude Code's idle timeout (`afkTimeoutMs`), shown on the card; 0 otherwise.</param>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        static void _applyQuestionResultLocked(QuestionCard& c, QuestionResult result, const std::wstring& answerText, int64_t now, QuestionEffects& fx, int64_t timeoutMs = 0);
        /// <summary>
        /// Prepares the phone's ANSWER of a card for the hook: the answers and annotations composed as the PC composes them, the
        /// allow decision built, the card in Sending. An answer past Claude Code's bounds is refused (the toast says so) and the card
        /// stays open. Call with `_mtx` held.
        /// </summary>
        /// <param name="c">The card.</param>
        /// <param name="now">The clock.</param>
        /// <param name="fx">Out: the decision, the edit, the log and nav lines, the write prompt to delete.</param>
        /// <param name="toast">Out: the tap's toast (or the reply to a typed answer).</param>
        /// <exception cref="std::bad_alloc">If the decision cannot be built.</exception>
        static void _prepareQuestionAnswerLocked(QuestionCard& c, int64_t now, QuestionEffects& fx, std::wstring& toast);
        /// <summary>Under `_mtx`: the card with this key, or null. The pointer dies with the lock (the vector may move).</summary>
        /// <param name="key">The card's key.</param>
        /// <returns>The card, or null.</returns>
        QuestionCard* _findQuestionCardLocked(std::wstring_view key);
        /// <summary>
        /// The mirror met a QUESTION item (Messaging.cpp _applyItems, tick thread). A card of the session that shows the same
        /// questions takes it (its tool_use id recorded); else, with a question registry, it waits as a PlainQuestion for its hook's
        /// request. Either way the caller only closes the turn's work log — nothing is posted now.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="it">The question item (its text is the questions' signature, its toolUseId the dialog's).</param>
        /// <param name="html">The show-only message, posted if no hook offers the question within kAskPairWaitMs.</param>
        /// <param name="sound">The show-only message rings (the turn's one "needs you" sound).</param>
        /// <param name="replyRef">The turn's prompt (the message replies to it).</param>
        /// <returns>True when a card shows it or it waits for one; false without a question registry (the m5 harness): the caller
        /// posts the question at once, as before §21.30.</returns>
        /// <exception cref="std::bad_alloc">If the plain question cannot be stored.</exception>
        bool _noteTranscriptQuestion(const std::wstring& sessionId, const TopicItem& it, const std::wstring& html, bool sound, const std::shared_ptr<PromptRef>& replyRef);
        /// <summary>
        /// The mirror met a TOOL RESULT (an answer item, or a plain result) of a dialog (tick thread): a card with that tool_use id
        /// takes it as its result (_applyQuestionResultLocked) and shows the answer itself; a plain question of that tool_use that
        /// still waits for its hook is posted NOW, so it lands above the answer line that follows. Cheap for every other tool's result.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="toolUseId">The result's tool_use id.</param>
        /// <param name="answerText">The answer as the item carries it ("" for a plain result).</param>
        /// <param name="result">Answered, Rejected, or TimedOut (the item's `afkTimeoutMs`: Claude Code's own idle timeout).</param>
        /// <param name="timeoutMs">TimedOut: the idle timeout in ms (the card shows it); 0 otherwise.</param>
        /// <returns>True when a posted card shows this result: the mirror then posts no "You ↩ answer" line.</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        bool _onTranscriptAnswer(const std::wstring& sessionId, const std::wstring& toolUseId, const std::wstring& answerText, QuestionResult result, int64_t timeoutMs = 0);
        /// <summary>
        /// A question card's button ("q:&lt;card&gt;:&lt;verb&gt;[:&lt;arg&gt;]", _handleCallback, inside the tap's scope): an option (single-select
        /// answers it — a card of one question SENDS at once, as the PC's Enter does; on a card of several the next unanswered tab,
        /// or the review, comes next — multi-select toggles it), ✍️ write my own answer or 📝 a note (a ForceReply prompt opens the
        /// phone's keyboard), the note removed or sent alone, ✅ Done, a TAB (a question, or the review: "Review your answers", the
        /// PC's Submit tab; ◀ / ▶ of an earlier keyboard move one tab), 📨 Submit answers, 💬 Chat about this (the PC's rejection
        /// with its clarify request), ✖️ Cancel (asked to confirm, then the PC's Esc: the turn ends), 🖼 the previews as a picture,
        /// and the "what is this message?" question's three buttons (my answer / note, 💬 a reply instead of answering — Claude
        /// Code's `response` — or the next prompt). A button of a card this run does not know answers "no longer open here" and
        /// loses its keyboard. Poll thread.
        /// </summary>
        /// <param name="data">The callback data.</param>
        /// <param name="threadId">The topic the button sits in.</param>
        /// <param name="messageId">The message the button sits on (the card, or an "answer or next prompt?" question).</param>
        /// <returns>The tap's toast ("" = none).</returns>
        /// <exception cref="std::bad_alloc">If a text, the decision or an outbox item cannot be allocated.</exception>
        std::wstring _onQuestionTap(const std::wstring& data, int64_t threadId, int64_t messageId);
        /// <summary>
        /// A typed message in a session's topic while its question card is open (_handleTopicMessage, poll thread): a /command is
        /// not the card's; a message written after ✍️ / 📝 or as a reply to the card (or its write prompt) is TAKEN — the user's own
        /// answer (one question: sent at once, as the PC's "Type something." + Enter) or the note, for the tab's question (on the
        /// review: the first one without an answer) — with a 👌 on it; any other message, and a reply when no question is left to
        /// take it, is HELD and asked about: my answer (note), a reply to Claude instead of answering, or the next prompt?
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The Telegram message.</param>
        /// <param name="threadId">The topic.</param>
        /// <returns>True when the card took or held it (the caller does nothing more); false: the topic's usual handling.</returns>
        /// <exception cref="std::bad_alloc">If a text, the decision or an outbox item cannot be allocated.</exception>
        bool _takeQuestionText(const std::wstring& sessionId, const json::Value& msg, int64_t threadId);
        /// <summary>An EDIT of a message the "answer or next prompt?" question holds (poll thread): its new text replaces the held one.</summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The edited message.</param>
        /// <returns>True when a card held it.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be copied.</exception>
        bool _questionTextEdited(const std::wstring& sessionId, const json::Value& msg);
        /// <summary>
        /// Carries out a change outside `_mtx`: the decision to the hook (refused when the PC was first: the card then says so),
        /// a release, the transient deletes, the 👌, the card's post or edit, the ForceReply prompt, the log and nav lines.
        /// </summary>
        /// <param name="fx">What to do.</param>
        /// <returns>False when a decision was refused because the request was no longer open (the PC answered or closed it first).</returns>
        /// <exception cref="std::bad_alloc">If an outbox item or a line cannot be allocated.</exception>
        bool _applyQuestionEffects(QuestionEffects fx);
        /// <summary>
        /// Posts a card's message (its first post rings when `sound`, and replies to the turn's prompt); its answer records the
        /// message id and queues the edit that catches up with any change made while the post was on its way. A refused post is
        /// tried again by the tick while the card is open. Nothing while a post is in flight.
        /// </summary>
        /// <param name="key">The card's key.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _postQuestionCard(const std::wstring& key);
        /// <summary>
        /// Queues the edit of a card's message (one per card in the outbox: "qcard:&lt;key&gt;" replaces a queued one). The text is
        /// rendered AGAIN right before the call (the item's beforeSend), so the edit always shows the card's latest state however
        /// many changes came while it waited; its answer queues one more edit when a change came after that render. Nothing for a
        /// card whose message is not known (its post's answer catches up instead).
        /// §21.30 "Your words in full": a final outcome whose words do not fit the card (BuildAskCardText's `more`) gets them in
        /// continuation messages. They are posted here, silently, quoting the card, once per distinct set of pages
        /// (QuestionCard::morePostedHash), and the card ends in "⤵️ continued below".
        /// </summary>
        /// <param name="key">The card's key.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _queueQuestionCardEdit(const std::wstring& key);
        /// <summary>
        /// Posts the ForceReply prompt of ✍️ / 📝 (silent, outside the sticky card's clock): Telegram opens the phone's keyboard
        /// as a reply to it, with a placeholder. One per card at a time; deleted when the text came, or the writing was cancelled.
        /// </summary>
        /// <param name="key">The card's key.</param>
        /// <param name="target">Answer or Note.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _postQuestionWritePrompt(const std::wstring& key, AskTextTarget target);
        /// <summary>
        /// Deletes one of the bot's own transient messages (a write prompt, an "answer or next prompt?" question) — at the answers'
        /// priority, since a tapped button that asked for it waits for it (§21.28). A refusal is logged only.
        /// </summary>
        /// <param name="messageId">The message (0 or less = nothing).</param>
        /// <exception cref="std::bad_alloc">If the outbox item cannot be allocated.</exception>
        void _deleteQuestionMessage(int64_t messageId);
        /// <summary>
        /// Posts a plain question show-only into its session's CURRENT topic (a recreation may have made it anew meanwhile); none
        /// when the session has no topic any more.
        /// </summary>
        /// <param name="p">The plain question.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _postPlainQuestion(const PlainQuestion& p);
        /// <summary>
        /// 🖼: draws the card's current question's previews (BuildAskPreviewSheet) into a PICTURE on a worker thread of its own and
        /// sends it to the topic as a photo — box drawing and ASCII mockups survive a phone's narrow screen there. One picture per
        /// card at a time, and the screen pictures' shared bound (kAskPictureMaxRenders). The tapped button stays busy until the
        /// photo is in (the worker carries the tap's holds, §21.28). Poll thread.
        /// </summary>
        /// <param name="key">The card's key.</param>
        /// <returns>The tap's toast ("" when the drawing started).</returns>
        /// <exception cref="std::bad_alloc">If the sheet cannot be built.</exception>
        std::wstring _startQuestionPicture(const std::wstring& key);

        /// <summary>The process's question registry (SetAskRegistry; null in the m5 harness). Under `_mtx`; never called with `_mtx` held.</summary>
        std::shared_ptr<AskRegistry> _asks;
        /// <summary>The question cards of this run, oldest first (at most kAskMaxCards). Under `_mtx`.</summary>
        std::vector<QuestionCard> _questionCards;
        /// <summary>The questions the mirror met that wait for their hook's request (kAskPairWaitMs). Under `_mtx`.</summary>
        std::vector<PlainQuestion> _plainQuestions;
        /// <summary>The requests already turned into a card or released by the tick: never a second card for one. Under `_mtx`.</summary>
        std::unordered_set<uint64_t> _asksTaken;

        // ----- §21.34: a LOCAL command's dialog answered from Telegram — /add-dir's menu (Messaging.Menus.cpp; the pure half is
        //       TuiMenus.h) -----

        /// <summary>
        /// One /add-dir a topic queued (_queueRemotePrompt), WATCHED from its queueing to its result. The command runs inside
        /// Claude Code and records nothing until it is done, so the watch has three readers: the registry (the prompt's delivery),
        /// the screen (the dialog, read by the hosting window — kMenuScreenAction — once the prompt was delivered), and the
        /// transcript from where it stood at the queueing (the echo and the result Claude Code writes once the command ran). A
        /// dialog found becomes the MENU CARD (its options as buttons, the countdown of the user's rule: the default is pressed by
        /// itself kTuiMenuAutoAnswerMs after the dialog was seen); a result without a dialog becomes a reply to the user's
        /// message. Under `_mtx`; never two for one prompt.
        /// </summary>
        struct MenuWatch
        {
            std::wstring key; // the card's callback key ([0-9a-z]{10}, random): a button of another card, or of an earlier run, never acts on this one
            std::wstring sessionId;
            std::wstring promptId; // the queued prompt: its delivery (Sent, injected) and its echo are read in the registry
            std::wstring promptText; // what was queued ("/add-dir <path>"): the transcript's echo is matched against it
            std::wstring args; // the path as the user typed it
            int64_t messageId{ 0 }; // the user's /add-dir message: the card and the replies answer it (0 = §21.25.9's own command: no quote)
            int64_t threadId{ 0 }; // the topic (re-read at each post: a recreated topic has a new thread)
            int64_t createdMs{ 0 };
            // §21.25.9: the option chosen BEFORE the dialog opened — a new thread's ➕ message (1 for this session, 2 remember it).
            // The dialog is then answered with it the moment it is seen (the card is posted silent, already Answering, with no
            // buttons and no clock); 0 = none, the card asks and the 60 s default runs (§21.34).
            int preset{ 0 };
            // The transcript reader (ReadMenuTranscript, outside `_mtx`).
            std::wstring transcriptPath; // "" until it resolves (a session's first command can come before its transcript)
            int64_t offset{ 0 }; // where the reader goes on: the transcript's size at the queueing, then after each complete line read
            int64_t lastReadMs{ 0 };
            bool echoSeen{ false }; // the command's echo was read; its result is the next result line
            int64_t echoTsMs{ 0 }; // the echo line's time (the outcome's time on the card)
            // The dialog (the screen reads).
            bool menuSeen{ false }; // the dialog was found: the card exists (model) and the clock runs
            int probes{ 0 }; // screen reads asked for (at most kMenuProbeMax)
            bool probeInFlight{ false };
            int64_t probeSentMs{ 0 };
            uint64_t probeSerial{ 0 }; // a reply of an older read (one that timed out) is ignored
            bool unreadableNoted{ false }; // the "a dialog this Agentmaster cannot read" note went (once)
            int64_t notStartedSinceMs{ 0 }; // when the tab was first seen without its claude while the card was open (0 = running)
            // The card.
            AddDirCardModel model;
            int64_t cardMessageId{ 0 }; // 0 = not posted (or refused, or deleted), -1 = its post is in flight
            int64_t postFailedMs{ 0 }; // when the last post was refused (an open card posts again kMenuRepostAfterFailureMs later)
            uint64_t version{ 1 }; // bumped by every change of what the card shows
            uint64_t sendingVersion{ 0 }; // the version the edit on its way rendered (its beforeSend)
            uint64_t shownVersion{ 0 }; // the version Telegram last took: a newer one wants another edit
            // The press (kMenuAnswerAction).
            bool pressInFlight{ false };
            int64_t pressSentMs{ 0 };
            uint64_t pressSerial{ 0 };
            int pressAttempts{ 0 }; // presses that counted (at most kMenuPressMaxAttempts; a BUSY answer gives its attempt back)
            MenuAnswerResult lastPress{ MenuAnswerResult::Failed }; // the window's last reply (meaningful once pressSerial > 0)
            int64_t lastPressMs{ 0 }; // when it came (or when its wait ran out)
            int64_t busySinceMs{ 0 }; // the first of an unbroken run of BUSY answers (0 = the last answer was not busy)
            int64_t finishedMs{ 0 }; // when the watch's work ended (a result, a reply, a close); forgotten kMenuWatchKeepMs later
        };

        /// <summary>
        /// _queueRemotePrompt, right after a "/add-dir &lt;path&gt;" went into the queue: starts its watch, with the transcript's size NOW
        /// as the reader's start (a dialog-free command's result can land within milliseconds of the delivery, before any tick).
        /// At most kMenuMaxWatches open watches (the oldest open one is dropped beyond it, logged). Poll thread.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="promptId">The queued prompt.</param>
        /// <param name="promptText">Its text.</param>
        /// <param name="args">The path as typed (ParseAddDirCommandText).</param>
        /// <param name="messageId">The user's message (0 = a command the service wrote: §21.25.9's extra folders).</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="preset">§21.25.9: the dialog's option chosen in advance (1 or 2; MenuWatch::preset), pressed as soon as the
        /// dialog shows; 0 (the default) = the card asks, with its 60 s default. Any other value is taken as 0.</param>
        /// <exception cref="std::bad_alloc">If the watch cannot be stored (the caller's guard logs it; the command still goes, unwatched).</exception>
        void _watchAddDir(const std::wstring& sessionId, const std::wstring& promptId, const std::wstring& promptText, const std::wstring& args, int64_t messageId, int64_t threadId, int preset = 0);
        /// <summary>
        /// The tick's pass over the menu watches (after _questionsTick): each open watch is advanced (_tickMenuWatch), and finished
        /// ones are forgotten kMenuWatchKeepMs after their end. Tick thread. Never throws (Rule #18: a failure is logged, and the next
        /// tick runs the pass again).
        /// </summary>
        void _menusTick() noexcept;
        /// <summary>
        /// One watch's step: reads the prompt's delivery in the registry and the transcript past the watch's offset (both outside
        /// `_mtx`), then decides under it — the result (the card's outcome, or a reply when no dialog was shown), the session's end,
        /// a screen read for the dialog, the clock's default press, a press to repeat — and carries out what it decided outside the
        /// lock. Tick thread.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <param name="now">The tick's wall clock.</param>
        /// <exception cref="std::bad_alloc">If a copy or a message cannot be allocated (the pass's guard logs it).</exception>
        void _tickMenuWatch(const std::wstring& key, int64_t now);
        /// <summary>
        /// A screen read's reply (the hosting window's UI thread): the dialog of the watched command found on it (ParseAddDirMenuScreen,
        /// and its path the command's — AddDirMenuBelongsTo) opens the card: phase Open, the clock started, the card posted.
        /// §21.25.9: a watch with a PRESET answers at once instead — the card goes up silent and already Answering (pressed by the
        /// wizard's choice), and the window is asked to press it. A reply of an older read is ignored.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <param name="serial">The read's serial (MenuWatch::probeSerial when it was asked for).</param>
        /// <param name="screen">The terminal's last rows ("" for a dormant tab).</param>
        /// <exception cref="std::bad_alloc">If the parse or the card cannot be allocated (the window's action guard logs it).</exception>
        void _onMenuScreen(const std::wstring& key, uint64_t serial, const std::wstring& screen);
        /// <summary>
        /// Asks the hosting window to press the card's chosen option (MenuWatch::model.pressed): kMenuAnswerAction with the card's
        /// path, so the window presses only into that very dialog. `taps` (a tapped option's holds, §21.28) go with the reply, so the
        /// tapped button stays busy until the window answered. Without a session-action hook (the m5 harness) the press fails at once.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <param name="taps">The holds of the tap that chose the option (empty for the clock's press).</param>
        /// <exception cref="std::bad_alloc">If the request cannot be allocated.</exception>
        void _pressMenuOption(const std::wstring& key, std::vector<TapHoldRef> taps);
        /// <summary>
        /// The window's reply to a press (MenuAnswerResultWord): recorded for the tick, which waits for the transcript's result after a
        /// press, repeats a press that found the box busy or failed, and closes the card when the dialog went away with no result.
        /// A reply of an older press is ignored. The hosting window's UI thread.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <param name="serial">The press's serial.</param>
        /// <param name="reply">The window's word.</param>
        /// <exception cref="std::bad_alloc">If the log line cannot be built.</exception>
        void _onMenuPressed(const std::wstring& key, uint64_t serial, const std::wstring& reply);
        /// <summary>
        /// A menu card's button ("tm:&lt;key&gt;:&lt;digit&gt;", _handleCallback, inside the tap's scope): an Open card turns Answering with
        /// the tapped option and asks the window to press it; any other card says what became of the dialog. A button of a card this
        /// run does not know (an earlier run's) loses its keyboard. Poll thread.
        /// </summary>
        /// <param name="data">The callback data.</param>
        /// <param name="messageId">The message the button sits on.</param>
        /// <returns>The tap's toast ("" for none).</returns>
        /// <exception cref="std::bad_alloc">If the toast or an outbox item cannot be allocated.</exception>
        std::wstring _onMenuTap(const std::wstring& data, int64_t messageId);
        /// <summary>
        /// Posts the card in the watch's CURRENT topic as a reply to the user's /add-dir message, with sound (a dialog that answers
        /// itself in a minute is a "needs you" moment) — silent for a §21.25.9 preset, which needs nobody — at an answer's priority.
        /// A post Telegram refuses is tried again kMenuRepostAfterFailureMs later while the card is open; a change made while the
        /// post was on its way is edited in after.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _postMenuCard(const std::wstring& key);
        /// <summary>
        /// Edits the card to what it shows NOW (rendered again right before the call, one queued edit per card): the outcome, the
        /// answering state, or the close — an edit without a keyboard removes the buttons. A card whose message is gone is not
        /// edited again.
        /// </summary>
        /// <param name="key">The watch's key.</param>
        /// <exception cref="std::bad_alloc">If the text or the outbox item cannot be allocated.</exception>
        void _queueMenuCardEdit(const std::wstring& key);
        /// <summary>The watch of a key, or nullptr. Caller holds `_mtx`.</summary>
        /// <param name="key">The key.</param>
        /// <returns>The watch (valid while `_mtx` is held and the list is not changed).</returns>
        MenuWatch* _findMenuWatchLocked(std::wstring_view key);

        /// <summary>The /add-dir watches of this run, oldest first. Under `_mtx`; cleared at a start and at a change of bot.</summary>
        std::vector<MenuWatch> _menuWatches;

        // ----- §21.40: /status shows what Claude Code's own /status shows — its Status tab, the account, the plan usage
        //       (Messaging.Status.cpp; the pure half is MessagingStatus.h + ClaudeStatus.h) -----

        /// <summary>
        /// /status's REPORT (§21.40), after the reply the command already gave (a session's card copy; the bot's own line in the
        /// 🔎 Search topic and the main view). For a session it is the dialog's Status tab out of band — the transcript's facts
        /// (ReadClaudeTranscriptStatusFile), claude's heartbeat — plus the account (claude auth status --text) and the plan usage
        /// (claude -p /usage) as Claude Code prints them; for the fleet (`sessionId` empty) the account and the plan usage alone.
        /// Everything slow runs on a worker thread of its own (the usage alone takes ~6 s; a big transcript a second or more):
        /// this only checks, claims a report slot (at most kClaudeStatusMaxReports at once — past it the thread is told to ask
        /// again) and starts the worker, which replies to `replyTo` with one or two messages. A session that is not Claude Code's
        /// gets one line instead. §21.28: the worker carries the calling scope's taps, so a button that asks for a report stays busy
        /// until it is in. Poll thread.
        /// </summary>
        /// <param name="sessionId">The session ("" = the fleet report).</param>
        /// <param name="threadId">The topic the report goes to (0 = the chat's main view).</param>
        /// <param name="replyTo">The /status message the report answers (0 = none).</param>
        /// <returns>The outcome for the command's [nav] line: "report" (the worker runs), "not-claude", "busy" or "failed".</returns>
        /// <remarks>
        /// Never throws: a failure to start the worker is logged (Rule #18), its slot given back, and the thread told. The worker's
        /// own failures are contained the same way and end with a line in the thread.
        /// </remarks>
        const wchar_t* _startClaudeStatusReport(const std::wstring& sessionId, int64_t threadId, int64_t replyTo) noexcept;

        // ----- §21.56: /btw — a side question about the session, answered in its topic while it works (Messaging.Btw.cpp;
        //       the pure half is MessagingBtw.h + SideQuestion.h, the asking SideQuestion.cpp, the session link SessionLink.h) -----

        /// <summary>One side question waiting for, or running on, a worker.</summary>
        struct BtwJob
        {
            std::wstring sessionId; // the session asked about
            std::wstring question; // the question
            int64_t messageId{ 0 }; // the user's message (the answer replies to it; its reaction shows the progress)
            int64_t threadId{ 0 }; // the session's topic
            int64_t askedAtMs{ 0 }; // when it was asked (Unix ms)
        };

        /// <summary>
        /// Takes a message of a session's topic when it is a /btw (MessagingBtw.h ParseBtwMessage) — checked FIRST in
        /// _handleTopicMessage (after only an open note prompt's text, §21.59, which lets every /command through), before a
        /// question card's text and before any command reading, because "/clear btw" must never reach Claude Code's /clear. Answers the usage and the clear at once; a question goes to _askBtw. Poll thread (the
        /// voice thread for a voice note's transcript).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="held">A new thread held it (written before its session existed): only a typed /btw counts then.</param>
        /// <returns>True when the message was a /btw (handled here); false for any other message.</returns>
        /// <exception cref="std::bad_alloc">If a reply cannot be queued.</exception>
        bool _takeBtwMessage(const std::wstring& sessionId, const json::Value& msg, int64_t threadId, bool held);

        /// <summary>
        /// A side question, checked before it is asked: a Codex session and a session with no conversation get one line; a
        /// session whose prompt cache most likely expired (SideQuestionCacheLikelyWarm) is ASKED first — [☁️ Ask anyway] /
        /// [Cancel] — because the fork would pay for the whole conversation again (the user's "so we don't waste tokens");
        /// otherwise, or once confirmed, the question is queued for a worker (_startBtw).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="question">The question.</param>
        /// <param name="messageId">The user's message.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="confirmed">The user already chose "Ask anyway" (no cache check).</param>
        /// <exception cref="std::bad_alloc">If a reply or the job cannot be queued.</exception>
        void _askBtw(const std::wstring& sessionId, const std::wstring& question, int64_t messageId, int64_t threadId, bool confirmed);

        /// <summary>
        /// Queues a side question for a worker and starts what may run now: one question per session at a time (its btw thread
        /// grows in order), at most kBtwMaxRunning across the fleet (each may be a headless claude for a few seconds). Reacts 🤔 on
        /// the question. Any thread; takes `_btwMtx` (a leaf lock: no other lock is taken under it).
        /// </summary>
        /// <param name="job">The question.</param>
        /// <exception cref="std::bad_alloc">If the job cannot be queued.</exception>
        void _startBtw(BtwJob job);

        /// <summary>
        /// Starts a worker for every queued question that may run now (its session runs none, fewer than kBtwMaxRunning run).
        /// Called after a question is queued and when one ends. Never throws (a worker that cannot start is logged, its
        /// question answered with the failure).
        /// </summary>
        void _pumpBtw() noexcept;

        /// <summary>
        /// A worker's body: reads the btw thread, asks the question (SideQuestion.cpp AskSideQuestion: in the session through
        /// the link, else a headless fork), keeps the exchange in the thread file, replies to the question — the header
        /// "☁️ /btw · 14:02 · #n", the session's title row, the answer (Claude's Markdown, a rich message), a footer saying how it
        /// was answered and what it read from the cache — and clears the 🤔. Runs on the worker's own thread.
        /// </summary>
        /// <param name="job">The question.</param>
        /// <param name="claudeExe">The engine's claude.exe (read on the poll thread; "" = not found: no headless way).</param>
        void _runBtw(const BtwJob& job, const std::wstring& claudeExe) noexcept;

        /// <summary>At most this many side questions run at once across the fleet (each may hold a headless claude briefly).</summary>
        static constexpr size_t kBtwMaxRunning = 2;

        std::mutex _btwMtx; // guards _btwQueue and _btwRunning (a LEAF lock: nothing else is locked under it, no reply sent)
        std::deque<BtwJob> _btwQueue; // questions waiting, oldest first
        std::set<std::wstring> _btwRunning; // the sessions with a question running now

        // ----- §21.59: the session's NOTE on the card, its Note page, its prompt and /note (Messaging.Note.cpp; MessagingNote.h).
        //       The note itself is SESSION_NOTES.md's: the session store's `note` key, the one place the PC's editor writes too. -----

        /// <summary>How a note prompt ends (_endNotePrompt): its text came, it was cancelled, or nothing came in time.</summary>
        enum class NotePromptEnd
        {
            Written, // the text came (the window's message, /note): the prompt goes, nothing is posted
            Cancelled, // ✖ Cancel the prompt, or a lone ❌: the prompt goes, nothing is posted (the toast or the 👌 says so)
            Expired, // nothing came in kNoteWindowMs (and no voice note sent in time waits): the prompt goes, NoteExpiredHtml is posted
        };

        /// <summary>
        /// Takes a message of a session's topic when the session's open NOTE PROMPT reads it (DecideNoteWindowMessage) - checked
        /// FIRST in _handleTopicMessage, before /btw, the queue's gestures and a question card's text, because the user asked to write
        /// a note and is writing it. A Note verdict writes the note (replaced or appended: NoteWriteMode), reacts 👌 on the message,
        /// replies when the cap cut it, and ends the window (its prompt goes; the card is refreshed); a Cancel ends the window with
        /// the note unchanged (👌 on the ❌). Poll thread (the tick thread for a voice note's transcript, _voiceDeliver).
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="msg">The message (its text, reply_to_message, date, message_id).</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="held">A new thread held it (written before its session existed): never a note.</param>
        /// <returns>True when the message was the note or the prompt's cancel (handled here); false for any other message.</returns>
        /// <exception cref="std::bad_alloc">If a text or a reply cannot be allocated.</exception>
        bool _takeNoteText(const std::wstring& sessionId, const json::Value& msg, int64_t threadId, bool held);

        /// <summary>
        /// A NOTE page button (§21.59): ✏️ Edit note / Write a note and ➕ Add a line open a note prompt (_openNotePrompt); 🗑 Yes,
        /// remove the note removes the note and flips the card back to the Note page; ✖ Cancel the prompt ends the open prompt. The
        /// session is the sticky card's OWNER when the tap came from it (a /clear may have moved the card to the tab's next session),
        /// else the one the button's data names. Poll thread, inside the tap's scope.
        /// </summary>
        /// <param name="sessionId">The session the button's data names.</param>
        /// <param name="verb">kCardVerbNoteEdit, kCardVerbNoteAdd, kCardVerbNoteRemoveYes or kCardVerbNoteCancel.</param>
        /// <param name="threadId">The topic the button sits in.</param>
        /// <param name="messageId">The message the button sits on (the sticky card or a /status copy of it).</param>
        /// <returns>The toast ("" = none).</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        std::wstring _noteFromCard(const std::wstring& sessionId, std::wstring_view verb, int64_t threadId, int64_t messageId);

        /// <summary>
        /// /note in a session's topic (§21.59, ParseNoteCommandArgs): bare = the whole note (NoteShowHtml); "/note &lt;text&gt;" writes
        /// it, "/note + &lt;text&gt;" adds a line, "/note -" removes it - 👌 on the command when it wrote, the cut line when the cap cut
        /// the text. An open note prompt for the session ends (its text came by the command). Poll thread.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="args">The command's words (RemoteCommand::args).</param>
        /// <param name="messageId">The command's message (the reaction and the replies quote it).</param>
        /// <param name="threadId">The topic.</param>
        /// <exception cref="std::bad_alloc">If a text or a reply cannot be allocated.</exception>
        void _runNoteCommand(const std::wstring& sessionId, const std::wstring& args, int64_t messageId, int64_t threadId);

        /// <summary>
        /// /retitle [wish] in a session's topic (§21.63, AI_TITLES.md §12): asks the AI titler for a new title from the session's
        /// conversation (RequestAiRetitle; the words after the command are the user's wish, NormalizeAiRetitleWish). Queued: ✍ on
        /// the command, and the titler's worker answers later through _retitleAnswered. Refused at once, with a reply that quotes
        /// the command: an unknown session, a Codex one (RetitleNotClaudeHtml), a /retitle of this session still running
        /// (RetitleBusyHtml), a full queue or no titler (RetitleNotTakenHtml). Works whatever the cog's AI-title switches say. Poll
        /// thread; never blocks on the model call.
        /// </summary>
        /// <param name="sessionId">The topic's session.</param>
        /// <param name="args">The command's words (RemoteCommand::args): the wish.</param>
        /// <param name="messageId">The command's message (the reactions go on it, the replies quote it).</param>
        /// <param name="threadId">The topic.</param>
        /// <exception cref="std::bad_alloc">If a text or a reply cannot be allocated.</exception>
        void _retitleFromTopic(const std::wstring& sessionId, const std::wstring& args, int64_t messageId, int64_t threadId);

        /// <summary>
        /// The titler's answer to a /retitle (§21.63), on the titler's worker thread: renamed = 👌 on the command and nothing posted
        /// (the topic's change line, which follows every rename of the title, is the answer); kept = the ✍ comes off and
        /// RetitleKeptHtml says why, quoting the command. Logs `[msg] <sid8> retitle …` and one [nav] line.
        /// </summary>
        /// <param name="sessionId">The session the command was for.</param>
        /// <param name="messageId">The command's message.</param>
        /// <param name="threadId">The topic it was sent in.</param>
        /// <param name="outcome">How the titler's job ended.</param>
        void _retitleAnswered(const std::wstring& sessionId, int64_t messageId, int64_t threadId, const AiRetitleOutcome& outcome) noexcept;

        /// <summary>
        /// Opens a NOTE PROMPT for the session (§21.59): a window of kNoteWindowMs - an open one is REPLACED (its prompt message goes)
        /// - and the prompt posted in the topic with ForceReply (NotePromptHtml, NotePromptPlaceholder), silent, at an answer's
        /// priority, outside the sticky card's clock. The card is refreshed, so its Note page shows ✖ Cancel the prompt. Any thread;
        /// never called under `_notesMtx` or `_mtx`.
        /// </summary>
        /// <param name="sessionId">The session whose note the text writes.</param>
        /// <param name="threadId">Its topic.</param>
        /// <param name="mode">Replace (✏️) or Append (➕).</param>
        /// <returns>The toast (NoteOpenToast).</returns>
        /// <exception cref="std::bad_alloc">If a text or the outbox item cannot be allocated.</exception>
        std::wstring _openNotePrompt(const std::wstring& sessionId, int64_t threadId, NoteWriteMode mode);

        /// <summary>
        /// Ends the session's note prompt when one is open (§21.59): its prompt message goes (or, still on its way, goes the moment
        /// its post is answered), Expired also posts NoteExpiredHtml, and the card is refreshed (its Note page loses ✖ Cancel).
        /// `seq` != 0 ends only that window, so a tick's verdict on a window a tap has replaced meanwhile ends nothing. Never called
        /// under `_notesMtx` or `_mtx`.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="how">Written, Cancelled or Expired.</param>
        /// <param name="seq">0 = whatever window is open; else only the window with this NoteWindow::seq.</param>
        /// <returns>True when a window ended here.</returns>
        /// <exception cref="std::bad_alloc">If a text or the outbox item cannot be allocated.</exception>
        bool _endNotePrompt(const std::wstring& sessionId, NotePromptEnd how, uint64_t seq = 0);

        /// <summary>
        /// Writes the session's note (§21.59) - the Telegram side's ONE writer (the prompt's text, /note, 🗑): the note the cards show
        /// is recorded FIRST (so _noteTick's epoch pass reads this write as the service's own, never as a change at the PC), then
        /// SetSessionNote (normalized, stamped now, AtomicWriteUtf8 - which refuses to replace an unreadable record, Rule #16), then
        /// the card is refreshed at an answer's priority. A refused write puts the shown note back. Logs `[msg] <sid8> note …`
        /// (the size, never the text).
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <param name="raw">The new note as composed ("" or blank = remove it).</param>
        /// <param name="cut">Out: the cap (kMaxSessionNoteLength) cut the text.</param>
        /// <param name="via">What wrote it, for the log ("prompt", "/note", "remove").</param>
        /// <returns>True when the store took the write.</returns>
        /// <exception cref="std::bad_alloc">If a text cannot be allocated.</exception>
        bool _writeSessionNote(const std::wstring& sessionId, const std::wstring& raw, bool& cut, std::wstring_view via);

        /// <summary>
        /// The note the cards SHOW for a session (§21.59): the service's cache - read from the store (one record read) the first time
        /// the session is asked about, and again for every topic whenever SessionNotesEpoch() moves (_noteTick). Any thread; takes
        /// `_notesMtx` only, never across the store read. Const because _cardMarkupFor asks it: the cache is mutable.
        /// </summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>The note ("" = none).</returns>
        /// <exception cref="std::bad_alloc">If the copy cannot be allocated.</exception>
        std::wstring _noteShownFor(const std::wstring& sessionId) const;

        /// <summary>Whether a note prompt is open for the session (the Note page's ✖ Cancel the prompt). Any thread; `_notesMtx` only.</summary>
        /// <param name="sessionId">The session.</param>
        /// <returns>True while its window is open.</returns>
        bool _notePromptOpenFor(const std::wstring& sessionId) const;

        /// <summary>
        /// The tick's note work (§21.59): every open prompt's expiry (DecideNoteWindowTick - a voice note sent inside the window and
        /// still in its topic's transcription lane is waited for), and, when SessionNotesEpoch() moved since the last pass, every
        /// topic's note read again - a changed note refreshes its card, and one written AT THE PC (ClassifyNoteChange: Changed or
        /// Removed) posts NotePcChangeHtml in its topic. Run by the tick before its per-topic pass, so a card renders the note of this
        /// pass. Tick thread.
        /// </summary>
        /// <param name="nowMs">The wall clock (Unix ms).</param>
        void _noteTick(int64_t nowMs) noexcept;

        /// <summary>Deletes a note prompt's message (one cheap call, at an answer's priority); a failed delete is a log line, and the prompt stays.</summary>
        /// <param name="messageId">The message (&lt;= 0 = nothing to do).</param>
        void _deleteNoteMessage(int64_t messageId);

        // §21.59's state. `_notesMtx` is a LEAF lock: nothing else is locked under it, no store read or Telegram call is made under it.
        mutable std::mutex _notesMtx;
        mutable std::unordered_map<std::wstring, std::wstring> _notesShown; // session id -> the note its cards show (absent = never asked)
        std::unordered_map<std::wstring, NoteWindow> _noteWindows; // session id -> its open note prompt (at most one per session)
        uint64_t _noteWindowSeq{ 0 }; // the windows opened this run (NoteWindow::seq); under `_notesMtx`
        uint64_t _notesEpochSeen{ UINT64_MAX }; // the SessionNotesEpoch() of the last every-topic pass; the tick thread's own (no lock)

        // ===== §21.60: the CONVERSATION HOLD (OBSERVER.md §22; Messaging.Hold.cpp, the words in MessagingHold.h) ==================

        /// <summary>
        /// The tick's hold pass (§21.60): every HELD file in &lt;profile&gt;\conversation-hold\ is a managed tab whose resume waits
        /// because another live claude runs its conversation (the gate, ClaudeSpawn.h BuildConversationHoldGateScript). For each one
        /// whose gate process lives, ONE notice is posted in the session's topic (ConversationHoldNoticeHtml) with ▶ Start anyway —
        /// once per waiting gate, so a hold is told once however many ticks it lasts, and a new hold later is told again. A HELD file
        /// whose gate process is gone (its tab closed mid-wait) is deleted. A session with no topic is looked at again next tick.
        /// Tick thread; never throws (a failure is logged, Rule #18, and the next tick tries again).
        /// </summary>
        /// <param name="nowMs">The wall clock (Unix ms); unused today, taken like every tick pass's.</param>
        void _holdTick(int64_t nowMs) noexcept;

        /// <summary>
        /// ▶ Start anyway (the hold notice's button, "c:holdgo:&lt;session id&gt;"): reads the session's HELD file AT the tap and, when its
        /// gate still waits, writes the GO file naming that gate's process (ConversationHold.h) — the gate starts claude within a
        /// second, beside the other claude. Stateless: no window is asked, so it works whichever window hosts the tab. Poll thread.
        /// </summary>
        /// <param name="sessionId">The held session (the button's data).</param>
        /// <returns>The tap's toast (ConversationHoldStartAnywayToast): started, not waiting any more, or could not.</returns>
        /// <exception cref="std::bad_alloc">The toast could not be built (everything else is contained and logged).</exception>
        std::wstring _startHeldAnyway(const std::wstring& sessionId);

        /// <summary>
        /// Whether the session's tab waits at the conversation hold's gate right now (§21.60): its HELD file parses and names a live
        /// gate process - the same test as ▶ Start anyway's (_startHeldAnyway), so the two never disagree about a hold. §21.61's ⏎ Enter
        /// asks it before it writes anything: the gate reads keys while it waits, and an Enter there means "start a second claude on
        /// this conversation anyway" - a choice only the hold notice's ▶ Start anyway (or the PC, with the notice in front of the user)
        /// may make. Reads the file only (no lock, no window); a HELD file whose gate process is gone reads as not waiting (the tick's
        /// hold pass removes it).
        /// </summary>
        /// <remarks>
        /// ⚠ The read happens right before the request leaves, a dispatcher hop before the window writes the key, and it sees only a
        /// gate that already waits: a gate that STARTS in that gap, or a tab whose gate script is still starting (its HELD file not
        /// written yet), is not seen, and an Enter typed then waits in the console's input and reaches the gate's key loop as Start
        /// anyway. A tap can meet that only within a second or two of the tab's own start (MESSAGING.md §21.61, still open).
        /// </remarks>
        /// <param name="sessionId">The session (its id names its HELD file; an id not in claude's own form has none).</param>
        /// <returns>True while a live gate waits for the session's conversation.</returns>
        /// <exception cref="std::bad_alloc">If the file's path or text cannot be allocated.</exception>
        bool _conversationHoldWaiting(const std::wstring& sessionId) const;

        // §21.60's state: session id -> the waiting gate process whose notice was posted. The tick thread's own (no lock): only _holdTick
        // reads and writes it; the button reads the files, never this map.
        std::unordered_map<std::wstring, uint32_t> _holdNoticesPosted;
    };
}
