// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the Telegram service's VOICE NOTES (MESSAGING.md §21.43, VOICE.md §6): a voice note in a session's topic is
// downloaded, transcribed and read like the text it says; one in the 🔎 Search topic the same way, as the search it says.
// See Messaging.h's §21.43 section for the shape (the voice thread, the lanes, the leaf lock); VoiceBridge.h for the seam to
// the transcriber. Plain C++ (no WinRT, no PCH).
//
// The flow of one note:
//   poll thread  _voiceTake: 👀 on the note, a VoiceJob queued, a pending item at the end of its thread's lane
//   voice thread _voiceLoop → _voiceRun: getFile, the download, the transcriber (vocabulary → engine → dictionary pass) —
//                the session's vocabulary, or for a Search note the FLEET's (FillVoiceSearchContext: the registry's folders
//                and open tabs' titles, VOICE.md §5.6) → the lane item marked done, the tick woken
//   tick thread  _voiceTick → _voiceDeliver: the transcript echoed under the note ("🎤 …"), then the note read as that text by
//                _handleTopicMessage — the same path as a typed message (a queued prompt with its reactions on the NOTE, an
//                answer to an open question card, a backlog question for a note sent while Agentmaster was closed) — or, for a
//                Search note, by _handleSearchMessage, the path of a search typed there (a request asked of the Search agent,
//                /clear, a fleet command; the backlog answer for a note sent while Agentmaster was closed) — or, for a 🎤 voice2text
//                note (§21.66, the fleet's vocabulary like a Search note's), POSTED as that topic's text with its buttons and read by
//                nothing (_voiceTextPost, Messaging.VoiceText.cpp) — unless it REPLIES to one of that topic's texts: then its words
//                say what to change there (§21.66.8, _takeVoiceTextReply)
// Messages of the same thread that arrive while a note is pending wait in its lane and are handed to _handleMessage again in
// arrival order, so "voice, then a typed follow-up" reaches the session (or the search) in that order.
//
// §21.65 (2026-12-13, the user's "it should be treated as a prompt even before it was accepted"): a session's note whose transcript
// would be read as a PROMPT — decided at its arrival (DecideVoiceSlot: live, no note prompt and no question card waiting, an open
// session) — gets a SLOT in the queue the moment it arrives (_queueVoiceSlot): a prompt with no words yet that holds its place, so
// its ticket, its number, ⚡ Steer, 🗑 Delete and ⏫ Move Up act on it at once. Such a note goes to `_voiceSlots`, never to a lane,
// so the messages after it are queued behind its slot at once instead of waiting. When its transcript is in, _voiceDeliverSlot
// reads it with the slot's mark and a plain prompt FILLS the slot (_fillVoiceSlot, Messaging.Inbound.cpp), running a ⚡ Steer the
// user tapped meanwhile; a failure, or words read as something else (/btw, a command), give the slot up (_dropVoiceSlot).

#include "Messaging.h"

#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator> // std::distance (§21.65: a slot's place)
#include <optional> // §21.65: a slot's state read from one registry snapshot

#include "ClaudeSpawn.h" // AppendStateLog, LogNav, ShortId, LogSwallowedException
#include "MessagingVoice.h" // where a note goes (DecideVoiceNoteRoute), why one cannot be read, kVoiceMaxBytes, VoiceNoteMedia, OrderVoiceSearchTitles
#include "MessagingVoiceText.h" // §21.66: WithoutMicrophone, for the answers under a voice2text note
#include "SessionFolderFilter.h" // a Search note's fleet folders: CollectSessionFolders + SortFoldersByRecency (NormDirKey, Rule #8)
#include "SessionRegistry.h"

namespace Agentmaster::Msg
{
    namespace
    {
        /// <summary>
        /// The reaction a note wears while it is downloaded and transcribed (one of the reactions a bot may set): 👀, the one spelling
        /// MessagingVoiceSlot.h keeps (an ↩ Undo of a §21.65 slot puts the same mark back).
        /// </summary>
        constexpr std::wstring_view kVoiceHeardReaction = kVoiceHeardMark;
        /// <summary>How often the idle voice thread wakes to let the transcriber end an idle worker.</summary>
        constexpr int64_t kVoiceIdleTickMs = 30 * 1000;

        /// <summary>Now, as Unix ms.</summary>
        /// <returns>The time.</returns>
        int64_t WallMs()
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }

        /// <summary>
        /// Who a voice note's hooks.log line names: its session's short id, or "Search topic" for a note of the 🔎 Search topic
        /// (it has no session: ShortId of "" would name nobody, and the line would read like a session's).
        /// </summary>
        /// <param name="forSearch">The note is the Search topic's (VoiceJob / VoiceLaneItem::forSearch).</param>
        /// <param name="sessionId">Its session ("" for a Search note).</param>
        /// <param name="forText">§21.66: the note is the 🎤 voice2text topic's (VoiceJob / VoiceLaneItem::forText): named "voice2text
        /// topic" — it has no session either. Defaults to false, so the session and Search callers read as before.</param>
        /// <returns>The label.</returns>
        /// <exception cref="std::bad_alloc">If the label cannot be allocated.</exception>
        std::wstring VoiceLogWho(bool forSearch, const std::wstring& sessionId, bool forText = false)
        {
            if (forText)
            {
                return L"voice2text topic";
            }
            return forSearch ? std::wstring{ L"Search topic" } : ShortId(sessionId);
        }

        /// <summary>Who a voice note's [nav] line names: its session's short id, "search" for the Search topic's note, "voice2text" for that topic's.</summary>
        /// <param name="forSearch">The note is the Search topic's.</param>
        /// <param name="sessionId">Its session ("" for a Search note).</param>
        /// <param name="forText">§21.66: the note is the voice2text topic's (defaults to false: the callers of before read as before).</param>
        /// <returns>The label.</returns>
        /// <exception cref="std::bad_alloc">If the label cannot be allocated.</exception>
        std::wstring VoiceNavWho(bool forSearch, const std::wstring& sessionId, bool forText = false)
        {
            if (forText)
            {
                return L"voice2text";
            }
            return forSearch ? std::wstring{ L"search" } : ShortId(sessionId);
        }

        /// <summary>
        /// The FLEET's names for a 🔎 Search note's vocabulary (VOICE.md §5.6): the note has no session, and the names a spoken
        /// search says are the fleet's. Every folder a session of the registry worked in — live AND archived (a search finds
        /// closed sessions too), its launch folder and its inferred one — each once by NormDirKey (Rule #8) and the most recently
        /// active first (SessionFolderFilter.h: the Sessions page's and the new-thread picker's own collection and order); and
        /// the open tabs' titles, the most recent first, each once (OrderVoiceSearchTitles). The transcriber reads only the first
        /// ones (kSearchVocabularyMaxFolders names, kSearchVocabularyMaxTitles titles), so the order is the priority. Both reads
        /// are the registry's LEAN snapshots — PlaceSamples (two folders and a stamp per record) and SnapshotLiveForCards (the
        /// live records without their queues or transcript texts) — taken once per note, on the voice thread, never the UI's.
        /// </summary>
        /// <param name="registry">The engine's registry.</param>
        /// <param name="note">The note: its searchFolders and searchTitles are replaced.</param>
        /// <exception cref="std::bad_alloc">If a snapshot or a list cannot be allocated.</exception>
        void FillVoiceSearchContext(const SessionRegistry& registry, Voice::VoiceNote& note)
        {
            std::vector<SessionFolderFacts> facts;
            for (const auto& sample : registry.PlaceSamples())
            {
                facts.push_back(SessionFolderFacts{ sample.workingDir, sample.inferredWorkingDir, sample.lastActivityUnixMs });
            }
            std::vector<SessionFolderUse> folders = CollectSessionFolders(facts);
            SortFoldersByRecency(folders);
            note.searchFolders.clear();
            note.searchFolders.reserve(folders.size());
            for (auto& f : folders)
            {
                note.searchFolders.push_back(std::move(f.path));
            }
            std::vector<VoiceSearchTitleSample> titles;
            for (const auto& s : registry.SnapshotLiveForCards())
            {
                // The newer of the hook-side and the transcript-side stamp: how the registry's own headlines rank a session.
                titles.push_back(VoiceSearchTitleSample{ s.title, (std::max)(s.lastActivityUnixMs, s.convLastActivityUnixMs) });
            }
            note.searchTitles = OrderVoiceSearchTitles(std::move(titles));
        }

