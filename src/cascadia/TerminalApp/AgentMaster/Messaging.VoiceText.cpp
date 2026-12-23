// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the Telegram service's 🎤 VOICE2TEXT topic (MESSAGING.md §21.66): a dedicated topic like 🔎 Search, made by the
// bot whenever it is missing, where a voice note comes back as TEXT. The pure half (the name, the icon, the records, the merge
// rule, the texts) is MessagingVoiceText.h; the note's way in is the voice path (Messaging.Voice.cpp: _voiceTake routes it here
// by DecideVoiceNoteRoute's TranscribeForText, _voiceRun gives it the fleet's vocabulary, _voiceDeliver hands its words to
// _voiceTextPost). Plain C++ (no WinRT, no PCH).
//
// The flow:
//   tick thread  _ensureVoiceTextTopic: the topic made when missing (with its 🎤 icon and its opening message), or — once per bot
//                start — checked with its own name and icon, and forgotten after two "thread not found" answers (the next tick
//                makes a new one); _voiceTextPost: a transcript posted (its words and nothing else, so a copy of it is ready to
//                paste; ⬆️ Merge on it when one is above) and recorded in MessagingState::voiceTextEntries; _voiceTextMakePlain:
//                a transcript an earlier build posted with the 🎤 and italics edited to its words alone, one at a time, once
//   poll thread  _onVoiceTextTap → _voiceTextMerge: the tapped transcript's words joined to the one above it (one new line) by ONE
//                editMessageText, both records busy meanwhile
//   send thread  _onVoiceTextMergeEdited: the records follow Telegram's answer; the merged-away message is deleted (or, past 48 h,
//                edited to a "merged" mark: _voiceTextRetire); a target the user deleted sends the merge one transcript up;
//                _onVoiceTextMadePlain: the clean-up edit's answer
// Every merge runs inside the tap's scope (§21.28), so the ⬆️ Merge button spins until the edit and the delete are in, and its
// toast says what happened.

