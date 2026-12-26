// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the Telegram service's 🎤 VOICE2TEXT topic (MESSAGING.md §21.66): a dedicated topic like 🔎 Search, made by the
// bot whenever it is missing, where a voice note comes back as TEXT with a row of buttons under it. The pure half (the records, what
// a message shows, every rule of the buttons, the texts) is MessagingVoiceText.h; the note's way in is the voice path
// (Messaging.Voice.cpp: _voiceTake routes it here by DecideVoiceNoteRoute's TranscribeForText, _voiceRun gives it the fleet's
// vocabulary, _voiceDeliver hands its words to _voiceTextPost, or to _takeVoiceTextReply when the note replies to a text). A TYPED message
// needs none of that (_takeVoiceTextTyped): its words are a text at once, or are added to the text it replies to. A picture, a file or a
// video sent as a reply is LINKED to the text (§21.69: _takeVoiceTextFiles; Messaging.Drop.cpp's _dropInVoiceText brings it here), and 🚀
// sends the words with it. Nothing is downloaded before 🚀. Plain C++ (no WinRT, no PCH).
//
// The threads:
//   tick   _ensureVoiceTextTopic (the topic made when missing, checked once per start); _voiceTextPost (a note's words); _voiceTextSync:
//          whatever does not stand where it should, or does not show what it should, is posted again or edited, one message at a time; an
//          album of files, once it is complete, and a file that waited behind a voice note (_takeVoiceTextFiles)
//   poll   _onVoiceTextTap: the buttons; _handleVoiceTextMessage: an edit from the input box, typed words, /words; a file; the editor page's
//          answer (_onVoiceTextSheetData); an edit or /words written in the chat's "All" view (_takeVoiceTextElsewhere)
//   send   the answers: _onVoiceTextPosted, _onVoiceTextPostedAgain, _onVoiceTextShown, and the second halves of the steps (a move, a
//          merge, 🚀)
//   worker _runVoiceTextRewrite (Claude changes a text); the new thread's picker (_holdForNewThread)
// Everything a tap sets off is queued in its scope (§21.28), so its button spins until the chat shows the change.
//
// How no word is lost:
//   - a text is recorded, and saved, before it is posted; one that is not posted yet is posted by the next start;
//   - the records are on disk before the chat changes by them (_voiceTextSaveNow), and a message whose edit was cut off by a stop or a
//     crash is edited again by the next start;
//   - a text that moves down is posted there first, and its old message is deleted only once the record names the new one; a move that
//     was cut off goes on from the list's order at the next start;
//   - a message that is to leave is on disk as such before Telegram is asked to take it (MessagingState::voiceTextLeaving), so none is left
//     behind with its words a second time;
//   - a step between two messages changes the records only when Telegram has taken it, and its texts are `busy` until then;
//   - new words that find their text busy wait for it, in the order they were sent in; ones that cannot be used are told, and shown when
//     nothing else shows them — a typed reply's become a text of their own;
//   - a file's own message is never deleted: one that could not be linked still stands in the chat, with the reason under it;
//   - a message found deleted takes its text with it only if the chat had shown those very words (VoiceTextWords::unseen).

#include "Messaging.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "ClaudeSpawn.h" // LogNav, LogSwallowedException
#include "MessagingDrop.h" // DroppedFileOf, AddDropMentions, DropMessageFor (§21.69)
#include "MessagingNewThread.h" // NewThreadNameForMessage, kNewThreadHeldMax
#include "MessagingVoiceText.h"

namespace Agentmaster::Msg
{
    namespace
    {
        /// <summary>The wall clock in Unix ms (a record's post time, the retry times; compared with Telegram's 48 h delete window).</summary>
        /// <returns>Milliseconds since 1970.</returns>
        int64_t WallMs() noexcept
        {
            return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
        }

