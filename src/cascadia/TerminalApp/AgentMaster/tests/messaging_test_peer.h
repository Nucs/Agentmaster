// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — the harness's way INTO the real MessagingService: MessagingServiceTestPeer, the friend Messaging.h names. It does what
// the bot's threads would — queue an item, take the one the send loop would send next, answer it as Telegram would — with no thread,
// no clock to wait for and no network. A header of its own, because the service's tests are split over files (tests_messaging_cardedits.cpp:
// the cards, MESSAGING.md §21.67; tests_voice_text.cpp: the voice2text topic, §21.66; tests_messaging_drop.cpp: dropped files, §21.68)
// and one program may define a class only once.

#pragma once

#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../Messaging.h"
#include "../MessagingModels.h"

namespace Agentmaster::Msg
{
    /// <summary>
    /// The suite's way into the service (Messaging.h names it a friend): it reads and sets what the bot's threads would, and sends
    /// one queued item the way _sendLoop does. ⚠ Only for a service that was never started: nothing here waits for a thread.
    /// </summary>
    struct MessagingServiceTestPeer
    {
        using Item = MessagingService::OutItem;

        /// <summary>Puts a topic into the bot's map and gives the bot its paired user and its name (so titles link).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="t">The topic.</param>
        static void AddTopic(MessagingService& bot, const TopicRecord& t)
        {
            bot._ownerId = 777;
            bot._linkBotName = L"standin_bot";
            std::lock_guard lk{ bot._mtx };
            bot._state.topics[t.sessionId] = t;
        }

        /// <summary>The topic's record as the bot holds it.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <returns>A copy.</returns>
        static TopicRecord Topic(MessagingService& bot, const std::wstring& id)
        {
            std::lock_guard lk{ bot._mtx };
            return bot._state.topics[id];
        }

        /// <summary>Changes the topic's record as another part of the service would.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <param name="change">The change.</param>
        static void EditTopic(MessagingService& bot, const std::wstring& id, const std::function<void(TopicRecord&)>& change)
        {
            std::lock_guard lk{ bot._mtx };
            change(bot._state.topics[id]);
        }

        /// <summary>The bot's whole state as it would be saved.</summary>
        /// <param name="bot">The service.</param>
        /// <returns>The document.</returns>
        static json::Value Saved(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            return StateToJson(bot._state);
        }

        /// <summary>The card's state in this run (made when it has none).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <returns>A reference that lives as long as the bot keeps the card.</returns>
        static auto& Card(MessagingService& bot, const std::wstring& id)
        {
            return bot._cards[id];
        }

        /// <summary>Runs the card's refresh, as the tick or a tapped button does.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <param name="force">A state change or a rename: past the edit gap.</param>
        /// <param name="ping">With sound.</param>
        /// <param name="tapped">A button on the card asked for it.</param>
        static void Refresh(MessagingService& bot, const std::wstring& id, bool force = false, bool ping = false, bool tapped = false)
        {
            bot._refreshCard(id, force, ping, tapped);
        }

        /// <summary>Posts a turn's reply, as the mirror does when the turn ends.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <param name="words">The reply (HTML).</param>
        static void Reply(MessagingService& bot, const std::wstring& id, const std::wstring& words)
        {
            TopicRecord topic = Topic(bot, id);
            MessagingService::Mirror mirror;
            bot._postFinal(id, topic, mirror, words, L"test", true);
        }

        /// <summary>Lets the card's next change go without waiting out the edit gap.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        static void PassGap(MessagingService& bot, const std::wstring& id)
        {
            std::lock_guard lk{ bot._mtx };
            bot._cards[id].lastEditMs = 0;
        }

        /// <summary>When the bot started, for the slow lane (0 = long ago), and whether its slot is free again.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="startedMs">Unix ms.</param>
        static void SlowLane(MessagingService& bot, int64_t startedMs)
        {
            bot._startedMs = startedMs;
            bot._lastCardFormatEditMs = 0;
        }

