// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — a VOICE NOTE is a queued prompt from the moment it arrives (MESSAGING.md §21.65). The user's request (2026-12-13):
// "when I send a recording on Telegram, it should be treated as a prompt even before it was accepted, meaning that I can press
// steer and as soon as it finishes transcribing and turns into a message, it will immediately act as if I pressed steer right
// after the transcription. I have to have it be the same functionalities like the other ones." Their picks the same day: a ticket
// at once (the 🎤 transcript stays its own line), ⚡ Steer fires when the words are in (the queue keeps going meanwhile), a
// message typed after the note goes into the queue at once behind it, and the note wears 👀 until its words are in, then ✍.
//
// How: the note gets a SLOT — a QueuedPrompt with QueuedPrompt::remoteTranscribing set, an empty text and kTranscribingPromptLabel
// — at its place in the queue (D30's: after the phone's earlier messages, before the runner's own), so its ticket, its number and
// every control a typed message's ticket has act on it at once. The transcript later FILLS that slot (its words, its label; the
// flag cleared) instead of queueing a new prompt; the scheduler holds on a slot that is first (nothing behind it overtakes it), and
// every manual send defers or refuses it. A slot is never written to disk (Persistence's ToJson leaves it out).
//
// This header is the pure half (no Telegram call, no service, no registry): when a note gets a slot (decided at its ARRIVAL, as
// the backlog rule is), the slot prompt and its fill, finding a slot in a queue, and the texts the service shows. The m5 suite pins
// every rule (tests_messaging_queue.cpp, "§21.65"); the service (Messaging.Voice.cpp, Messaging.Inbound.cpp, Messaging.Queue.cpp)
// makes, fills, defers and gives up the slots.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "MessagingQueueTickets.h" // RejoinRemoteParts (files linked to a note while it was transcribed, §21.69)
#include "Scheduler.h" // kAnswersQuestionOk (the user's own words answer an open question themselves, D30)
#include "SessionModels.h" // QueuedPrompt, PromptStatus, PromptGate, PromptOrigin, kTranscribingPromptLabel
#include "TelegramFormat.h" // TgEscapeHtml, TgFirstLine

namespace Agentmaster::Msg
{
    // ===== the message's mark =========================================================================================

    /// <summary>
    /// The member the voice lane adds to a note's message when it hands the transcript to the topic's reading
    /// (MessagingService::_handleTopicMessage): the id of the note's SLOT. Its presence says "this note was queued as a prompt at its
    /// arrival" — the readings decided at arrival (a note prompt's window, a question card, a ❌ / ➕ gesture) are skipped, the
    /// readings that depend on the WORDS (/btw, a command) still apply, and a plain prompt fills the slot instead of queueing a new
    /// one. A member Telegram never sends ("am_" like "am_voice_live"), so a forged one cannot arrive from the chat.
    /// </summary>
    inline constexpr std::wstring_view kVoiceSlotMessageKey = L"am_voice_slot";

    // ===== when a note gets a slot ===================================================================================

    /// <summary>What the arrival of a voice note says about its slot (DecideVoiceSlot), in the order the rules are read.</summary>
    enum class VoiceSlotVerdict
    {
        Slot, // a slot now: the note is a queued prompt from its arrival
        NotASessionNote, // not a note for a session's queue (the 🔎 Search topic's, a thread no session owns, a refusal)
        Backlog, // sent while Agentmaster was closed (D2): its transcript is asked about first, never queued at once
        NoteWindowOpen, // a NOTE PROMPT waits in this topic (§21.59): the note may be the session's note, not a prompt
        QuestionCardOpen, // a QUESTION CARD is open for the session (§21.30): the note may be the card's answer
        FileWaits, // a dropped FILE (§21.68) still comes in, or waits for the user's words: the note is read after it, and may be those words
        SessionClosed, // the session has no open tab (or its record is gone): its transcript is answered as before
    };

    /// <summary>The facts DecideVoiceSlot reads, all taken when the note ARRIVES.</summary>
    struct VoiceSlotFacts
    {
        bool sessionNote{ true }; // the note is read for a session's topic (VoiceNoteRoute::Transcribe with a session)
        bool liveAtArrival{ true }; // it is no backlog (IsBacklogUpdate at arrival; a note a new thread held counts as live)
        bool noteWindowOpen{ false }; // a note prompt of this session waits in this thread (MessagingService::_noteWindows)
        bool questionCardOpen{ false }; // the session has an OPEN question card (MessagingService::_questionCards)
        bool fileWaits{ false }; // a file of this topic is being downloaded or waits for words (MessagingService::_dropHoldsTopicLocked)
        bool sessionLive{ true }; // the session's record exists and it has an open tab (SessionInfo::live)
    };

