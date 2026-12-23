// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — the harness's way INTO the real MessagingService: MessagingServiceTestPeer, the friend Messaging.h names. It does what
// the bot's threads would — queue an item, take the one the send loop would send next, answer it as Telegram would — with no thread,
// no clock to wait for and no network. A header of its own, because the service's tests are split over files (tests_messaging_cardedits.cpp:
// the cards, MESSAGING.md §21.67; tests_voice_text.cpp: the voice2text topic, §21.66) and one program may define a class only once.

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

        /// <summary>Gives the bot its paired user and a voice2text topic with these transcripts, as a state file read at a start would.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="entries">Its transcripts, oldest first.</param>
        static void SetVoiceText(MessagingService& bot, int64_t threadId, std::vector<VoiceTextEntry> entries)
        {
            bot._ownerId = 777;
            std::lock_guard lk{ bot._mtx };
            bot._state.voiceTextThreadId = threadId;
            bot._state.voiceTextEntries = std::move(entries);
        }

        /// <summary>The transcripts the bot remembers.</summary>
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

        /// <summary>A tap on a transcript's ⬆️ Merge.</summary>
        /// <param name="bot">The service.</param>
        /// <param name="threadId">The topic's thread.</param>
        /// <param name="messageId">The transcript the button sits on.</param>
        /// <returns>The toast.</returns>
        static std::wstring TapVoiceTextMerge(MessagingService& bot, int64_t threadId, int64_t messageId)
        {
            return bot._onVoiceTextTap(std::wstring{ kVoiceTextMergeCallbackData }, threadId, messageId);
        }

        /// <summary>One tick's look for a transcript an earlier build posted with the 🎤 (_voiceTextMakePlain).</summary>
        /// <param name="bot">The service.</param>
        /// <param name="topicChecked">The start's check has found the topic.</param>
        static void VoiceTextTick(MessagingService& bot, bool topicChecked)
        {
            bot._voiceTextChecked = topicChecked;
            bot._voiceTextMakePlain();
        }

        /// <summary>Ends the rest after an edit of _voiceTextMakePlain that got no answer, as if its ten minutes were over.</summary>
        /// <param name="bot">The service.</param>
        static void EndVoiceTextRest(MessagingService& bot)
        {
            std::lock_guard lk{ bot._mtx };
            bot._voiceTextPlainRetryAtMs = 0;
        }
    };
}