        /// <summary>How many items wait in the outbox.</summary>
        /// <param name="bot">The service.</param>
        /// <returns>The count.</returns>
        static size_t Queued(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            return bot._outbox.size();
        }

        /// <summary>Queues an item as any part of the service does.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="item">The item.</param>
        static void Enqueue(MessagingService& bot, Item item)
        {
            bot._enqueue(std::move(item));
        }

        /// <summary>Takes the item the send loop would send next: the lowest priority value, then the oldest.</summary>
        /// <param name="bot">The service.</param>
        /// <returns>The item, out of the outbox; nullopt when nothing waits.</returns>
        static std::optional<Item> Take(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            auto best = bot._outbox.end();
            for (auto it = bot._outbox.begin(); it != bot._outbox.end(); ++it)
            {
                if (best == bot._outbox.end() || static_cast<int>(it->prio) < static_cast<int>(best->prio) ||
                    (it->prio == best->prio && (it->seq < best->seq || (it->seq == best->seq && it->subSeq < best->subSeq))))
                {
                    best = it;
                }
            }
            if (best == bot._outbox.end())
            {
                return std::nullopt;
            }
            Item item = std::move(*best);
            bot._outbox.erase(best);
            return item;
        }

        /// <summary>Finishes a taken item as the send loop does: the last gate, else Telegram's answer; then its callback.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="item">The item.</param>
        /// <param name="r">What Telegram answers when the call is made.</param>
        /// <returns>True when a call was made; false when the last gate answered.</returns>
        static bool Finish(MessagingService& bot, Item& item, const TgResult& r)
        {
            std::optional<uint64_t> print;
            if (bot._editChangesNothing(item, print))
            {
                TgResult same;
                same.httpStatus = 400;
                same.description = L"Bad Request: message is not modified";
                bot._answerItem(item, same);
                return false;
            }
            bot._noteEditAnswered(item, print, r);
            bot._answerItem(item, r);
            return true;
        }

        // ----- §21.66: the voice2text topic -----

        /// <summary>Gives the bot its paired user, its name and a voice2text topic with these texts, as a state file read at a start would.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="entries">Its texts, oldest first.</param>
        static void SetVoiceText(MessagingService& bot, int64_t threadId, std::vector<VoiceTextEntry> entries)
        {
            bot._ownerId = 777;
            bot._linkBotName = L"standin_bot";
            std::lock_guard lk{ bot._mtx };
            bot._state.voiceTextThreadId = threadId;
            bot._state.voiceTextEntries = std::move(entries);
        }

        /// <summary>Changes the bot's state as another part of it, or the clock, would, and lets the next tick look at the texts.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="change">The change.</param>
        static void EditState(MessagingService& bot, const std::function<void(MessagingState&)>& change)
        {
            std::lock_guard lk{ bot._mtx };
            change(bot._state);
            bot._voiceTextLookAtMs = 0;
            bot._voiceTextRestUntilMs = 0;
        }

        /// <summary>The texts the bot remembers.</summary>
        /// <param name="bot">The service.</param>
        /// <returns>A copy, oldest first.</returns>
        static std::vector<VoiceTextEntry> VoiceTexts(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            return bot._state.voiceTextEntries;
        }

        /// <summary>
        /// Hands a finished voice note to the tick's delivery (_voiceDeliver), as the voice thread leaves it: transcribed, or failed.
        /// </summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The note's thread.</param>
        /// <param name="forText">The note is the voice2text topic's; false = `sessionId`'s own.</param>
        /// <param name="sessionId">The session of a note outside the voice2text topic ("" for one inside).</param>
        /// <param name="note">The note's message (its message_id, maybe a caption).</param>
        /// <param name="result">What the transcriber made of it.</param>
        static void DeliverVoice(MessagingService& bot, int64_t threadId, bool forText, const std::wstring& sessionId, const json::Value& note, const Voice::VoiceTranscript& result)
        {
            MessagingService::VoiceLaneItem item;
            item.seq = 1;
            item.isVoice = true;
            item.done = true;
            item.forText = forText;
            item.sessionId = sessionId;
            item.msg = note;
            item.result = result;
            item.threadId = threadId;
            bot._voiceDeliver(threadId, item);
        }