    /// <summary>
    /// Does a voice note that arrives now get a SLOT (MESSAGING.md §21.65)? Only a note whose transcript would be READ AS A PROMPT —
    /// decided now, at its arrival, like the backlog rule (`am_voice_live`): a note for a session's topic, live, while no note
    /// prompt and no question card could take it, in an open session. Every other note keeps the old path (transcribed first, its
    /// transcript then read by the topic's usual rules, the thread's later messages waiting behind it): its reading may not be a
    /// prompt at all, and a slot would put words in the queue the user meant for the card or the note.
    /// </summary>
    /// <param name="f">The facts at the note's arrival.</param>
    /// <returns>Slot, or why not (the first rule that refuses, in the enum's order).</returns>
    inline VoiceSlotVerdict DecideVoiceSlot(const VoiceSlotFacts& f) noexcept
    {
        if (!f.sessionNote)
        {
            return VoiceSlotVerdict::NotASessionNote;
        }
        if (!f.liveAtArrival)
        {
            return VoiceSlotVerdict::Backlog;
        }
        if (f.noteWindowOpen)
        {
            return VoiceSlotVerdict::NoteWindowOpen;
        }
        if (f.questionCardOpen)
        {
            return VoiceSlotVerdict::QuestionCardOpen;
        }
        if (f.fileWaits)
        {
            // With a slot the note would be ahead of a file sent before it, and a message typed after the note could take the file.
            return VoiceSlotVerdict::FileWaits;
        }
        if (!f.sessionLive)
        {
            return VoiceSlotVerdict::SessionClosed;
        }
        return VoiceSlotVerdict::Slot;
    }

    /// <summary>The verdict in a hooks.log line's words ("" for Slot): "… voice note queued for transcription (…; no slot: …)".</summary>
    /// <param name="v">The verdict.</param>
    /// <returns>A static string.</returns>
    inline const wchar_t* VoiceSlotVerdictWords(VoiceSlotVerdict v) noexcept
    {
        switch (v)
        {
        case VoiceSlotVerdict::NotASessionNote:
            return L"not a session's note";
        case VoiceSlotVerdict::Backlog:
            return L"sent while Agentmaster was closed: its transcript is asked about first";
        case VoiceSlotVerdict::NoteWindowOpen:
            return L"a note prompt waits in the topic: the transcript may be the session's note";
        case VoiceSlotVerdict::QuestionCardOpen:
            return L"a question card is open: the transcript may be its answer";
        case VoiceSlotVerdict::FileWaits:
            return L"a file sent before it still comes in or waits for words: the note is read after it";
        case VoiceSlotVerdict::SessionClosed:
            return L"the session is closed";
        case VoiceSlotVerdict::Slot:
        default:
            return L"";
        }
    }

    // ===== the slot prompt ============================================================================================

    /// <summary>
    /// A voice note's SLOT: the queued prompt that holds the note's place from its arrival. A REMOTE prompt like every message of
    /// the topic (its source is the NOTE's message, so the reactions, the delete check, a ❌ reply and the ticket all find it; its
    /// thread is the topic it was sent in; the question guard's pass, D30) — but with no words yet: an EMPTY text, the
    /// kTranscribingPromptLabel label every surface shows, and QueuedPrompt::remoteTranscribing set, which the scheduler holds on,
    /// every sender skips and every save leaves out.
    /// </summary>
    /// <param name="id">The slot's prompt id (a fresh one; it stays the prompt's id after the fill).</param>
    /// <param name="noteMessageId">The voice note's Telegram message.</param>
    /// <param name="threadId">The topic the note was sent in.</param>
    /// <returns>The slot prompt (Pending).</returns>
    /// <exception cref="std::bad_alloc">If the prompt cannot be allocated.</exception>
    inline QueuedPrompt MakeVoiceSlotPrompt(std::wstring id, int64_t noteMessageId, int64_t threadId)
    {
        QueuedPrompt p;
        p.id = std::move(id);
        p.label = std::wstring{ kTranscribingPromptLabel };
        p.text.clear(); // nothing to type until the transcript fills it (SessionRegistry::SubmitPrompt refuses an empty text)
        p.status = PromptStatus::Pending;
        p.gate = PromptGate::OnTurnComplete; // what it waits for once filled, like every message of the topic
        p.origin = PromptOrigin::Autorun; // every delivery-evidence rule keys on Autorun (QueuedPrompt::remoteSource)
        p.guardPattern = std::wstring{ kAnswersQuestionOk }; // the user's own words answer an open question themselves (D30)
        p.remoteSource = L"telegram:" + std::to_wstring(noteMessageId);
        p.remoteThreadId = threadId;
        p.remoteTranscribing = true;
        return p;
    }

    /// <summary>
    /// The transcript FILLS a slot: the words become the prompt's text and label, and the slot is an ordinary phone prompt from now
    /// on — its id, its place, its source, its "waited" stamp, its left-over mark and its ticket all stay. Files that were LINKED to
    /// the note while it was transcribed (§21.69) go with its words. A prompt that is not a slot any more (filled already, or never
    /// one) is left as it is, so a second fill can never overwrite words.
    /// </summary>
    /// <param name="q">The queued prompt (the caller's registry Update, under its lock).</param>
    /// <param name="words">The words as they go to the session (the topic's reading of the transcript).</param>
    /// <returns>True when the slot was filled; false when it was no slot.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline bool FillVoiceSlotPrompt(QueuedPrompt& q, std::wstring words)
    {
        if (!q.remoteTranscribing)
        {
            return false;
        }
        q.remoteTranscribing = false; // first: RejoinRemoteParts leaves a slot alone
        if (!q.remoteParts.empty())
        {
            q.remoteParts.front().text = std::move(words); // the note is always the first part (LinkDropToPrompt made it)
            RejoinRemoteParts(q);
            return true;
        }
        q.label = TgFirstLine(words, 56);
        q.text = std::move(words);
        return true;
    }

