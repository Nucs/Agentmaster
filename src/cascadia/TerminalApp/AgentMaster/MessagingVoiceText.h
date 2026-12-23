// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the 🎤 VOICE2TEXT topic (MESSAGING.md §21.66), its pure half: the topic's name and icon, the transcripts the
// topic shows and the rule that MERGES one into the one above it. No Telegram call, no service, no lock: the m5 suite pins every
// rule (tests_voice_text.cpp). The service's half is Messaging.VoiceText.cpp.
//
// The topic (the owner's request of 2026-12-21): a dedicated topic like 🔎 Search, named "voice2text", that the bot makes by itself
// whenever it is missing (at the first tick of a start, or once Telegram says it is gone). A voice note there is transcribed
// exactly as one in a session's topic (the engine, the dictionary pass, the correction), with the FLEET's names as its vocabulary
// (it has no session, like a Search note: VOICE.md §5.6), and comes back as TEXT — nothing is queued anywhere, nothing is searched.
// Every transcript after the first carries ⬆️ Merge: a tap appends its words to the transcript right above it, after ONE new
// line ("no empty line between the first and second, just a new line, and not at the end of the row"), and the merged-away message
// is deleted (the owner's pick; the voice note itself stays). Merging again keeps growing one message, so several short notes
// become one text to copy.
//
// The look (the owner, 2026-12-23): "make sure that there's no microphone emoji inside … just inside the voice2text channel or topic.
// This way we can just copy paste everything as easy as possible". A transcript's message therefore holds the owner's words and
// NOTHING else — no 🎤, no italics, no "continued" line, no remark about the correction — so a copy of it is what they said, ready to
// paste. It still quotes its note (a quote is not copied). Anything else the bot has to say there goes in a message of its own, and
// no text of the bot in this topic carries the 🎤 (WithoutMicrophone): it is the topic's icon, and nothing more. Until then a
// transcript wore the session echo's look (🎤 and italics); the ones posted that way are edited once (NextVoiceTextToMakePlain).
// Sessions' topics keep their 🎤 echo.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Json.h"
#include "TelegramFormat.h" // TgWordsLinesOf / TgSplitWords (a transcript's words over messages, never cut), TgEscapeHtml, kTelegramTopicColors

namespace Agentmaster::Msg
{
    // ===== the topic =================================================================================================

    /// <summary>
    /// The topic's NAME, exactly as the owner gave it ("voice2text, together without spaces"). It is also the name the start's check
    /// and the outbox's probe write back, so a topic the user renamed is named so again at the next start.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextTopicName = L"voice2text";

    /// <summary>
    /// The topic's ICON: Telegram's own 🎤 (MICROPHONE, U+1F3A4), one of the 112 forum-topic icons a bot may set (getForumTopicIconStickers,
    /// read 2026-12-21: #69 of that list). The one place the glyph stays for this topic — its icon in the topic list and its chip in the
    /// pinned directory, neither of which a copy takes along; the bot's texts INSIDE the topic carry none (WithoutMicrophone). Not one
    /// of the state icons (StateTopicIcon) or the Search topic's 🔎: a voice2text topic never looks like a session's topic.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextTopicIconEmoji = L"\U0001F3A4";

    /// <summary>The 🎤 icon's custom_emoji_id (createForumTopic / editForumTopic `icon_custom_emoji_id`). ⚠ Telegram's id: never edit it.</summary>
    inline constexpr std::wstring_view kVoiceTextTopicIconId = L"5382003830487523366";

    /// <summary>
    /// The topic's creation color (kTelegramTopicColors[2], violet): what Telegram draws when the icon is refused, and the directory
    /// chip's look (§21.16). Not the Search topic's blue, so the two dedicated topics' chips tell apart at a glance.
    /// </summary>
    /// <returns>The color as 0xRRGGBB.</returns>
    inline constexpr uint32_t VoiceTextTopicColor() noexcept
    {
        return kTelegramTopicColors[2];
    }