        /// <summary>A voice note arriving in a thread, as the poll thread takes it (_voiceTake), with voice notes switched on or off.</summary>
        /// <param name="bot">The service (never given a transcriber: a note that is on is answered "not available in this build").</param>
        /// <param name="threadId">The thread.</param>
        /// <param name="sessionId">The thread's session ("" for the voice2text topic).</param>
        /// <param name="note">The note's message.</param>
        /// <param name="voiceOn">AppSettings::messagingVoiceEnabled.</param>
        /// <returns>True when the note was taken (answered or queued).</returns>
        static bool TakeVoice(MessagingService& bot, int64_t threadId, const std::wstring& sessionId, const json::Value& note, bool voiceOn)
        {
            {
                std::lock_guard lk{ bot._voiceMtx };
                bot._voiceOn = voiceOn;
            }
            return bot._voiceTake(note, sessionId, threadId, false, false);
        }

        /// <summary>A message typed in the voice2text topic.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="message">The message.</param>
        static void TypeInVoiceText(MessagingService& bot, int64_t threadId, const json::Value& message)
        {
            bot._handleVoiceTextMessage(message, threadId);
        }

        /// <summary>A tapped button, as Telegram's update brings it (_handleCallback): its answer comes once everything it set off is in.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="data">The button's data.</param>
        /// <param name="threadId">The thread its message is in.</param>
        /// <param name="messageId">The message.</param>
        /// <param name="tapId">Telegram's id of the tap (the answer names it).</param>
        static void Tap(MessagingService& bot, const std::wstring& data, int64_t threadId, int64_t messageId, const std::wstring& tapId)
        {
            auto from = json::Value::MkObj();
            from.Set(L"id", json::Value::MkNum(777));
            auto message = json::Value::MkObj();
            message.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
            message.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(threadId)));
            auto cq = json::Value::MkObj();
            cq.Set(L"id", json::Value::MkStr(tapId));
            cq.Set(L"from", std::move(from));
            cq.Set(L"message", std::move(message));
            cq.Set(L"data", json::Value::MkStr(data));
            bot._handleCallback(cq);
        }

        /// <summary>Queues the answers of the taps whose work is in, as the send loop does before every call.</summary>
        /// <param name="bot">The service.</param>
        static void AnswerTaps(MessagingService& bot)
        {
            bot._answerDueTaps();
        }

        /// <summary>One tick's look at the texts (_voiceTextSync).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="topicChecked">The start's check has found the topic.</param>
        static void VoiceTextTick(MessagingService& bot, bool topicChecked = true)
        {
            bot._voiceTextChecked = topicChecked;
            bot._voiceTextSync();
        }

        /// <summary>Whether the next tick has anything to look at now (0 = at once).</summary>
        /// <param name="bot">The service.</param>
        /// <returns>The time of the next look.</returns>
        static int64_t VoiceTextLooksAt(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            return bot._voiceTextLookAtMs;
        }

        /// <summary>Keeps this service off the disk: a test that saves hundreds of times is about the chat, not the file.</summary>
        /// <param name="bot">The service.</param>
        static void NeverSave(MessagingService& bot)
        {
            bot._stateSaveDisabled = true;
        }

        /// <summary>Writes the state now, as every change of a text does (_voiceTextSaveNow).</summary>
        /// <param name="bot">The service.</param>
        static void SaveNow(MessagingService& bot)
        {
            bot._voiceTextSaveNow();
        }

        /// <summary>The bot's inline mode, as getMe reports it.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="on">supports_inline_queries.</param>
        static void SetInlineMode(MessagingService& bot, bool on)
        {
            bot._botInlineMode.store(on);
            std::lock_guard lk{ bot._mtx };
            bot._voiceTextLookAtMs = 0;
        }

        /// <summary>Gives the service this transcriber (its voice thread does not run: only Rewrite is ever asked).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="voice">The transcriber.</param>
        static void SetTranscriber(MessagingService& bot, std::shared_ptr<Voice::VoiceBridge> voice)
        {
            std::lock_guard lk{ bot._voiceMtx };
            bot._voiceOn = true;
            bot._voice = std::move(voice);
        }

        /// <summary>Whether the worker that changes texts by their owner's words has nothing left to do.</summary>
        /// <param name="bot">The service.</param>
        /// <returns>True when it is idle.</returns>
        static bool RewritesDone(MessagingService& bot)
        {
            std::lock_guard lk{ bot._voiceTextRewriteMtx };
            return bot._voiceTextRewrites.empty() && !bot._voiceTextRewriting;
        }

        /// <summary>What a new session's thread holds for its session.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The thread.</param>
        /// <returns>The held messages, or nullopt when the thread has no wizard.</returns>
        static std::optional<std::vector<json::Value>> HeldIn(MessagingService& bot, int64_t threadId)
        {
            std::lock_guard lk{ bot._mtx };
            const auto it = bot._newThreads.find(threadId);
            return it == bot._newThreads.end() ? std::nullopt : std::optional<std::vector<json::Value>>{ it->second.held };
        }

        // ----- §21.68: dropped files -----

        /// <summary>A message of the paired user's chat, as the poll thread reads it (_handleMessage).</summary>
        /// <param name="bot">The service (paired by AddTopic).</param>
        /// <param name="message">The message (from and chat included: the sender is checked first).</param>
        /// <param name="edited">The update is an edit.</param>
        static void Receive(MessagingService& bot, const json::Value& message, bool edited = false)
        {
            bot._handleMessage(message, edited);
        }

        /// <summary>
        /// The drop thread's part for every file still to come: `download` stands in for Telegram and the disk, every album counts as
        /// quiet, and the batches are handed to the tick. A file that is in is remembered as the real thread does.
        /// </summary>
        /// <param name="bot">The service.</param>
        /// <param name="download">Called once per file: why it could not be taken ("" = it is in).</param>
        static void SettleDrops(MessagingService& bot, const std::function<std::wstring(const DropFile&)>& download)
        {
            std::vector<DropFile> in;
            {
                std::lock_guard lk{ bot._voiceMtx };
                for (const auto& batch : bot._dropBatches)
                {
                    for (auto& item : batch->items)
                    {
                        if (item.settled)
                        {
                            continue; // refused before any download (over the limit)
                        }
                        item.settled = true;
                        item.why = download(item.file);
                        if (item.why.empty())
                        {
                            in.push_back(item.file);
                        }
                    }
                    batch->ready = true;
                }
                bot._dropBatches.clear();
            }
            std::lock_guard lk{ bot._mtx };
            for (auto& file : in)
            {
                file.eyes = false;
                RememberDropFile(bot._state.dropFiles, std::move(file));
            }
        }

        /// <summary>The tick's two passes that read dropped files: the lanes (_voiceTick), then the notices and the rest (_dropTick).</summary>
        /// <param name="bot">The service.</param>
        static void DropTick(MessagingService& bot)
        {
            bot._voiceTick();
            bot._dropTick();
        }

        /// <summary>Every album that is being gathered counts as complete now: its quiet time is not waited out.</summary>
        /// <param name="bot">The service.</param>
        static void CloseGathered(MessagingService& bot)
        {
            std::lock_guard lk{ bot._voiceMtx };
            for (auto& album : bot._dropGathered)
            {
                album.closeAtMs = 0;
            }
        }

        /// <summary>A tap on the waiting files' notice.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="data">kDropCallbackSend or kDropCallbackForget.</param>
        /// <param name="threadId">The topic.</param>
        /// <param name="messageId">The notice.</param>
        /// <returns>The toast.</returns>
        static std::wstring TapDrop(MessagingService& bot, std::wstring_view data, int64_t threadId, int64_t messageId)
        {
            return bot._onDropTap(std::wstring{ data }, threadId, messageId);
        }

        /// <summary>The bot's state, as it stands (what waits, what is being downloaded, what can be fetched again).</summary>
        /// <param name="bot">The service.</param>
        /// <returns>A copy.</returns>
        static MessagingState State(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            return bot._state;
        }

        /// <summary>Gives a new service another one's saved state and its paired user, as a start reads them.</summary>
        /// <param name="bot">The new service.</param>
        /// <param name="saved">Saved()'s document.</param>
        /// <param name="holdOpen">The start-up hold is still on: the windows have not brought their tabs back.</param>
        static void Restart(MessagingService& bot, const json::Value& saved, bool holdOpen)
        {
            bot._ownerId = 777;
            bot._startedMs = 1; // another run than the one that saved it
            bot._startupHoldOpen = holdOpen;
            std::lock_guard lk{ bot._mtx };
            bot._state = StateFromJson(saved).value_or(MessagingState{});
        }

        /// <summary>Ends the start-up hold.</summary>
        /// <param name="bot">The service.</param>
        static void EndStartupHold(MessagingService& bot)
        {
            bot._startupHoldOpen = false;
        }

        /// <summary>Names the dedicated topics (0 = none).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="searchThread">The 🔎 Search topic.</param>
        /// <param name="voiceTextThread">The 🎤 voice2text topic.</param>
        static void SetDedicatedTopics(MessagingService& bot, int64_t searchThread, int64_t voiceTextThread)
        {
            std::lock_guard lk{ bot._mtx };
            bot._state.searchThreadId = searchThread;
            bot._state.voiceTextThreadId = voiceTextThread;
        }

        /// <summary>Forgets a session's topic, as every way of deleting one does (its thread is gone from the chat).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        static void ForgetTopic(MessagingService& bot, const std::wstring& id)
        {
            std::lock_guard lk{ bot._mtx };
            bot._state.topics.erase(id);
        }

        /// <summary>
        /// The delete the sync plans for a topic whose session went idle. ⚠ The call itself is never made: the service counts as
        /// stopping meanwhile, so the call slot is refused (there is no client to call).
        /// </summary>
        /// <param name="bot">The service.</param>
        /// <param name="id">The session.</param>
        /// <returns>True when the topic was kept because something waits in it; false when its delete was about to go.</returns>
        static bool IdleDeleteWaits(MessagingService& bot, const std::wstring& id)
        {
            bot._idleDeleteWaitLoggedMs.erase(id);
            const bool was = bot._stop.exchange(true);
            bot._deleteTopic(id, L"idle");
            bot._stop.store(was);
            return bot._idleDeleteWaitLoggedMs.count(id) > 0;
        }

        /// <summary>Switches voice notes on with an engine that is never asked (its thread is not running): a note is taken and waits.</summary>
        /// <param name="bot">The service.</param>
        static void VoiceEngineThatNeverRuns(MessagingService& bot)
        {
            std::lock_guard lk{ bot._voiceMtx };
            bot._voiceOn = true;
            bot._voiceFactory = [] { return std::unique_ptr<Voice::VoiceBridge>{}; };
        }

        /// <summary>The transcriber's part for every note taken so far: all of them say these words.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="words">The words.</param>
        static void Transcribe(MessagingService& bot, const std::wstring& words)
        {
            std::lock_guard lk{ bot._voiceMtx };
            const auto hear = [&words](auto& items) {
                for (auto& item : items)
                {
                    if (item.isVoice && !item.done)
                    {
                        item.done = true;
                        item.result.ok = true;
                        item.result.text = words;
                    }
                }
            };
            for (auto& lane : bot._voiceLanes)
            {
                hear(lane.second);
            }
            hear(bot._voiceSlots);
            bot._voiceJobs.clear();
        }

        /// <summary>The check just before a phone prompt is sent, for its files alone (_dropFetchMissing).</summary>
        /// <param name="bot">The service (without a client: a file that is gone cannot be fetched).</param>
        /// <param name="sessionId">The session.</param>
        /// <param name="prompt">The prompt.</param>
        static void FetchMissing(MessagingService& bot, const std::wstring& sessionId, const QueuedPrompt& prompt)
        {
            bot._dropFetchMissing(sessionId, prompt);
        }
    };
}