    /// <summary>
    /// Where a voice note's slot is in a queue: the index of the prompt with this id while it is still a WAITING slot (Pending and
    /// remoteTranscribing), else npos — a slot that was filled, removed (🗑, ❌, the PC's Delete), or never existed.
    /// </summary>
    /// <param name="queue">The session's queue.</param>
    /// <param name="promptId">The slot's prompt id.</param>
    /// <returns>The index, or std::wstring::npos.</returns>
    inline size_t FindVoiceSlot(const std::vector<QueuedPrompt>& queue, std::wstring_view promptId) noexcept
    {
        if (promptId.empty())
        {
            return std::wstring::npos;
        }
        for (size_t i = 0; i < queue.size(); ++i)
        {
            const QueuedPrompt& q = queue[i];
            if (q.id == promptId)
            {
                return q.remoteTranscribing && (q.status == PromptStatus::Pending || q.status == PromptStatus::Held) ? i : std::wstring::npos;
            }
        }
        return std::wstring::npos;
    }

    // ===== the texts ==================================================================================================

    /// <summary>
    /// The reaction a voice note wears while its words are being transcribed (👀, "heard": one of the reactions a bot may set). With
    /// a slot it stays until the words fill it, then ✍ (the user's pick, 2026-12-13); a note ↩ Undo puts back before its words came
    /// wears it again. The voice lane sets it at the note's arrival (Messaging.Voice.cpp).
    /// </summary>
    inline constexpr std::wstring_view kVoiceHeardMark = L"\U0001F440";

    /// <summary>⚡ Steer's toast on a slot (the steer is remembered and runs the moment the words are in — the user's pick).</summary>
    inline constexpr std::wstring_view kVoiceSteerArmedToast = L"\x26A1 It goes the moment its words are in.";
    /// <summary>⚡ Steer's toast on a slot whose steer is set already.</summary>
    inline constexpr std::wstring_view kVoiceSteerAlreadyArmedToast = L"\x26A1 Already set: it goes the moment its words are in.";
    /// <summary>🔗 Merge's answer when either message is a slot: the merge's preview needs both texts.</summary>
    inline constexpr std::wstring_view kVoiceMergeNotYetToast = L"\U0001F3A4 A voice note still being transcribed cannot be merged yet \x2014 tap \U0001F517 Merge once its words are in.";
    /// <summary>A ➕ reply's answer when the replied-to message is a slot: there are no words to queue again yet.</summary>
    inline constexpr std::wstring_view kVoiceAgainNotYetText = L"That voice note is still being transcribed \x2014 reply \x2795 again once its words are in.";
    /// <summary>
    /// Why a slot was given up when Agentmaster stopped (or went down) while its note was transcribed: the job lives in memory
    /// only, so the note is lost and the user is asked to send it again (the failure's own words, below).
    /// </summary>
    inline constexpr std::wstring_view kVoiceStoppedWhy = L"Agentmaster stopped while it was being transcribed";

    /// <summary>
    /// The reply under a voice note that could not be read: the transcription failed, or Agentmaster stopped while it ran. The same
    /// words the voice lane has always used (§21.43), so a slot's end reads like any failed note.
    /// </summary>
    /// <param name="why">The reason (plain text; escaped here).</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceNotTranscribedHtml(std::wstring_view why)
    {
        return L"\U0001F3A4 I could not transcribe this voice note: " + TgEscapeHtml(why) + L". Send it again, or as text.";
    }

    /// <summary>
    /// /sendnow's (and the /queue list's ▶ Send next now's) answer when the NEXT prompt is a slot: it cannot go before it has words,
    /// so its steer is set instead — it goes the moment its words are in, as ⚡ Steer on its ticket does.
    /// </summary>
    /// <param name="alreadySet">The steer was set before (a second /sendnow).</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceSendnowArmedHtml(bool alreadySet)
    {
        return std::wstring{ L"\U0001F3A4 The next message is a voice note still being transcribed: " } +
               (alreadySet ? L"it is set to go the moment its words are in." : L"it goes the moment its words are in (\x26A1 Steer on its ticket does the same).");
    }

    /// <summary>
    /// The silent reply under a voice note whose remembered ⚡ Steer could NOT send it at the moment its words came in (a menu open,
    /// the tab starting, claude ended, the input box busy, the session closed): the tap's own toast is long gone, so the topic says
    /// what happened — the same words ⚡ Steer's toast would have said then.
    /// </summary>
    /// <param name="steerToast">_steerQueuedPrompt's toast for that moment.</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceDeferredSteerHtml(std::wstring_view steerToast)
    {
        return L"\x26A1 Steer, now that its words are in: " + TgEscapeHtml(steerToast);
    }
}