#include "Messaging.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "ClaudeSpawn.h" // LogNav, LogSwallowedException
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

        /// <summary>Whether a text holds any words (anything but white space at a merge's seam: VoiceTextSeamSpace).</summary>
        /// <param name="text">The text.</param>
        /// <returns>True when there is something to show.</returns>
        bool HasWords(const std::wstring& text) noexcept
        {
            for (const wchar_t c : text)
            {
                if (!VoiceTextSeamSpace(c))
                {
                    return true;
                }
            }
            return false;
        }
    }

    // ===== the topic =================================================================================================

    void MessagingService::_ensureVoiceTextTopic()
    {
        // Only while voice notes are on: with them off every note there would be refused, and a topic that does nothing would only
        // sit in the list. Turning them on makes it at the next tick.
        bool voiceOn = false;
        {
            std::lock_guard lk{ _voiceMtx };
            voiceOn = _voiceOn;
        }
        if (!voiceOn)
        {
            return;
        }
        int64_t thread = 0;
        {
            std::lock_guard lk{ _mtx };
            thread = _state.voiceTextThreadId;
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
                _state.voiceTextEntries.clear(); // records of an older topic name messages of no topic now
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
            // One answer is never the verdict (MESSAGING_OUTBOX.md §8): a wrong one would leave the old topic, with its transcripts,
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
                    _state.voiceTextEntries.clear();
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

    // ===== a transcript ==============================================================================================

    void MessagingService::_voiceTextPost(int64_t threadId, int64_t noteMessageId, const std::wstring& text, const std::wstring& correctionError)
    {
        if (!HasWords(text))
        {
            // Silence or noise: no transcript to show — and none to merge, so no record either.
            _reply(threadId, VoiceTextNoWordsHtml(), false, json::Value{}, noteMessageId);
            _log(L"[msg] voice2text topic: voice note " + std::to_wstring(noteMessageId) + L" holds no words");
            return;
        }
        // The words and nothing else (the owner's rule: a copy of the message must be ready to paste), never cut: one message for a usual
        // note, more for a very long one. Only a one-message transcript can take part in a merge.
        const std::vector<std::wstring> pages = VoiceTextPages(text);
        const bool whole = pages.size() == 1;
        bool recorded = false;
        bool button = false;
        {
            std::lock_guard lk{ _mtx };
            // Recorded only in the topic it belongs to: a note whose topic was made again while it was transcribed is posted where its
            // thread's posts now go (the outbox moves them), but the new topic's list starts empty.
            if (threadId > 0 && threadId == _state.voiceTextThreadId)
            {
                // ⬆️ Merge goes on every one-message transcript with a transcript above it (the owner's "the second voice message gets
                // a button"); the first one here has nothing to merge into.
                button = whole && !_state.voiceTextEntries.empty();
                VoiceTextEntry e;
                e.noteMessageId = noteMessageId;
                e.text = text;
                e.mergeButton = button;
                e.whole = whole;
                e.plain = true; // posted as the words alone: nothing for _voiceTextMakePlain to do
                e.postedMs = WallMs();
                // In the list NOW, in delivery order — the order the posts go out in (one outbox, FIFO at one priority) — so "the one
                // above" is right even before the answers come. Saved once its message id is known (the answer marks the state).
                AppendVoiceTextEntry(_state.voiceTextEntries, std::move(e));
                recorded = true;
            }
        }
        const json::Value markup = button ? _buttons(VoiceTextMergeButtonRows()) : json::Value{};
        auto self = weak_from_this();
        for (size_t i = 0; i < pages.size(); ++i)
        {
            std::function<void(const TgResult&)> onDone;
            if (i == 0 && recorded)
            {
                // The FIRST page's answer names the record's message (the only page of a mergeable transcript). A refused post drops
                // the record: a merge must never aim at a message that does not exist.
                onDone = [self, noteMessageId](const TgResult& sent) {
                    const auto me = self.lock();
                    if (!me)
                    {
                        return;
                    }
                    const int64_t posted = sent.ok ? sent.result.I64At(L"message_id", 0) : 0;
                    std::lock_guard lk{ me->_mtx };
                    auto& entries = me->_state.voiceTextEntries;
                    const size_t at = FindVoiceTextEntryByNote(entries, noteMessageId);
                    if (at == std::wstring::npos)
                    {
                        return; // the topic was made again, or the record left the list meanwhile
                    }
                    if (posted > 0)
                    {
                        entries[at].messageId = posted;
                        me->_stateDirty = true; // structural: a restart must still find the message a ⬆️ Merge names
                    }
                    else if (entries[at].messageId <= 0 && !entries[at].busy)
                    {
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
                    }
                };
            }
            // Silent, quoting the note — the echo's way — and only the last page carries the keyboard (one page when it has one). The
            // quote says which note the words are of, and a copy of the message leaves it out.
            _sendText(threadId, pages[i], true, SendPriority::Final, L"", i + 1 == pages.size() ? markup : json::Value{}, std::move(onDone), noteMessageId);
        }
        if (!correctionError.empty())
        {
            // The correction failed: its reason follows in a message of ITS OWN — under the words, where a session's echo puts it, a copy
            // of the transcript would take it along. Silent, quoting the same note.
            _reply(threadId, VoiceTextNotCorrectedHtml(correctionError), false, json::Value{}, noteMessageId);
        }
        _log(L"[msg] voice2text topic: voice note " + std::to_wstring(noteMessageId) + L" posted as text (" + std::to_wstring(text.size()) + L" chars, " +
             std::to_wstring(pages.size()) + L" message(s)" + (button ? L", with \x2B06\xFE0F Merge" : L"") + (correctionError.empty() ? L"" : L", not corrected: said under it") +
             (recorded ? L"" : L", not recorded: its topic was made again") + L")");
    }

    // ===== the look of an earlier build's transcripts ================================================================

    void MessagingService::_voiceTextMakePlain()
    {
        if (!_voiceTextChecked)
        {
            return; // voice notes are off, or the start's check has not found the topic yet: its messages may be gone with it
        }
        int64_t messageId = 0;
        std::wstring html;
        bool button = false;
        {
            std::lock_guard lk{ _mtx };
            if (WallMs() < _voiceTextPlainRetryAtMs)
            {
                return;
            }
            const size_t at = NextVoiceTextToMakePlain(_state.voiceTextEntries);
            if (at == std::wstring::npos)
            {
                return; // nearly every tick: every transcript shows its words alone, or an edit of one is still on its way
            }
            VoiceTextEntry& e = _state.voiceTextEntries[at];
            // One page: the words fitted one message with the 🎤 and the italics around them (whole), so they fit without.
            html = VoiceTextPages(e.text).front();
            messageId = e.messageId;
            button = e.mergeButton;
            // Busy until Telegram answers: a merge planned meanwhile would edit the same message, and this edit — queued behind it, with
            // the words of before — would take the merged ones away again. LAST in the lock: nothing after it here can throw and leave
            // the flag set.
            e.busy = true;
        }
        try
        {
            auto self = weak_from_this();
            // Behind every post and answer (WorkLogEdit): it is only a look, and a start has more urgent things to say.
            _editText(messageId,
                      html,
                      SendPriority::WorkLogEdit,
                      L"",
                      button ? _buttons(VoiceTextMergeButtonRows()) : json::Value{}, // an edit without a keyboard would remove ⬆️ Merge
                      [self, messageId](const TgResult& r) {
                          if (const auto me = self.lock())
                          {
                              me->_onVoiceTextMadePlain(messageId, r);
                          }
                      });
        }
        catch (...)
        {
            // Nothing was queued: the record is free again (a busy one would refuse every merge with it until the next start), and the
            // tick loop's catch reports the failure (Rule #18: logged there, with its stack).
            std::lock_guard lk{ _mtx };
            if (const size_t at = FindVoiceTextEntry(_state.voiceTextEntries, messageId); at != std::wstring::npos)
            {
                _state.voiceTextEntries[at].busy = false;
            }
            throw;
        }
    }

    void MessagingService::_onVoiceTextMadePlain(int64_t messageId, const TgResult& r) noexcept
    {
        try
        {
            // Deleted in Telegram meanwhile: its record goes, as after a merge's edit that finds the message gone.
            const bool gone = VoiceTextEditTargetGone(r.httpStatus, r.description);
            // Taken; or "not modified" (an earlier try went through and its answer was lost); or a 400 — Telegram's no to THIS edit, the
            // same one next time. In each case nothing is left to do for the message's look.
            const bool settled = r.ok || r.NotModified() || r.httpStatus == 400;
            {
                std::lock_guard lk{ _mtx };
                auto& entries = _state.voiceTextEntries;
                if (const size_t at = FindVoiceTextEntry(entries, messageId); at != std::wstring::npos)
                {
                    if (gone)
                    {
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(at));
                    }
                    else
                    {
                        entries[at].busy = false;
                        entries[at].plain = settled;
                    }
                    _stateDirty = _stateDirty || settled; // `gone` is a 400 too: saved, so the next start does not ask again
                }
                if (!settled)
                {
                    // No answer, or a refusal that passes (Telegram down, the bot blocked): the same message again, after a while.
                    _voiceTextPlainRetryAtMs = WallMs() + kVoiceTextPlainRetryMs;
                }
            }
            if (gone)
            {
                _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" is gone (deleted in Telegram); its transcript is forgotten");
            }
            else if (r.ok || r.NotModified())
            {
                _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" shows its words alone now (an earlier build had posted it with the \U0001F3A4 and italics)");
            }
            else
            {
                _log(L"[msg] voice2text: message " + std::to_wstring(messageId) + L" could not be edited to its words alone (" + WhyNot(r) + L"); " +
                     (settled ? std::wstring{ L"it stays as it is" } : L"tried again in " + std::to_wstring(kVoiceTextPlainRetryMs / 60000) + L" min"));
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the record is freed (best effort) so a merge can use it; its look is tried again at the next tick or
            // start — a repeated edit answers "not modified".
            LogSwallowedException(L"MessagingService::_onVoiceTextMadePlain");
            try
            {
                std::lock_guard lk{ _mtx };
                if (const size_t at = FindVoiceTextEntry(_state.voiceTextEntries, messageId); at != std::wstring::npos)
                {
                    _state.voiceTextEntries[at].busy = false;
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: none left — the record stays busy until the next start drops every busy flag (never saved).
                LogSwallowedException(L"MessagingService::_onVoiceTextMadePlain (free the record)");
            }
        }
    }

    // ===== typed messages ============================================================================================

    void MessagingService::_handleVoiceTextMessage(const json::Value& msg, int64_t threadId)
    {
        const std::wstring text = msg.StrAt(L"text");
        const RemoteCommand cmd = ParseRemoteCommand(text);
        if (cmd.kind == RemoteKind::Text)
        {
            // Words typed here are the owner's own (a note beside the transcripts, the start of a text): left as they are, unanswered.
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
        _reply(threadId, VoiceTextHelpHtml(), false, json::Value{}, msg.I64At(L"message_id", 0));
        LogNav(L"remote telegram voice2text /" + cmd.name + L" -> help");
    }

    // ===== ⬆️ Merge ==================================================================================================

    std::wstring MessagingService::_onVoiceTextTap(const std::wstring& data, int64_t threadId, int64_t messageId)
    {
        if (data != kVoiceTextMergeCallbackData)
        {
            return {};
        }
        LogNav(L"remote telegram voice2text merge msg=" + std::to_wstring(messageId) + L" thread=" + std::to_wstring(threadId));
        return _voiceTextMerge(messageId, 0);
    }

    std::wstring MessagingService::_voiceTextMerge(int64_t sourceMessageId, int attempt)
    {
        VoiceTextMergePlan plan;
        int64_t targetMessageId = 0;
        bool targetButton = false;
        {
            std::lock_guard lk{ _mtx };
            plan = PlanVoiceTextMerge(_state.voiceTextEntries, sourceMessageId);
            if (plan.verdict == VoiceTextMergeVerdict::Merge)
            {
                // Both busy until Telegram answers the edit: a second tap, or a tap on the transcript below, must not plan with words
                // that are about to change (PlanVoiceTextMerge answers Busy meanwhile).
                VoiceTextEntry& below = _state.voiceTextEntries[plan.source];
                VoiceTextEntry& above = _state.voiceTextEntries[plan.target];
                below.busy = true;
                above.busy = true;
                targetMessageId = above.messageId;
                targetButton = above.mergeButton;
            }
        }
        const std::wstring toast = VoiceTextMergeToast(plan.verdict);
        if (plan.verdict != VoiceTextMergeVerdict::Merge)
        {
            _log(L"[msg] voice2text: \x2B06\xFE0F Merge of message " + std::to_wstring(sourceMessageId) + L" not done: " + toast);
            return toast;
        }
        try
        {
            // The target keeps its own ⬆️ Merge (an edit without a keyboard would remove it), so a merged message can itself be merged
            // up later. One page: PlanVoiceTextMerge checked that the words fit one message.
            const std::wstring html = VoiceTextPages(plan.merged).front();
            auto self = weak_from_this();
            _editText(targetMessageId,
                      html,
                      SendPriority::Final,
                      L"",
                      targetButton ? _buttons(VoiceTextMergeButtonRows()) : json::Value{},
                      [self, sourceMessageId, targetMessageId, merged = plan.merged, attempt](const TgResult& r) {
                          if (const auto me = self.lock())
                          {
                              me->_onVoiceTextMergeEdited(sourceMessageId, targetMessageId, merged, attempt, r);
                          }
                      });
        }
        catch (...)
        {
            // Nothing was queued: both records are free again (a busy pair would refuse every tap until the next start), and the
            // caller's catch reports the failure (Rule #18: logged there, with its stack).
            std::lock_guard lk{ _mtx };
            for (auto& e : _state.voiceTextEntries)
            {
                if (e.messageId == sourceMessageId || e.messageId == targetMessageId)
                {
                    e.busy = false;
                }
            }
            throw;
        }
        _log(L"[msg] voice2text: \x2B06\xFE0F Merge of message " + std::to_wstring(sourceMessageId) + L" into message " + std::to_wstring(targetMessageId) +
             L" queued (" + std::to_wstring(plan.merged.size()) + L" chars" + (attempt > 0 ? L", try " + std::to_wstring(attempt + 1) : std::wstring{}) + L")");
        return toast;
    }

    void MessagingService::_onVoiceTextMergeEdited(int64_t sourceMessageId, int64_t targetMessageId, const std::wstring& merged, int attempt, const TgResult& r) noexcept
    {
        try
        {
            if (r.ok || r.NotModified())
            {
                // Taken ("not modified": an earlier try went through and its answer was lost — the message shows these words). The
                // target's record holds the merged words now; the tapped one leaves the list, then the chat.
                int64_t sourcePostedMs = 0;
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    if (const size_t t = FindVoiceTextEntry(entries, targetMessageId); t != std::wstring::npos)
                    {
                        entries[t].text = merged;
                        entries[t].plain = true; // the merge's edit wrote the words alone, whatever the message looked like before
                        entries[t].busy = false;
                    }
                    if (const size_t s = FindVoiceTextEntry(entries, sourceMessageId); s != std::wstring::npos)
                    {
                        sourcePostedMs = entries[s].postedMs;
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(s));
                    }
                    _stateDirty = true;
                }
                _voiceTextRetire(sourceMessageId, sourcePostedMs); // queued in this answer's tap scope: the button spins until it is in
                _log(L"[msg] voice2text: message " + std::to_wstring(sourceMessageId) + L" merged into message " + std::to_wstring(targetMessageId) + L" (" +
                     std::to_wstring(merged.size()) + L" chars)");
                LogNav(L"remote telegram voice2text merged msg=" + std::to_wstring(sourceMessageId) + L" into=" + std::to_wstring(targetMessageId));
                return;
            }
            if (VoiceTextEditTargetGone(r.httpStatus, r.description))
            {
                // The transcript above was deleted in Telegram (only the edit can tell): its record goes, and the merge tries the one
                // above IT — "the message above" is the nearest transcript still there. Each try drops one record, so it ends.
                {
                    std::lock_guard lk{ _mtx };
                    auto& entries = _state.voiceTextEntries;
                    if (const size_t t = FindVoiceTextEntry(entries, targetMessageId); t != std::wstring::npos)
                    {
                        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(t));
                    }
                    if (const size_t s = FindVoiceTextEntry(entries, sourceMessageId); s != std::wstring::npos)
                    {
                        entries[s].busy = false; // free for the next plan just below
                    }
                    _stateDirty = true;
                }
                _log(L"[msg] voice2text: message " + std::to_wstring(targetMessageId) + L" is gone (deleted in Telegram); the merge of message " +
                     std::to_wstring(sourceMessageId) + L" goes on with the transcript above it");
                const std::wstring toast = attempt + 1 < kVoiceTextMergeAttemptsMax ? _voiceTextMerge(sourceMessageId, attempt + 1)
                                                                                     : std::wstring{ L"The transcripts above were deleted: nothing left to merge into." };
                _toastScopeTaps(toast);
                return;
            }
            // Any other refusal: both are free again, the words stay where they were, and the toast says why.
            {
                std::lock_guard lk{ _mtx };
                for (auto& e : _state.voiceTextEntries)
                {
                    if (e.messageId == sourceMessageId || e.messageId == targetMessageId)
                    {
                        e.busy = false;
                    }
                }
            }
            const std::wstring why = WhyNot(r);
            _log(L"[msg] voice2text: Telegram refused the merge of message " + std::to_wstring(sourceMessageId) + L" into message " +
                 std::to_wstring(targetMessageId) + L" (" + why + L")");
            _toastScopeTaps(L"Telegram did not take the merge: " + why);
        }
        catch (...)
        {
            // Rule #18. Recovery: the two records are freed (best effort) so a later tap can merge again; the words in the chat are
            // whatever Telegram did with the edit.
            LogSwallowedException(L"MessagingService::_onVoiceTextMergeEdited");
            try
            {
                std::lock_guard lk{ _mtx };
                for (auto& e : _state.voiceTextEntries)
                {
                    if (e.messageId == sourceMessageId || e.messageId == targetMessageId)
                    {
                        e.busy = false;
                    }
                }
            }
            catch (...)
            {
                // Rule #18. Recovery: none left — the pair stays busy until the next start drops every busy flag (never saved).
                LogSwallowedException(L"MessagingService::_onVoiceTextMergeEdited (free the records)");
            }
        }
    }

    void MessagingService::_voiceTextRetire(int64_t messageId, int64_t postedMs)
    {
        if (messageId <= 0)
        {
            return;
        }
        if (CardTooOldToDelete(postedMs, WallMs()))
        {
            // Past what Telegram lets a bot delete (48 h, with the cards' margin): no refused call — the message is edited instead, its
            // words gone and no button left (a bot may edit its own message at any age).
            _editText(messageId, std::wstring{ kVoiceTextMergedAwayHtml }, SendPriority::Final, L"", json::Value{});
            return;
        }
        OutItem del;
        del.prio = SendPriority::Final;
        del.method = L"deleteMessage";
        del.params = json::Value::MkObj();
        del.params.Set(L"chat_id", json::Value::MkNum(static_cast<double>(_ownerId)));
        del.params.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
        auto self = weak_from_this();
        del.onDone = [self, messageId](const TgResult& r) {
            if (r.ok || VoiceTextDeleteTargetGone(r.httpStatus, r.description))
            {
                return; // gone, as wanted
            }
            const auto me = self.lock();
            if (!me)
            {
                return;
            }
            // Refused (Telegram's clock past 48 h, a passing failure the outbox gave up on): its words must not stay twice in the
            // chat — the merged message holds them — so the message becomes the "merged" mark.
            me->_log(L"[msg] voice2text: the merged message " + std::to_wstring(messageId) + L" could not be deleted (" + WhyNot(r) + L"); it now says it was merged");
            me->_editText(messageId, std::wstring{ kVoiceTextMergedAwayHtml }, SendPriority::Final, L"", json::Value{});
        };
        _enqueue(std::move(del));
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