        /// <summary>
        /// The parameters of the topic's createForumTopic (no thread) or of its check (editForumTopic of `threadId`): its name, and its
        /// 🎤 icon unless Telegram refused it in this run. A create also gives the creation color (fixed for the topic's life).
        /// </summary>
        /// <param name="ownerId">The paired owner's chat.</param>
        /// <param name="threadId">The topic to check (0 = a create: no thread id is sent).</param>
        /// <param name="withIcon">Send the icon (false after TopicIconRefused in this run).</param>
        /// <returns>The call's parameters.</returns>
        /// <exception cref="std::bad_alloc">If the object cannot be allocated.</exception>
        json::Value VoiceTextTopicParams(int64_t ownerId, int64_t threadId, bool withIcon)
        {
            auto p = json::Value::MkObj();
            p.Set(L"chat_id", json::Value::MkNum(static_cast<double>(ownerId)));
            if (threadId > 0)
            {
                p.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(threadId)));
            }
            p.Set(L"name", json::Value::MkStr(std::wstring{ kVoiceTextTopicName }));
            if (threadId <= 0)
            {
                // Only a create takes a color: Telegram fixes it at creation (editForumTopic has no icon_color).
                p.Set(L"icon_color", json::Value::MkNum(static_cast<double>(VoiceTextTopicColor())));
            }
            if (withIcon)
            {
                p.Set(L"icon_custom_emoji_id", json::Value::MkStr(std::wstring{ kVoiceTextTopicIconId }));
            }
            return p;
        }

        /// <summary>Why a call failed, in the words a log line or a toast shows (Telegram's description, else the transport's or the HTTP status).</summary>
        /// <param name="r">The answer.</param>
        /// <returns>The words.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        std::wstring WhyNot(const TgResult& r)
        {
            if (!r.description.empty())
            {
                return r.description;
            }
            return r.transportFailed ? std::wstring{ L"no answer from Telegram" } : L"HTTP " + std::to_wstring(r.httpStatus);
        }

        /// <summary>
        /// The outbox key of everything that changes one text's message: a newer edit takes the place of one still waiting, and a delete takes
        /// its place too (an edit after it would only be refused).
        /// </summary>
        /// <param name="messageId">The message.</param>
        /// <returns>The key.</returns>
        /// <exception cref="std::bad_alloc">If the key cannot be allocated.</exception>
        std::wstring VoiceTextOutboxKey(int64_t messageId)
        {
            return L"v2t:" + std::to_wstring(messageId);
        }

        /// <summary>
        /// Whether a message replies to one of the BOT's: words that do were meant to be added somewhere, and the user must hear when they were
        /// not. A reply to a message of their own says nothing of the kind: that one has no text any more, or it never had one.
        /// </summary>
        /// <param name="msg">The message.</param>
        /// <param name="threadId">Its topic.</param>
        /// <returns>True when it quotes a bot's message.</returns>
        bool RepliesToBot(const json::Value& msg, int64_t threadId)
        {
            const json::Value* quoted = QuotedMessageOf(msg, threadId);
            const json::Value* from = quoted ? quoted->Find(L"from") : nullptr;
            return from && from->type == json::Value::Type::Obj && from->BoolAt(L"is_bot", false);
        }
    }

    // ===== the topic =================================================================================================

    void MessagingService::_ensureVoiceTextTopic()
    {
        bool voiceOn = false;
        {
            std::lock_guard lk{ _voiceMtx };
            voiceOn = _voiceOn;
        }
        int64_t thread = 0;
        {
            std::lock_guard lk{ _mtx };
            thread = _state.voiceTextThreadId;
        }
        if (thread == 0 && !voiceOn)
        {
            // MADE only while voice notes are on: with them off every note there would be refused, and a topic nobody asked for would only sit in
            // the list. Turning them on makes it at the next tick. One that is there is checked below either way: what is typed there becomes a
            // text without any voice note, and _voiceTextSync keeps no text right before the check has found the topic.
            return;
        }
        const int64_t now = WallMs();
        if (thread == 0)
        {
            // MAKE it: the owner's "on the next update or next time you launch it will auto create itself as it's missing". Paced and
            // gated like the Search topic's create (§21.18 / §21.51): a refusal waits kVoiceTextRetryMs, a chat whose creates are
            // paused makes none (each refused create can leave a "topic was created" notice no bot can delete).
            if (now < _voiceTextCreateRetryAtMs || _topicCreatesPaused(now) || !_awaitCallSlot(L"createForumTopic"))
            {
                return;
            }
            bool withIcon = !_voiceTextIconRefused;
            TgResult r = _api->Call(L"createForumTopic", VoiceTextTopicParams(_ownerId, 0, withIcon), 20000);
            if (!r.ok && withIcon && TopicIconRefused(r.httpStatus, r.description))
            {
                // Telegram did not take the 🎤: the topic is made without an icon in this run (its violet bubble shows the name's
                // first letter), and the next start tries the icon again. The state icons and the Search topic's are not touched.
                _voiceTextIconRefused = true;
                withIcon = false;
                _log(L"[msg] Telegram refused the voice2text topic's icon (" + r.description + L"): it is made without one");
                if (!_awaitCallSlot(L"createForumTopic"))
                {
                    return;
                }
                r = _api->Call(L"createForumTopic", VoiceTextTopicParams(_ownerId, 0, false), 20000);
            }
            if (!r.ok)
            {
                _handleTickFlood(L"createForumTopic", r); // a 429: a short verdict waited out here, a long one parks the method
                _voiceTextCreateRetryAtMs = WallMs() + kVoiceTextRetryMs;
                if (r.TopicHomeRefused())
                {
                    _pauseTopicCreates(r.description); // §21.51: every create of the chat waits (it sets the status line itself)
                }
                else
                {
                    _log(L"[msg] the voice2text topic could not be created (" + WhyNot(r) + L"); tried again in " + std::to_wstring(kVoiceTextRetryMs / 1000) + L" s");
                }
                return;
            }
            _noteTopicCreateWorked(L""); // §21.51: a pause of the chat (this was its probe) ends here
            const int64_t made = r.result.I64At(L"message_thread_id", 0);
            if (made <= 0)
            {
                // An answer without a thread id names no topic to post into: asked again later, never every tick.
                _voiceTextCreateRetryAtMs = WallMs() + kVoiceTextRetryMs;
                _log(L"[msg] the voice2text topic's create answered without a thread id; tried again in " + std::to_wstring(kVoiceTextRetryMs / 1000) + L" s");
                return;
            }
            {
                std::lock_guard lk{ _mtx };
                _state.voiceTextThreadId = made;
                _state.ForgetVoiceTextMessages(); // an older topic's: messages of no topic now
                _voiceTextLookAtMs = 0; // a text that never got a message is posted here
                _stateDirty = true;
            }
            // Made in this run: it is there, so the start's check has nothing to ask.
            _voiceTextChecked = true;
            _voiceTextGoneAnswers = 0;
            _log(L"[msg] topic created: voice2text (thread " + std::to_wstring(made) + (withIcon ? L", icon \U0001F3A4)" : L", no icon)"));
            LogNav(L"remote telegram voice2text topic created thread=" + std::to_wstring(made));
            _sendText(made, VoiceTextIntroHtml(), true, SendPriority::Final, L"", json::Value{}, nullptr);
            return;
        }
        if (_voiceTextChecked || now < _voiceTextCheckRetryAtMs)
        {
            return;
        }
        // CHECK it, once per bot start: the user may have deleted the topic while Agentmaster was closed, and nothing else would tell —
        // the Search topic learns it from its start note, this topic posts nothing until a voice note comes. The probe sets its OWN
        // name and icon: an editForumTopic that changes no field answers "ok" even for a dead topic (tdlib/telegram-bot-api#944, the
        // outbox's probe, §21.51), while one with them finds a dead topic "not found" — and puts back a name the user changed.
        if (!_awaitCallSlot(L"editForumTopic"))
        {
            return; // stopping, or a long 429 parks topic edits: a later tick checks
        }
        const bool withIcon = !_voiceTextIconRefused;
        const TgResult r = _api->Call(L"editForumTopic", VoiceTextTopicParams(_ownerId, thread, withIcon), 20000);
        if (r.ok || r.TopicNotModified())
        {
            _voiceTextChecked = true;
            _voiceTextGoneAnswers = 0;
            {
                std::lock_guard lk{ _mtx };
                _voiceTextLookAtMs = 0; // from now on _voiceTextSync may edit and post: it looks at every text once
            }
            _log(L"[msg] voice2text topic (thread " + std::to_wstring(thread) + L") is there: name \x201C" + std::wstring{ kVoiceTextTopicName } + L"\x201D" +
                 (withIcon ? L", icon \U0001F3A4" : L", no icon"));
            return;
        }
        if (_handleTickFlood(L"editForumTopic", r))
        {
            _voiceTextCheckRetryAtMs = WallMs() + kVoiceTextRetryMs; // flood control: never again before the gap
            return;
        }
        if (withIcon && TopicIconRefused(r.httpStatus, r.description))
        {
            // The icon is refused, not the topic: the next tick checks again without it (no verdict about the topic yet).
            _voiceTextIconRefused = true;
            _log(L"[msg] Telegram refused the voice2text topic's icon (" + r.description + L"): it is checked without one");
            return;
        }
        if (r.ThreadNotFound())
        {
            // One answer is never the verdict (MESSAGING_OUTBOX.md §8): a wrong one would leave the old topic, with its texts,
            // beside a new empty one. The second, kVoiceTextGoneProbeGapMs later, is.
            if (++_voiceTextGoneAnswers < 2)
            {
                _voiceTextCheckRetryAtMs = WallMs() + kVoiceTextGoneProbeGapMs;
                _log(L"[msg] voice2text topic (thread " + std::to_wstring(thread) + L"): Telegram did not find it (" + r.description + L"); asked again in " +
                     std::to_wstring(kVoiceTextGoneProbeGapMs / 1000) + L" s");
                return;
            }
            bool forgot = false;
            {
                std::lock_guard lk{ _mtx };
                // Only if it is still the topic this check asked about (the outbox's probes may have replaced it meanwhile).
                if (_state.voiceTextThreadId == thread)
                {
                    _state.voiceTextThreadId = 0;
                    _state.ForgetVoiceTextMessages();
                    _stateDirty = true;
                    forgot = true;
                }
            }
            _voiceTextGoneAnswers = 0;
            _log(L"[msg] voice2text topic (thread " + std::to_wstring(thread) + L") is gone in Telegram (two checks)" +
                 (forgot ? std::wstring{ L"; a new one is made" } : std::wstring{ L"; it was replaced already" }));
            return;
        }
        // No verdict (no answer, another refusal): asked again later, never on every tick.
        _voiceTextGoneAnswers = 0;
        _voiceTextCheckRetryAtMs = WallMs() + kVoiceTextRetryMs;
        _log(L"[msg] voice2text topic (thread " + std::to_wstring(thread) + L") not checked (" + WhyNot(r) + L"); asked again in " +
             std::to_wstring(kVoiceTextRetryMs / 1000) + L" s");
    }

    // ===== a text's message: posted, and kept right ==================================================================

    VoiceTextLook MessagingService::_voiceTextLookLocked() const noexcept
    {
        VoiceTextLook look;
        look.wordButtons = _state.voiceTextWordButtons;
        look.inputBox = !_botInlineMode.load();
        return look;
    }

    void MessagingService::_voiceTextTouchLocked() noexcept
    {
        _voiceTextLookAtMs = 0;
        _tickRequested = true;
    }

    void MessagingService::_voiceTextSaveNow()
    {
        {
            std::lock_guard lk{ _mtx };
            _stateDirty = true;
            _lastStateSaveMs = 0; // due now: the gap between saves only spares the disk from the fleet's steady changes
        }
        _saveStateIfDirty(false);
    }

    void MessagingService::_voiceTextPost(int64_t threadId, int64_t noteMessageId, const std::wstring& text, const std::wstring& correctionError, const std::vector<DropFile>& files)
    {
        const std::wstring words = NormalizeVoiceTextWords(text);
        if (words.empty())
        {
            // Silence or noise: no text to show, so no record either. (A typed message without words never gets here: _takeVoiceTextTyped.)
            _reply(threadId, VoiceTextNoWordsHtml(), false, json::Value{}, noteMessageId);
            _log(L"[msg] voice2text topic: note " + std::to_wstring(noteMessageId) + L" holds no words");
            return;
        }
        bool recorded = false;
        {
            std::lock_guard lk{ _mtx };
            // Recorded only in the topic it belongs to: a note whose topic was made again while it was transcribed is posted where its
            // thread's posts now go (the outbox moves them), but the new topic's list starts empty.
            if (threadId > 0 && threadId == _state.voiceTextThreadId && noteMessageId > 0 &&
                FindVoiceTextEntryByNote(_state.voiceTextEntries, noteMessageId) == std::wstring::npos)
            {
                VoiceTextEntry e;
                e.words.noteMessageId = noteMessageId;
                e.words.text = words;
                e.words.files = files;
                e.words.unseen = true; // until Telegram has taken it: a restart before that posts it then
                AppendVoiceTextEntry(_state.voiceTextEntries, std::move(e));
                _stateDirty = true;
                recorded = true;
            }
        }
        if (recorded)
        {
            _voiceTextSaveNow(); // the words exist nowhere else yet
            _voiceTextPostEntry(noteMessageId);
            for (const DropFile& file : files)
            {
                if (file.eyes)
                {
                    _react(file.messageId, kDropLinkedReaction); // 🤝: it goes with this text (an album wears one, on its first item)
                }
            }
        }
        else
        {
            for (const std::wstring& page : VoiceTextCopyPages(words))
            {
                _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, nullptr, noteMessageId);
            }
        }
        if (!correctionError.empty())
        {
            // The correction failed: its reason follows in a message of ITS OWN — under the words, where a session's echo puts it, a copy
            // of the text would take it along. Silent, quoting the same note.
            _reply(threadId, VoiceTextNotCorrectedHtml(correctionError), false, json::Value{}, noteMessageId);
        }
        _log(L"[msg] voice2text topic: note " + std::to_wstring(noteMessageId) + L" goes up as text (" + std::to_wstring(words.size()) + L" chars" +
             (files.empty() ? std::wstring{} : L", " + std::to_wstring(files.size()) + L" file(s)") + (correctionError.empty() ? L"" : L", not corrected: said under it") +
             (recorded ? L"" : L", without buttons: its topic was made again") + L")");
    }

    void MessagingService::_voiceTextPostEntry(int64_t noteMessageId)
    {
        std::lock_guard show{ _voiceTextShowMtx };
        int64_t threadId = 0;
        uint32_t base = 0;
        VoiceTextView view;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            size_t at = FindVoiceTextEntryByNote(entries, noteMessageId);
            threadId = _state.voiceTextThreadId;
            if (at == std::wstring::npos || threadId <= 0 || entries[at].messageId > 0 || entries[at].posting)
            {
                return; // gone, there already, on its way — or no topic yet: the one made next gets it
            }
            // Telegram puts the message at the END of the topic, so its record goes to the end of the list: "the text above" stays true.
            std::rotate(entries.begin() + static_cast<std::ptrdiff_t>(at), entries.begin() + static_cast<std::ptrdiff_t>(at) + 1, entries.end());
            at = entries.size() - 1;
            view = BuildVoiceTextView(entries, at, _voiceTextLookLocked(), WallMs());
            base = VoiceTextBase(entries[at].words.text);
            entries[at].posting = true; // last: nothing after it here can throw and leave it set
        }
        const uint32_t hash = VoiceTextViewHash(view);
        try
        {
            auto self = weak_from_this();
            // Keyed: the outbox then tries it until Telegram answers (§21.50), and holds the topic's later posts behind it.
            _sendText(threadId, view.html, true, SendPriority::Final, L"v2tp:" + std::to_wstring(noteMessageId), VoiceTextKeyboard(view.rows),
                      [self, noteMessageId, hash, base](const TgResult& r) {
                          if (const auto me = self.lock())
                          {
                              me->_onVoiceTextPosted(noteMessageId, hash, base, r);
                          }
                      },
                      noteMessageId);
        }
        catch (...)
        {
            // Nothing was queued: the text is still to be posted, and the caller's catch reports the failure (Rule #18: logged there).
            std::lock_guard lk{ _mtx };
            if (const size_t at = FindVoiceTextEntryByNote(_state.voiceTextEntries, noteMessageId); at != std::wstring::npos)
            {
                _state.voiceTextEntries[at].posting = false;
            }
            _voiceTextTouchLocked();
            throw;
        }
    }

    void MessagingService::_onVoiceTextPosted(int64_t noteMessageId, uint32_t hash, uint32_t base, const TgResult& r) noexcept
    {
        try
        {
            const int64_t posted = r.ok ? r.result.I64At(L"message_id", 0) : 0;
            // A 400 is Telegram's no to THIS message, the same one next time — unless it is about the topic, which is made again.
            const bool refused = !r.ok && r.httpStatus == 400 && !r.ThreadNotFound();
            std::wstring alone;
            int64_t threadId = 0;
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                const size_t at = FindVoiceTextEntryByNote(entries, noteMessageId);
                if (at != std::wstring::npos && entries[at].messageId <= 0)
                {
                    VoiceTextEntry& e = entries[at];
                    e.posting = false;
                    if (posted > 0)
                    {
                        e.messageId = posted;
                        e.postedMs = WallMs();
                        e.shown = hash;
                        e.words.unseen = VoiceTextBase(e.words.text) != base; // changed while the post was on its way: the tick edits it
                    }
                    else if (refused)
                    {
                        alone = e.words.text;
                        threadId = _state.voiceTextThreadId;
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
                    }
                    else
                    {
                        _voiceTextRestUntilMs = WallMs() + (r.ThreadNotFound() ? kVoiceTextRetryMs : kVoiceTextRestMs);
                    }
                    _stateDirty = true; // a restart must find the message, or know that there is none
                    _voiceTextTouchLocked(); // and the text above it now has one below
                }
            }
            _tickCv.notify_all();
            if (posted > 0)
            {
                _voiceTextSaveNow(); // a start that did not know of this message would post the text a second time
                _log(L"[msg] voice2text: the text of note " + std::to_wstring(noteMessageId) + L" is message " + std::to_wstring(posted));
                return;
            }
            if (!alone.empty())
            {
                // The words matter, the buttons do not: they go up as they are, over as many messages as they need.
                for (const std::wstring& page : VoiceTextCopyPages(alone))
                {
                    _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, nullptr, noteMessageId);
                }
            }
            _log(L"[msg] voice2text: Telegram did not take the text of note " + std::to_wstring(noteMessageId) + L" (" + WhyNot(r) + L")" +
                 (alone.empty() ? L"; it is posted again later" : L"; its words go up without buttons"));
        }
        catch (...)
        {
            // Rule #18. Recovery: the record keeps what it knows; a text without a message is posted again by a later tick or start.
            LogSwallowedException(L"MessagingService::_onVoiceTextPosted");
        }
    }

    void MessagingService::_voiceTextSync()
    {
        std::vector<VoiceTextChange> ready;
        std::vector<int64_t> posts;
        int64_t again = 0; // the message of the text that is posted again
        int64_t edit = 0;
        bool sheetOver = false;
        bool sweep = false;
        {
            std::lock_guard lk{ _mtx };
            const int64_t now = WallMs();
            if (now < _voiceTextLookAtMs)
            {
                return; // nearly every tick: every message shows what it should, and nothing ends yet
            }
            auto& entries = _state.voiceTextEntries;
            int64_t next = INT64_MAX; // when something ends by itself
            for (const VoiceTextChange& change : _voiceTextChanges)
            {
                const size_t at = FindVoiceTextEntryByNote(entries, change.noteMessageId);
                if (at == std::wstring::npos || !entries[at].busy) // else its step still runs, and the step's end looks here again
                {
                    ready.push_back(change); // a copy: it stays in line until _voiceTextChange has used it, so nothing later can get ahead of it
                }
            }
            if (_state.voiceTextSheetMessageId > 0)
            {
                const int64_t over = _state.voiceTextSheetPostedMs + kVoiceTextSheetStaysMs;
                sheetOver = now >= over;
                next = sheetOver ? next : (std::min)(next, over);
            }
            const bool mayAct = _voiceTextChecked && now >= _voiceTextRestUntilMs;
            if (now < _voiceTextRestUntilMs)
            {
                next = (std::min)(next, _voiceTextRestUntilMs);
            }
            // One edit of the tick's own at a time: these only follow what the user did, and must not fill the chat's budget. The answer to
            // the one on its way looks here again.
            const bool waits = std::any_of(entries.begin(), entries.end(), [](const VoiceTextEntry& e) { return e.queued != 0; });
            const VoiceTextLook look = _voiceTextLookLocked();
            const size_t outOfPlace = FirstVoiceTextToPostAgain(entries); // from this one on, every text gets a new message
            for (size_t i = entries.size(); i-- > 0;)
            {
                VoiceTextEntry& e = entries[i];
                if (e.ask != VoiceTextAsk::None)
                {
                    if (now >= e.askUntilMs)
                    {
                        e.ask = VoiceTextAsk::None;
                        e.askUntilMs = 0;
                    }
                    else
                    {
                        next = (std::min)(next, e.askUntilMs);
                    }
                }
                if (e.unfoldUntilMs != 0)
                {
                    if (now >= e.unfoldUntilMs)
                    {
                        e.unfoldUntilMs = 0;
                    }
                    else
                    {
                        next = (std::min)(next, e.unfoldUntilMs);
                    }
                }
                if (!mayAct || e.busy)
                {
                    continue;
                }
                if (e.messageId <= 0)
                {
                    if (!e.posting)
                    {
                        posts.push_back(e.words.noteMessageId);
                    }
                }
                else if (edit == 0 && !waits && i < outOfPlace && VoiceTextViewHash(BuildVoiceTextView(entries, i, look, now)) != e.shown)
                {
                    edit = e.messageId; // the newest first: that is where the user looks. A text out of its place gets its look with its new message
                }
            }
            again = mayAct && outOfPlace != std::wstring::npos ? entries[outOfPlace].messageId : 0;
            for (VoiceTextLeaving& m : _state.voiceTextLeaving)
            {
                if (mayAct && !m.asked)
                {
                    // The end of its move takes them all away together (_onVoiceTextPostedAgain). This is for one that ended otherwise: a stop, a crash,
                    // a post that Telegram holds back.
                    m.sinceMs = m.sinceMs == 0 ? now : m.sinceMs;
                    const int64_t until = outOfPlace == std::wstring::npos ? now : m.sinceMs + kVoiceTextLeaveWaitMs;
                    sweep = sweep || now >= until;
                    next = now >= until ? next : (std::min)(next, until);
                }
            }
            _voiceTextLookAtMs = next;
        }
        if (sheetOver)
        {
            _endVoiceTextSheet();
        }
        for (auto& change : ready)
        {
            _voiceTextChange(std::move(change));
        }
        if (again > 0)
        {
            _voiceTextPostAgain(again, 0, false, 0); // before a new text's post: that one belongs below it
        }
        if (sweep)
        {
            _voiceTextSweep();
        }
        for (auto note = posts.rbegin(); note != posts.rend(); ++note)
        {
            _voiceTextPostEntry(*note); // the oldest first, so they stand in the topic in their old order
        }
        if (edit > 0)
        {
            _voiceTextShow(edit, SendPriority::WorkLogEdit);
        }
    }

    void MessagingService::_voiceTextShow(int64_t messageId, SendPriority prio, bool endsStep)
    {
        std::lock_guard show{ _voiceTextShowMtx };
        VoiceTextView view;
        uint32_t hash = 0;
        uint32_t base = 0;
        bool passing = false;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return;
            }
            VoiceTextEntry& e = entries[at];
            if (e.busy && !endsStep)
            {
                return; // the end of its step shows it, with whatever changed meanwhile
            }
            view = BuildVoiceTextView(entries, at, _voiceTextLookLocked(), WallMs());
            hash = VoiceTextViewHash(view);
            base = VoiceTextBase(e.words.text);
            if (hash == (e.queued != 0 ? e.queued : e.shown))
            {
                // The message shows just this already, or is about to: two texts with the same words traded places, or a change is in the
                // part of a long text that its short form leaves out.
                if (e.words.unseen && e.queued == 0)
                {
                    e.words.unseen = false;
                    _stateDirty = true;
                }
                if (endsStep)
                {
                    e.busy = false;
                    _voiceTextTouchLocked();
                }
                return;
            }
            e.queued = hash;
            passing = e.ask != VoiceTextAsk::None || e.unfoldUntilMs != 0;
        }
        try
        {
            if (passing)
            {
                // No record holds a question or an unfolded text. Were the app to end before the next save, the next start would want the
                // usual look, find it in the record as the one the message shows, and leave the other one standing for good. The save
                // writes "not known" for a message whose edit is on its way (VoiceTextEntriesToJson).
                _voiceTextSaveNow();
            }
            auto self = weak_from_this();
            _editText(messageId, view.html, prio, VoiceTextOutboxKey(messageId), VoiceTextKeyboard(view.rows), [self, messageId, hash, base, endsStep](const TgResult& r) {
                if (const auto me = self.lock())
                {
                    me->_onVoiceTextShown(messageId, hash, base, endsStep, r);
                }
            });
        }
        catch (...)
        {
            // Nothing was queued: a later tick edits it, and the caller's catch reports the failure (Rule #18: logged there).
            std::lock_guard lk{ _mtx };
            if (const size_t at = FindVoiceTextEntry(_state.voiceTextEntries, messageId); at != std::wstring::npos)
            {
                VoiceTextEntry& e = _state.voiceTextEntries[at];
                e.queued = 0;
                e.busy = e.busy && !endsStep;
            }
            _voiceTextTouchLocked();
            throw;
        }
    }

    void MessagingService::_onVoiceTextShown(int64_t messageId, uint32_t hash, uint32_t base, bool endsStep, const TgResult& r) noexcept
    {
        try
        {
            const bool taken = r.ok || r.NotModified(); // "not modified": an earlier try went through and its answer was lost
            const bool gone = VoiceTextEditTargetGone(r.httpStatus, r.description);
            std::wstring alone;
            int64_t threadId = 0;
            bool known = false;
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                if (const size_t at = FindVoiceTextEntry(entries, messageId); at != std::wstring::npos)
                {
                    known = true;
                    VoiceTextEntry& e = entries[at];
                    if (e.queued == hash)
                    {
                        e.queued = 0; // else a newer edit waits behind this one, and its answer counts
                    }
                    if (endsStep)
                    {
                        e.busy = false;
                    }
                    const bool sameWords = VoiceTextBase(e.words.text) == base;
                    if (taken)
                    {
                        e.shown = hash;
                        e.words.unseen = e.words.unseen && !sameWords;
                    }
                    else if (gone)
                    {
                        _voiceTextGoneLocked(messageId);
                    }
                    else if (r.httpStatus == 400)
                    {
                        // Telegram's no to this very look, the same one next time: never asked for again. Words that nothing shows yet
                        // still have to reach the user.
                        e.shown = hash;
                        if (e.words.unseen && sameWords)
                        {
                            alone = e.words.text;
                            threadId = _state.voiceTextThreadId;
                            e.words.unseen = false;
                        }
                    }
                    else
                    {
                        _voiceTextRestUntilMs = WallMs() + kVoiceTextRestMs; // nothing about the message (the user blocked the bot): later
                    }
                    _stateDirty = true;
                    _voiceTextTouchLocked();
                }
            }
            _tickCv.notify_all();
            if (taken || !known)
            {
                return;
            }
            for (const std::wstring& page : alone.empty() ? std::vector<std::wstring>{} : VoiceTextCopyPages(alone))
            {
                _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, nullptr, messageId);
            }
            _log(L"[msg] voice2text: message " + std::to_wstring(messageId) +
                 (gone ? std::wstring{ L" is gone (deleted in Telegram)" } :
                         L" could not be edited (" + WhyNot(r) + L")" + (alone.empty() ? L"" : L"; its new words go up in a message of their own")));
        }
        catch (...)
        {
            // Rule #18. Recovery: the text is free for the next tap; what its message shows is worked out again by the next tick.
            LogSwallowedException(L"MessagingService::_onVoiceTextShown");
            if (endsStep)
            {
                _voiceTextFree({ messageId });
            }
        }
    }

    void MessagingService::_voiceTextGoneLocked(int64_t messageId) noexcept
    {
        auto& entries = _state.voiceTextEntries;
        const size_t at = FindVoiceTextEntry(entries, messageId);
        if (at == std::wstring::npos)
        {
            return;
        }
        if (entries[at].words.unseen)
        {
            VoiceTextEntry again; // everything about the old message goes; the words are posted by the tick
            again.words = std::move(entries[at].words);
            entries[at] = std::move(again);
        }
        else
        {
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
        }
        _stateDirty = true;
        _voiceTextTouchLocked();
    }

    void MessagingService::_voiceTextFree(std::initializer_list<int64_t> messageIds) noexcept
    {
        {
            std::lock_guard lk{ _mtx };
            for (const int64_t id : messageIds)
            {
                if (const size_t at = FindVoiceTextEntry(_state.voiceTextEntries, id); at != std::wstring::npos)
                {
                    _state.voiceTextEntries[at].busy = false;
                }
            }
            _voiceTextTouchLocked();
        }
        _tickCv.notify_all();
    }

    // ===== the buttons ===============================================================================================

    std::wstring MessagingService::_onVoiceTextTap(const std::wstring& data, int64_t threadId, int64_t messageId)
    {
        const VoiceTextTap tap = ParseVoiceTextTap(data);
        LogNav(L"remote telegram voice2text " + data.substr((std::min)(data.size(), kVoiceTextCallbackPrefix.size())) + L" msg=" + std::to_wstring(messageId) + L" thread=" +
               std::to_wstring(threadId));
        {
            std::lock_guard lk{ _mtx };
            const auto& leaving = _state.voiceTextLeaving;
            if (std::any_of(leaving.begin(), leaving.end(), [messageId](const VoiceTextLeaving& m) { return m.messageId == messageId; }))
            {
                return std::wstring{ kVoiceTextBusyToast }; // its text stands further down already, and this message goes in a moment
            }
        }
        if (const int64_t file = ParseVoiceTextUnlink(data); file > 0)
        {
            return _voiceTextUnlink(messageId, file); // a ✖ of the list below: it names its file, so it is no plain tap
        }
        switch (tap)
        {
        case VoiceTextTap::Up:
        case VoiceTextTap::Down:
            return _voiceTextMove(messageId, tap == VoiceTextTap::Up, 0);
        case VoiceTextTap::Merge:
            return _voiceTextMerge(messageId, 0);
        case VoiceTextTap::Copy:
            return _voiceTextCopy(messageId);
        case VoiceTextTap::BoxOff:
            return VoiceTextBoxOffToast(!_botInlineMode.load());
        case VoiceTextTap::Sheet:
            return _voiceTextSheet(messageId);
        case VoiceTextTap::Send:
        case VoiceTextTap::SendAgain:
            return _voiceTextSend(messageId, tap == VoiceTextTap::SendAgain);
        case VoiceTextTap::Delete:
            return _voiceTextAsk(messageId, VoiceTextAsk::Delete);
        case VoiceTextTap::DeleteYes:
            return _voiceTextDelete(messageId);
        case VoiceTextTap::Keep:
            return _voiceTextAsk(messageId, VoiceTextAsk::None);
        case VoiceTextTap::Undo:
            return _voiceTextUndo(messageId);
        case VoiceTextTap::Files:
            return _voiceTextAsk(messageId, VoiceTextAsk::Files);
        case VoiceTextTap::None:
        default:
            return {}; // a button of a newer build: this one does not know it
        }
    }

    void MessagingService::_voiceTextStepEdit(int64_t tappedId, int64_t editedId, const VoiceTextView& view, std::function<void(const TgResult&)> onDone)
    {
        try
        {
            // The records still say what the messages show NOW, but for the edited one they say "not known" (VoiceTextEntriesToJson): a crash
            // before its answer makes the next start edit it back, and the step simply did not happen.
            _voiceTextSaveNow();
            _editText(editedId, view.html, SendPriority::Final, VoiceTextOutboxKey(editedId), VoiceTextKeyboard(view.rows), std::move(onDone));
        }
        catch (...)
        {
            // Nothing was queued: both texts are free again (a busy pair would refuse every tap until the next start), and the caller's
            // catch reports the failure (Rule #18: logged there, with its stack).
            {
                std::lock_guard lk{ _mtx };
                if (const size_t at = FindVoiceTextEntry(_state.voiceTextEntries, editedId); at != std::wstring::npos)
                {
                    _state.voiceTextEntries[at].queued = 0;
                }
            }
            _voiceTextFree({ tappedId, editedId });
            throw;
        }
    }

    std::wstring MessagingService::_voiceTextMove(int64_t messageId, bool up, int attempt)
    {
        std::unique_lock show{ _voiceTextShowMtx };
        VoiceTextNeighborPlan plan;
        VoiceTextView view;
        uint32_t hash = 0; // the neighbor's edit (0 = this move needs none)
        int64_t neighborId = 0;
        bool posts = false;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            plan = PlanVoiceTextMove(entries, messageId, up);
            if (plan.verdict == VoiceTextNeighborVerdict::Go)
            {
                const int64_t now = WallMs();
                posts = VoiceTextMovePosts(entries, (std::min)(plan.tapped, plan.neighbor), [now](int64_t postedMs) { return !CardTooOldToDelete(postedMs, now); });
                neighborId = entries[plan.neighbor].messageId;
                if (!posts || !up)
                {
                    // The neighbor's message as it will be: the view of a copy of the list in which the two have traded already.
                    std::vector<VoiceTextEntry> after = entries;
                    if (posts)
                    {
                        std::swap(after[plan.tapped], after[plan.neighbor]);
                    }
                    else
                    {
                        SwapVoiceTextWords(after[plan.tapped], after[plan.neighbor]);
                    }
                    view = BuildVoiceTextView(after, posts ? plan.tapped : plan.neighbor, _voiceTextLookLocked(), now);
                    hash = VoiceTextViewHash(view);
                    if (posts)
                    {
                        // This edit is asked for even when it changes nothing (a text in the middle keeps its look): Telegram's answer says
                        // whether the message is there. Without this the last gate would answer it by itself (§21.67).
                        _shownEdits.Forget(neighborId);
                    }
                    _stateDirty = true; // a save before the answer writes "not known" for this message (VoiceTextEntriesToJson)
                    entries[plan.neighbor].queued = hash; // from here on nothing in this scope can throw
                }
                entries[plan.neighbor].busy = true;
                entries[plan.tapped].busy = true;
            }
        }
        const std::wstring toast = VoiceTextMoveToast(plan.verdict, up);
        if (plan.verdict != VoiceTextNeighborVerdict::Go)
        {
            _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + (up ? L" not moved up: " : L" not moved down: ") + toast);
            return toast;
        }
        if (hash == 0)
        {
            show.unlock(); // _voiceTextPostAgain takes it; the two texts are busy, so nothing gets in between
            _voiceTextPostAgain(neighborId, messageId, up, attempt);
            return toast;
        }
        auto self = weak_from_this();
        _voiceTextStepEdit(messageId, neighborId, view, [self, messageId, neighborId, up, attempt, posts, hash](const TgResult& r) {
            if (const auto me = self.lock())
            {
                me->_onVoiceTextMoveEdited(messageId, neighborId, up, attempt, posts, hash, r);
            }
        });
        return toast;
    }

    void MessagingService::_onVoiceTextMoveEdited(int64_t messageId, int64_t neighborId, bool up, int attempt, bool posts, uint32_t hash, const TgResult& r) noexcept
    {
        try
        {
            if (posts && (r.ok || r.NotModified()))
            {
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    if (const size_t neighbor = FindVoiceTextEntry(entries, neighborId); neighbor != std::wstring::npos)
                    {
                        VoiceTextEntry& n = entries[neighbor];
                        n.shown = hash;
                        n.queued = n.queued == hash ? 0 : n.queued;
                        n.words.unseen = false; // the edit carried its words, and a busy text gets no others
                        _stateDirty = true;
                    }
                }
                _voiceTextPostAgain(messageId, neighborId, up, attempt); // the neighbor is there: the tapped text goes below it
                return;
            }
            if (r.ok || r.NotModified())
            {
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    const size_t tapped = FindVoiceTextEntry(entries, messageId);
                    const size_t neighbor = FindVoiceTextEntry(entries, neighborId);
                    if (tapped != std::wstring::npos && neighbor != std::wstring::npos)
                    {
                        SwapVoiceTextWords(entries[tapped], entries[neighbor]);
                        entries[neighbor].words.unseen = false;
                        entries[tapped].words.unseen = true; // the message that showed them has just been given other words
                    }
                    if (neighbor != std::wstring::npos)
                    {
                        VoiceTextEntry& n = entries[neighbor];
                        n.shown = hash;
                        n.queued = n.queued == hash ? 0 : n.queued;
                        n.busy = false;
                    }
                    _stateDirty = true;
                    _voiceTextTouchLocked();
                }
                _tickCv.notify_all();
                _voiceTextSaveNow(); // the neighbor's old words are in no message until the next edit is in
                // The tapped message stays busy until it shows its new words: a second tap on it in between would be about words the user
                // does not see there yet.
                _voiceTextShow(messageId, SendPriority::Final, true);
                _log(L"[msg] voice2text: messages " + std::to_wstring(messageId) + L" and " + std::to_wstring(neighborId) + L" traded their texts (" + (up ? L"up)" : L"down)"));
                return;
            }
            const bool gone = VoiceTextEditTargetGone(r.httpStatus, r.description);
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                if (const size_t neighbor = FindVoiceTextEntry(entries, neighborId); neighbor != std::wstring::npos)
                {
                    entries[neighbor].queued = 0;
                    if (gone)
                    {
                        _voiceTextGoneLocked(neighborId);
                    }
                }
            }
            _voiceTextFree({ messageId, neighborId });
            if (gone)
            {
                // The user deleted the neighbor in Telegram (only the edit can tell): the next one on that side is the neighbor.
                _log(L"[msg] voice2text: message " + std::to_wstring(neighborId) + L" is gone (deleted in Telegram); message " + std::to_wstring(messageId) + L" moves past it");
                _toastScopeTaps(attempt + 1 < kVoiceTextNeighborTriesMax ? _voiceTextMove(messageId, up, attempt + 1) :
                                                                           VoiceTextMoveToast(VoiceTextNeighborVerdict::NoNeighbor, up));
                return;
            }
            const std::wstring why = WhyNot(r);
            _log(L"[msg] voice2text: Telegram refused the move of message " + std::to_wstring(messageId) + L" (" + why + L")");
            _toastScopeTaps(L"Telegram did not take the move: " + why);
        }
        catch (...)
        {
            // Rule #18. Recovery: both texts are free, the records say what they said, and the next tick makes the messages show that.
            LogSwallowedException(L"MessagingService::_onVoiceTextMoveEdited");
            _voiceTextFree({ messageId, neighborId });
        }
    }

    void MessagingService::_voiceTextPostAgain(int64_t messageId, int64_t passedId, bool up, int attempt)
    {
        try
        {
            std::lock_guard show{ _voiceTextShowMtx };
            int64_t threadId = 0;
            int64_t noteMessageId = 0;
            uint32_t shown = 0;
            VoiceTextView view;
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                const size_t at = FindVoiceTextEntry(entries, messageId);
                const size_t passed = FindVoiceTextEntry(entries, passedId);
                threadId = _state.voiceTextThreadId;
                if (passedId == 0 && at != std::wstring::npos && entries[at].busy)
                {
                    return; // it is on its way already, or a step has it: the end of either looks here again
                }
                if (at != std::wstring::npos && threadId > 0 && (passedId == 0 || passed != std::wstring::npos))
                {
                    const int64_t now = WallMs();
                    const VoiceTextLook look = _voiceTextLookLocked();
                    view = BuildVoiceTextView(entries, at, look, now);
                    // A copy takes the words its message shows in that moment. They are the text's own when the message shows just what it
                    // should and no edit of it is on its way; else what the new one shows is not known, and the tick edits it.
                    const bool upToDate = entries[at].queued == 0 && entries[at].shown == VoiceTextViewHash(view);
                    if (passed != std::wstring::npos)
                    {
                        // The buttons of its new place: the view of a copy of the list in which the two have traded already. The words are the
                        // same in both views, since a place changes only the buttons.
                        std::vector<VoiceTextEntry> after = entries;
                        std::swap(after[at], after[passed]);
                        view = BuildVoiceTextView(after, passed, look, now);
                    }
                    shown = upToDate ? VoiceTextViewHash(view) : 0;
                    noteMessageId = entries[at].words.noteMessageId;
                    entries[at].busy = true; // last: nothing in this scope can throw after it
                }
            }
            if (view.html.empty())
            {
                // The topic was found gone between two calls of the move, and its texts were forgotten with it (_settleGoneThread).
                _voiceTextFree({ messageId, passedId });
                return;
            }
            const auto number = [](int64_t n) { return json::Value::MkNum(static_cast<double>(n)); };
            OutItem item;
            item.prio = SendPriority::Final;
            item.key = L"v2tc:" + std::to_wstring(messageId); // nothing ever takes its place; a keyed call is tried until Telegram answers (§21.50)
            item.method = L"copyMessage";
            item.params = json::Value::MkObj();
            item.params.Set(L"chat_id", number(_ownerId));
            item.params.Set(L"message_thread_id", number(threadId));
            item.params.Set(L"from_chat_id", number(_ownerId));
            item.params.Set(L"message_id", number(messageId));
            item.params.Set(L"disable_notification", json::Value::MkBool(true));
            if (noteMessageId > 0)
            {
                auto reply = json::Value::MkObj();
                reply.Set(L"message_id", number(noteMessageId));
                reply.Set(L"allow_sending_without_reply", json::Value::MkBool(true)); // the user may have deleted the recording: the text goes all the same
                item.params.Set(L"reply_parameters", std::move(reply));
            }
            item.params.Set(L"reply_markup", VoiceTextKeyboard(view.rows));
            auto self = weak_from_this();
            item.onDone = [self, messageId, passedId, up, attempt, shown](const TgResult& r) {
                if (const auto me = self.lock())
                {
                    me->_onVoiceTextPostedAgain(messageId, passedId, up, attempt, shown, r);
                }
            };
            _enqueue(std::move(item));
        }
        catch (...)
        {
            // Nothing was queued: the texts are free again (busy ones would refuse every tap until the next start), and the caller's catch
            // reports the failure (Rule #18: logged there, with its stack).
            _voiceTextFree({ messageId, passedId });
            throw;
        }
    }

    void MessagingService::_onVoiceTextPostedAgain(int64_t messageId, int64_t passedId, bool up, int attempt, uint32_t shown, const TgResult& r) noexcept
    {
        try
        {
            const int64_t posted = r.ok ? r.result.I64At(L"message_id", 0) : 0;
            const bool gone = VoiceTextCopySourceGone(r.httpStatus, r.description);
            // A 400 is Telegram's no to THIS copy, the same one next time — unless it is about the topic, which is made again.
            const bool refused = !r.ok && r.httpStatus == 400 && !gone && !r.ThreadNotFound();
            bool known = false;
            bool over = false; // every text stands in its place now, or stays where it is
            int64_t next = 0; // the text that goes down after this one
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                const int64_t now = WallMs();
                const size_t passed = FindVoiceTextEntry(entries, passedId);
                if (passed != std::wstring::npos)
                {
                    entries[passed].busy = false;
                }
                if (const size_t at = FindVoiceTextEntry(entries, messageId); at != std::wstring::npos)
                {
                    known = true;
                    VoiceTextEntry& e = entries[at];
                    e.busy = false;
                    if (posted > 0)
                    {
                        _state.voiceTextLeaving.push_back({ messageId, e.words.noteMessageId, e.postedMs, VoiceTextLeft::Moved }); // first: the only step here that can throw
                        e.messageId = posted;
                        e.postedMs = now;
                        e.shown = shown;
                        e.queued = 0; // an edit of the old message says nothing about the new one
                        if (passed != std::wstring::npos)
                        {
                            std::swap(entries[at], entries[passed]);
                        }
                    }
                    else if (gone)
                    {
                        _voiceTextGoneLocked(messageId);
                    }
                    else if (passedId == 0 && refused)
                    {
                        PutVoiceTextsInChatOrder(entries); // asked for again at every look, it would be refused at every look
                    }
                    else if (passedId == 0)
                    {
                        _voiceTextRestUntilMs = now + (r.ThreadNotFound() ? kVoiceTextRetryMs : kVoiceTextRestMs); // the user blocked the bot: later
                    }
                    const size_t follower = FirstVoiceTextToPostAgain(entries);
                    over = follower == std::wstring::npos || (passedId == 0 && posted == 0 && !gone);
                    if (!over && !entries[follower].busy) // one that another step has goes down when that step ends
                    {
                        next = entries[follower].messageId;
                    }
                    _stateDirty = true;
                }
                _voiceTextTouchLocked(); // the buttons around the two, once everything stands in its place
            }
            if (!known)
            {
                _tickCv.notify_all();
                return; // its topic is gone, and its texts with it
            }
            const std::wstring who = L"[msg] voice2text: message " + std::to_wstring(messageId);
            const std::wstring other = std::to_wstring(passedId);
            if (posted > 0)
            {
                _voiceTextSaveNow(); // before the old message goes: a record that still named it would lose its text at the next start
            }
            // The rest of the move at once, and in a tap's scope: its button spins until the topic is right. The old messages go together after
            // the last post, so what the user sees meanwhile is the old order with the new one growing below it, never a wrong one.
            if (over)
            {
                _voiceTextSweep(); // refused half-way, too: what has gone down must not stand there twice
            }
            else if (next > 0)
            {
                _voiceTextPostAgain(next, 0, false, 0);
            }
            _tickCv.notify_all();
            if (posted > 0)
            {
                _log(who + (passedId > 0 ? L" went below message " + other + (up ? L" (up)" : L" (down)") : std::wstring{ L" followed it down" }) + L": it is message " +
                     std::to_wstring(posted) + L" now");
                return;
            }
            if (gone)
            {
                _log(who + L" is gone (deleted in Telegram)" + (passedId > 0 && up ? L"; message " + other + L" moves past it" : std::wstring{}));
                if (passedId > 0)
                {
                    // ⬆️: "the text above" is the nearest one still there. ⬇️: the tapped message itself went while its neighbor was asked for.
                    _toastScopeTaps(!up                                             ? std::wstring{ kVoiceTextUnknownToast } :
                                    attempt + 1 < kVoiceTextNeighborTriesMax ? _voiceTextMove(passedId, true, attempt + 1) :
                                                                               VoiceTextMoveToast(VoiceTextNeighborVerdict::NoNeighbor, true));
                }
                return;
            }
            const std::wstring why = WhyNot(r);
            _log(who + L" could not be posted again (" + why + L")" +
                 (passedId > 0 ? L": nothing moved" :
                  refused      ? L"; the texts keep the order the chat shows" :
                                 L"; tried again later"));
            if (passedId > 0)
            {
                _toastScopeTaps(L"Telegram did not take the move: " + why);
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the texts are free, and the next tick goes on with whatever the list still asks for.
            LogSwallowedException(L"MessagingService::_onVoiceTextPostedAgain");
            _voiceTextFree({ messageId, passedId });
        }
    }

    std::wstring MessagingService::_voiceTextMerge(int64_t messageId, int attempt)
    {
        std::lock_guard show{ _voiceTextShowMtx };
        VoiceTextNeighborPlan plan;
        VoiceTextView view;
        uint32_t hash = 0;
        int64_t aboveId = 0;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            plan = PlanVoiceTextMerge(entries, messageId);
            if (plan.verdict == VoiceTextNeighborVerdict::Go)
            {
                // The upper message as it will be: with the words of both, and nothing below it when the tapped text was the last.
                std::vector<VoiceTextEntry> after = entries;
                MergeVoiceTextWords(after[plan.neighbor], after[plan.tapped], plan.merged);
                after.erase(after.begin() + static_cast<std::ptrdiff_t>(plan.tapped));
                view = BuildVoiceTextView(after, plan.neighbor, _voiceTextLookLocked(), WallMs());
                hash = VoiceTextViewHash(view);
                aboveId = entries[plan.neighbor].messageId;
                _stateDirty = true; // a save before the answer writes "not known" for this message (VoiceTextEntriesToJson)
                entries[plan.neighbor].queued = hash; // from here on nothing in this scope can throw
                entries[plan.neighbor].busy = true;
                entries[plan.tapped].busy = true;
            }
        }
        const std::wstring toast = VoiceTextMergeToast(plan.verdict);
        if (plan.verdict != VoiceTextNeighborVerdict::Go)
        {
            _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" not merged: " + toast);
            return toast;
        }
        auto self = weak_from_this();
        _voiceTextStepEdit(messageId, aboveId, view, [self, messageId, aboveId, merged = plan.merged, attempt, hash](const TgResult& r) {
            if (const auto me = self.lock())
            {
                me->_onVoiceTextMergeEdited(messageId, aboveId, merged, attempt, hash, r);
            }
        });
        return toast;
    }

    void MessagingService::_onVoiceTextMergeEdited(int64_t messageId, int64_t aboveId, const std::wstring& merged, int attempt, uint32_t hash, const TgResult& r) noexcept
    {
        try
        {
            if (r.ok || r.NotModified())
            {
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    const size_t above = FindVoiceTextEntry(entries, aboveId);
                    const size_t tapped = FindVoiceTextEntry(entries, messageId);
                    if (above != std::wstring::npos)
                    {
                        VoiceTextEntry& a = entries[above];
                        MergeVoiceTextWords(a, tapped != std::wstring::npos ? entries[tapped] : VoiceTextEntry{}, merged);
                        a.words.unseen = false;
                        a.shown = hash;
                        a.queued = a.queued == hash ? 0 : a.queued;
                        a.busy = false;
                    }
                    if (tapped != std::wstring::npos)
                    {
                        const VoiceTextEntry& t = entries[tapped];
                        _state.voiceTextLeaving.push_back({ messageId, t.words.noteMessageId, t.postedMs, VoiceTextLeft::Merged }); // may throw: the text then just stays
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(tapped));
                    }
                    _stateDirty = true;
                    _voiceTextTouchLocked();
                }
                _tickCv.notify_all();
                _voiceTextSaveNow(); // before the message that still shows the lower words goes
                _voiceTextSweep(); // in this answer's tap scope: the button spins until it is in
                _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" merged into message " + std::to_wstring(aboveId) + L" (" + std::to_wstring(merged.size()) +
                     L" chars)");
                return;
            }
            const bool gone = VoiceTextEditTargetGone(r.httpStatus, r.description);
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                if (const size_t above = FindVoiceTextEntry(entries, aboveId); above != std::wstring::npos)
                {
                    entries[above].queued = 0;
                    if (gone)
                    {
                        _voiceTextGoneLocked(aboveId);
                    }
                }
            }
            _voiceTextFree({ messageId, aboveId });
            if (gone)
            {
                // The text above was deleted in Telegram (only the edit can tell): "the text above" is the nearest one still there.
                _log(L"[msg] voice2text: message " + std::to_wstring(aboveId) + L" is gone (deleted in Telegram); the merge of message " + std::to_wstring(messageId) +
                     L" goes on with the text above it");
                _toastScopeTaps(attempt + 1 < kVoiceTextNeighborTriesMax ? _voiceTextMerge(messageId, attempt + 1) : VoiceTextMergeToast(VoiceTextNeighborVerdict::NoNeighbor));
                return;
            }
            const std::wstring why = WhyNot(r);
            _log(L"[msg] voice2text: Telegram refused the merge of message " + std::to_wstring(messageId) + L" into message " + std::to_wstring(aboveId) + L" (" + why + L")");
            _toastScopeTaps(L"Telegram did not take the merge: " + why);
        }
        catch (...)
        {
            // Rule #18. Recovery: both texts are free, the records say what they said, and the next tick makes the messages show that.
            LogSwallowedException(L"MessagingService::_onVoiceTextMergeEdited");
            _voiceTextFree({ messageId, aboveId });
        }
    }

    std::wstring MessagingService::_voiceTextCopy(int64_t messageId)
    {
        std::wstring whole; // a text that no single message holds
        int64_t threadId = 0;
        bool open = false;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            VoiceTextEntry& e = entries[at];
            if (VoiceTextOneTapHtml(e.words.text).size() > kTelegramMessageMaxChars)
            {
                whole = e.words.text;
                threadId = _state.voiceTextThreadId;
            }
            else
            {
                const int64_t now = WallMs();
                open = now >= e.unfoldUntilMs;
                e.unfoldUntilMs = open ? now + kVoiceTextUnfoldMs : 0;
                e.ask = VoiceTextAsk::None;
                _voiceTextLookAtMs = open ? (std::min)(_voiceTextLookAtMs, e.unfoldUntilMs) : _voiceTextLookAtMs;
            }
        }
        if (!whole.empty())
        {
            const std::vector<std::wstring> pages = VoiceTextCopyPages(whole);
            for (const std::wstring& page : pages)
            {
                _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, nullptr, messageId);
            }
            return L"The whole text is below, in " + std::to_wstring(pages.size()) + L" messages. One tap on each copies it.";
        }
        _voiceTextShow(messageId, SendPriority::Final);
        return open ? L"Now tap the words: that copies all of them." : L"";
    }

    std::wstring MessagingService::_voiceTextAsk(int64_t messageId, VoiceTextAsk ask)
    {
        std::wstring toast = ask == VoiceTextAsk::Delete ? L"Delete this text?" : std::wstring{ ask == VoiceTextAsk::Files ? kVoiceTextFilesToast : std::wstring_view{} };
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            VoiceTextEntry& e = entries[at];
            if (e.busy)
            {
                return std::wstring{ kVoiceTextBusyToast };
            }
            if (ask == VoiceTextAsk::Files && e.words.files.empty())
            {
                ask = VoiceTextAsk::None; // a 📎 drawn before the last file went: there is nothing to list, and the edit below takes it away
                toast = kVoiceTextNoSuchFileToast;
            }
            e.ask = ask;
            e.askUntilMs = ask == VoiceTextAsk::None ? 0 : WallMs() + kVoiceTextAskMs;
            _voiceTextLookAtMs = ask == VoiceTextAsk::None ? _voiceTextLookAtMs : (std::min)(_voiceTextLookAtMs, e.askUntilMs);
        }
        _voiceTextShow(messageId, SendPriority::Final);
        return toast;
    }

    std::wstring MessagingService::_voiceTextUnlink(int64_t messageId, int64_t fileMessageId)
    {
        std::optional<DropFile> off;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            VoiceTextEntry& e = entries[at];
            if (e.busy)
            {
                return std::wstring{ kVoiceTextBusyToast };
            }
            off = UnlinkVoiceTextFile(e.words, fileMessageId);
            // The list stays for the next file, with its time beginning anew; the last one takes it along.
            const bool more = !e.words.files.empty();
            e.ask = more ? VoiceTextAsk::Files : VoiceTextAsk::None;
            e.askUntilMs = more ? WallMs() + kVoiceTextAskMs : 0;
            _voiceTextLookAtMs = more ? (std::min)(_voiceTextLookAtMs, e.askUntilMs) : _voiceTextLookAtMs;
        }
        if (!off)
        {
            _voiceTextShow(messageId, SendPriority::Final); // the ✖ of a list drawn before: the user gets the one that is true now
            return std::wstring{ kVoiceTextNoSuchFileToast };
        }
        _voiceTextSaveNow(); // before the message stops naming it: a restart would link it again
        _voiceTextShow(messageId, SendPriority::Final);
        if (off->eyes)
        {
            _react(off->messageId, L"");
        }
        _log(L"[msg] voice2text: file message " + std::to_wstring(fileMessageId) + L" taken off message " + std::to_wstring(messageId));
        return VoiceTextUnlinkedToast(off->name);
    }

    std::wstring MessagingService::_voiceTextDelete(int64_t messageId)
    {
        std::vector<DropFile> files; // of a text that was never sent: they stay in the chat, and go with nothing any more
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            if (entries[at].busy)
            {
                return std::wstring{ kVoiceTextBusyToast };
            }
            _state.voiceTextLeaving.push_back({ messageId, entries[at].words.noteMessageId, entries[at].postedMs, VoiceTextLeft::Deleted });
            if (entries[at].words.sentMs == 0)
            {
                // A file that did go to a session keeps its 🤝: it says so, and there is nothing to take back.
                files = std::move(entries[at].words.files);
            }
            entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
            _stateDirty = true;
            _voiceTextTouchLocked(); // the texts around it may be the first or the last now
        }
        _tickCv.notify_all();
        _voiceTextSaveNow(); // a crash before the delete is through: the next start knows that the message is to go
        _voiceTextSweep();
        for (const DropFile& file : files)
        {
            if (file.eyes)
            {
                _react(file.messageId, L"");
            }
        }
        _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" deleted by its owner");
        return std::wstring{ kVoiceTextDeletedToast };
    }

    std::wstring MessagingService::_voiceTextUndo(int64_t messageId)
    {
        bool newer = false;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            VoiceTextEntry& e = entries[at];
            if (e.busy)
            {
                return std::wstring{ kVoiceTextBusyToast };
            }
            newer = e.words.otherIsNewer;
            if (!UndoVoiceTextWords(e.words))
            {
                return L"There is nothing to undo.";
            }
        }
        _voiceTextSaveNow();
        _voiceTextShow(messageId, SendPriority::Final);
        return newer ? L"\x21AA The change is back." : L"\x21A9 The old words are back.";
    }

    // ===== 🚀 a new session ===========================================================================================

    std::wstring MessagingService::_voiceTextSend(int64_t messageId, bool again)
    {
        const int64_t now = WallMs();
        std::wstring words;
        std::vector<DropFile> files;
        std::wstring asked;
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            VoiceTextEntry& e = entries[at];
            if (e.busy)
            {
                return std::wstring{ kVoiceTextBusyToast };
            }
            if (e.words.sentMs > 0 && !again)
            {
                asked = VoiceTextSendAgainToast(e.words.sentMs, now);
                e.ask = VoiceTextAsk::SendAgain;
                e.askUntilMs = now + kVoiceTextAskMs;
                _voiceTextLookAtMs = (std::min)(_voiceTextLookAtMs, e.askUntilMs);
            }
            else
            {
                words = e.words.text;
                files = e.words.files;
                e.ask = VoiceTextAsk::None;
                e.busy = true;
            }
        }
        if (!asked.empty())
        {
            _voiceTextShow(messageId, SendPriority::Final);
            return asked;
        }
        // Every way out from here frees the text first, and shows it: the question it may have worn is answered.
        const auto giveUp = [this, messageId] {
            _voiceTextFree({ messageId });
            _voiceTextShow(messageId, SendPriority::Final);
        };
        try
        {
            if (int64_t until = 0; _topicCreatesPaused(now, &until))
            {
                // §21.51: Telegram refuses topics for the whole chat right now. No create is asked for: it would only be one refusal more.
                giveUp();
                return L"Telegram refuses new threads right now. Try again at " + TgClockText(until, now) + L".";
            }
            // §21.69: the prompt names the files' temporary copies, as a caption's prompt does. They are fetched from now on, while the user
            // answers the thread's questions; what is not there yet when the prompt goes is fetched then.
            const std::wstring prompt = AddDropMentions(words, DropPathsOf(files));
            _dropFetchAhead(files);
            OutItem item;
            item.prio = SendPriority::Final;
            item.method = L"createForumTopic";
            item.params = json::Value::MkObj();
            item.params.Set(L"chat_id", json::Value::MkNum(static_cast<double>(_ownerId)));
            item.params.Set(L"name", json::Value::MkStr(NewThreadNameForMessage(words))); // as Telegram names a thread opened from "All"
            auto self = weak_from_this();
            item.onDone = [self, messageId, prompt](const TgResult& r) {
                if (const auto me = self.lock())
                {
                    me->_onVoiceTextThreadMade(messageId, prompt, r);
                }
            };
            _enqueue(std::move(item));
        }
        catch (...)
        {
            _voiceTextFree({ messageId }); // the caller's catch reports the failure (Rule #18: logged there)
            throw;
        }
        return L"\U0001F680 Opening a thread for it\x2026";
    }

    void MessagingService::_onVoiceTextThreadMade(int64_t messageId, const std::wstring& prompt, const TgResult& r) noexcept
    {
        try
        {
            const int64_t thread = r.ok ? r.result.I64At(L"message_thread_id", 0) : 0;
            if (thread <= 0)
            {
                const std::wstring why = WhyNot(r);
                if (r.TopicHomeRefused())
                {
                    _pauseTopicCreates(why); // §21.51: Telegram refuses topics for the whole chat — every create waits
                }
                _log(L"[msg] voice2text: no thread could be opened for message " + std::to_wstring(messageId) + L" (" + why + L")");
                _voiceTextFree({ messageId });
                _voiceTextShow(messageId, SendPriority::Final);
                _toastScopeTaps(L"No thread could be opened: " + why);
                return;
            }
            _noteTopicCreateWorked(L""); // §21.51: a pause of the chat ends with any create that works
            {
                // The thread's wizard, as a thread the user opens from "All" gets it: no name of its own, so the session is named after
                // its folder (or by AI).
                std::lock_guard lk{ _mtx };
                auto& nt = _newThreads[thread];
                nt.topicName.clear();
                nt.lastUseMs = WallMs();
                _stateDirty = true;
            }
            LogNav(L"remote telegram voice2text send msg=" + std::to_wstring(messageId) + L" -> new thread " + std::to_wstring(thread));
            auto self = weak_from_this();
            // The words are posted IN the thread, so the session's topic shows what it was started with; that post is the prompt's message.
            _sendText(
                thread, VoiceTextPromptHtml(WallMs(), prompt), true, SendPriority::Final, L"", json::Value{},
                [self, messageId, thread, prompt](const TgResult& posted) {
                    if (const auto me = self.lock())
                    {
                        me->_onVoiceTextPromptPosted(messageId, thread, prompt, posted);
                    }
                },
                0, false, nullptr, nullptr, false);
        }
        catch (...)
        {
            // Rule #18. Recovery: the text is free, and its 🚀 can be tapped again; a thread opened meanwhile has a wizard, and is deleted
            // when nobody uses it (_newThreadsTick).
            LogSwallowedException(L"MessagingService::_onVoiceTextThreadMade");
            _voiceTextFree({ messageId });
        }
    }

    void MessagingService::_onVoiceTextPromptPosted(int64_t messageId, int64_t threadId, const std::wstring& prompt, const TgResult& r) noexcept
    {
        try
        {
            const int64_t posted = r.ok ? r.result.I64At(L"message_id", 0) : 0;
            if (posted <= 0)
            {
                const std::wstring why = WhyNot(r);
                _log(L"[msg] voice2text: the words of message " + std::to_wstring(messageId) + L" could not be posted in thread " + std::to_wstring(threadId) + L" (" + why + L")");
                _voiceTextFree({ messageId });
                _voiceTextShow(messageId, SendPriority::Final);
                _toastScopeTaps(L"The text could not be sent: " + why);
                _abortUntouchedNewThread(threadId, L"the voice2text topic's words could not be posted in it");
                return;
            }
            // The thread holds that post for its session exactly as it holds a message the user writes there: the 👀, the picker counting
            // it, the first prompt of the session it starts.
            auto user = json::Value::MkObj();
            user.Set(L"id", json::Value::MkNum(static_cast<double>(_ownerId)));
            auto held = json::Value::MkObj();
            held.Set(L"message_id", json::Value::MkNum(static_cast<double>(posted)));
            held.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(threadId)));
            held.Set(L"date", json::Value::MkNum(static_cast<double>(WallMs() / 1000)));
            held.Set(L"chat", user);
            held.Set(L"from", std::move(user));
            held.Set(L"text", json::Value::MkStr(prompt));
            if (!FindDropMentions(prompt).empty())
            {
                // Read as a dropped file's caption is (§21.68.3): never as the session's note or a side question, which would lose the files.
                held.Set(std::wstring{ kDropMessageKey }, json::Value::MkBool(true));
            }
            // On a worker of its own, as every opened thread (_openNewSessionThread): the picker looks at every listed folder, and this is
            // the send loop's thread, which every other message waits for.
            std::thread([self = weak_from_this(), threadId, held = std::move(held)]() noexcept {
                try
                {
                    if (const auto me = self.lock())
                    {
                        me->_holdForNewThread(threadId, held, false);
                    }
                }
                catch (...)
                {
                    // Rule #18. Recovery: the thread shows the words but no picker; the user's next message there posts it.
                    LogSwallowedException(L"MessagingService (hold a voice2text prompt)");
                }
            }).detach();
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                if (const size_t at = FindVoiceTextEntry(entries, messageId); at != std::wstring::npos)
                {
                    VoiceTextWords& w = entries[at].words;
                    w.sentMs = WallMs();
                    w.sentThreadId = threadId; // a file linked to the text from now on finds its prompt by these two, while it waits there
                    w.sentMessageId = posted;
                    w.other.clear(); // sent as it is: there is nothing left to undo
                    w.otherIsNewer = false;
                    _stateDirty = true;
                }
            }
            _voiceTextSaveNow(); // before the message says ✅: a record that did not know would send the words again without asking
            _voiceTextShow(messageId, SendPriority::Final, true); // ✅, still in the tap's scope
            _toastScopeTaps(L"\U0001F680 Sent. Its thread is first in the list and asks for the folder.");
            _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" sent to a new session's thread " + std::to_wstring(threadId) + L" (" +
                 std::to_wstring(prompt.size()) + L" chars)");
        }
        catch (...)
        {
            // Rule #18. Recovery: the text is free; whether its thread got the words shows in that thread.
            LogSwallowedException(L"MessagingService::_onVoiceTextPromptPosted");
            _voiceTextFree({ messageId });
        }
    }

    // ===== 📝 the editor page =========================================================================================

    std::wstring MessagingService::_voiceTextSheet(int64_t messageId)
    {
        std::wstring url;
        int64_t threadId = 0;
        {
            std::lock_guard lk{ _mtx };
            const auto& entries = _state.voiceTextEntries;
            const size_t at = FindVoiceTextEntry(entries, messageId);
            if (at == std::wstring::npos)
            {
                return std::wstring{ kVoiceTextUnknownToast };
            }
            if (!VoiceTextFitsSheet(entries[at].words.text))
            {
                return std::wstring{ kVoiceTextSheetOffToast };
            }
            url = VoiceTextSheetUrl(entries[at].words);
            threadId = _state.voiceTextThreadId;
        }
        _endVoiceTextSheet(); // one button at a time: the last one tapped is the one the user means
        auto self = weak_from_this();
        _sendText(threadId, VoiceTextSheetHtml(), true, SendPriority::Final, L"v2t-sheet", VoiceTextSheetKeyboard(url), [self](const TgResult& r) {
            const auto me = self.lock();
            const int64_t posted = r.ok ? r.result.I64At(L"message_id", 0) : 0;
            if (!me || posted <= 0)
            {
                if (me)
                {
                    me->_log(L"[msg] voice2text: Telegram did not take the editor's button (" + WhyNot(r) + L")");
                    me->_toastScopeTaps(L"Telegram did not take the editor's button: " + WhyNot(r));
                }
                return;
            }
            int64_t older = 0; // a second tap overtook the first one's answer
            {
                std::lock_guard lk{ me->_mtx };
                older = me->_state.voiceTextSheetMessageId;
                me->_state.voiceTextSheetMessageId = posted;
                me->_state.voiceTextSheetPostedMs = WallMs();
                me->_voiceTextLookAtMs = (std::min)(me->_voiceTextLookAtMs, me->_state.voiceTextSheetPostedMs + kVoiceTextSheetStaysMs);
                me->_stateDirty = true; // a restart must still find it, or the button stands for good
            }
            me->_deleteChatMessage(older, SendPriority::Final, {});
        });
        return VoiceTextSheetToast();
    }

    void MessagingService::_endVoiceTextSheet()
    {
        int64_t messageId = 0;
        {
            std::lock_guard lk{ _mtx };
            messageId = std::exchange(_state.voiceTextSheetMessageId, 0);
            _stateDirty = _stateDirty || messageId != 0;
        }
        _deleteChatMessage(messageId, SendPriority::Final, {}); // nothing for 0
    }

    void MessagingService::_onVoiceTextSheetData(const json::Value& msg)
    {
        const json::Value* page = msg.Find(L"web_app_data");
        const int64_t messageId = msg.I64At(L"message_id", 0);
        const VoiceTextSheetEdit edit = ReadVoiceTextSheetData(page ? page->StrAt(L"data") : std::wstring{});
        LogNav(L"remote telegram voice2text editor-save chars=" + std::to_wstring(edit.words.size()) + (edit.ok ? L"" : L" (not understood)"));
        _endVoiceTextSheet(); // the page is closed: its button has done its work
        if (!edit.ok)
        {
            int64_t threadId = 0;
            {
                std::lock_guard lk{ _mtx };
                threadId = _state.voiceTextThreadId;
            }
            _reply(threadId, VoiceTextNotRewrittenHtml(L"the editor page is of another version than this app"), false);
            _deleteChatMessage(messageId, SendPriority::Final, {});
            return;
        }
        _voiceTextChange(VoiceTextChange{ edit.noteMessageId, edit.base, edit.words, messageId, VoiceTextChangeFrom::Sheet });
    }

    // ===== typed messages ============================================================================================

    void MessagingService::_handleVoiceTextMessage(const json::Value& msg, int64_t threadId)
    {
        const std::wstring text = msg.StrAt(L"text");
        const int64_t messageId = msg.I64At(L"message_id", 0);
        // An edit from the input box first: it starts with the bot's name, and its words may be anything, a "/" or a quote included.
        if (const VoiceTextBoxEdit edit = ReadVoiceTextBoxEdit(text, _linkBot()); edit.isEdit)
        {
            _takeVoiceTextBoxEdit(edit, text.size(), messageId, threadId, VoiceTextChangeFrom::Box, 0);
            return;
        }
        const RemoteCommand cmd = ParseRemoteCommand(text);
        if (cmd.kind == RemoteKind::Text)
        {
            _takeVoiceTextTyped(msg, cmd.text, threadId);
            return;
        }
        if (cmd.name == L"words" || cmd.name == L"icons")
        {
            _setVoiceTextButtons(cmd.name == L"words");
            _reply(threadId, VoiceTextButtonsHtml(cmd.name == L"words"), false, json::Value{}, messageId);
            LogNav(L"remote telegram voice2text /" + cmd.name);
            return;
        }
        if (cmd.kind == RemoteKind::AgentmasterCommand && cmd.name == L"newsession")
        {
            // §21.48's promise, "/newsession works everywhere": a thread for the new session, whose wizard asks for the folder, the
            // model and the window (a folder and a model given here are its pre-picks) — exactly the main view's way.
            _openNewSessionThread(cmd.args, msg, threadId, false);
            LogNav(L"remote telegram voice2text /newsession -> new thread");
            return;
        }
        // Any other command — /help, or one that belongs to a session's topic — gets what this topic does: nothing else runs here.
        _reply(threadId, VoiceTextHelpHtml(), false, json::Value{}, messageId);
        LogNav(L"remote telegram voice2text /" + cmd.name + L" -> help");
    }

    void MessagingService::_setVoiceTextButtons(bool words)
    {
        {
            std::lock_guard lk{ _mtx };
            _state.voiceTextWordButtons = words;
            _stateDirty = true;
            _voiceTextTouchLocked(); // every text's message follows, the newest first
        }
        _voiceTextSaveNow(); // before the first of them does: the next start must want the same look
        _tickCv.notify_all();
    }

    bool MessagingService::_takeVoiceTextElsewhere(const json::Value& msg, const std::wstring& text, int64_t threadId, bool newThread)
    {
        int64_t topic = 0;
        {
            std::lock_guard lk{ _mtx };
            topic = _state.voiceTextThreadId;
        }
        if (topic <= 0 || threadId == topic)
        {
            return false;
        }
        if (const VoiceTextBoxEdit edit = ReadVoiceTextBoxEdit(text, _linkBot()); edit.marked)
        {
            _takeVoiceTextBoxEdit(edit, text.size(), msg.I64At(L"message_id", 0), topic, VoiceTextChangeFrom::Elsewhere, newThread ? threadId : 0);
            return true;
        }
        const RemoteCommand cmd = ParseRemoteCommand(text);
        if (cmd.kind == RemoteKind::Text || (cmd.name != L"words" && cmd.name != L"icons") || !(threadId == 0 || (newThread && _newThreadUntouched(threadId))))
        {
            return false; // in a session's topic, or once a thread's wizard has begun, the message is theirs
        }
        _setVoiceTextButtons(cmd.name == L"words");
        _reply(0, VoiceTextButtonsHtml(cmd.name == L"words"), false); // where it was typed; quoting nothing, since the message may go with its thread
        LogNav(L"remote telegram voice2text /" + cmd.name + L" (thread " + std::to_wstring(threadId) + L")");
        if (newThread)
        {
            _abortUntouchedNewThread(threadId, L"its only message was /" + cmd.name + L", which is about the voice2text topic");
        }
        return true;
    }

    std::pair<int64_t, uint32_t> MessagingService::_voiceTextOfEdit(const VoiceTextBoxEdit& edit) const
    {
        if (edit.marked)
        {
            return { edit.noteMessageId, edit.base };
        }
        std::lock_guard lk{ _mtx };
        const auto& entries = _state.voiceTextEntries;
        const size_t at = ClosestVoiceText(entries, edit.words);
        if (at == std::wstring::npos)
        {
            return { 0, 0 };
        }
        return { entries[at].words.noteMessageId, VoiceTextBase(entries[at].words.text) }; // guessed: it can only mean the text as it is
    }

    void MessagingService::_takeVoiceTextBoxEdit(const VoiceTextBoxEdit& edit, size_t length, int64_t messageId, int64_t threadId, VoiceTextChangeFrom from, int64_t openedThread)
    {
        const std::wstring how = std::wstring{ edit.marked ? L"marked" : L"marker lost" } + (from == VoiceTextChangeFrom::Elsewhere ? L", from outside the topic" : L"");
        if (length >= kVoiceTextBoxReplyMaxChars)
        {
            // The thread it may have opened stays: the message's end comes there next.
            _reply(threadId, VoiceTextEditSplitHtml(), false, json::Value{}, VoiceTextMessageStays(from) ? messageId : 0);
            LogNav(L"remote telegram voice2text edit (" + how + L") -> refused:split");
            return;
        }
        const auto [noteMessageId, base] = _voiceTextOfEdit(edit);
        if (noteMessageId == 0)
        {
            _reply(threadId, VoiceTextEditLostHtml(), false, json::Value{}, messageId);
            LogNav(L"remote telegram voice2text edit (" + how + L") -> refused:which");
            return;
        }
        LogNav(L"remote telegram voice2text edit (" + how + L") note=" + std::to_wstring(noteMessageId) + L" chars=" + std::to_wstring(edit.words.size()));
        _voiceTextChange(VoiceTextChange{ noteMessageId, base, edit.words, messageId, from, openedThread });
    }

    void MessagingService::_takeVoiceTextTyped(const json::Value& msg, const std::wstring& typed, int64_t threadId)
    {
        const int64_t messageId = msg.I64At(L"message_id", 0);
        const std::wstring words = TypedVoiceTextWords(typed);
        if (words.empty())
        {
            // A microphone and nothing else: nothing to show, and nothing to add to a text it replies to.
            _reply(threadId, VoiceTextNoWordsHtml(true), false, json::Value{}, messageId);
            LogNav(L"remote telegram voice2text typed msg=" + std::to_wstring(messageId) + L" -> no words");
            return;
        }
        if (const int64_t note = _voiceTextRepliedTo(msg, threadId); note > 0)
        {
            LogNav(L"remote telegram voice2text append note=" + std::to_wstring(note) + L" chars=" + std::to_wstring(words.size()));
            _voiceTextChange(VoiceTextChange{ note, 0, words, messageId, VoiceTextChangeFrom::Append });
            return;
        }
        LogNav(L"remote telegram voice2text typed msg=" + std::to_wstring(messageId) + L" chars=" + std::to_wstring(words.size()));
        std::vector<DropFile> files;
        if (std::optional<DropFile> loose = _voiceTextQuotedFile(msg, threadId))
        {
            files.push_back(std::move(*loose)); // words for a picture that was sent before them: one text with both
        }
        _voiceTextPost(threadId, messageId, words, {}, files);
        if (RepliesToBot(msg, threadId))
        {
            // To something of the bot's that is no text it keeps: said, or the user would look for the words there.
            _reply(threadId, VoiceTextReplyLostHtml(), false, json::Value{}, messageId);
        }
    }

    std::optional<DropFile> MessagingService::_voiceTextQuotedFile(const json::Value& msg, int64_t threadId) const
    {
        const json::Value* quoted = QuotedMessageOf(msg, threadId);
        if (!quoted || RepliesToBot(msg, threadId))
        {
            return std::nullopt;
        }
        const std::optional<DroppedFile> file = DroppedFileOf(*quoted);
        if (!file || !DropUnusableWhy(*file).empty())
        {
            return std::nullopt; // the user heard when it came that a bot cannot take it
        }
        return _dropFileOf(*quoted, *file, true);
    }

    void MessagingService::_takeVoiceTextFiles(const std::vector<json::Value>& messages, int64_t threadId)
    {
        const int64_t messageId = messages.front().I64At(L"message_id", 0);
        VoiceTextChange change;
        change.messageId = messageId;
        change.from = VoiceTextChangeFrom::Files;
        std::vector<std::wstring> refused;
        int64_t edited = 0; // the text whose ✏️ edit is the caption
        for (const json::Value& msg : messages)
        {
            if (const std::optional<DroppedFile> file = DroppedFileOf(msg))
            {
                if (const std::wstring why = DropUnusableWhy(*file); why.empty())
                {
                    change.files.push_back(_dropFileOf(msg, *file, change.files.empty())); // an album wears one mark, on its first item
                    change.messages.push_back(msg);
                }
                else
                {
                    refused.push_back(DropShownName(file->name) + L": " + why);
                }
            }
            if (change.noteMessageId == 0)
            {
                change.noteMessageId = _voiceTextRepliedTo(msg, threadId); // of an album, the first item that says it speaks for all
            }
            // The caption is WORDS here, whatever it looks like, as every recording's in this topic is: nothing runs from this topic.
            const std::wstring caption = msg.StrAt(L"caption");
            const VoiceTextBoxEdit edit = ReadVoiceTextBoxEdit(caption, _linkBot());
            if (edit.isEdit && edited == 0)
            {
                // ✏️ had put a text into the input box, and the user added a picture before sending it.
                const auto [note, base] = _voiceTextOfEdit(edit);
                edited = note;
                change.base = base;
                if (edited > 0)
                {
                    change.words = JoinVoiceText(edit.words, change.words);
                    continue;
                }
            }
            change.words = JoinVoiceText(change.words, TypedVoiceTextWords(edit.isEdit ? std::wstring_view{ edit.words } : std::wstring_view{ caption }));
        }
        change.noteMessageId = edited > 0 ? edited : change.noteMessageId; // the text it came out of, whatever the message replies to
        const bool one = change.files.size() == 1;
        LogNav(L"remote telegram voice2text files msg=" + std::to_wstring(messageId) + L" files=" + std::to_wstring(change.files.size()) + L" refused=" + std::to_wstring(refused.size()) +
               L" caption=" + std::to_wstring(change.words.size()) + (change.noteMessageId > 0 ? L" -> note=" + std::to_wstring(change.noteMessageId) : std::wstring{ L" -> no text" }));
        if (!refused.empty())
        {
            change.messages.clear(); // a prompt 🚀 has made already must get all of it or nothing: 🚀 again sends what there is
            _reply(threadId, DropNotLinkedHtml(refused), false, json::Value{}, messageId);
        }
        if (change.noteMessageId > 0)
        {
            if (!change.files.empty() || !change.words.empty())
            {
                _voiceTextChange(std::move(change));
            }
            return;
        }
        if (change.words.empty())
        {
            if (!change.files.empty())
            {
                _reply(threadId, VoiceTextFilesHtml(VoiceTextFilesAnswer::NoText, one, false), false, json::Value{}, messageId);
            }
            return;
        }
        // Words with files, for no text: a text of their own.
        std::vector<DropFile> files = std::move(change.files);
        if (std::optional<DropFile> loose = _voiceTextQuotedFile(messages.front(), threadId))
        {
            files.insert(files.begin(), std::move(*loose));
        }
        _voiceTextPost(threadId, messageId, change.words, {}, files);
        if (RepliesToBot(messages.front(), threadId))
        {
            _reply(threadId, VoiceTextReplyLostHtml(), false, json::Value{}, messageId);
        }
    }

    int64_t MessagingService::_voiceTextRepliedTo(const json::Value& msg, int64_t threadId)
    {
        // One that had to wait knows its text since it came (_handleMessage): the message it quotes may be gone by now, or show another text.
        if (const int64_t known = msg.I64At(kVoiceTextRepliedToKey, 0); known > 0)
        {
            return known;
        }
        const json::Value* quoted = QuotedMessageOf(msg, threadId);
        if (!quoted)
        {
            return 0;
        }
        const int64_t target = quoted->I64At(L"message_id", 0);
        int64_t note = target; // a reply to the note itself is about its text, wherever it stands now
        std::lock_guard lk{ _mtx };
        for (const VoiceTextLeaving& m : _state.voiceTextLeaving)
        {
            note = m.messageId == target ? m.noteMessageId : note; // and so is one to a message its text has just left
        }
        const auto& entries = _state.voiceTextEntries;
        const size_t text = FindVoiceTextEntry(entries, target);
        const size_t at = text != std::wstring::npos ? text : FindVoiceTextEntryByNote(entries, note);
        return at == std::wstring::npos ? 0 : entries[at].words.noteMessageId;
    }

    bool MessagingService::_takeVoiceTextReply(const json::Value& msg, const std::wstring& words, int64_t threadId)
    {
        if (NormalizeVoiceTextWords(words).empty())
        {
            return false; // a voice note of silence says no change: its caller answers that it heard no words
        }
        VoiceTextRewrite job;
        job.instruction = words;
        job.messageId = msg.I64At(L"message_id", 0);
        job.threadId = threadId;
        job.noteMessageId = _voiceTextRepliedTo(msg, threadId); // a text that was deleted while the note waited: the worker says so
        if (job.noteMessageId <= 0)
        {
            return false;
        }
        LogNav(L"remote telegram voice2text change note=" + std::to_wstring(job.noteMessageId) + L" chars=" + std::to_wstring(words.size()));
        _react(job.messageId, kVoiceTextWorkingReaction);
        {
            std::lock_guard lk{ _voiceTextRewriteMtx };
            _voiceTextRewrites.push_back(std::move(job));
        }
        _pumpVoiceTextRewrites();
        return true;
    }

    // ===== new words =================================================================================================

    void MessagingService::_pumpVoiceTextRewrites() noexcept
    {
        try
        {
            {
                std::lock_guard lk{ _voiceTextRewriteMtx };
                if (_voiceTextRewriting || _voiceTextRewrites.empty())
                {
                    return; // the worker that runs takes the new job too
                }
                _voiceTextRewriting = true;
            }
            // One worker for all of them: two instructions for one text must follow each other, and the owner sends them one at a time.
            std::thread([self = weak_from_this()]() noexcept {
                for (;;)
                {
                    const auto me = self.lock();
                    if (!me)
                    {
                        return; // the service is gone (an app quit): nothing to change any more
                    }
                    VoiceTextRewrite job;
                    {
                        std::lock_guard lk{ me->_voiceTextRewriteMtx };
                        if (me->_voiceTextRewrites.empty())
                        {
                            me->_voiceTextRewriting = false;
                            return;
                        }
                        job = std::move(me->_voiceTextRewrites.front());
                        me->_voiceTextRewrites.pop_front();
                    }
                    me->_runVoiceTextRewrite(job);
                }
            }).detach();
        }
        catch (...)
        {
            // Rule #18. Recovery: no worker could start; the jobs wait for the next instruction, which tries again.
            LogSwallowedException(L"MessagingService::_pumpVoiceTextRewrites");
            std::lock_guard lk{ _voiceTextRewriteMtx };
            _voiceTextRewriting = false;
        }
    }

    void MessagingService::_runVoiceTextRewrite(const VoiceTextRewrite& job) noexcept
    {
        try
        {
            Voice::VoiceRewriteRequest request;
            {
                // Read NOW, not when the instruction came: the one before it may have changed the text.
                std::lock_guard lk{ _mtx };
                const auto& entries = _state.voiceTextEntries;
                if (const size_t at = FindVoiceTextEntryByNote(entries, job.noteMessageId); at != std::wstring::npos)
                {
                    request.text = entries[at].words.text;
                }
            }
            if (request.text.empty())
            {
                _react(job.messageId, L"");
                _reply(job.threadId, VoiceTextGoneHtml(VoiceTextChangeFrom::Reply), false, json::Value{}, job.messageId);
                return;
            }
            request.instruction = job.instruction;
            request.claudeExe = _hooks.claudeExe ? _hooks.claudeExe() : std::wstring{};
            Voice::VoiceRewriteResult result;
            if (const std::shared_ptr<Voice::VoiceBridge> voice = _voiceBridgeNow())
            {
                result = voice->Rewrite(request);
            }
            else
            {
                result.error = _stop.load() ? L"the bot was stopping. Say it again." : L"voice notes are not available in this build";
            }
            if (!result.ok)
            {
                _react(job.messageId, L"");
                _reply(job.threadId, VoiceTextNotRewrittenHtml(result.error), false, json::Value{}, job.messageId);
                _log(L"[msg] voice2text: the text of note " + std::to_wstring(job.noteMessageId) + L" was not changed by message " + std::to_wstring(job.messageId) + L" (" +
                     result.error + L")");
                return;
            }
            _voiceTextChange(VoiceTextChange{ job.noteMessageId, VoiceTextBase(request.text), result.text, job.messageId, VoiceTextChangeFrom::Reply });
        }
        catch (...)
        {
            // Rule #18. Recovery: the text stays as it is; the ✍ under the instruction is the only sign left of it.
            LogSwallowedException(L"MessagingService::_runVoiceTextRewrite");
        }
    }

    void MessagingService::_voiceTextChange(VoiceTextChange change)
    {
        int64_t threadId = 0;
        int64_t textMessageId = 0;
        bool known = false;
        bool waits = false;
        VoiceTextChangeResult result = VoiceTextChangeResult::MovedOn;
        VoiceTextLinked was; // a change that brings files
        {
            std::lock_guard lk{ _mtx };
            auto& entries = _state.voiceTextEntries;
            auto& line = _voiceTextChanges;
            threadId = _state.voiceTextThreadId;
            const size_t at = FindVoiceTextEntryByNote(entries, change.noteMessageId);
            // Where these words stand in the line: the tick brings them back from it (_voiceTextSync), and new ones are not in it yet.
            const auto mine = std::find_if(line.begin(), line.end(), [&change](const VoiceTextChange& c) { return c.messageId == change.messageId; });
            // A move, a merge or 🚀 has the text: the words wait for its end. They then go to the text wherever it is, and into a merged one
            // line for line (ReplaceVoiceTextPart). They wait behind others for the same text too, though its step may be over by now: what two
            // quick replies add must stand in the order it was written in.
            waits = (at != std::wstring::npos && entries[at].busy) || std::any_of(line.begin(), mine, [&entries, &change, at](const VoiceTextChange& c) {
                        return c.noteMessageId == change.noteMessageId || (at != std::wstring::npos && FindVoiceTextEntryByNote(entries, c.noteMessageId) == at);
                    });
            if (!waits)
            {
                if (at != std::wstring::npos)
                {
                    VoiceTextEntry& e = entries[at];
                    known = true;
                    textMessageId = e.messageId;
                    if (change.from == VoiceTextChangeFrom::Files)
                    {
                        was.sentMs = e.words.sentMs; // what 🚀 has sent until now: linking makes a text that was never sent
                        was.sentThreadId = e.words.sentThreadId;
                        was.sentMessageId = e.words.sentMessageId;
                        result = LinkVoiceTextFiles(e.words, change.files, change.words, change.base);
                        was.base = VoiceTextBase(e.words.text);
                        was.files = e.words.files.size();
                        was.prompt = was.sentMs > 0 ? AddDropMentions(e.words.text, DropPathsOf(e.words.files)) : std::wstring{};
                    }
                    else
                    {
                        result = change.from == VoiceTextChangeFrom::Append ? AppendVoiceTextWords(e.words, change.words) : ChangeVoiceTextWords(e.words, change.base, change.words);
                    }
                    if (result == VoiceTextChangeResult::Changed)
                    {
                        e.ask = VoiceTextAsk::None;
                        e.unfoldUntilMs = 0;
                    }
                }
                if (mine != line.end())
                {
                    line.erase(mine); // only now, in the lock that used them: words that came in the meantime found them there and stand behind
                }
            }
            else if (mine == line.end())
            {
                line.push_back(std::move(change));
                _voiceTextTouchLocked(); // the tick may have looked at the step's end already, and nothing else would make it look again
            }
        }
        if (waits)
        {
            _tickCv.notify_all();
            return;
        }
        if (change.from == VoiceTextChangeFrom::Files)
        {
            was.known = known;
            was.result = result;
            was.threadId = threadId;
            was.textMessageId = textMessageId;
            _voiceTextFilesDone(change, was);
            return;
        }
        const std::wstring how = change.from == VoiceTextChangeFrom::Reply  ? L"Claude" :
                                 change.from == VoiceTextChangeFrom::Append ? L"a typed reply" :
                                 change.from == VoiceTextChangeFrom::Sheet  ? L"the editor" :
                                                                              L"the input box";
        const std::wstring told = known ? VoiceTextNotChangedHtml(result, change.from) : VoiceTextGoneHtml(change.from);
        const auto endThread = [this, &change] {
            if (change.openedThread != 0)
            {
                // Telegram opened it for this one message; one the user went on writing in stays (its wizard has begun).
                _abortUntouchedNewThread(change.openedThread, L"its only message was an edit of a voice2text text");
            }
        };
        if (told.empty())
        {
            if (result == VoiceTextChangeResult::Changed)
            {
                _voiceTextSaveNow(); // before the message that brought the words goes
            }
            _voiceTextShow(textMessageId, SendPriority::Final);
            if (change.from == VoiceTextChangeFrom::Reply)
            {
                _react(change.messageId, kVoiceTextDoneReaction);
            }
            else
            {
                _deleteChatMessage(change.messageId, SendPriority::Final, {}); // the text shows its very words now
            }
            endThread();
            _log(L"[msg] voice2text: the text of note " + std::to_wstring(change.noteMessageId) + (result == VoiceTextChangeResult::Changed ? L" changed by " : L" unchanged by ") + how +
                 L" (" + std::to_wstring(change.words.size()) + L" chars)");
            return;
        }
        // Not used. The user's message says what they wanted, so it stays, with the reason under it — but the editor's words are in no message
        // anyone can read, and an edit written in "All" goes with the thread it opened: those are posted.
        const bool shown = VoiceTextMessageStays(change.from);
        if (change.from == VoiceTextChangeFrom::Reply)
        {
            _react(change.messageId, L""); // the ✍ of an instruction that did nothing
        }
        if (change.from == VoiceTextChangeFrom::Append)
        {
            // Typed words that could not be added are typed words like any others: a text of their own, answering the message that brought them.
            _voiceTextPost(threadId, change.messageId, change.words, {});
        }
        _reply(threadId, told, false, json::Value{}, shown ? change.messageId : 0);
        if (!shown)
        {
            const std::wstring words = NormalizeVoiceTextWords(change.words);
            for (const std::wstring& page : words.empty() ? std::vector<std::wstring>{} : VoiceTextCopyPages(words))
            {
                _sendText(threadId, page, true, SendPriority::Final, L"", json::Value{}, nullptr);
            }
            _deleteChatMessage(change.messageId, SendPriority::Final, {});
            endThread();
        }
        _log(L"[msg] voice2text: new words from " + how + L" for the text of note " + std::to_wstring(change.noteMessageId) + L" were not used (" +
             (!known                                   ? L"it is gone" :
              result == VoiceTextChangeResult::Empty   ? L"no words" :
              result == VoiceTextChangeResult::Same    ? L"nothing to change" :
              result == VoiceTextChangeResult::TooLong ? L"together they are too long" :
                                                         L"it changed meanwhile") +
             L")");
    }

    // ===== files linked to a text (§21.69) ===========================================================================

    void MessagingService::_voiceTextFilesDone(const VoiceTextChange& change, const VoiceTextLinked& was)
    {
        const bool one = change.files.size() == 1;
        const std::wstring what = L"[msg] voice2text: " + std::to_wstring(change.files.size()) + L" file(s) of message " + std::to_wstring(change.messageId) +
                                  (change.words.empty() ? std::wstring{} : L" with a caption of " + std::to_wstring(change.words.size()) + L" chars");
        if (was.known && was.result == VoiceTextChangeResult::Changed)
        {
            _voiceTextSaveNow(); // before the chat says so
            for (const DropFile& file : change.files)
            {
                if (file.eyes)
                {
                    _react(file.messageId, kDropLinkedReaction); // first: where a queued prompt takes the file below, its own mark comes after this one
                }
            }
            const bool sent = was.sentMs > 0 && !change.files.empty();
            // An edit that came with the picture has replaced the words that went: that prompt cannot become this text any more.
            const bool caught = sent && change.base == 0 && _linkToSentPrompt(was.sentThreadId, was.sentMessageId, change.messages, VoiceTextPromptHtml(was.sentMs, was.prompt));
            if (caught)
            {
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    const size_t at = FindVoiceTextEntryByNote(entries, change.noteMessageId);
                    VoiceTextWords* const w = at == std::wstring::npos ? nullptr : &entries[at].words;
                    if (w && w->sentMs == 0 && w->files.size() == was.files && VoiceTextBase(w->text) == was.base) // else it changed since: that was never sent
                    {
                        w->sentMs = was.sentMs; // its session gets it as it is now, so it is sent, as before
                        w->sentThreadId = was.sentThreadId;
                        w->sentMessageId = was.sentMessageId;
                        w->other.clear(); // a caption taken back here would not leave the prompt
                        w->otherIsNewer = false;
                    }
                }
                _voiceTextSaveNow();
            }
            _voiceTextShow(was.textMessageId, SendPriority::Final);
            if (sent && !caught)
            {
                _reply(was.threadId, VoiceTextFilesHtml(VoiceTextFilesAnswer::SentWithout, one, false), false, json::Value{}, change.messageId);
            }
            _log(what + L" linked to the text of note " + std::to_wstring(change.noteMessageId) +
                 (caught ? L"; its prompt still waits and has them too" : sent ? L"; its prompt went without them" : L""));
            return;
        }
        if (was.known && was.result == VoiceTextChangeResult::MovedOn)
        {
            // An edit ✏️ began, sent with a picture, of a text that changed since. Both are still in the user's message.
            _reply(was.threadId, VoiceTextNotChangedHtml(was.result, change.from), false, json::Value{}, change.messageId);
            _log(what + L" not used: the text of note " + std::to_wstring(change.noteMessageId) + L" changed after that edit began");
            return;
        }
        // The text is gone, or it cannot take them: the caption is a text of its own, which has them.
        const bool ownText = !change.words.empty();
        if (ownText)
        {
            _voiceTextPost(was.threadId, change.messageId, change.words, {}, change.files);
        }
        std::wstring told;
        if (change.files.empty())
        {
            // None of them could be taken, which was said when they came: what is left is a typed reply's words.
            told = was.known ? VoiceTextNotChangedHtml(was.result, VoiceTextChangeFrom::Append) : VoiceTextGoneHtml(VoiceTextChangeFrom::Append);
        }
        else
        {
            const VoiceTextFilesAnswer answer = !was.known                                      ? VoiceTextFilesAnswer::Gone :
                                                was.result == VoiceTextChangeResult::TooLong ? VoiceTextFilesAnswer::TooLong :
                                                                                               VoiceTextFilesAnswer::TooMany;
            told = VoiceTextFilesHtml(answer, one, ownText);
        }
        _reply(was.threadId, told, false, json::Value{}, change.messageId);
        _log(what + L" not linked to the text of note " + std::to_wstring(change.noteMessageId) + L" (" +
             (!was.known ? L"it is gone" : was.result == VoiceTextChangeResult::TooLong ? L"together they are too long" : L"it has too many files") + L")" +
             (ownText ? L"; the caption is a text of its own" : L""));
    }

    bool MessagingService::_linkToSentPrompt(int64_t threadId, int64_t promptMessageId, const std::vector<json::Value>& messages, const std::wstring& html)
    {
        if (threadId <= 0 || promptMessageId <= 0 || messages.empty())
        {
            return false; // sent by a build that kept no address, or a file of them could not be taken
        }
        std::vector<json::Value> copies;
        copies.reserve(messages.size());
        for (const json::Value& msg : messages)
        {
            copies.push_back(DropMessageFor(msg, threadId, promptMessageId));
        }
        std::wstring sessionId;
        bool waits = false; // the thread's session is not up yet: the files wait there with the words
        bool picker = false;
        {
            // One look for all three: a bind leaves its list only once its topic is recorded (_adoptBoundThreads), so the thread is in one of them.
            std::lock_guard lk{ _mtx };
            const auto hold = [&copies](std::vector<json::Value>& held) {
                if (held.size() + copies.size() > kNewThreadHeldMax)
                {
                    return false;
                }
                held.insert(held.end(), copies.begin(), copies.end());
                return true;
            };
            const auto bind = std::find_if(_threadBinds.begin(), _threadBinds.end(), [threadId](const ThreadBind& b) { return b.threadId == threadId; });
            if (const auto nt = _newThreads.find(threadId); nt != _newThreads.end())
            {
                waits = picker = hold(nt->second.held);
                nt->second.lastUseMs = waits ? WallMs() : nt->second.lastUseMs;
            }
            else if (bind != _threadBinds.end())
            {
                waits = hold(bind->held); // the words are in there, or were handed over a moment ago: these come after them either way
            }
            else
            {
                const auto topic = std::find_if(_state.topics.begin(), _state.topics.end(), [threadId](const auto& t) { return t.second.threadId == threadId; });
                sessionId = topic == _state.topics.end() ? std::wstring{} : topic->first;
            }
            _stateDirty = _stateDirty || waits; // the held messages are saved with their wizard, or their bind (§21.25)
        }
        if (waits)
        {
            if (html.size() <= kTelegramMessageMaxChars) // a longer one is spread over messages, of which only the last is known
            {
                _editText(promptMessageId, html, SendPriority::Final, L"", json::Value{});
            }
            if (picker)
            {
                _showNewThreadPicker(threadId); // it counts what the thread holds
            }
            return true;
        }
        bool all = !sessionId.empty();
        for (const json::Value& msg : copies)
        {
            const std::optional<DroppedFile> file = DroppedFileOf(msg);
            // Every one is asked for, also after one that failed: an album's items are linked one by one, and those that can be are.
            const bool linked = !sessionId.empty() && file && _dropLink(msg, *file, sessionId, threadId, false, true) == DropLinked::Done;
            all = all && linked;
        }
        return all;
    }

    // ===== leaving the chat ==========================================================================================

    void MessagingService::_voiceTextSweep()
    {
        std::vector<int64_t> ids;
        std::vector<int64_t> tooOld;
        try
        {
            {
                std::lock_guard lk{ _mtx };
                const int64_t now = WallMs();
                for (const VoiceTextLeaving& m : _state.voiceTextLeaving)
                {
                    if (!m.asked)
                    {
                        (CardTooOldToDelete(m.postedMs, now) ? tooOld : ids).push_back(m.messageId);
                    }
                }
                for (VoiceTextLeaving& m : _state.voiceTextLeaving)
                {
                    m.asked = true; // nothing in this scope can throw any more
                }
            }
            for (const int64_t id : tooOld)
            {
                _voiceTextEmpty(id); // past what Telegram lets a bot delete (48 h, with the cards' margin): no refused call
            }
            for (size_t i = 0; i < ids.size(); i += kDeleteMessagesMaxIds)
            {
                _voiceTextTakeAway({ ids.begin() + static_cast<std::ptrdiff_t>(i), ids.begin() + static_cast<std::ptrdiff_t>((std::min)(ids.size(), i + kDeleteMessagesMaxIds)) });
            }
        }
        catch (...)
        {
            // Some may not have been asked for: the next tick asks again (one that was is "not found" then), and the caller's catch reports the
            // failure (Rule #18: logged there, with its stack).
            std::lock_guard lk{ _mtx };
            for (VoiceTextLeaving& m : _state.voiceTextLeaving)
            {
                m.asked = false;
            }
            _voiceTextTouchLocked();
            throw;
        }
    }

    void MessagingService::_voiceTextTakeAway(std::vector<int64_t> messageIds)
    {
        if (messageIds.empty())
        {
            return;
        }
        OutItem del;
        del.prio = SendPriority::Final;
        del.params = json::Value::MkObj();
        del.params.Set(L"chat_id", json::Value::MkNum(static_cast<double>(_ownerId)));
        if (messageIds.size() == 1)
        {
            del.key = VoiceTextOutboxKey(messageIds.front()); // an edit of it still waiting is pointless now
            del.method = L"deleteMessage";
            del.params.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageIds.front())));
        }
        else
        {
            del.key = L"v2tx:" + std::to_wstring(messageIds.front()); // a keyed call is tried until Telegram answers (§21.50)
            del.method = L"deleteMessages";
            auto ids = json::Value::MkArr();
            for (const int64_t id : messageIds)
            {
                ids.Push(json::Value::MkNum(static_cast<double>(id)));
            }
            del.params.Set(L"message_ids", std::move(ids));
        }
        auto self = weak_from_this();
        del.onDone = [self, messageIds = std::move(messageIds)](const TgResult& r) {
            if (const auto me = self.lock())
            {
                me->_onVoiceTextTakenAway(messageIds, r);
            }
        };
        _enqueue(std::move(del));
    }

    void MessagingService::_onVoiceTextTakenAway(const std::vector<int64_t>& messageIds, const TgResult& r) noexcept
    {
        try
        {
            if (r.ok || (messageIds.size() == 1 && VoiceTextDeleteTargetGone(r.httpStatus, r.description)))
            {
                _voiceTextLeft(messageIds);
                return;
            }
            std::wstring which;
            for (const int64_t id : messageIds)
            {
                which += (which.empty() ? L"" : L", ") + std::to_wstring(id);
            }
            if (messageIds.size() > 1)
            {
                // Telegram refuses the WHOLE call when it lets the bot delete all of them but one.
                _log(L"[msg] voice2text: messages " + which + L" could not be deleted together (" + WhyNot(r) + L"); asked for one by one");
                for (const int64_t id : messageIds)
                {
                    _voiceTextTakeAway({ id });
                }
                return;
            }
            // Refused (Telegram's clock past 48 h, the user blocked the bot): its words must not stay as if nothing had happened.
            _log(L"[msg] voice2text: message " + which + L" could not be deleted (" + WhyNot(r) + L"); it now says why it is empty");
            _voiceTextEmpty(messageIds.front());
        }
        catch (...)
        {
            // Rule #18. Recovery: the messages stay on the list, and the next start of the bot asks for them again.
            LogSwallowedException(L"MessagingService::_onVoiceTextTakenAway");
        }
    }

    void MessagingService::_voiceTextEmpty(int64_t messageId)
    {
        VoiceTextLeft why = VoiceTextLeft::Moved;
        {
            std::lock_guard lk{ _mtx };
            for (const VoiceTextLeaving& m : _state.voiceTextLeaving)
            {
                why = m.messageId == messageId ? m.why : why;
            }
        }
        auto self = weak_from_this();
        // Its words gone and no button left: a bot may edit its own message at any age.
        _editText(messageId, std::wstring{ VoiceTextLeftHtml(why) }, SendPriority::Final, VoiceTextOutboxKey(messageId), json::Value{}, [self, messageId](const TgResult&) {
            if (const auto me = self.lock())
            {
                me->_voiceTextLeft({ messageId }); // whatever the answer: there is nothing more a bot could do about it
            }
        });
    }

    void MessagingService::_voiceTextLeft(const std::vector<int64_t>& messageIds) noexcept
    {
        std::lock_guard lk{ _mtx };
        auto& leaving = _state.voiceTextLeaving;
        leaving.erase(std::remove_if(leaving.begin(), leaving.end(),
                                     [&messageIds](const VoiceTextLeaving& m) { return std::find(messageIds.begin(), messageIds.end(), m.messageId) != messageIds.end(); }),
                      leaving.end());
        _stateDirty = true;
    }

    void MessagingService::_toastScopeTaps(const std::wstring& text) noexcept
    {
        try
        {
            // New holds of the scope's taps (the item's own still keep them unanswered while its answer runs): through them, the toast.
            for (const auto& hold : _holdTaps())
            {
                if (hold && hold->Tap())
                {
                    hold->Tap()->SetToast(text);
                }
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the tap is answered with the toast it had (the plan's), which may read "merged" for a merge Telegram
            // refused — the chat itself shows what happened.
            LogSwallowedException(L"MessagingService::_toastScopeTaps");
        }
    }
}