        /// <summary>
        /// A transcript's facts as the "voice note transcribed (message N, …)" hooks.log line has always written them: the length,
        /// the engine, the time, the vocabulary fixes and what the correction did. One spelling for both deliveries (§21.43's and
        /// §21.65's), so a log reader matches one shape.
        /// </summary>
        /// <param name="r">The transcript (a successful one).</param>
        /// <returns>"N chars, engine, M ms, K vocabulary fix(es)[, corrected in … ms | , correction kept it, … ms | , correction failed: …]".</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring TranscriptLogFacts(const Voice::VoiceTranscript& r)
        {
            const std::wstring correction = !r.correctionError.empty() ? L", correction failed: " + r.correctionError
                                            : r.correctionMs > 0       ? (r.corrected ? L", corrected in " : L", correction kept it, ") +
                                                                       std::to_wstring(r.correctionMs) + L" ms"
                                                                       : std::wstring{};
            return std::to_wstring(r.text.size()) + L" chars, " + r.engine + L", " + std::to_wstring(r.totalMs) + L" ms, " + std::to_wstring(r.fixes.size()) +
                   L" vocabulary fix(es)" + correction;
        }

        /// <summary>Where a voice note's slot stands in its session's queue (§21.65): read from one registry snapshot.</summary>
        enum class SlotState
        {
            Waits, // still a waiting slot: no words yet (FindVoiceSlot finds it)
            Filled, // the prompt is in the queue with words (the transcript filled it; maybe sent since)
            Gone, // not in the queue at all (removed: 🗑, ❌, the /queue list's ✖, the PC's Delete) — or the session is gone
        };