    /// <summary>
    /// How long a refused or unanswered create (or check) of the topic waits before the next try: the tick runs every 1.5 s, and a
    /// refusal that lasts must never become a createForumTopic call on every tick (a flood verdict grows that way, §21.18).
    /// </summary>
    inline constexpr int64_t kVoiceTextRetryMs = 60 * 1000;

    /// <summary>
    /// The gap between the two "message thread not found" answers the start's check needs before it calls the topic gone and makes a
    /// new one. One answer is never enough (MESSAGING_OUTBOX.md §8's rule: Telegram has answered transient nonsense before), and a
    /// wrong verdict would leave the old topic behind, with its transcripts, beside a new empty one.
    /// </summary>
    inline constexpr int64_t kVoiceTextGoneProbeGapMs = 20 * 1000;

    /// <summary>
    /// How long the one-time clean-up of an earlier build's transcripts (MessagingService::_voiceTextMakePlain) rests after an edit that got
    /// no answer or a passing refusal. Longer than kVoiceTextRetryMs: it is only a look, and must not spend a call a minute on it while
    /// Telegram is down or the user has the bot blocked.
    /// </summary>
    inline constexpr int64_t kVoiceTextPlainRetryMs = 10 * 60 * 1000;

    // ===== the transcripts the topic shows ===========================================================================

    /// <summary>
    /// The most transcripts the bot remembers (MessagingState::voiceTextEntries). A ⬆️ Merge tap on an older one is answered "no longer
    /// mergeable" — 40 is far more than one dictation, and the list is saved in the state store's head row with every change, so it
    /// stays small (a few hundred characters each, usually).
    /// </summary>
    inline constexpr size_t kVoiceTextEntriesMax = 40;

    /// <summary>
    /// The most merges ONE tap tries: a target the user deleted in Telegram is found gone only by the edit's refusal, and the merge then
    /// goes on with the transcript above it. Bounds the chain when many were deleted (each try drops one record, so it always ends).
    /// </summary>
    inline constexpr int kVoiceTextMergeAttemptsMax = 8;

    /// <summary>
    /// The ⬆️ Merge button's callback data. Stateless: the transcript is the message the button sits on (the callback query's
    /// message id), and the target is found in the records at the tap, so the button works after a restart too. ⚠ Must not start
    /// with another button family's prefix ("q:", "pq:", "tm:", "dl:", "c:", "t:", the Search and directory data).
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextMergeCallbackData = L"v2t:merge";

    /// <summary>The button's label: "an up arrow and then the word merge" (the owner's words).</summary>
    inline constexpr std::wstring_view kVoiceTextMergeLabel = L"\x2B06\xFE0F Merge";

    /// <summary>
    /// What a merged-away transcript becomes when Telegram no longer lets the bot DELETE it (older than 48 h, CardTooOldToDelete's
    /// rule, or a refused delete): the bot may still edit its own message at any age, so its words go and this line stays, with no
    /// button. Telegram HTML.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextMergedAwayHtml = L"\x2B06\xFE0F <i>merged into the message above</i>";

    /// <summary>
    /// One transcript the topic shows, as the bot remembers it (MessagingState::voiceTextEntries, oldest first: the list's order IS the
    /// topic's order of transcripts, so "the one above" is the previous element). A merged-away transcript leaves the list; one found
    /// deleted in Telegram leaves it too.
    /// </summary>
    struct VoiceTextEntry
    {
        int64_t messageId{ 0 }; // the bot's message (its FIRST page for a long one); 0 = the post is not answered yet
        int64_t noteMessageId{ 0 }; // the voice note it transcribes — the message it quotes, and its key until messageId is known
        std::wstring text; // the words the message shows: the transcript (and the note's caption), as plain text
        // The message carries ⬆️ Merge. An edit of it (a merge INTO it) must pass the button again: editMessageText without a
        // reply_markup removes the message's keyboard.
        bool mergeButton{ false };
        // The words fit ONE message (VoiceTextPages gave one page). A longer transcript went over several messages and never
        // takes part in a merge, either way: the result could never be one message.
        bool whole{ true };
        // The message shows the words ALONE (VoiceTextPages), or Telegram will never take that edit: nothing is left to do for its look.
        // False only for a transcript a build before 2026-12-23 posted, with the 🎤 and italics: its record has no such key, and one
        // edit brings it to today's look (NextVoiceTextToMakePlain). Every post and every merge writes the words alone and sets it.
        bool plain{ false };
        int64_t postedMs{ 0 }; // when it was posted (wall ms): a merged-away message past Telegram's 48 h is edited, never deleted
        // An edit of the message waits for Telegram's answer: a merge into or out of it, or the one that takes the 🎤 off it. In memory
        // only (never saved): a restart drops every wait with it.
        bool busy{ false };
    };