        /// <summary>The state of a slot in a session snapshot (a missing session reads Gone).</summary>
        /// <param name="s">The session (nullopt = its record is gone).</param>
        /// <param name="slotId">The slot's prompt id.</param>
        /// <returns>Waits, Filled or Gone.</returns>
        SlotState SlotStateIn(const std::optional<SessionInfo>& s, std::wstring_view slotId) noexcept
        {
            if (!s)
            {
                return SlotState::Gone;
            }
            if (FindVoiceSlot(s->queue, slotId) != std::wstring::npos)
            {
                return SlotState::Waits;
            }
            const bool present = std::any_of(s->queue.begin(), s->queue.end(), [slotId](const QueuedPrompt& q) { return q.id == slotId; });
            return present ? SlotState::Filled : SlotState::Gone;
        }
    }

    // ===== the factory and the status line ===================================================================================

    void MessagingService::SetVoiceFactory(Voice::VoiceBridgeFactory factory) noexcept
    {
        try
        {
            std::lock_guard lk{ _voiceMtx };
            _voiceFactory = std::move(factory);
        }
        catch (...)
        {
            // Rule #18. Recovery: no factory — each voice note is answered "not available in this build".
            LogSwallowedException(L"MessagingService::SetVoiceFactory");
        }
    }

    std::wstring MessagingService::VoiceStatusLine() const noexcept
    {
        try
        {
            std::shared_ptr<Voice::VoiceBridge> voice;
            bool on = true;
            bool hasFactory = false;
            {
                std::lock_guard lk{ _voiceMtx };
                voice = _voice;
                on = _voiceOn;
                hasFactory = static_cast<bool>(_voiceFactory);
            }
            if (!on)
            {
                return L"Voice notes: off.";
            }
            if (!hasFactory)
            {
                return L"Voice notes: not available in this build.";
            }
            // Describe outside the lock: it takes the transcriber's own lock (the leaf rule of `_voiceMtx`).
            return voice ? voice->Describe() : std::wstring{ L"Voice notes: ready when the bot runs." };
        }
        catch (...)
        {
            LogSwallowedException(L"MessagingService::VoiceStatusLine");
            return L"Voice notes: (status unavailable)";
        }
    }

    // ===== settings, start, stop ===========================================================================================

    void MessagingService::_voiceApply(const AppSettings& settings) noexcept
    {
        try
        {
            Voice::VoiceEngineConfig cfg;
            cfg.engine = settings.voiceEngine;
            cfg.workerCommand = settings.voiceWorkerCommand;
            cfg.endpoint = settings.voiceEndpoint.empty() ? std::wstring{ L"https://api.openai.com/v1/audio/transcriptions" } : settings.voiceEndpoint;
            cfg.model = settings.voiceModel;
            cfg.language = settings.voiceLanguage;
            cfg.useSessionContext = settings.voiceUseSessionContext;
            cfg.dictionary = settings.voiceDictionary;
            cfg.idleMinutes = ClampVoiceWorkerIdleMinutes(settings.voiceWorkerIdleMinutes);
            cfg.profileDir = _profile;
            // "off" or "" = no correction (VoiceTranscriber reads both); any other value is handed to claude's --model as is, so
            // a model id typed into settings.json works too.
            cfg.correctionModel = settings.voiceCorrectionModel;
            std::shared_ptr<Voice::VoiceBridge> voice;
            {
                std::lock_guard lk{ _voiceMtx };
                _voiceOn = settings.messagingVoiceEnabled;
                _voiceEcho = settings.voiceEchoTranscript;
                _voiceConfig = cfg;
                voice = _voice;
            }
            // Outside the leaf lock: Configure takes the transcriber's lock, and it never waits for a note in flight.
            if (voice)
            {
                voice->Configure(cfg);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the previous voice settings stay in force until the next Save.
            LogSwallowedException(L"MessagingService::_voiceApply");
        }
    }

    void MessagingService::_voiceStart() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _voiceMtx };
                _voiceStopping = false;
                _voiceJobs.clear();
                _voiceLanes.clear();
                _voiceSlots.clear(); // §21.65: _voiceStop gave every pending one up (and took its slot out of the queue)
                _dropBatches.clear(); // §21.68: what a stop cut off is in the state, and this run takes it again (_dropTick)
                _dropRefusedAlbums.clear();
                _dropGathered.clear();
                _dropLinkedAlbums.clear();
            }
            _dropResumed = false;
            // §21.65: this run's first voice tick looks for the tickets a run before left "transcribing" (_sweepLostVoiceTickets).
            _voiceLostTicketsSwept.store(false);
            // The transcriber itself is made by the FIRST note (_voiceRun), not here: the app layer may set the factory after the
            // engine's first Apply started the bot (the Search agent's factory has the same order), and a note must still find it.
            _voiceThread = std::thread([this]() noexcept { _voiceLoop(); });
            _dropThread = std::thread([this]() noexcept { _dropLoop(); }); // §21.68: the files, apart from the voice engine: a download never waits for a transcription
        }
        catch (...)
        {
            // Rule #18. Recovery: no voice thread this run — a voice note waits in its lane until the next start drops it (logged).
            LogSwallowedException(L"MessagingService::_voiceStart");
        }
    }

    void MessagingService::_voiceStop() noexcept
    {
        try
        {
            std::shared_ptr<Voice::VoiceBridge> voice;
            {
                std::lock_guard lk{ _voiceMtx };
                _voiceStopping = true;
                voice = _voice;
            }
            // Kill the engine FIRST: a note in flight then fails fast, and the join below does not wait for a transcription.
            if (voice)
            {
                voice->Shutdown();
            }
            _voiceCv.notify_all();
            _dropCv.notify_all();
            if (_voiceThread.joinable())
            {
                _voiceThread.join();
            }
            if (_dropThread.joinable())
            {
                _dropThread.join(); // §21.68: a download in flight ended with the client (TelegramApi::Shutdown, before this)
            }
            size_t notes = 0;
            size_t held = 0;
            size_t files = 0; // §21.68: not lost — the state has them, and the next start takes them again
            std::deque<VoiceLaneItem> slots; // §21.65: the notes with a slot still pending, given up below
            {
                std::lock_guard lk{ _voiceMtx };
                for (const auto& [thread, lane] : _voiceLanes)
                {
                    (void)thread;
                    for (const auto& item : lane)
                    {
                        // §21.69: a file held in a session's topic is recorded like one being downloaded; one in the voice2text topic is not.
                        const bool recorded = item.drop || (!item.isVoice && !item.sessionId.empty() && DroppedFileOf(item.msg));
                        (item.isVoice ? notes : recorded ? files : held)++;
                    }
                }
                _voiceJobs.clear();
                _voiceLanes.clear();
                _dropBatches.clear();
                slots = std::move(_voiceSlots);
                _voiceSlots.clear();
                // The transcriber goes with the bot: its worker (and its model's memory) must not outlive a stopped bot. The last
                // reference is dropped outside the lock below (its destructor joins the worker's readers).
                voice = std::move(_voice);
            }
            voice.reset();
            // §21.65: a slot whose note will never be transcribed now must not stay in its queue — the scheduler holds everything
            // behind a slot, and no transcript is coming. Each is taken out (outside `_voiceMtx`: the registry is called); its ticket
            // is left showing "transcribing" ON PURPOSE (endTicket false): the tick has stopped, and the next start's sweep
            // (_sweepLostVoiceTickets) tells the user under the note to send it again.
            for (const auto& item : slots)
            {
                // Done or not: an item still in `_voiceSlots` was never delivered, so its slot still waits for words.
                if (!item.slotPromptId.empty())
                {
                    _dropVoiceSlot(item.sessionId, item.slotPromptId, false);
                }
            }
            {
                std::lock_guard lk{ _mtx };
                _voiceSteers.clear(); // every remembered steer named one of those slots
                _voiceLate.clear(); // no ↩ Undo outlives the stop (its records are in memory only)
            }
            if (files)
            {
                _log(L"[msg] files: the bot stopped while " + std::to_wstring(files) + L" file message(s) were being downloaded; the next start takes them again");
            }
            if (notes || held || !slots.empty())
            {
                _log(L"[msg] voice: the bot stopped with " + std::to_wstring(notes + slots.size()) + L" voice note(s) not transcribed (" +
                     std::to_wstring(slots.size()) + L" of them queued as prompts: their places were given up) and " + std::to_wstring(held) +
                     L" message(s) waiting behind them; they are not read (send them again)");
            }
        }
        catch (...)
        {
            LogSwallowedException(L"MessagingService::_voiceStop");
        }
    }

    // ===== the poll thread: take a note, hold what follows it ==============================================================

    bool MessagingService::_holdInLane(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool edited, bool heldByNewThread)
    {
        const int64_t messageId = msg.I64At(L"message_id", 0);
        {
            std::lock_guard lk{ _voiceMtx };
            const auto it = _voiceLanes.find(threadId);
            if (threadId == 0 || it == _voiceLanes.end())
            {
                return false;
            }
            if (edited)
            {
                // An edit of a message the lane still holds replaces it there; an edit of one already read goes on to
                // the usual edit handling (a queued prompt's text is replaced, a sent one is answered).
                for (auto& item : it->second)
                {
                    if (!item.isVoice && item.msg.I64At(L"message_id", 0) == messageId)
                    {
                        item.msg = msg;
                        return true;
                    }
                }
                return false;
            }
            VoiceLaneItem item;
            item.seq = ++_voiceSeq;
            item.isVoice = false;
            item.held = heldByNewThread; // a new thread's held message keeps its hand-over reading when its turn comes
            item.sessionId = sessionId;
            item.msg = msg;
            it->second.push_back(std::move(item));
        }
        // The tick hands it over as soon as the notes ahead of it are done (maybe already: wake it).
        {
            std::lock_guard lk{ _mtx };
            _tickRequested = true;
        }
        _tickCv.notify_all();
        return true;
    }

    bool MessagingService::_voiceTake(const json::Value& msg, const std::wstring& sessionId, int64_t threadId, bool bindHandingOver, bool edited,
                                      bool heldByNewThread)
    {
        std::wstring kind;
        const json::Value* media = VoiceNoteMedia(msg, kind);
        const int64_t messageId = msg.I64At(L"message_id", 0);
        if (!media)
        {
            // Not a note: held when its thread's lane holds anything (it must not overtake a note still being transcribed).
            return _holdInLane(msg, sessionId, threadId, edited, heldByNewThread);
        }
        // §21.17 / §21.25: the note goes where a TYPED message of its thread goes (MessagingVoice.h) — a thread no session owns
        // yet holds it in its new-thread wizard (writing in "All" opens such a thread with that very note), a topic whose bind
        // still hands over holds it in the bind. Before 2026-10-28 both answered "no session" / "still starting" instead. The 🔎
        // Search topic transcribes it now with no session (the fleet's names are its vocabulary, _voiceRun); before 2026-11-03
        // it answered "reads typed searches only".
        VoiceNoteRoute route = VoiceNoteRoute::Transcribe;
        if (sessionId.empty())
        {
            int64_t searchThread = 0;
            int64_t voiceTextThread = 0; // §21.66: the 🎤 voice2text topic, a dedicated topic like Search (never a wizard's thread)
            bool orphan = false;
            {
                std::lock_guard lk{ _mtx };
                searchThread = _state.searchThreadId;
                voiceTextThread = _state.voiceTextThreadId;
                orphan = std::find(_state.orphanThreads.begin(), _state.orphanThreads.end(), threadId) != _state.orphanThreads.end();
            }
            route = DecideVoiceNoteRoute(false, false, threadId, searchThread, orphan, voiceTextThread);
        }
        else
        {
            route = DecideVoiceNoteRoute(true, bindHandingOver, threadId, 0, false);
        }
        const bool holdForSession = route == VoiceNoteRoute::HoldForNewThread || route == VoiceNoteRoute::HoldInBind;
        // A Search note takes the transcribe path below with an EMPTY session: the job, its lane item and every line about it
        // carry this flag, so nothing downstream reads "no session" as "a session's note gone missing".
        const bool forSearch = route == VoiceNoteRoute::TranscribeForSearch;
        // §21.66: a voice2text note takes the same path with an empty session, under its own flag: its transcript is POSTED as the
        // topic's text (_voiceTextPost), never read as a search or a prompt.
        const bool forText = route == VoiceNoteRoute::TranscribeForText;
        if (edited)
        {
            // An edited note (its caption) is never read again — but a copy a wizard or a bind still holds takes the edit, so the
            // caption that follows its transcript is the latest one (_holdForNewThread replaces it; a copy gone by now: nothing).
            if (holdForSession)
            {
                _holdForNewThread(threadId, msg, true);
            }
            return true;
        }
        if (const std::wstring refusal = VoiceNoteRouteRefusalText(route); !refusal.empty())
        {
            _reply(threadId, refusal, false, json::Value{}, messageId);
            LogNav(L"remote telegram voice thread=" + std::to_wstring(threadId) + L" -> refused:no-session");
            return true;
        }
        VoiceJob job;
        job.sessionId = sessionId;
        job.forSearch = forSearch;
        job.forText = forText; // §21.66
        job.threadId = threadId;
        job.messageId = messageId;
        job.fileId = media->StrAt(L"file_id");
        job.durationSec = media->I64At(L"duration", 0);
        job.fileSize = media->I64At(L"file_size", 0);
        job.kind = kind;
        if (holdForSession)
        {
            // Asked NOW whether the note can be read at all: a note that would fail must not wait through a whole folder pick
            // for its answer. The hand-over asks again (this function, with the session): the settings may change meanwhile.
            std::wstring refusal;
            {
                std::lock_guard lk{ _voiceMtx };
                refusal = VoiceNoteUnreadableText(_voiceOn, static_cast<bool>(_voiceFactory), _voiceStopping, !job.fileId.empty(), job.fileSize);
            }
            if (!refusal.empty())
            {
                _reply(threadId, refusal, false, json::Value{}, messageId);
                LogNav(L"remote telegram voice thread=" + std::to_wstring(threadId) + L" -> refused");
                return true;
            }
            // Held untranscribed: the session it is for does not exist yet (or is being bound), and ITS folder and CLAUDE.md are
            // the vocabulary the note needs — the hand-over (_adoptBoundThreads) brings it back here with the session.
            _log(L"[msg] " + (route == VoiceNoteRoute::HoldForNewThread ? L"new thread " + std::to_wstring(threadId) : ShortId(sessionId) + L" (binding)") +
                 L" holds a voice note for its new session (message " + std::to_wstring(messageId) + L", " + kind + L", " + std::to_wstring(job.durationSec) +
                 L" s): transcribed with that session's vocabulary once it is up");
            LogNav(L"remote telegram voice thread=" + std::to_wstring(threadId) + L" -> held for the new session");
            _holdForNewThread(threadId, msg, false); // 👀, the picker (posted with a thread's first message), or the bind's queue
            return true;
        }
        // 1. Can it be read at all? Asked FIRST, so a note that is refused never gets a slot (§21.65) for a moment.
        std::wstring refusal;
        {
            std::lock_guard lk{ _voiceMtx };
            refusal = VoiceNoteUnreadableText(_voiceOn, static_cast<bool>(_voiceFactory), _voiceStopping, !job.fileId.empty(), job.fileSize);
        }
        if (!refusal.empty())
        {
            // §21.66: the same words in the voice2text topic, without their 🎤 (the owner wants none there).
            _reply(threadId, forText ? WithoutMicrophone(refusal) : refusal, false, json::Value{}, messageId);
            LogNav(L"remote telegram voice " + VoiceNavWho(forSearch, sessionId, forText) + L" -> refused");
            return true;
        }
        // D2 is judged at ARRIVAL: a note read live stays live however long its transcription takes (a first worker start loads a
        // model; a slow CPU engine on a long note). A note a new thread held was read live when it came, however long the folder
        // pick took (the typed messages it held are no backlog either: _handleTopicMessage's `held`).
        const bool liveAtArrival = heldByNewThread || !IsBacklogUpdate(msg.I64At(L"date", 0) * 1000, WallMs());
        // 2. §21.65: a SLOT in the queue now, when the transcript is sure to be read as a prompt — decided at ARRIVAL, like D2. A
        //    note a new thread HELD is a prompt whatever opened since (its reading skips the note prompt and the question card,
        //    _handleTopicMessage's `held`), so neither is asked for it. Every other note keeps the old way: its lane.
        std::wstring slotId;
        VoiceSlotVerdict verdict = VoiceSlotVerdict::NotASessionNote;
        if (!forSearch && !sessionId.empty())
        {
            VoiceSlotFacts facts;
            facts.sessionNote = true;
            facts.liveAtArrival = liveAtArrival;
            facts.noteWindowOpen = !heldByNewThread && _noteWindowOpenIn(sessionId, threadId);
            facts.questionCardOpen = !heldByNewThread && _questionCardOpenFor(sessionId);
            {
                std::lock_guard lk{ _mtx };
                facts.fileWaits = _dropHoldsTopicLocked(threadId); // §21.68, a held note too: the file it was sent after is held with it
            }
            const auto s = _session(sessionId);
            facts.sessionLive = s && s->live;
            verdict = DecideVoiceSlot(facts);
            if (verdict == VoiceSlotVerdict::Slot)
            {
                slotId = _queueVoiceSlot(sessionId, messageId, threadId);
                if (slotId.empty())
                {
                    verdict = VoiceSlotVerdict::SessionClosed; // closed (or gone) between the look above and the insert
                }
            }
        }
        // 3. The job, and the note's place: its slot list (nothing waits behind it: the queue keeps the order) or its thread's lane.
        bool stopping = false;
        {
            std::lock_guard lk{ _voiceMtx };
            stopping = _voiceStopping;
            if (!stopping)
            {
                VoiceLaneItem item;
                item.seq = ++_voiceSeq;
                item.isVoice = true;
                item.held = heldByNewThread;
                item.forSearch = forSearch;
                item.forText = forText; // §21.66: never a slot (no session), so always a lane item
                item.sessionId = sessionId;
                item.msg = msg;
                item.liveAtArrival = liveAtArrival;
                item.slotPromptId = slotId;
                item.threadId = threadId;
                job.seq = item.seq;
                if (slotId.empty())
                {
                    _voiceLanes[threadId].push_back(std::move(item));
                }
                else
                {
                    _voiceSlots.push_back(std::move(item));
                }
                _voiceJobs.push_back(job);
            }
        }
        if (stopping)
        {
            // The bot began to stop between the first look and now: no voice thread will transcribe the note, so its slot must not
            // wait in the queue (the scheduler would hold everything behind it until the next start).
            if (!slotId.empty())
            {
                _dropVoiceSlot(sessionId, slotId, true);
            }
            _log(L"[msg] " + VoiceLogWho(forSearch, sessionId, forText) + L" voice note not transcribed (message " + std::to_wstring(messageId) + L"): the bot is stopping");
            return true;
        }
        _voiceCv.notify_all();
        // The note is heard: 👀 until its transcript is read (then the queued prompt's own reactions take over, §7.1; a Search
        // note's then gets the "Searching…" line, as a typed search does; a voice2text note's comes off when its text is posted).
        _react(messageId, kVoiceHeardReaction);
        if (!forSearch && !forText)
        {
            // Any action in a topic marks its session READ on the PC; the Search and voice2text topics have no session to mark.
            _registry->UpdateQuiet(sessionId, [](SessionInfo& s) { s.readUnixMs = WallMs(); });
        }
        // §21.65: whether the note holds a place in the queue already, or why not (the old way: its transcript is read first).
        const std::wstring slotWords = forSearch || forText ? std::wstring{} :
                                       !slotId.empty() ? L"; queued as prompt " + ShortId(slotId) + L" now, its words fill it" :
                                                         L"; not queued yet: " + std::wstring{ VoiceSlotVerdictWords(verdict) };
        _log(L"[msg] " + VoiceLogWho(forSearch, sessionId, forText) + L" voice note queued for transcription (message " + std::to_wstring(messageId) + L", " + kind + L", " +
             std::to_wstring(job.durationSec) + L" s" +
             (forSearch      ? L", a search: the fleet's names are its vocabulary" :
              forText        ? L", posted back as text: the fleet's names are its vocabulary" :
              heldByNewThread ? L", held by its new thread until the session came up" :
                               L"") +
             slotWords + L")");
        LogNav(L"remote telegram voice " + VoiceNavWho(forSearch, sessionId, forText) + L" seconds=" + std::to_wstring(job.durationSec) + (slotId.empty() ? L"" : L" slot"));
        return true;
    }

    // ===== the voice thread ================================================================================================

    void MessagingService::_voiceLoop() noexcept
    {
        // The spell checker the transcriber asks (VoiceSpellWords.h) is COM: this thread lives in the multithreaded apartment
        // for its whole life, and leaves it only after the last job.
        const HRESULT com = ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;)
        {
            VoiceJob job;
            std::shared_ptr<Voice::VoiceBridge> voice;
            {
                std::unique_lock lk{ _voiceMtx };
                _voiceCv.wait_for(lk, std::chrono::milliseconds(kVoiceIdleTickMs), [this] { return _voiceStopping || !_voiceJobs.empty(); });
                if (_voiceStopping)
                {
                    break;
                }
                voice = _voice;
                if (_voiceJobs.empty())
                {
                    lk.unlock();
                    if (voice)
                    {
                        voice->Tick(); // an idle worker ends here
                    }
                    continue;
                }
                job = std::move(_voiceJobs.front());
                _voiceJobs.pop_front();
            }
            Voice::VoiceTranscript result = _voiceRun(job);
            {
                std::lock_guard lk{ _voiceMtx };
                bool marked = false;
                if (const auto it = _voiceLanes.find(job.threadId); it != _voiceLanes.end())
                {
                    for (auto& item : it->second)
                    {
                        if (item.seq == job.seq)
                        {
                            item.done = true;
                            item.result = std::move(result);
                            marked = true;
                            break;
                        }
                    }
                }
                if (!marked)
                {
                    // §21.65: a note with a slot waits in `_voiceSlots`, not in a lane (none was found above).
                    for (auto& item : _voiceSlots)
                    {
                        if (item.seq == job.seq)
                        {
                            item.done = true;
                            item.result = std::move(result);
                            break;
                        }
                    }
                }
            }
            {
                std::lock_guard lk{ _mtx };
                _tickRequested = true;
            }
            _tickCv.notify_all();
            if (voice)
            {
                voice->Tick();
            }
        }
        // Every COM object this thread made goes BEFORE CoUninitialize (the transcriber's spell checker): released after it, it
        // would call into an unloaded server at the thread's exit. `_voice` is still set here (_voiceStop drops it after the join).
        std::shared_ptr<Voice::VoiceBridge> last;
        {
            std::lock_guard lk{ _voiceMtx };
            last = _voice;
        }
        if (last)
        {
            last->ThreadEnding();
        }
        if (SUCCEEDED(com))
        {
            ::CoUninitialize();
        }
    }

    std::shared_ptr<Voice::VoiceBridge> MessagingService::_voiceBridgeNow()
    {
        std::shared_ptr<Voice::VoiceBridge> voice;
        bool made = false;
        Voice::VoiceEngineConfig cfg;
        Voice::VoiceBridgeFactory factory;
        {
            std::lock_guard lk{ _voiceMtx };
            voice = _voice;
            if (!voice)
            {
                factory = _voiceFactory;
            }
            cfg = _voiceConfig;
        }
        if (!voice && factory)
        {
            // Made outside the leaf lock (the factory allocates; it starts no process), then published unless a concurrent
            // stop came first.
            std::shared_ptr<Voice::VoiceBridge> fresh{ factory().release() };
            std::lock_guard lk{ _voiceMtx };
            if (!_voiceStopping)
            {
                if (!_voice)
                {
                    _voice = fresh;
                    made = true;
                }
                voice = _voice;
            }
        }
        if (voice && made)
        {
            voice->Configure(cfg); // with the settings in force; a later change reaches it through _voiceApply
        }
        return voice;
    }

    Voice::VoiceTranscript MessagingService::_voiceRun(const VoiceJob& job) noexcept
    {
        Voice::VoiceTranscript out;
        std::wstring path;
        try
        {
            // The transcriber, made by the first note of a bot run and reused by the later ones.
            const std::shared_ptr<Voice::VoiceBridge> voice = _voiceBridgeNow();
            if (!voice)
            {
                out.error = L"the transcriber is not available";
                return out;
            }
            // 1. getFile names the download (paced like every direct call: the chat's ~1 call/s budget is shared).
            if (!_awaitCallSlot(L"getFile"))
            {
                out.error = L"the bot is stopping";
                return out;
            }
            auto params = json::Value::MkObj();
            params.Set(L"file_id", json::Value::MkStr(job.fileId));
            const TgResult file = _api->Call(L"getFile", params, 30000);
            const std::wstring filePath = file.ok ? file.result.StrAt(L"file_path") : std::wstring{};
            if (filePath.empty())
            {
                out.error = L"Telegram did not give the file (" + (file.description.empty() ? std::wstring{ L"no path" } : file.description) + L")";
                return out;
            }
            // 2. The bytes, into the profile (a packaged app's %LOCALAPPDATA% is virtualized; a worker outside the package must
            //    read the same file): <profile>\messaging\telegram\voice\<message id>.<ext>.
            std::string bytes;
            const TgResult dl = _api->DownloadFile(filePath, kVoiceMaxBytes, bytes, 120000);
            if (!dl.ok || bytes.empty())
            {
                out.error = L"the voice note could not be downloaded (" + (dl.description.empty() ? std::wstring{ L"empty" } : dl.description) + L")";
                return out;
            }
            const std::filesystem::path dir = std::filesystem::path{ _profile } / L"messaging" / L"telegram" / L"voice";
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            const size_t dot = filePath.rfind(L'.');
            const std::wstring ext = dot == std::wstring::npos || filePath.size() - dot > 6 ? std::wstring{ L".oga" } : filePath.substr(dot);
            path = (dir / (std::to_wstring(job.messageId) + ext)).wstring();
            {
                std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
                f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
                if (!f)
                {
                    out.error = L"the voice note could not be saved for the engine";
                    path.clear();
                    return out;
                }
            }
            // 3. The transcriber, with the session the note is for (its folder and title shape the vocabulary) — or, for a 🔎
            //    Search note, with the fleet's folders and open tabs' titles (VOICE.md §5.6), read now so the newest tabs count.
            Voice::VoiceNote note;
            note.audioPath = path;
            note.durationSec = job.durationSec;
            note.sessionId = job.sessionId;
            if (job.forSearch || job.forText)
            {
                // §21.66: a 🎤 voice2text note has no session either — it says whatever the owner wants written, most often about
                // the fleet's projects, so it gets the Search note's vocabulary (the fleet's folders and tab titles); `forText` only
                // names it in voice.log.
                note.forSearch = true;
                note.forText = job.forText;
                FillVoiceSearchContext(*_registry, note);
            }
            else if (const auto s = _session(job.sessionId))
            {
                // The folder claude runs in (where Claude Code reads its CLAUDE.md), not the inferred one: the vocabulary is
                // the project's the session works in.
                note.workdir = s->workingDir;
                note.title = s->title;
            }
            // The claude the correction runs, read for EACH note: a claude installed or re-pointed while the bot runs is used
            // by the next note ("" = none found: the note keeps the dictionary's text and the echo says why).
            note.claudeExe = _hooks.claudeExe ? _hooks.claudeExe() : std::wstring{};
            out = voice->Transcribe(note);
        }
        catch (...)
        {
            LogSwallowedException(L"MessagingService::_voiceRun");
            out.ok = false;
            if (out.error.empty())
            {
                out.error = L"the transcription failed (an exception; see hooks.log)";
            }
        }
        // 4. The audio is the owner's voice: deleted as soon as it is transcribed, whatever the outcome (VOICE.md §8).
        if (!path.empty())
        {
            ::DeleteFileW(path.c_str());
        }
        return out;
    }

    // ===== the tick: hand the lanes over ===================================================================================

    void MessagingService::_voiceTick() noexcept
    {
        try
        {
            // §21.65: once per bot run, the tickets a run before left "transcribing" — their slots went with that run.
            if (!_voiceLostTicketsSwept.exchange(true))
            {
                _sweepLostVoiceTickets();
            }
            // §21.65: the outcomes kept for ↩ Undo of a removed slot end with the window they could serve.
            {
                const int64_t now = WallMs();
                std::lock_guard lk{ _mtx };
                for (auto it = _voiceLate.begin(); it != _voiceLate.end();)
                {
                    it = now > it->second.untilMs ? _voiceLate.erase(it) : std::next(it);
                }
            }
            // One item at a time, taken under the leaf lock and delivered outside it. A lane stays in the map while it is being
            // handed over (it is erased only when found empty at the next look), so a message the poll thread reads meanwhile
            // still joins the lane BEHIND the items being delivered and never overtakes them.
            for (int guard = 0; guard < 256; ++guard)
            {
                int64_t threadId = 0;
                VoiceLaneItem item;
                std::vector<VoiceLaneItem> album; // §21.69: the rest of the album `item` begins
                bool got = false;
                {
                    std::lock_guard lk{ _voiceMtx };
                    for (auto it = _voiceLanes.begin(); it != _voiceLanes.end();)
                    {
                        if (it->second.empty())
                        {
                            it = _voiceLanes.erase(it);
                            continue;
                        }
                        auto& front = it->second.front();
                        if ((front.isVoice && !front.done) || (front.drop && !front.drop->ready))
                        {
                            ++it; // its note is still being transcribed, or its files downloaded (§21.68): the whole lane waits
                            continue;
                        }
                        threadId = it->first;
                        item = std::move(front);
                        it->second.pop_front();
                        // §21.69: an album held here is one message per file. Its first item may go into this lane again, to be downloaded;
                        // left behind it, the others would come after that download, when the album is closed.
                        const std::wstring group = item.isVoice || item.drop ? std::wstring{} : item.msg.StrAt(L"media_group_id");
                        while (!group.empty() && !it->second.empty())
                        {
                            auto& next = it->second.front();
                            if (next.isVoice || next.drop || next.msg.StrAt(L"media_group_id") != group)
                            {
                                break;
                            }
                            album.push_back(std::move(next));
                            it->second.pop_front();
                        }
                        got = true;
                        break;
                    }
                }
                if (!got)
                {
                    break;
                }
                const auto handOver = [this, threadId](const VoiceLaneItem& held) {
                    try
                    {
                        if (held.held)
                        {
                            // A message a new thread HELD, behind a held voice note: handed over exactly as the hand-over
                            // (_adoptBoundThreads) hands a held message — straight to the topic, read as live however long the
                            // folder pick took. Through _handleMessage it would be judged by its date, and a long pick makes it
                            // a backlog question. §21.69: a file waited here for the message it replies to.
                            if (!_dropTake(held.msg, held.sessionId, threadId, false, false, true, true))
                            {
                                _handleTopicMessage(held.sessionId, held.msg, threadId, true);
                            }
                        }
                        else
                        {
                            _handleMessage(held.msg, held.edited, true);
                        }
                    }
                    catch (...)
                    {
                        // Rule #18. Recovery: this held message is dropped (logged); the lane goes on with the next one.
                        LogSwallowedException(L"MessagingService::_voiceTick (a held message)");
                    }
                };
                if (item.drop)
                {
                    _dropDeliver(threadId, item); // §21.68: the files are in: read as their caption, or put to wait for the user's words
                }
                else if (item.isVoice)
                {
                    _voiceDeliver(threadId, item);
                }
                else
                {
                    handOver(item);
                    for (const VoiceLaneItem& more : album)
                    {
                        handOver(more);
                    }
                }
            }
            // §21.65: the notes with a slot, each as soon as it is done — a note still being transcribed holds nothing back (its
            // place in the queue is its slot), so the walk takes the first DONE one wherever it is. One engine transcribes one note
            // at a time in arrival order, so they come done in that order anyway.
            for (int guard = 0; guard < 256; ++guard)
            {
                VoiceLaneItem item;
                bool got = false;
                {
                    std::lock_guard lk{ _voiceMtx };
                    for (auto it = _voiceSlots.begin(); it != _voiceSlots.end(); ++it)
                    {
                        if (it->done)
                        {
                            item = std::move(*it);
                            _voiceSlots.erase(it);
                            got = true;
                            break;
                        }
                    }
                }
                if (!got)
                {
                    break;
                }
                _voiceDeliverSlot(item.threadId, item);
            }
        }
        catch (...)
        {
            LogSwallowedException(L"MessagingService::_voiceTick");
        }
    }

    void MessagingService::_voiceDeliver(int64_t threadId, VoiceLaneItem& item) noexcept
    {
        try
        {
            const int64_t messageId = item.msg.I64At(L"message_id", 0);
            const Voice::VoiceTranscript& r = item.result;
            if (!r.ok)
            {
                _react(messageId, L"");
                const std::wstring failed = VoiceNotTranscribedHtml(r.error);
                _reply(threadId, item.forText ? WithoutMicrophone(failed) : failed, false, json::Value{}, messageId); // §21.66: no 🎤 in the voice2text topic
                _log(L"[msg] " + VoiceLogWho(item.forSearch, item.sessionId, item.forText) + L" voice note not transcribed (message " + std::to_wstring(messageId) + L"): " + r.error);
                LogNav(L"remote telegram voice " + VoiceNavWho(item.forSearch, item.sessionId, item.forText) + L" -> failed");
                return;
            }
            // The text the note says, with the caption (a recording sent with words typed under it) after it.
            std::wstring text = r.text;
            if (const std::wstring caption = item.msg.StrAt(L"caption"); !caption.empty())
            {
                text += L"\n\n" + caption;
            }
            if (item.forText)
            {
                // §21.66: the 🎤 voice2text topic's note. One that REPLIES to a text says what to change in it (§21.66.8): its 👀 turns ✍.
                if (_takeVoiceTextReply(item.msg, text, threadId))
                {
                    _log(L"[msg] " + VoiceLogWho(item.forSearch, item.sessionId, true) + L" voice note transcribed (message " + std::to_wstring(messageId) + L", " +
                         TranscriptLogFacts(r) + L"): it says what to change in a text");
                    return;
                }
                // Any other note's words ARE the answer: posted as a text of the topic (the words and nothing else, ready to copy, with
                // the topic's buttons) and read by nothing. The 👀 comes off as the text goes up. §21.69: one that replies to a file no
                // text has takes it along.
                _react(messageId, L"");
                const std::optional<DropFile> quoted = _voiceTextQuotedFile(item.msg, threadId);
                _voiceTextPost(threadId, messageId, text, r.correctionError, quoted ? std::vector<DropFile>{ *quoted } : std::vector<DropFile>{});
                _log(L"[msg] " + VoiceLogWho(item.forSearch, item.sessionId, true) + L" voice note transcribed (message " + std::to_wstring(messageId) + L", " +
                     TranscriptLogFacts(r) + L"): posted as text");
                LogNav(L"remote telegram voice voice2text -> text chars=" + std::to_wstring(text.size()));
                return;
            }
            _postVoiceEcho(threadId, messageId, r);
            _log(L"[msg] " + VoiceLogWho(item.forSearch, item.sessionId) + L" voice note transcribed (message " + std::to_wstring(messageId) + L", " +
                 TranscriptLogFacts(r) + L")");
            // The note, read as the text it says: every rule of a typed message applies (a question card takes it as its answer,
            // a note sent while Agentmaster was closed is asked about, a queued prompt's reactions land on the note itself).
            json::Value said = item.msg;
            said.Set(L"text", json::Value::MkStr(text));
            if (item.liveAtArrival)
            {
                // D2 judged at arrival (_voiceTake): _handleTopicMessage skips its backlog question for a note that came live.
                said.Set(L"am_voice_live", json::Value::MkBool(true));
            }
            _react(messageId, L"");
            if (item.forSearch)
            {
                // §21.43: the 🔎 Search topic's note is read as a search TYPED there — the topic's own reading (a request asked
                // of the Search agent, /clear, a fleet command), with the backlog rule judged at the note's arrival (the mark
                // above). This runs on the tick thread, which is safe: SearchBridge's methods may be called from any of the
                // service's threads, and `_search` changes only under `_mtx` (_askSearch says why its unlocked read holds).
                _handleSearchMessage(said, threadId);
            }
            else
            {
                // A note a new thread HELD (the session's first prompt, maybe) is handed over like the typed messages it held: as a
                // held message, which no question card takes and no backlog question asks about.
                _handleTopicMessage(item.sessionId, said, threadId, item.held);
            }
            LogNav(L"remote telegram voice " + VoiceNavWho(item.forSearch, item.sessionId) + L" -> read chars=" + std::to_wstring(text.size()));
        }
        catch (...)
        {
            // Rule #18. Recovery: this note's transcript is not read (logged); the owner sees no answer and can send it again.
            LogSwallowedException(L"MessagingService::_voiceDeliver");
        }
    }

    void MessagingService::_postVoiceEcho(int64_t threadId, int64_t noteMessageId, const Voice::VoiceTranscript& r)
    {
        bool echo = true;
        {
            std::lock_guard lk{ _voiceMtx };
            echo = _voiceEcho;
        }
        if (!echo)
        {
            return;
        }
        // Silent, quoting the note: the owner sees what the session will get before it gets it. A correction that ran and failed
        // says so under it: the text is the engine's, so a misheard word is more likely, and the reason tells the owner what to
        // fix (Claude Code missing, a timeout). MESSAGING.md §21.30 "Your words in full" (2026-12-21): the transcript is never cut
        // ("…" past 3,500 characters until then). A long note's echo goes on in the next messages (BuildVoiceEchoPages).
        const std::vector<std::wstring> pages = BuildVoiceEchoPages(r.text, r.correctionError);
        // §21.57.7: each echo message's id is remembered with its note's, so a ❌ or ➕ REPLY to any of them acts on the note's
        // prompt (a reply carries only the message it quotes, never what that one quoted). Otherwise exactly _reply's send: silent,
        // quoting the note. Each page is its own _sendText, taken in order, so the pages reach the chat in order.
        auto self = weak_from_this();
        const int64_t noteId = noteMessageId;
        for (const std::wstring& page : pages)
        {
            _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, [self, noteId](const TgResult& sent) {
                const int64_t echoId = sent.ok ? sent.result.I64At(L"message_id", 0) : 0;
                if (echoId <= 0)
                {
                    return;
                }
                const auto me = self.lock();
                if (!me)
                {
                    return;
                }
                std::lock_guard lk{ me->_mtx };
                me->_voiceEchoNotes[echoId] = noteId;
                while (me->_voiceEchoNotes.size() > kVoiceEchoNotesMax)
                {
                    me->_voiceEchoNotes.erase(me->_voiceEchoNotes.begin()); // the oldest echo (message ids grow)
                }
            }, noteMessageId);
        }
    }

    // ===== §21.65: a voice note is a queued prompt from its arrival ========================================================

    bool MessagingService::_noteWindowOpenIn(const std::wstring& sessionId, int64_t threadId) const
    {
        std::lock_guard lk{ _notesMtx };
        const auto it = _noteWindows.find(sessionId);
        // The prompt's own thread only: a prompt that waits in another topic (the session's topic was recreated) takes nothing here.
        return it != _noteWindows.end() && it->second.threadId == threadId;
    }

    bool MessagingService::_questionCardOpenFor(const std::wstring& sessionId) const
    {
        std::lock_guard lk{ _mtx };
        return std::any_of(_questionCards.begin(), _questionCards.end(), [&sessionId](const QuestionCard& c) {
            return c.sessionId == sessionId && c.model.phase == AskCardPhase::Open;
        });
    }

    std::wstring MessagingService::_queueVoiceSlot(const std::wstring& sessionId, int64_t noteMessageId, int64_t threadId)
    {
        const QueuedPrompt slot = MakeVoiceSlotPrompt(NewSessionId(), noteMessageId, threadId);
        bool inserted = false;
        bool started = true;
        bool external = false;
        RemoteWait waits = RemoteWait::None;
        _registry->Update(sessionId, [&](SessionInfo& ss) {
            if (!ss.live)
            {
                return; // closed since the look in _voiceTake: no slot, the transcript is answered the old way
            }
            // D30's place, exactly a typed message's (_queueRemotePrompt): after the phone's earlier messages, before the runner's own
            // and every left-over one — so a message typed after the note lands behind it.
            auto at = ss.queue.begin() + static_cast<std::ptrdiff_t>(FreshRemoteInsertIndex(ss.queue));
            // §21.44: read in the update that inserts it, so the state and the queue are those of this moment. A slot that only starts
            // to wait during its transcription (a turn typed at the PC meanwhile) is stamped by its fill instead.
            waits = RemotePromptWait(ss, static_cast<size_t>(std::distance(ss.queue.begin(), at)));
            at = ss.queue.insert(at, slot);
            if (waits != RemoteWait::None)
            {
                at->remoteQueuedBusyUnixMs = WallMs();
            }
            inserted = true;
            started = ss.started;
            external = ss.external;
        });
        if (!inserted)
        {
            return {};
        }
        // No ✍ and no _reacted record, on purpose (the user's pick, 2026-12-13): the note keeps its 👀 until its words are in — the
        // reaction sync shows nothing for a Pending prompt it never recorded — and the fill puts ✍ on it then.
        _log(L"[msg] " + ShortId(sessionId) + L" voice note " + std::to_wstring(noteMessageId) + L" holds its place in the queue as prompt " + ShortId(slot.id) +
             L" while it is transcribed" + (waits != RemoteWait::None ? std::wstring{ L" (waits: " } + RemoteWaitWords(waits) + L")" : std::wstring{}));
        // Its ticket goes up NOW (the user's pick, "a ticket at once"): the tick posts it without the usual beat, so ⚡ Steer can be
        // tapped while the note is transcribed — woken here rather than at the tick's next period.
        {
            std::lock_guard lk{ _mtx };
            _tickRequested = true;
        }
        _tickCv.notify_all();
        LogNav(L"remote telegram voice " + ShortId(sessionId) + L" -> slot " + ShortId(slot.id));
        if (!started && !external && _hooks.sessionAction)
        {
            // A dormant tab starts NOW, while the note is transcribed, as for a typed message (§7.1): its claude is up when the words come.
            try
            {
                _startDormantTab(sessionId, L"a voice note"); // FOLDER_GATE.md: never in a missing folder (the topic is told)
            }
            catch (...)
            {
                // Rule #18. Recovery: the slot waits; its fill tries the start again, and entering the tab starts it too.
                LogSwallowedException(L"MessagingService::_queueVoiceSlot (start)");
            }
        }
        return slot.id;
    }

    bool MessagingService::_dropVoiceSlot(const std::wstring& sessionId, const std::wstring& slotId, bool endTicket)
    {
        if (slotId.empty())
        {
            return false;
        }
        bool removed = false;
        std::vector<RemotePromptPart> files; // §21.69: what was linked to the note goes on waiting, without it
        if (!sessionId.empty())
        {
            _registry->Update(sessionId, [&](SessionInfo& ss) {
                // Only while it is still a waiting SLOT: a prompt the transcript filled is an ordinary prompt and is never taken here.
                const size_t at = FindVoiceSlot(ss.queue, slotId);
                if (at != std::wstring::npos)
                {
                    files = std::move(ss.queue[at].remoteParts);
                    ss.queue.erase(ss.queue.begin() + static_cast<std::ptrdiff_t>(at));
                    removed = true;
                }
            });
        }
        bool wake = false;
        {
            std::lock_guard lk{ _mtx };
            _voiceSteers.erase(slotId);
            // The reaction records go too, before the reaction sync's vanish check sees the prompt gone: that check would take the
            // reaction off the note, which may be another reading's by now (a /btw's, a command's) — or the caller's own choice.
            _reacted.erase(slotId);
            _reactedWhere.erase(slotId);
            _sendingMarks.erase(slotId);
            _ticketSeen.erase(slotId); // no ↩ Undo from a copy the tick saw: the note was given up, not removed by the user
            if (endTicket)
            {
                if (const auto it = _tickets.find(slotId);
                    it != _tickets.end() && (it->second.phase == TicketPhase::Live || it->second.phase == TicketPhase::MergePreview))
                {
                    it->second.phase = TicketPhase::Gone; // deleted at the next render (edited when too old to delete)
                    it->second.transcribing = false;
                    ++_ticketGen[slotId];
                    _stateDirty = true;
                    _tickRequested = true;
                    wake = true;
                }
            }
        }
        if (wake)
        {
            _tickCv.notify_all();
        }
        _dropWaitAgain(sessionId, files); // after the records are gone: its 👀 must not be taken off with them
        if (removed && _scheduler)
        {
            _scheduler->RequestAdvance(sessionId); // a prompt that waited behind the slot may go now
        }
        return removed;
    }

    void MessagingService::_noteVoiceLate(const std::wstring& slotId, const std::wstring& sessionId, bool ok, const std::wstring& text)
    {
        {
            std::lock_guard lk{ _mtx };
            _voiceSteers.erase(slotId); // its steer went with the removal: an Undo puts the prompt back, never the tap
            VoiceLate late;
            late.sessionId = sessionId;
            late.ok = ok;
            late.text = text;
            // At least as long as any Undo window that could still bring the slot back (each starts at its removal, before now).
            late.untilMs = WallMs() + kQueueUndoWindowMs;
            _voiceLate[slotId] = std::move(late);
        }
        // The second look: an Undo that put the slot back between this delivery's look and the record above found nothing to settle
        // (its own _resolveVoiceSlotLate ran before the record existed) — this call settles it then.
        _resolveVoiceSlotLate(slotId);
    }

    void MessagingService::_resolveVoiceSlotLate(const std::wstring& slotId)
    {
        std::wstring sessionId;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _voiceLate.find(slotId);
            if (it == _voiceLate.end())
            {
                return; // no outcome came while it was out of the queue (its transcription still runs, or the record was taken)
            }
            sessionId = it->second.sessionId;
        }
        // Only a slot that is BACK and still waits takes the outcome. Looked at BEFORE the record is taken: a call that finds the slot
        // still out leaves the record for the Undo's own call (taking it first would lose it to a race with that Undo).
        const auto s = _session(sessionId);
        const size_t at = s ? FindVoiceSlot(s->queue, slotId) : std::wstring::npos;
        if (at == std::wstring::npos)
        {
            return;
        }
        const int64_t noteId = TopicMessageIdOf(s->queue[at]);
        const int64_t threadId = s->queue[at].remoteThreadId > 0 ? s->queue[at].remoteThreadId : _threadOf(sessionId);
        VoiceLate late;
        {
            std::lock_guard lk{ _mtx };
            const auto it = _voiceLate.find(slotId);
            if (it == _voiceLate.end())
            {
                return; // the other caller (the Undo, or the late delivery) took it between the two looks
            }
            late = std::move(it->second);
            _voiceLate.erase(it);
        }
        if (late.ok)
        {
            // Read like an EDIT of a waiting message (§21.57.9 fix 2): the words came while the note was out of the queue, so the
            // topic's full reading (a /btw, a question card) no longer applies — but a command that would be refused is never queued.
            const QueuedEditDecision d = DecideQueuedEdit(ParseRemoteCommand(late.text));
            if (d.outcome == QueuedEditOutcome::Replace && _fillVoiceSlot(sessionId, slotId, d.text, noteId, threadId))
            {
                _log(L"[msg] " + ShortId(sessionId) + L" voice note " + std::to_wstring(noteId) + L" put back by Undo: the words that came while it was out of the queue fill prompt " +
                     ShortId(slotId));
                LogNav(L"remote telegram voice " + ShortId(sessionId) + L" -> filled after undo");
                return;
            }
            _dropVoiceSlot(sessionId, slotId, true);
            if (d.outcome != QueuedEditOutcome::Replace && threadId > 0)
            {
                _reply(threadId,
                       L"\U0001F3A4 That voice note says something that cannot be queued from here" +
                           (d.name.empty() ? std::wstring{} : L" (<code>/" + TgEscapeHtml(d.name) + L"</code>)") + L" \x2014 send it as a new message.",
                       false,
                       json::Value{},
                       noteId);
            }
            _log(L"[msg] " + ShortId(sessionId) + L" voice note " + std::to_wstring(noteId) + L" put back by Undo, but its words cannot be queued: its place was given up");
            return;
        }
        _dropVoiceSlot(sessionId, slotId, true);
        _react(noteId, L"");
        if (threadId > 0)
        {
            _reply(threadId, VoiceNotTranscribedHtml(late.text), false, json::Value{}, noteId);
        }
        _log(L"[msg] " + ShortId(sessionId) + L" voice note " + std::to_wstring(noteId) + L" put back by Undo, but it could not be transcribed (" + late.text +
             L"): its place was given up");
    }

    void MessagingService::_sweepLostVoiceTickets() noexcept
    {
        try
        {
            struct Lost
            {
                std::wstring promptId; // the slot's prompt (the ticket's key)
                std::wstring sessionId; // its session
                int64_t threadId{ 0 }; // the ticket's topic
                int64_t noteId{ 0 }; // the voice note (a reply ticket's replyTo)
            };
            std::vector<Lost> candidates;
            {
                std::lock_guard lk{ _mtx };
                for (const auto& [pid, t] : _tickets)
                {
                    if (t.transcribing && t.phase == TicketPhase::Live)
                    {
                        candidates.push_back(Lost{ pid, t.sessionId, t.threadId, t.replyTo });
                    }
                }
            }
            bool changed = false;
            for (const auto& c : candidates)
            {
                // A slot of THIS run waits in its queue: never lost. A prompt that has words already lost only its record's flag
                // (saved before the fill's render): the next render shows it as it is. Only a ticket whose slot is gone was lost.
                const SlotState state = SlotStateIn(_session(c.sessionId), c.promptId);
                if (state == SlotState::Waits)
                {
                    continue;
                }
                {
                    std::lock_guard lk{ _mtx };
                    const auto it = _tickets.find(c.promptId);
                    if (it == _tickets.end() || !it->second.transcribing || it->second.phase != TicketPhase::Live)
                    {
                        continue;
                    }
                    it->second.transcribing = false;
                    if (state == SlotState::Gone)
                    {
                        it->second.phase = TicketPhase::Gone; // deleted at its next render (edited when too old to delete)
                    }
                    ++_ticketGen[c.promptId];
                    _stateDirty = true;
                    _tickRequested = true;
                    changed = true;
                }
                if (state != SlotState::Gone)
                {
                    continue;
                }
                _react(c.noteId, L""); // its 👀 would say "being transcribed" for good
                if (c.threadId > 0 && !_sessionOfThread(c.threadId).empty())
                {
                    _reply(c.threadId, VoiceNotTranscribedHtml(kVoiceStoppedWhy), false, json::Value{}, c.noteId);
                }
                _log(L"[msg] " + ShortId(c.sessionId) + L" voice note " + std::to_wstring(c.noteId) +
                     L" was being transcribed when Agentmaster stopped: its place in the queue went with that run; the topic is asked to send it again");
                LogNav(L"remote telegram voice " + ShortId(c.sessionId) + L" -> lost at a stop");
            }
            if (changed)
            {
                _tickCv.notify_all();
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: those tickets keep "transcribing" until their next render (which ends them as removed); the notes
            // keep their 👀. Nothing is queued either way.
            LogSwallowedException(L"MessagingService::_sweepLostVoiceTickets");
        }
    }

    void MessagingService::_voiceDeliverSlot(int64_t threadId, VoiceLaneItem& item) noexcept
    {
        try
        {
            const int64_t messageId = item.msg.I64At(L"message_id", 0);
            const Voice::VoiceTranscript& r = item.result;
            const std::wstring& slotId = item.slotPromptId;
            const std::wstring who = ShortId(item.sessionId);
            const SlotState before = SlotStateIn(_session(item.sessionId), slotId);
            if (!r.ok)
            {
                if (before == SlotState::Waits)
                {
                    // Nothing will fill it: its place is given up (its ticket deleted), and the usual reply says why under the note.
                    _dropVoiceSlot(item.sessionId, slotId, true);
                    _react(messageId, L"");
                    _reply(threadId, VoiceNotTranscribedHtml(r.error), false, json::Value{}, messageId);
                    _log(L"[msg] " + who + L" voice note not transcribed (message " + std::to_wstring(messageId) + L"): " + r.error + L"; its place in the queue (prompt " +
                         ShortId(slotId) + L") was given up");
                }
                else
                {
                    // The user took it out of the queue while it was transcribed: nothing to give up and nothing to say — but a ↩ Undo
                    // must not put back a slot no transcript will fill (_noteVoiceLate keeps the failure for it).
                    _noteVoiceLate(slotId, item.sessionId, false, r.error);
                    _log(L"[msg] " + who + L" voice note not transcribed (message " + std::to_wstring(messageId) + L"): " + r.error + L"; it had left the queue already");
                }
                LogNav(L"remote telegram voice " + who + L" -> failed");
                return;
            }
            // The text the note says, with the caption (a recording sent with words typed under it) after it.
            std::wstring text = r.text;
            if (const std::wstring caption = item.msg.StrAt(L"caption"); !caption.empty())
            {
                text += L"\n\n" + caption;
            }
            if (before != SlotState::Waits)
            {
                // REMOVED while it was transcribed (🗑 Delete, a ❌ reply, the /queue list's ✖, the PC's Delete): the user took the
                // message out, so its words are never queued by themselves. They are kept for ↩ Undo, and the 🎤 line is posted while
                // an Undo can still use them (it shows what the note said, so the user can decide).
                bool undoOpen = false;
                {
                    std::lock_guard lk{ _mtx };
                    undoOpen = _queueUndo.count(slotId) > 0;
                }
                if (undoOpen)
                {
                    _postVoiceEcho(threadId, messageId, r);
                }
                _noteVoiceLate(slotId, item.sessionId, true, text);
                _log(L"[msg] " + who + L" voice note transcribed (message " + std::to_wstring(messageId) + L", " + TranscriptLogFacts(r) +
                     L"); it had left the queue: its words are kept for \x21A9 Undo only");
                LogNav(L"remote telegram voice " + who + L" -> words after removal");
                return;
            }
            _postVoiceEcho(threadId, messageId, r);
            _log(L"[msg] " + who + L" voice note transcribed (message " + std::to_wstring(messageId) + L", " + TranscriptLogFacts(r) + L"; its words fill prompt " +
                 ShortId(slotId) + L")");
            // The note, read as the text it says, with the slot's mark: the readings its ARRIVAL decided are skipped (a note prompt,
            // a question card, a gesture — none could take it then), the ones its WORDS decide still apply (/btw, a command), and a
            // plain prompt fills the slot (_queueRemotePrompt → _fillVoiceSlot). D2 was judged at arrival too: a slot is only ever
            // made for a note that came live.
            json::Value said = item.msg;
            said.Set(L"text", json::Value::MkStr(text));
            said.Set(L"am_voice_live", json::Value::MkBool(true));
            said.Set(std::wstring{ kVoiceSlotMessageKey }, json::Value::MkStr(slotId));
            _react(messageId, L""); // the 👀 comes off; the fill puts ✍ (or a steer's ⚡), another reading its own
            _handleTopicMessage(item.sessionId, said, threadId, item.held);
            const SlotState after = SlotStateIn(_session(item.sessionId), slotId);
            if (after == SlotState::Waits)
            {
                // The words were read as something else — a side question (/btw, "btw …"), a command, a refused one, a bare /add-dir:
                // the note was not a prompt after all. Its place is given up; the note's reaction is that reading's.
                _dropVoiceSlot(item.sessionId, slotId, true);
                _log(L"[msg] " + who + L" voice note " + std::to_wstring(messageId) + L" was read as something other than a prompt: its place in the queue (prompt " +
                     ShortId(slotId) + L") was given up");
            }
            else if (after == SlotState::Gone)
            {
                // Removed between the look above and the fill (the fill found no slot, and queued nothing): kept for ↩ Undo, as above.
                _noteVoiceLate(slotId, item.sessionId, true, text);
            }
            LogNav(L"remote telegram voice " + who + L" -> read chars=" + std::to_wstring(text.size()) + (after == SlotState::Filled ? L" filled" : L""));
        }
        catch (...)
        {
            // Rule #18. Recovery: the slot is given up, so nothing waits behind a prompt no transcript will fill (logged); the owner
            // can send the note again.
            LogSwallowedException(L"MessagingService::_voiceDeliverSlot");
            try
            {
                _dropVoiceSlot(item.sessionId, item.slotPromptId, true);
            }
            catch (...)
            {
                LogSwallowedException(L"MessagingService::_voiceDeliverSlot (giving the slot up)");
            }
        }
    }
}