    /// <summary>
    /// The records as the state file keeps them: an array of objects. A record whose post was never answered (messageId 0) is left out:
    /// after a restart nothing could find its message, and the transcript below it would read "busy" forever.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <returns>The JSON array (empty when nothing is worth keeping).</returns>
    /// <exception cref="std::bad_alloc">If the array cannot be allocated.</exception>
    inline json::Value VoiceTextEntriesToJson(const std::vector<VoiceTextEntry>& entries)
    {
        auto arr = json::Value::MkArr();
        for (const auto& e : entries)
        {
            if (e.messageId <= 0)
            {
                continue;
            }
            auto o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkNum(static_cast<double>(e.messageId)));
            o.Set(L"noteMessageId", json::Value::MkNum(static_cast<double>(e.noteMessageId)));
            o.Set(L"text", json::Value::MkStr(e.text));
            o.Set(L"mergeButton", json::Value::MkBool(e.mergeButton));
            o.Set(L"whole", json::Value::MkBool(e.whole));
            o.Set(L"plain", json::Value::MkBool(e.plain));
            o.Set(L"postedMs", json::Value::MkNum(static_cast<double>(e.postedMs)));
            arr.Push(std::move(o));
        }
        return arr;
    }

    /// <summary>
    /// Reads the records back (StateFromJson). Tolerant: a missing or non-array value is no records, an element that is not an object
    /// or names no message is skipped, and only the newest kVoiceTextEntriesMax are kept. Every key is read through the lookups
    /// (I64At / StrAt / BoolAt), so the state's residue keeps any member a newer build adds (PERSISTENCE.md §17).
    /// </summary>
    /// <param name="v">The "voiceTextEntries" value, or null when the file has none (written before §21.66).</param>
    /// <returns>The records, oldest first (none of them busy).</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<VoiceTextEntry> VoiceTextEntriesFromJson(const json::Value* v)
    {
        std::vector<VoiceTextEntry> out;
        if (!v || v->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const auto& o : v->arr)
        {
            if (o.type != json::Value::Type::Obj)
            {
                continue;
            }
            VoiceTextEntry e;
            e.messageId = o.I64At(L"messageId", 0);
            if (e.messageId <= 0)
            {
                continue; // no message to edit or to merge from: worth nothing (only a damaged file holds one)
            }
            e.noteMessageId = o.I64At(L"noteMessageId", 0);
            e.text = o.StrAt(L"text");
            e.mergeButton = o.BoolAt(L"mergeButton", false);
            e.whole = o.BoolAt(L"whole", true);
            e.plain = o.BoolAt(L"plain", false); // absent: posted by a build that put the 🎤 and italics in it — cleaned once
            e.postedMs = o.I64At(L"postedMs", 0);
            out.push_back(std::move(e));
        }
        if (out.size() > kVoiceTextEntriesMax)
        {
            out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(out.size() - kVoiceTextEntriesMax));
        }
        return out;
    }

    /// <summary>
    /// Adds a new transcript at the end (it is the newest, the one below every other) and forgets the oldest ones past
    /// kVoiceTextEntriesMax. A busy record is never forgotten — its merge's answer must still find it — so the list may stay one or two
    /// over the cap until that merge ends.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <param name="entry">The new transcript.</param>
    /// <exception cref="std::bad_alloc">If the list cannot grow.</exception>
    inline void AppendVoiceTextEntry(std::vector<VoiceTextEntry>& entries, VoiceTextEntry entry)
    {
        entries.push_back(std::move(entry));
        while (entries.size() > kVoiceTextEntriesMax && !entries.front().busy)
        {
            entries.erase(entries.begin());
        }
    }

    /// <summary>The record of a transcript message (std::wstring::npos when the bot keeps none: merged away, or past the cap).</summary>
    /// <param name="entries">The records.</param>
    /// <param name="messageId">The bot's message (0 or less never matches: an unanswered post has no message yet).</param>
    /// <returns>Its index, or std::wstring::npos.</returns>
    inline size_t FindVoiceTextEntry(const std::vector<VoiceTextEntry>& entries, int64_t messageId) noexcept
    {
        if (messageId <= 0)
        {
            return std::wstring::npos;
        }
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].messageId == messageId)
            {
                return i;
            }
        }
        return std::wstring::npos;
    }

    /// <summary>
    /// The record of a voice note's transcript, by the NOTE's message id: how the post's answer finds its record before the bot's own
    /// message id is known (a note has one transcript, so its id is a unique key).
    /// </summary>
    /// <param name="entries">The records.</param>
    /// <param name="noteMessageId">The voice note's message (0 or less never matches).</param>
    /// <returns>Its index, or std::wstring::npos.</returns>
    inline size_t FindVoiceTextEntryByNote(const std::vector<VoiceTextEntry>& entries, int64_t noteMessageId) noexcept
    {
        if (noteMessageId <= 0)
        {
            return std::wstring::npos;
        }
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].noteMessageId == noteMessageId)
            {
                return i;
            }
        }
        return std::wstring::npos;
    }

    /// <summary>
    /// The next transcript to bring to today's look (MessagingService::_voiceTextMakePlain): the oldest posted one-message record that an
    /// earlier build wrote with the 🎤 and italics (VoiceTextEntry::plain false). None while ANY record is busy: these edits go one at a
    /// time, and never beside a merge, which writes the plain words into its target anyway.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <returns>Its index, or std::wstring::npos when there is nothing to do now.</returns>
    /// <remarks>
    /// A transcript that went over several messages is left as it is: the bot knows only its first message, so an edit would leave the
    /// others in the old look, with the words cut at another place.
    /// </remarks>
    inline size_t NextVoiceTextToMakePlain(const std::vector<VoiceTextEntry>& entries) noexcept
    {
        size_t next = std::wstring::npos;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].busy)
            {
                return std::wstring::npos;
            }
            if (next == std::wstring::npos && !entries[i].plain && entries[i].whole && entries[i].messageId > 0)
            {
                next = i;
            }
        }
        return next;
    }

    // ===== a transcript's messages ===================================================================================

    /// <summary>
    /// The most one transcript message holds, in Telegram HTML characters: Telegram's whole message. The words are all there is in it, and
    /// this topic gets no session title row (§21.54), so no room is kept back — unlike the session echo's kVoiceEchoPageMaxChars.
    /// </summary>
    inline constexpr size_t kVoiceTextPageMaxChars = kTelegramMessageMaxChars;

    /// <summary>
    /// A transcript as the messages that show it: the words and NOTHING else — no 🎤, no italics, no "continued" line — so a copy of a
    /// message is exactly what was said (the owner's rule of 2026-12-23). Never cut (MESSAGING.md §21.30 "Your words in full"): words past
    /// one message go on in the next, at a word boundary, and the messages one after the other hold every word in order.
    /// </summary>
    /// <param name="text">The words (VoiceTextEntry::text).</param>
    /// <returns>The messages' HTML (the words escaped, no tag), in order; at least one, each at most kVoiceTextPageMaxChars.</returns>
    /// <remarks>
    /// Whatever else there is to say about a transcript goes in a message of its own (VoiceTextNotCorrectedHtml): a line in here would be
    /// pasted with the words. Why no 📋 Copy button: Telegram copies at most 256 characters with one (CopyTextButton), about 25 seconds of
    /// speech. Typewriter text (a `code` entity) copies whole at one tap, at any length, but changes the font: MESSAGING.md §21.66.7.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the pages cannot be allocated.</exception>
    inline std::vector<std::wstring> VoiceTextPages(std::wstring_view text)
    {
        return TgSplitWords(TgWordsLinesOf(L"", text, TgWordsStyle::Plain), kVoiceTextPageMaxChars, kVoiceTextPageMaxChars);
    }

    /// <summary>Whether words fit ONE transcript message (VoiceTextPages gives one page) — the only kind a merge may make or touch.</summary>
    /// <param name="text">The words.</param>
    /// <returns>True when one message holds them.</returns>
    /// <exception cref="std::bad_alloc">If the pages cannot be allocated.</exception>
    inline bool VoiceTextFitsOneMessage(std::wstring_view text)
    {
        return VoiceTextPages(text).size() == 1;
    }

    /// <summary>Whether a character is white space at a merge's seam (ASCII blanks and breaks, the no-break and ideographic spaces).</summary>
    /// <param name="c">The character.</param>
    /// <returns>True for white space.</returns>
    inline bool VoiceTextSeamSpace(wchar_t c) noexcept
    {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\x00A0' || c == L'\x3000';
    }

    /// <summary>
    /// The MERGE's text: the transcript above, ONE line break, the transcript below — the owner's rule: "the second message appends
    /// itself onto the first message simply with a new line, nothing more than that; no empty line between, and not at the end of the
    /// row". White space at the seam (the end of the first, the start of the second) is dropped, so a transcript that ended in a break
    /// can never make an empty line; everything inside either text — its own breaks, a caption's empty line — stays as it was. When
    /// one side is empty (white space only) the other is the whole result, with no break.
    /// </summary>
    /// <param name="above">The transcript above (the merge's target).</param>
    /// <param name="below">The transcript tapped (the one merged away).</param>
    /// <returns>The merged text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring JoinVoiceText(std::wstring_view above, std::wstring_view below)
    {
        size_t end = above.size();
        while (end > 0 && VoiceTextSeamSpace(above[end - 1]))
        {
            --end;
        }
        size_t begin = 0;
        while (begin < below.size() && VoiceTextSeamSpace(below[begin]))
        {
            ++begin;
        }
        std::wstring out{ above.substr(0, end) };
        if (!out.empty() && begin < below.size())
        {
            out += L'\n';
        }
        out.append(below.substr(begin));
        return out;
    }

    // ===== the merge =================================================================================================

    /// <summary>What a ⬆️ Merge tap can do (PlanVoiceTextMerge).</summary>
    enum class VoiceTextMergeVerdict
    {
        Merge, // the tapped transcript goes into the one above it
        Unknown, // the bot keeps no record of the tapped message: merged already, past the cap, or a topic made again since
        NothingAbove, // it is the first transcript the bot keeps: there is nothing above to merge into
        Busy, // an edit of one of the two waits for Telegram (a merge, or the look's clean-up), or the one above has no message yet
        TooLong, // the two would not fit one message (or one of them is a long transcript of several messages)
    };

    /// <summary>A merge's plan: the verdict, and for Merge the two records and the merged words.</summary>
    struct VoiceTextMergePlan
    {
        VoiceTextMergeVerdict verdict{ VoiceTextMergeVerdict::Unknown };
        size_t source{ std::wstring::npos }; // the tapped transcript's record (found for every verdict but Unknown)
        size_t target{ std::wstring::npos }; // the record right above it (Merge, Busy, TooLong)
        std::wstring merged; // JoinVoiceText(target, source) (Merge only)
    };

    /// <summary>
    /// What a ⬆️ Merge tap on `tappedMessageId` does: its record, and the record right ABOVE it in the list — the transcript above it in
    /// the topic, since merged-away transcripts and ones found deleted leave the list — must both be posted, idle and whole, and their
    /// words joined (JoinVoiceText) must still fit one message.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <param name="tappedMessageId">The message the tapped button sits on (the callback query's message id).</param>
    /// <returns>The plan.</returns>
    /// <exception cref="std::bad_alloc">If the merged text cannot be allocated.</exception>
    inline VoiceTextMergePlan PlanVoiceTextMerge(const std::vector<VoiceTextEntry>& entries, int64_t tappedMessageId)
    {
        VoiceTextMergePlan plan;
        const size_t source = FindVoiceTextEntry(entries, tappedMessageId);
        if (source == std::wstring::npos)
        {
            return plan; // Unknown
        }
        plan.source = source;
        if (source == 0)
        {
            plan.verdict = VoiceTextMergeVerdict::NothingAbove;
            return plan;
        }
        plan.target = source - 1;
        const VoiceTextEntry& below = entries[source];
        const VoiceTextEntry& above = entries[plan.target];
        if (below.busy || above.busy || above.messageId <= 0)
        {
            plan.verdict = VoiceTextMergeVerdict::Busy;
            return plan;
        }
        if (!below.whole || !above.whole)
        {
            plan.verdict = VoiceTextMergeVerdict::TooLong;
            return plan;
        }
        std::wstring merged = JoinVoiceText(above.text, below.text);
        if (!VoiceTextFitsOneMessage(merged))
        {
            plan.verdict = VoiceTextMergeVerdict::TooLong;
            return plan;
        }
        plan.merged = std::move(merged);
        plan.verdict = VoiceTextMergeVerdict::Merge;
        return plan;
    }

    /// <summary>The toast a ⬆️ Merge tap answers with (Telegram shows it over the chat; plain text, short).</summary>
    /// <param name="verdict">The tap's verdict.</param>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextMergeToast(VoiceTextMergeVerdict verdict)
    {
        switch (verdict)
        {
        case VoiceTextMergeVerdict::Merge:
            return L"\x2B06\xFE0F Merged into the message above";
        case VoiceTextMergeVerdict::NothingAbove:
            return L"Nothing above to merge into: this is the first transcript here.";
        case VoiceTextMergeVerdict::Busy:
            return L"One of the two is still being updated \x2014 tap again in a moment.";
        case VoiceTextMergeVerdict::TooLong:
            return L"Too long to merge: the two would not fit in one message.";
        case VoiceTextMergeVerdict::Unknown:
        default:
            return L"This transcript can no longer be merged (it was merged already, or it is too old).";
        }
    }

    /// <summary>
    /// The ⬆️ Merge keyboard, as the rows MessagingService::_buttons takes: one button, the label and kVoiceTextMergeCallbackData.
    /// </summary>
    /// <returns>One row of one button.</returns>
    /// <exception cref="std::bad_alloc">If the rows cannot be allocated.</exception>
    inline std::vector<std::vector<std::pair<std::wstring, std::wstring>>> VoiceTextMergeButtonRows()
    {
        return { { { std::wstring{ kVoiceTextMergeLabel }, std::wstring{ kVoiceTextMergeCallbackData } } } };
    }

    /// <summary>Whether Telegram refused an edit because its message is gone ("message to edit not found": the user deleted it).</summary>
    /// <param name="httpStatus">The call's HTTP status.</param>
    /// <param name="description">Telegram's description.</param>
    /// <returns>True for that refusal only.</returns>
    inline bool VoiceTextEditTargetGone(int httpStatus, std::wstring_view description) noexcept
    {
        return httpStatus == 400 && description.find(L"message to edit not found") != std::wstring_view::npos;
    }

    /// <summary>Whether Telegram refused a delete because the message is gone already ("message to delete not found": nothing left to do).</summary>
    /// <param name="httpStatus">The call's HTTP status.</param>
    /// <param name="description">Telegram's description.</param>
    /// <returns>True for that refusal only.</returns>
    inline bool VoiceTextDeleteTargetGone(int httpStatus, std::wstring_view description) noexcept
    {
        return httpStatus == 400 && description.find(L"message to delete not found") != std::wstring_view::npos;
    }

    // ===== the topic's texts =========================================================================================

    /// <summary>
    /// A text of the bot without the 🎤: every one goes, with the space after it, and the rest stays as it is. The refusals and the failure
    /// of a voice note are worded once for every topic (VoiceNoteUnreadableText, VoiceNotTranscribedHtml) and open with a 🎤, which in a
    /// session's topic says "this is about your voice note"; in this topic everything is, and the owner wants none there (2026-12-23).
    /// </summary>
    /// <param name="text">The bot's text (Telegram HTML or plain).</param>
    /// <returns>The text without a 🎤.</returns>
    /// <remarks>
    /// ⚠ For the bot's OWN sentences only, never for the owner's words: a caption they typed under a recording may hold a 🎤, and their
    /// words come back as they wrote them.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring WithoutMicrophone(std::wstring_view text)
    {
        std::wstring out;
        out.reserve(text.size());
        size_t pos = 0;
        for (;;)
        {
            const size_t mic = text.find(kVoiceTextTopicIconEmoji, pos);
            if (mic == std::wstring_view::npos)
            {
                out.append(text.substr(pos));
                return out;
            }
            out.append(text.substr(pos, mic - pos));
            pos = mic + kVoiceTextTopicIconEmoji.size();
            if (pos < text.size() && text[pos] == L' ')
            {
                ++pos; // the space only set the 🎤 apart from the words: left behind, the sentence would start with it
            }
        }
    }

    /// <summary>The message that opens a new voice2text topic (posted once, when the bot made it). Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextIntroHtml()
    {
        return L"<b>voice2text</b> \x2014 send a voice note here and it comes back as text: transcribed and corrected like a voice "
               L"note in a session's topic, with your sessions' folders and tab titles as its vocabulary. Nothing goes to any session. The "
               L"text is a message of its own with nothing else in it, so a copy of it is ready to paste.\n\n"
               L"Every transcript after the first carries <b>\x2B06\xFE0F Merge</b>: a tap appends it to the transcript above, on a new line, "
               L"and deletes the merged message (your voice note stays). Merge again to keep growing one message, then copy it.\n\n"
               L"Pin this topic at the top of the list to keep it at hand (Telegram has no way for a bot to do it).";
    }

    /// <summary>The topic's /help (and the answer to any other command typed there). Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextHelpHtml()
    {
        return L"<b>voice2text</b> \x2014 a voice note here comes back as text, nothing more (nothing goes to a session).\n"
               L"\x2B06\xFE0F <b>Merge</b> under a transcript appends it to the one above on a new line and deletes it; merge again to "
               L"grow one message, then copy it. Typed messages are left as they are.\n"
               L"/newsession opens a new session's thread; /search &lt;words&gt; asks the \U0001F50E Search topic. Sessions take voice "
               L"notes in their own topics, and the Search topic takes one as a search.";
    }

    /// <summary>The answer under a voice note whose transcript holds no words (silence, noise). Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNoWordsHtml()
    {
        return L"I heard no words in this voice note.";
    }

    /// <summary>
    /// The message after a transcript whose CORRECTION failed: the words are the speech engine's own then, so a misheard one is likelier,
    /// and the reason tells the owner what to fix (Claude Code missing, a timeout). A message of its own, because a session's echo puts this
    /// under the words, where a copy would take it along (VoiceTextPages). Telegram HTML.
    /// </summary>
    /// <param name="why">Why the correction failed (plain text; escaped here).</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNotCorrectedHtml(std::wstring_view why)
    {
        return L"\x26A0\xFE0F Not corrected, so a word may be misheard: " + TgEscapeHtml(why);
    }
}
