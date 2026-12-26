// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the 🎤 VOICE2TEXT topic (MESSAGING.md §21.66), its pure half: the topic's name and icon, the texts it shows, what each
// text's message looks like (words and buttons), and every rule of the buttons — move, merge, copy, the three ways to edit, send,
// delete, undo. No Telegram call, no service, no lock: the m5 suite pins every rule (tests_voice_text.cpp). The service's half is
// Messaging.VoiceText.cpp; the hidden Claude call behind "say the change" is VoiceRewrite.h.
//
// The topic (the owner's request of 2026-12-21): a dedicated topic like 🔎 Search, named "voice2text", that the bot makes by itself
// whenever it is missing (at the first tick of a start, or once Telegram says it is gone). A voice note there is transcribed
// exactly as one in a session's topic (the engine, the dictionary pass, the correction), with the FLEET's names as its vocabulary
// (it has no session, like a Search note: VOICE.md §5.6), and comes back as TEXT — nothing is queued anywhere, nothing is searched.
//
// A TYPED message there is a voice note that needs no transcribing (the owner, 2026-12-26: "if i send text, you are to treat it as a message
// a voice message that is instantly translated (no agents)"): its words are a text at once, as they were typed, but for a microphone at
// their start (TypedVoiceTextWords). "The voice note of a text", "its note", mean that message too, wherever these files say so.
//
// The look (the owner, 2026-12-23: "make sure that there's no microphone emoji inside … This way we can just copy paste everything as
// easy as possible"): a text's message holds the owner's words and NOTHING else — no 🎤, no "continued" line, no remark about the
// correction. Anything else the bot has to say there goes in a message of its own, and no text of the bot in this topic carries the
// 🎤 (WithoutMicrophone). Sessions' topics keep their 🎤 echo.
//
// The buttons (the owner's request and picks of 2026-12-24, MESSAGING.md §21.66.8): one row of icons under every text —
//   ⬆️ ⬇️  the text trades places with the one above / below; the top text has no ⬆️, the bottom one no ⬇️. Every text answers its own
//          voice note (the owner's rule of 2026-12-24), and Telegram can neither move a message nor change what one answers: the
//          upper of the two is posted again below the other, then every text below the two, and the old messages go together
//          (VoiceTextLeaving). Far up in a long list the two messages trade their WORDS instead (VoiceTextMovePosts)
//   🔗     merged into the text above on ONE new line, and the emptied message deleted: the text goes on answering the FIRST note
//   📋     copied: Telegram's own copy button up to 256 characters, its limit; a longer text is shown whole first, in typewriter
//          letters, which one tap copies
//   ✏️     the whole text in the owner's own input box; what they send back replaces it (VoiceTextBoxEdit)
//   📝     a full-screen editor page (VoiceTextSheetUrl)
//   🚀     a new session's thread, with these words as its first prompt; ✅ afterwards, and one more tap asks before a second time
//   ❌     deleted, after a question
// "/words" puts words on the buttons, "/icons" the icons back. A REPLY to a text is about that text: a typed one is added to its end, as 🔗
// adds a text (AppendVoiceTextWords; the owner, 2026-12-26), a voice note says what to change, and Claude changes it (VoiceRewrite.h).
// A changed text offers ↩ Undo. A text over 256 characters is shown SHORTENED — its start, "...", its last one or two sentences (the
// owner's rule) — and nothing is ever lost of it: 📋 shows it whole.
//
// A picture, a file or a video sent as a reply is LINKED to the text (LinkVoiceTextFiles; the owner, 2026-12-26: "they are 'linked' to that
// message and will be attached to the prompt I sent"; MESSAGING.md §21.69): a 📎 row under the words names it, it follows the words wherever
// they go, and 🚀 sends it with them. A tap on 📎 lists a text's files, each with a ✖. Copies and edits are of the words alone.
//
// How a message is kept right: BuildVoiceTextView says what a text's message must show NOW, and VoiceTextEntry::shown remembers what
// Telegram last confirmed. The service edits a message whenever the two differ, whatever made them differ — a neighbor that came or
// went, new words, /words, a new build's look — so no button's code has to remember which other messages it touches. The same goes
// for their ORDER: the list is in the order the owner made, and a message that stands above one the list has before it is posted again
// at the end (FirstVoiceTextToPostAgain).

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "Json.h"
#include "MessagingDrop.h" // DropFile (a text's linked files), their names and how a prompt that has some is shown
#include "TelegramFormat.h" // TgWordsLinesOf / TgSplitWords (words over messages, never cut), TgEscapeHtml, TgPrefixUnits, TgClockText, kTelegramTopicColors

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
    /// wrong verdict would leave the old topic behind, with its texts, beside a new empty one.
    /// </summary>
    inline constexpr int64_t kVoiceTextGoneProbeGapMs = 20 * 1000;

    /// <summary>
    /// How long the texts' own edits and posts rest after an answer that says nothing about the message itself (the user blocked the
    /// bot, a refusal that may pass). Longer than kVoiceTextRetryMs: a look must not spend a call a minute while Telegram refuses.
    /// No answer at all never gets here: the outbox tries a keyed item again by itself until Telegram answers.
    /// </summary>
    inline constexpr int64_t kVoiceTextRestMs = 10 * 60 * 1000;

    // ===== the limits ================================================================================================

    /// <summary>
    /// The most texts the bot remembers (MessagingState::voiceTextEntries). A tap on an older one is answered "no longer kept here" —
    /// 40 is far more than one dictation, and the list is saved in the state store's head row with every change, so it stays small
    /// (a few hundred characters each, usually).
    /// </summary>
    inline constexpr size_t kVoiceTextEntriesMax = 40;

    /// <summary>
    /// The most neighbors ONE tap tries (⬆️ ⬇️ 🔗): a message the user deleted in Telegram is found gone only by its edit's refusal,
    /// and the tap then goes on with the next one. Bounds the chain when many were deleted (each try drops one record, so it ends).
    /// </summary>
    inline constexpr int kVoiceTextNeighborTriesMax = 8;

    /// <summary>
    /// The most texts ONE ⬆️ or ⬇️ posts again (VoiceTextMovePosts). Each is a call: about one second more in which the topic shows the moved
    /// texts twice, and a share of what Telegram lets a bot post in one chat. Past it the two messages trade their words: two calls whatever
    /// the list's length, but each then answers the other text's voice note.
    /// </summary>
    inline constexpr size_t kVoiceTextRepostMax = 8;

    /// <summary>
    /// How long the old messages of texts that were posted again wait for the rest of their move, so that all of them go in one call and the
    /// topic shows no wrong order on the way. A move that is held up longer (Telegram parks its next post) must not leave its first texts
    /// standing there twice.
    /// </summary>
    inline constexpr int64_t kVoiceTextLeaveWaitMs = 15 * 1000;

    /// <summary>
    /// The most Telegram's own copy button takes (CopyTextButton: "1-256 characters"; measured: 257 answers BUTTON_COPY_TEXT_INVALID), and
    /// with it the line between the two looks: up to here a text shows whole and copies with one tap on 📋, past it the message
    /// shows the short form (ShortVoiceText). Counted in UTF-16 units, so an emoji counts twice: never over Telegram's count.
    /// </summary>
    inline constexpr size_t kVoiceTextCopyButtonMaxChars = 256;

    /// <summary>
    /// The most HTML characters of words one message holds in typewriter letters: Telegram's whole message less the tag around them. A
    /// text past it is copied from several messages (VoiceTextCopyPages).
    /// </summary>
    inline constexpr size_t kVoiceTextOneTapMaxChars = kTelegramMessageMaxChars - 13; // "<code>" and "</code>"

    /// <summary>
    /// The longest text ✏️ puts into the input box. What comes back must fit ONE message with the bot's name and the marker in front of
    /// it: past Telegram's 4,096 the app sends the rest as a second message, and an edit would arrive in two halves.
    /// </summary>
    inline constexpr size_t kVoiceTextBoxMaxChars = 4000;

    /// <summary>
    /// The longest message that is read as an edit from the input box. One this long was very likely split by the app at Telegram's
    /// 4,096: its end came as another message, so using it would lose that end.
    /// </summary>
    inline constexpr size_t kVoiceTextBoxReplyMaxChars = 4090;

    /// <summary>
    /// The most bytes the editor page can send back (WebApp.sendData: 4,096), its first line included. Hebrew takes two bytes a letter,
    /// so about 2,000 letters; English about 4,000.
    /// </summary>
    inline constexpr size_t kVoiceTextSheetDataMaxBytes = 4096;

    /// <summary>
    /// The longest text a MERGE makes, or a typed reply whose words are added to one. A single note is never refused or cut whatever its
    /// length; this only stops the two from growing one text without end, since the list goes into one row of the state store with every
    /// change (VoiceTextEntriesToJson).
    /// </summary>
    inline constexpr size_t kVoiceTextMergedMaxChars = 20000;

    /// <summary>
    /// The most FILES one text takes (LinkVoiceTextFiles, a merge). Three full albums: more than one prompt is ever given, and it bounds
    /// what the state store writes with every change, as the merge's limit does for the words.
    /// </summary>
    inline constexpr size_t kVoiceTextFilesMax = 30;

    /// <summary>
    /// How long a question under a text ("Yes, delete it" / "Keep") stands before the usual buttons come back. Long enough to read it;
    /// left standing, a stray tap days later would delete a text.
    /// </summary>
    inline constexpr int64_t kVoiceTextAskMs = 2 * 60 * 1000;

    /// <summary>How long a long text stays shown whole after 📋, for the tap that copies it, before it is short again.</summary>
    inline constexpr int64_t kVoiceTextUnfoldMs = 2 * 60 * 1000;

    /// <summary>
    /// How long the editor's bottom button stands when nothing comes back from it (the owner closed the page). Its message is deleted
    /// then, and Telegram takes the button away with it.
    /// </summary>
    inline constexpr int64_t kVoiceTextSheetStaysMs = 15 * 60 * 1000;

    // ===== the buttons' data =========================================================================================

    /// <summary>
    /// The prefix of every button of this topic. Stateless: the text is the one whose message the button sits on, found in the records
    /// at the tap, so a button works after a restart too. ⚠ No other button family may start with it ("q:", "pq:", "tm:", "dl:", "c:",
    /// "t:", the Search, directory and new-thread data).
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextCallbackPrefix = L"v2t:";

    /// <summary>What a tapped button of a text asks for (ParseVoiceTextTap).</summary>
    enum class VoiceTextTap
    {
        None, // no button of this topic, or one a newer build made
        Up, // ⬆️ trade places with the text above
        Down, // ⬇️ … with the text below
        Merge, // 🔗 into the text above
        Copy, // 📋 of a long text: show it whole / short again (a short one copies in the app itself, with no tap here)
        BoxOff, // ✏️ of a text the input box cannot take: only an explanation
        Sheet, // 📝 the full-screen editor
        Send, // 🚀 a new session with these words; ✅ asks first
        SendAgain, // the yes to "send it again?"
        Delete, // ❌ asks
        DeleteYes, // the yes to it
        Keep, // the no to either question, and the way back from the list of files
        Undo, // ↩ the words before the last change, or ↪ the change back
        Files, // 📎 the list of the text's files, each with its ✖ (VoiceTextUnlinkData)
    };

    /// <summary>
    /// The data each tap carries. ⚠ "v2t:merge" is in the messages an earlier build posted, with ⬆️ Merge on their button: renamed, those
    /// buttons would do nothing until their message is edited.
    /// </summary>
    inline constexpr std::pair<VoiceTextTap, std::wstring_view> kVoiceTextTapData[] = {
        { VoiceTextTap::Up, L"v2t:up" },
        { VoiceTextTap::Down, L"v2t:down" },
        { VoiceTextTap::Merge, L"v2t:merge" },
        { VoiceTextTap::Copy, L"v2t:copy" },
        { VoiceTextTap::BoxOff, L"v2t:box" },
        { VoiceTextTap::Sheet, L"v2t:sheet" },
        { VoiceTextTap::Send, L"v2t:send" },
        { VoiceTextTap::SendAgain, L"v2t:again" },
        { VoiceTextTap::Delete, L"v2t:del" },
        { VoiceTextTap::DeleteYes, L"v2t:delyes" },
        { VoiceTextTap::Keep, L"v2t:keep" },
        { VoiceTextTap::Undo, L"v2t:undo" },
        { VoiceTextTap::Files, L"v2t:files" },
    };

    /// <summary>What the data of a file's ✖ starts with; the message that brought the file follows (VoiceTextUnlinkData).</summary>
    inline constexpr std::wstring_view kVoiceTextUnlinkPrefix = L"v2t:unlink:";

    /// <summary>The callback data of a tap.</summary>
    /// <param name="tap">The tap.</param>
    /// <returns>Its data; "" for None.</returns>
    inline constexpr std::wstring_view VoiceTextTapData(VoiceTextTap tap) noexcept
    {
        for (const auto& [t, data] : kVoiceTextTapData)
        {
            if (t == tap)
            {
                return data;
            }
        }
        return {};
    }

    /// <summary>The tap a button's data names.</summary>
    /// <param name="data">The callback data.</param>
    /// <returns>The tap; None for data this build does not know.</returns>
    inline constexpr VoiceTextTap ParseVoiceTextTap(std::wstring_view data) noexcept
    {
        for (const auto& [tap, known] : kVoiceTextTapData)
        {
            if (known == data)
            {
                return tap;
            }
        }
        return VoiceTextTap::None;
    }

    /// <summary>
    /// The data of a file's ✖. It names the file by its MESSAGE, never by its place in the list: the list may have changed since the buttons
    /// were drawn, and the tap would then take another file out.
    /// </summary>
    /// <param name="fileMessageId">The message that brought the file.</param>
    /// <returns>The data (well under Telegram's 64 bytes).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextUnlinkData(int64_t fileMessageId)
    {
        return std::wstring{ kVoiceTextUnlinkPrefix } + std::to_wstring(fileMessageId);
    }

    /// <summary>The file a ✖ is for.</summary>
    /// <param name="data">The callback data.</param>
    /// <returns>The message that brought it; 0 for any other button's data.</returns>
    inline constexpr int64_t ParseVoiceTextUnlink(std::wstring_view data) noexcept
    {
        if (data.substr(0, kVoiceTextUnlinkPrefix.size()) != kVoiceTextUnlinkPrefix)
        {
            return 0;
        }
        data.remove_prefix(kVoiceTextUnlinkPrefix.size());
        int64_t id = 0;
        for (const wchar_t c : data)
        {
            if (c < L'0' || c > L'9' || id > (int64_t{ 1 } << 53))
            {
                return 0; // no message's id (they fit a double): damaged, or a newer build's
            }
            id = id * 10 + (c - L'0');
        }
        return id;
    }

    // ===== the texts the topic shows =================================================================================

    /// <summary>
    /// The WORDS of one text and everything that belongs to them wherever they are shown: a text posted again keeps them, and a move far up
    /// in the list carries them to another message (SwapVoiceTextWords). Everything about a message is in VoiceTextEntry.
    /// </summary>
    struct VoiceTextWords
    {
        /// <summary>
        /// The NOTE these words came from — the owner's voice note, or the message they typed —: their identity for their whole life (a note
        /// has one text, and Telegram's message ids are never used twice), and the message every post of them answers. The edits carry it, so
        /// they find the words after a move. A merge keeps the upper text's: the merged text goes on answering the first note.
        /// </summary>
        int64_t noteMessageId{ 0 };
        /// <summary>The other notes merged into these words: an edit or a reply that names one of them is about this text.</summary>
        std::vector<int64_t> mergedNotes;
        /// <summary>The words, as plain text: what every copy, edit and prompt gets, never the shortened form.</summary>
        std::wstring text;
        /// <summary>The words before the last change (a typed reply's words added to them included), for ↩ Undo — or the changed ones after an
        /// undo, for ↪ Redo ("" = nothing to go back to). A merge or 🚀 drops it.</summary>
        std::wstring other;
        /// <summary>`other` holds the NEWER words (an undo swapped them): the button says ↪ Redo.</summary>
        bool otherIsNewer{ false };
        /// <summary>
        /// The FILES linked to these words (§21.69), in the order they were sent: 🚀 puts them into the prompt. Only their records: nothing is
        /// downloaded before 🚀, since most texts wait here for a while and Telegram keeps the files. `eyes` says that the file's message
        /// wears the bot's 🤝. ↩ Undo is about the words alone and leaves them as they are.
        /// </summary>
        std::vector<DropFile> files;
        /// <summary>When 🚀 sent these very words, with these files, to a new session (wall ms; 0 = never, or they changed since): the button
        /// is ✅.</summary>
        int64_t sentMs{ 0 };
        /// <summary>
        /// The new session's thread, and the message there that shows the sent words (both 0 = not sent, or by an earlier build). A file
        /// that is linked after 🚀 finds the prompt by them while it still waits there.
        /// </summary>
        int64_t sentThreadId{ 0 };
        int64_t sentMessageId{ 0 };
        /// <summary>
        /// These words are not in the chat yet: a change whose edit Telegram has not confirmed, or words a move took off their message. If
        /// their message turns out to be gone, they are posted again instead of being forgotten with it. Saved: a restart must not lose
        /// what the owner just wrote.
        /// </summary>
        bool unseen{ false };
    };

    /// <summary>What stands under a text for a while, in place of its usual buttons: a question, or the list of its files.</summary>
    enum class VoiceTextAsk
    {
        None,
        Delete, // ❌: "Yes, delete it" / "Keep"
        SendAgain, // ✅: "Yes, send again" / "No"
        Files, // 📎: a ✖ per file / "Back"
    };

    /// <summary>
    /// One text of the topic, as the bot remembers it (MessagingState::voiceTextEntries, top to bottom: the list's order IS the order the
    /// texts shall stand in, so "the one above" is the previous element, and a message out of its place is posted again:
    /// FirstVoiceTextToPostAgain). A merged or deleted text leaves the list, and so does one found deleted in Telegram.
    /// </summary>
    struct VoiceTextEntry
    {
        /// <summary>The bot's message (0 = not posted yet: the service posts it, after a restart too).</summary>
        int64_t messageId{ 0 };
        /// <summary>When the message was posted (wall ms): past Telegram's 48 h a bot cannot delete it, only edit it.</summary>
        int64_t postedMs{ 0 };
        /// <summary>What the message shows: VoiceTextViewHash of the view Telegram last confirmed (0 = not known, e.g. a message of an
        /// earlier build). The service edits the message while this differs from the view it should show.</summary>
        uint32_t shown{ 0 };
        VoiceTextWords words;

        // ----- in memory only: a restart starts without them -----
        /// <summary>The hash of a view whose edit is on its way (0 = none), so one change is asked for once.</summary>
        uint32_t queued{ 0 };
        /// <summary>The first post of the message is on its way (a text that is posted AGAIN is `busy`).</summary>
        bool posting{ false };
        /// <summary>A step of a move, a merge, a send or a post further down waits for Telegram: no other one may start with this text, and the
        /// look is left alone until the step ends. New words that come meanwhile wait too (MessagingService::_voiceTextChanges).</summary>
        bool busy{ false };
        VoiceTextAsk ask{ VoiceTextAsk::None };
        int64_t askUntilMs{ 0 }; // the question goes by itself then (kVoiceTextAskMs)
        int64_t unfoldUntilMs{ 0 }; // a long text is shown whole until then (kVoiceTextUnfoldMs); 0 = it is short
    };

    /// <summary>Why a text's message leaves the chat.</summary>
    enum class VoiceTextLeft
    {
        Moved, // its text was posted again further down
        Merged, // its words are in the text above it
        Deleted, // ❌
    };

    /// <summary>
    /// A message that is to LEAVE the chat: its text has another one, or none any more. Remembered and saved until Telegram has taken it away
    /// (MessagingState::voiceTextLeaving), so an app that ends before that leaves no copy behind under buttons that do nothing.
    /// </summary>
    struct VoiceTextLeaving
    {
        int64_t messageId{ 0 };
        /// <summary>The note of its text: a reply that was written to this message in its last seconds is about that text, wherever it
        /// stands now.</summary>
        int64_t noteMessageId{ 0 };
        /// <summary>When the message was posted (wall ms, 0 = not known): past Telegram's 48 h a bot cannot delete it, only empty it.</summary>
        int64_t postedMs{ 0 };
        VoiceTextLeft why{ VoiceTextLeft::Moved }; // what it says when it can only be emptied (VoiceTextLeftHtml)

        // ----- in memory only -----
        /// <summary>Since when the tick has seen it wait for the rest of its move (wall ms, 0 = not yet): not for longer than
        /// kVoiceTextLeaveWaitMs.</summary>
        int64_t sinceMs{ 0 };
        /// <summary>The call that takes it away is on its way.</summary>
        bool asked{ false };
    };

    /// <summary>The words `why` is saved as. ⚠ In the state file: never rename one.</summary>
    inline constexpr std::pair<VoiceTextLeft, std::wstring_view> kVoiceTextLeftWords[] = {
        { VoiceTextLeft::Moved, L"moved" },
        { VoiceTextLeft::Merged, L"merged" },
        { VoiceTextLeft::Deleted, L"deleted" },
    };

    /// <summary>The leaving messages as the state file keeps them.</summary>
    /// <param name="leaving">The messages.</param>
    /// <returns>The JSON array.</returns>
    /// <exception cref="std::bad_alloc">If the array cannot be allocated.</exception>
    inline json::Value VoiceTextLeavingToJson(const std::vector<VoiceTextLeaving>& leaving)
    {
        auto arr = json::Value::MkArr();
        for (const auto& m : leaving)
        {
            auto o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkNum(static_cast<double>(m.messageId)));
            o.Set(L"noteMessageId", json::Value::MkNum(static_cast<double>(m.noteMessageId)));
            o.Set(L"postedMs", json::Value::MkNum(static_cast<double>(m.postedMs)));
            for (const auto& [why, word] : kVoiceTextLeftWords)
            {
                if (why == m.why)
                {
                    o.Set(L"why", json::Value::MkStr(std::wstring{ word }));
                }
            }
            arr.Push(std::move(o));
        }
        return arr;
    }

    /// <summary>Reads the leaving messages back. Tolerant: what names no message is skipped, and a reason of a newer build reads as Moved (it is only
    /// ever shown when Telegram refuses the delete).</summary>
    /// <param name="v">The "voiceTextLeaving" value, or null when there is none.</param>
    /// <returns>The messages; none of them asked for yet.</returns>
    /// <exception cref="std::bad_alloc">If the list cannot be allocated.</exception>
    inline std::vector<VoiceTextLeaving> VoiceTextLeavingFromJson(const json::Value* v)
    {
        std::vector<VoiceTextLeaving> out;
        if (!v || v->type != json::Value::Type::Arr)
        {
            return out;
        }
        for (const auto& o : v->arr)
        {
            VoiceTextLeaving m;
            m.messageId = o.I64At(L"messageId", 0);
            m.noteMessageId = o.I64At(L"noteMessageId", 0);
            m.postedMs = o.I64At(L"postedMs", 0);
            const std::wstring said = o.StrAt(L"why");
            for (const auto& [why, word] : kVoiceTextLeftWords)
            {
                m.why = word == said ? why : m.why;
            }
            if (m.messageId > 0)
            {
                out.push_back(m);
            }
        }
        return out;
    }

    /// <summary>
    /// The records as the state file keeps them: an array of objects. A text that is not posted yet is written too (messageId 0): its
    /// words exist nowhere else, and the next start posts them.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <returns>The JSON array.</returns>
    /// <exception cref="std::bad_alloc">If the array cannot be allocated.</exception>
    inline json::Value VoiceTextEntriesToJson(const std::vector<VoiceTextEntry>& entries)
    {
        auto arr = json::Value::MkArr();
        for (const auto& e : entries)
        {
            auto o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkNum(static_cast<double>(e.messageId)));
            o.Set(L"noteMessageId", json::Value::MkNum(static_cast<double>(e.words.noteMessageId)));
            o.Set(L"text", json::Value::MkStr(e.words.text));
            o.Set(L"postedMs", json::Value::MkNum(static_cast<double>(e.postedMs)));
            // An edit is on its way: whether the message already shows the new look is not known, so 0 is written and the next start edits
            // it again. The old hash would call it up to date, and a move cut off in that second would leave a wrong text standing.
            o.Set(L"shown", json::Value::MkNum(static_cast<double>(e.queued != 0 ? 0u : e.shown)));
            // The rest only when there is something to say: most texts are never merged, changed or sent.
            if (!e.words.mergedNotes.empty())
            {
                auto notes = json::Value::MkArr();
                for (const int64_t id : e.words.mergedNotes)
                {
                    notes.Push(json::Value::MkNum(static_cast<double>(id)));
                }
                o.Set(L"mergedNotes", std::move(notes));
            }
            if (!e.words.other.empty())
            {
                o.Set(L"other", json::Value::MkStr(e.words.other));
                o.Set(L"otherIsNewer", json::Value::MkBool(e.words.otherIsNewer));
            }
            if (!e.words.files.empty())
            {
                o.Set(L"files", DropFilesToJson(e.words.files));
            }
            if (e.words.sentMs > 0)
            {
                o.Set(L"sentMs", json::Value::MkNum(static_cast<double>(e.words.sentMs)));
                if (e.words.sentMessageId > 0)
                {
                    o.Set(L"sentThreadId", json::Value::MkNum(static_cast<double>(e.words.sentThreadId)));
                    o.Set(L"sentMessageId", json::Value::MkNum(static_cast<double>(e.words.sentMessageId)));
                }
            }
            if (e.words.unseen)
            {
                o.Set(L"unseen", json::Value::MkBool(true));
            }
            arr.Push(std::move(o));
        }
        return arr;
    }

    /// <summary>
    /// Reads the records back (StateFromJson). Tolerant: a missing or non-array value is no records, an element that is not an object, or
    /// has neither a message nor words, is skipped, and only the newest kVoiceTextEntriesMax are kept. Every key is read through the
    /// lookups (I64At / StrAt / BoolAt), so the state's residue keeps any member a newer build adds (PERSISTENCE.md §17).
    /// </summary>
    /// <param name="v">The "voiceTextEntries" value, or null when the file has none (written before §21.66).</param>
    /// <returns>The records, oldest first.</returns>
    /// <remarks>
    /// A record of the build before this one has no `shown`: its message gets one edit to today's look. That build put a very long text
    /// over several messages and knew only the first ("whole" false); nothing can be done with one from here, so it is left alone in the
    /// chat and not remembered.
    /// </remarks>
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
            // The earlier build's three keys: looked up so the residue drops them (an unread key would be written back for good).
            const bool whole = o.BoolAt(L"whole", true);
            (void)o.BoolAt(L"mergeButton", false);
            (void)o.BoolAt(L"plain", false);
            VoiceTextEntry e;
            e.messageId = (std::max)(int64_t{ 0 }, o.I64At(L"messageId", 0)); // (std::max): the <windows.h> macro
            e.postedMs = o.I64At(L"postedMs", 0);
            e.shown = static_cast<uint32_t>((std::clamp)(o.I64At(L"shown", 0), int64_t{ 0 }, int64_t{ UINT32_MAX }));
            e.words.noteMessageId = o.I64At(L"noteMessageId", 0);
            e.words.text = o.StrAt(L"text");
            if (const auto* notes = o.Find(L"mergedNotes"); notes && notes->type == json::Value::Type::Arr)
            {
                for (const auto& n : notes->arr)
                {
                    if (n.type == json::Value::Type::Num && n.num > 0)
                    {
                        e.words.mergedNotes.push_back(static_cast<int64_t>(n.num));
                    }
                }
            }
            e.words.other = o.StrAt(L"other");
            e.words.otherIsNewer = o.BoolAt(L"otherIsNewer", false) && !e.words.other.empty();
            e.words.files = DropFilesFromJson(o.Find(L"files"));
            e.words.sentMs = o.I64At(L"sentMs", 0);
            e.words.sentThreadId = o.I64At(L"sentThreadId", 0);
            e.words.sentMessageId = o.I64At(L"sentMessageId", 0);
            e.words.unseen = o.BoolAt(L"unseen", false);
            if (!whole || e.words.text.empty() || (e.messageId <= 0 && e.words.noteMessageId <= 0))
            {
                continue; // nothing to show, or nothing that could ever be found again
            }
            out.push_back(std::move(e));
        }
        if (out.size() > kVoiceTextEntriesMax)
        {
            out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(out.size() - kVoiceTextEntriesMax));
        }
        return out;
    }

    /// <summary>
    /// Adds a new text at the end (its message will be the lowest) and forgets the topmost ones past kVoiceTextEntriesMax. One that a step
    /// is under way with, or whose words are not in the chat yet, is never forgotten, so the list may stay a little over the cap.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <param name="entry">The new text.</param>
    /// <exception cref="std::bad_alloc">If the list cannot grow.</exception>
    inline void AppendVoiceTextEntry(std::vector<VoiceTextEntry>& entries, VoiceTextEntry entry)
    {
        entries.push_back(std::move(entry));
        while (entries.size() > kVoiceTextEntriesMax && !entries.front().busy && entries.front().messageId > 0 && !entries.front().words.unseen)
        {
            entries.erase(entries.begin());
        }
    }

    /// <summary>
    /// The topic is gone, and its messages with it: forgets every text that had one and keeps those not posted yet, whose words exist
    /// nowhere else. They are posted in the topic made next.
    /// </summary>
    /// <param name="entries">The records.</param>
    inline void ForgetPostedVoiceTexts(std::vector<VoiceTextEntry>& entries) noexcept
    {
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const VoiceTextEntry& e) { return e.messageId > 0; }), entries.end());
    }

    /// <summary>
    /// A new run of the bot starts: nothing of the last one is on its way any more, so no text may wait for an answer that never comes. What
    /// a message shows is not known when its edit was cut off, so that message is edited again; and a message that was to leave is asked for
    /// again, once the rest of its move is done.
    /// </summary>
    /// <param name="entries">The records.</param>
    /// <param name="leaving">The messages that are to leave.</param>
    inline void ForgetVoiceTextSteps(std::vector<VoiceTextEntry>& entries, std::vector<VoiceTextLeaving>& leaving) noexcept
    {
        for (auto& m : leaving)
        {
            m.sinceMs = 0;
            m.asked = false;
        }
        for (auto& e : entries)
        {
            e.shown = e.queued != 0 ? 0 : e.shown;
            e.queued = 0;
            e.posting = false;
            e.busy = false;
            e.ask = VoiceTextAsk::None;
            e.askUntilMs = 0;
            e.unfoldUntilMs = 0;
        }
    }

    /// <summary>The record of a text's message (std::wstring::npos when the bot keeps none: merged, deleted, or past the cap).</summary>
    /// <param name="entries">The records.</param>
    /// <param name="messageId">The bot's message (0 or less never matches: a text on its way has no message yet).</param>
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
    /// The record that holds a note's words now, by the NOTE's message id (a voice note, or a typed message): the text it became, wherever a
    /// move took it, or the one it was merged into. A linked FILE's message finds its text too: a reply to the picture is about that text.
    /// </summary>
    /// <param name="entries">The records.</param>
    /// <param name="noteMessageId">The note's message, or a linked file's (0 or less never matches).</param>
    /// <returns>Its index, or std::wstring::npos.</returns>
    inline size_t FindVoiceTextEntryByNote(const std::vector<VoiceTextEntry>& entries, int64_t noteMessageId) noexcept
    {
        if (noteMessageId <= 0)
        {
            return std::wstring::npos;
        }
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const auto& w = entries[i].words;
            if (w.noteMessageId == noteMessageId || std::find(w.mergedNotes.begin(), w.mergedNotes.end(), noteMessageId) != w.mergedNotes.end() ||
                std::any_of(w.files.begin(), w.files.end(), [noteMessageId](const DropFile& f) { return f.messageId == noteMessageId; }))
            {
                return i;
            }
        }
        return std::wstring::npos;
    }

    // ===== the words =================================================================================================

    /// <summary>Whether a character is white space at a text's edge or a merge's seam (ASCII blanks and breaks, the no-break and ideographic spaces).</summary>
    /// <param name="c">The character.</param>
    /// <returns>True for white space.</returns>
    inline constexpr bool VoiceTextSeamSpace(wchar_t c) noexcept
    {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'\x00A0' || c == L'\x3000';
    }

    /// <summary>
    /// Words as a text keeps them: no white space around them (Telegram trims a message's ends, so a record that kept them would never
    /// equal what is shown) and every line break a single "\n". Everything inside stays as it is.
    /// </summary>
    /// <param name="words">The words as they came: a transcript, an edit, the editor's text, Claude's answer.</param>
    /// <returns>The words ("" when there is nothing but white space).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring NormalizeVoiceTextWords(std::wstring_view words)
    {
        size_t begin = 0;
        size_t end = words.size();
        while (begin < end && VoiceTextSeamSpace(words[begin]))
        {
            ++begin;
        }
        while (end > begin && VoiceTextSeamSpace(words[end - 1]))
        {
            --end;
        }
        std::wstring out;
        out.reserve(end - begin);
        for (size_t i = begin; i < end; ++i)
        {
            if (words[i] == L'\r')
            {
                if (i + 1 >= end || words[i + 1] != L'\n')
                {
                    out += L'\n'; // a lone CR is a line break too; CR LF gives its LF in the next round
                }
                continue;
            }
            out += words[i];
        }
        return out;
    }

    /// <summary>
    /// The words of a message TYPED in the topic, as they become a text (or are added to one): what the owner wrote, without the microphone it
    /// may start with (the owner, 2026-12-26: "if it starts with microphone then trim the mic"). The bot's own echo of a voice note opens
    /// with one, and so did this topic's texts once, so words copied from the chat bring it along.
    /// </summary>
    /// <param name="message">The message's text.</param>
    /// <returns>The words (NormalizeVoiceTextWords); "" for a message of microphones and white space alone.</returns>
    /// <remarks>
    /// ⚠ Only at the START, and only for typed messages: a microphone further in is a word of the owner's, and so is any in an edit (✏️, 📝)
    /// or in a recording's caption.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring TypedVoiceTextWords(std::wstring_view message)
    {
        // The one the bot writes, and the studio microphone, which looks the same to whoever picks one from a keyboard.
        constexpr std::wstring_view kMicrophones[] = { kVoiceTextTopicIconEmoji, L"\U0001F399" };
        for (;;)
        {
            while (!message.empty() && VoiceTextSeamSpace(message.front()))
            {
                message.remove_prefix(1);
            }
            size_t mic = 0; // the length of the microphone it starts with
            for (const std::wstring_view m : kMicrophones)
            {
                mic = message.substr(0, m.size()) == m ? m.size() : mic;
            }
            if (mic == 0)
            {
                return NormalizeVoiceTextWords(message);
            }
            message.remove_prefix(mic);
            if (!message.empty() && (message.front() == L'\xFE0E' || message.front() == L'\xFE0F'))
            {
                message.remove_prefix(1); // it only says how the microphone is drawn: left behind, the words would start with an invisible character
            }
        }
    }

    /// <summary>
    /// The MERGE's text: the text above, ONE line break, the text below — the owner's rule: "the second message appends itself onto the
    /// first message simply with a new line, nothing more than that; no empty line between, and not at the end of the row". White space
    /// at the seam (the end of the first, the start of the second) is dropped, so a text that ended in a break can never make an empty
    /// line; everything inside either text — its own breaks, a caption's empty line — stays as it was. When one side is empty (white
    /// space only) the other is the whole result, with no break. A typed reply's words join their text the same way (AppendVoiceTextWords).
    /// </summary>
    /// <param name="above">The text above (the merge's target).</param>
    /// <param name="below">The text tapped (the one merged away), or the typed reply's words.</param>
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

    /// <summary>FNV-1a 32 over a piece of text, continuing `h`: the building block of the two prints below.</summary>
    /// <param name="h">The hash so far (2166136261 to start).</param>
    /// <param name="s">The text.</param>
    /// <returns>The hash after it.</returns>
    inline constexpr uint32_t VoiceTextMix(uint32_t h, std::wstring_view s) noexcept
    {
        for (const wchar_t c : s)
        {
            h = (h ^ static_cast<uint32_t>(c)) * 16777619u;
        }
        return h;
    }

    /// <summary>
    /// The BASE of an edit: 24 bits that name the exact words ✏️ or 📝 handed out. What comes back changes the text only where it still
    /// holds those words (ReplaceVoiceTextPart), so an edit begun before a merge can never wipe out what the merge brought in.
    /// </summary>
    /// <param name="text">The words.</param>
    /// <returns>The print, never 0.</returns>
    inline constexpr uint32_t VoiceTextBase(std::wstring_view text) noexcept
    {
        const uint32_t h = VoiceTextMix(2166136261u, text);
        const uint32_t folded = (h ^ (h >> 24)) & 0xFFFFFFu;
        return folded == 0 ? 1u : folded;
    }

    /// <summary>
    /// New words put in place of the ones an edit was handed: the whole text when it still is those words, else the lines of it that are
    /// (the text was merged with others since the edit began). Nothing when neither is found: the text was changed another way, and the
    /// edit would throw that change away.
    /// </summary>
    /// <param name="current">The text as it is now.</param>
    /// <param name="base">VoiceTextBase of the words the edit was handed.</param>
    /// <param name="words">The edited words (NormalizeVoiceTextWords).</param>
    /// <returns>The new text, or nullopt.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::optional<std::wstring> ReplaceVoiceTextPart(std::wstring_view current, uint32_t base, std::wstring_view words)
    {
        if (VoiceTextBase(current) == base)
        {
            return std::wstring{ words };
        }
        // Where every line starts, and one past the end as if a line started there.
        std::vector<size_t> starts{ 0 };
        for (size_t i = 0; i < current.size(); ++i)
        {
            if (current[i] == L'\n')
            {
                starts.push_back(i + 1);
            }
        }
        starts.push_back(current.size() + 1);
        constexpr size_t kLinesMax = 200; // every run of lines is tried: a text of more lines (never seen) keeps to the whole-text rule
        if (starts.size() - 1 > kLinesMax)
        {
            return std::nullopt;
        }
        for (size_t a = 0; a + 1 < starts.size(); ++a)
        {
            for (size_t b = a + 1; b < starts.size(); ++b)
            {
                const size_t length = starts[b] - 1 - starts[a]; // the run's lines without the break after them
                if (VoiceTextBase(current.substr(starts[a], length)) == base)
                {
                    std::wstring out{ current.substr(0, starts[a]) };
                    out.append(words);
                    out.append(current.substr(starts[a] + length));
                    return out;
                }
            }
        }
        return std::nullopt;
    }

    /// <summary>Where new words for a text came from: what happens to the message behind them, and how a refusal is told.</summary>
    enum class VoiceTextChangeFrom
    {
        Box, // ✏️: the owner's own message holds the words; it is deleted once the text shows them
        Elsewhere, // ✏️ tapped in the chat's "All" view: the same, but that message opened a thread of its own, and both go in any case
        Sheet, // 📝: Telegram's service message holds them, and shows none of them
        Reply, // "say the change": Claude's words; the owner's voice note is the instruction, and it stays
        Append, // a TYPED reply: its words are added to the text's end (AppendVoiceTextWords); it is deleted once the text shows them
        Files, // a reply that brings FILES, with or without a caption (LinkVoiceTextFiles); it stays: the chat is where its picture is seen
    };

    /// <summary>
    /// Whether a refusal may point at the owner's own message: it stays in the chat, and it says what they wanted. Otherwise the words that
    /// were not used are in no message the owner can read afterwards, and the topic must show them.
    /// </summary>
    /// <param name="from">Where the words came from.</param>
    /// <returns>True for a message of the topic itself.</returns>
    inline constexpr bool VoiceTextMessageStays(VoiceTextChangeFrom from) noexcept
    {
        return from == VoiceTextChangeFrom::Box || from == VoiceTextChangeFrom::Reply || from == VoiceTextChangeFrom::Append || from == VoiceTextChangeFrom::Files;
    }

    /// <summary>What new words, or files, did to a text (ChangeVoiceTextWords, AppendVoiceTextWords, LinkVoiceTextFiles).</summary>
    enum class VoiceTextChangeResult
    {
        Changed, // the text has the new words, the old ones are ↩ Undo's; or it has the files
        Same, // the words are what the text says already
        Empty, // there are no words: a text is deleted with ❌, never by an empty edit
        MovedOn, // the text changed since the edit began, and the edit would undo that
        TooLong, // the text would pass kVoiceTextMergedMaxChars with the words that were to be added
        TooManyFiles, // the text would have more than kVoiceTextFilesMax files
    };

    namespace detail
    {
        /// <summary>
        /// What the text is now was never sent: its ✅ becomes 🚀 again, and the prompt 🚀 made is not this text's any more, so a file linked
        /// from now on is not put into it.
        /// </summary>
        /// <param name="w">The text's words.</param>
        inline void VoiceTextNotSentYet(VoiceTextWords& w) noexcept
        {
            w.sentMs = 0;
            w.sentThreadId = 0;
            w.sentMessageId = 0;
        }

        /// <summary>
        /// Puts new words in a text's place: the old ones are kept for ↩ Undo, a ✅ goes — these words were never sent — and the words count as
        /// not in the chat until Telegram confirms the edit.
        /// </summary>
        /// <param name="w">The text's words.</param>
        /// <param name="text">What the text says from now on.</param>
        inline void PutVoiceTextWords(VoiceTextWords& w, std::wstring text) noexcept
        {
            w.other = std::move(w.text); // no allocation from here on: the words are never half changed
            w.text = std::move(text);
            w.otherIsNewer = false;
            VoiceTextNotSentYet(w);
            w.unseen = true;
        }
    }

    /// <summary>
    /// The one way words take the place of a text's own (✏️, 📝, "say the change"): the old ones are kept for ↩ Undo
    /// (detail::PutVoiceTextWords).
    /// </summary>
    /// <param name="w">The text's words.</param>
    /// <param name="base">VoiceTextBase of the words the change was made from.</param>
    /// <param name="words">The new words, as they came.</param>
    /// <returns>What happened; `w` changes only for Changed.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated (`w` is then as it was).</exception>
    inline VoiceTextChangeResult ChangeVoiceTextWords(VoiceTextWords& w, uint32_t base, std::wstring_view words)
    {
        const std::wstring clean = NormalizeVoiceTextWords(words);
        if (clean.empty())
        {
            return VoiceTextChangeResult::Empty;
        }
        std::optional<std::wstring> text = ReplaceVoiceTextPart(w.text, base, clean);
        if (!text)
        {
            return VoiceTextChangeResult::MovedOn;
        }
        if (*text == w.text)
        {
            return VoiceTextChangeResult::Same;
        }
        detail::PutVoiceTextWords(w, std::move(*text));
        return VoiceTextChangeResult::Changed;
    }

    /// <summary>
    /// A TYPED reply to a text: its words go to the text's END, on one new line, exactly as 🔗 adds a text (JoinVoiceText; the owner, 2026-12-26:
    /// "append my message to your message like merge does"). They are added to whatever the text says by now, so nothing that changed it since
    /// the reply was written can refuse them. Unlike a merge it can be undone: ↩ takes the words out again, and ↪ brings them back.
    /// </summary>
    /// <param name="w">The text's words.</param>
    /// <param name="words">The words to add (TypedVoiceTextWords).</param>
    /// <returns>Changed; Empty when there are none; TooLong when the text would pass what a merge may make. `w` changes only for Changed.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated (`w` is then as it was).</exception>
    inline VoiceTextChangeResult AppendVoiceTextWords(VoiceTextWords& w, std::wstring_view words)
    {
        const std::wstring clean = NormalizeVoiceTextWords(words);
        if (clean.empty())
        {
            return VoiceTextChangeResult::Empty;
        }
        std::wstring text = JoinVoiceText(w.text, clean);
        if (text.size() > kVoiceTextMergedMaxChars)
        {
            return VoiceTextChangeResult::TooLong; // the merge's own limit: a reply must not grow a text past it either
        }
        detail::PutVoiceTextWords(w, std::move(text));
        return VoiceTextChangeResult::Changed;
    }

    /// <summary>
    /// LINKS files to a text (§21.69): 🚀 sends them with its words. Their caption is words like any typed reply's and goes to the text's end
    /// (AppendVoiceTextWords); ↩ takes those words out again, and a file's own ✖ the file (UnlinkVoiceTextFile).
    /// </summary>
    /// <param name="w">The text's words.</param>
    /// <param name="files">The files, in the order they were sent (one, or an album's; none when all of it was too large, and only the caption is left).</param>
    /// <param name="words">Their caption ("" = none).</param>
    /// <param name="base">0: the caption goes to the text's end. Else it is an edit that ✏️ began, which the owner put a picture to before
    /// sending it: the whole new text, made from the words with this VoiceTextBase, and it takes their place as that edit alone would.</param>
    /// <returns>Changed; TooManyFiles or TooLong when either limit would be passed; MovedOn when the text changed after such an edit began.
    /// `w` changes only for Changed: files and words both, or neither.</returns>
    /// <exception cref="std::bad_alloc">If the list or the text cannot be allocated (`w` is then as it was).</exception>
    inline VoiceTextChangeResult LinkVoiceTextFiles(VoiceTextWords& w, const std::vector<DropFile>& files, std::wstring_view words, uint32_t base = 0)
    {
        if (w.files.size() + files.size() > kVoiceTextFilesMax)
        {
            return VoiceTextChangeResult::TooManyFiles;
        }
        std::vector<DropFile> all = w.files;
        all.insert(all.end(), files.begin(), files.end());
        // The words first: only they can be refused from here on. No words, or an edit that changes none, refuse no file.
        const VoiceTextChangeResult said = base != 0 ? ChangeVoiceTextWords(w, base, words) : AppendVoiceTextWords(w, words);
        if (said == VoiceTextChangeResult::TooLong || said == VoiceTextChangeResult::MovedOn)
        {
            return said;
        }
        w.files.swap(all);
        if (!files.empty())
        {
            detail::VoiceTextNotSentYet(w); // the words may be the same: they were never sent with these files
        }
        return VoiceTextChangeResult::Changed;
    }

    /// <summary>A file's ✖: takes it off its text. Its message stays in the chat, so sending it as a reply again links it again.</summary>
    /// <param name="w">The text's words.</param>
    /// <param name="fileMessageId">The message that brought the file (ParseVoiceTextUnlink).</param>
    /// <returns>The file that is off; nullopt when the text has none of that message (a tap on an old list). Its `eyes` says that the bot's 🤝
    /// has to come off its message: an album wears one for all its files, and keeps it while any of them is linked.</returns>
    inline std::optional<DropFile> UnlinkVoiceTextFile(VoiceTextWords& w, int64_t fileMessageId) noexcept
    {
        const auto at = std::find_if(w.files.begin(), w.files.end(), [fileMessageId](const DropFile& f) { return fileMessageId > 0 && f.messageId == fileMessageId; });
        if (at == w.files.end())
        {
            return std::nullopt;
        }
        std::optional<DropFile> off{ std::move(*at) };
        const auto next = w.files.erase(at);
        if (off->eyes && next != w.files.end() && !next->eyes)
        {
            // The rest of its album (only the first file of each message or album has the mark): the next one answers for the 🤝 now.
            next->eyes = true;
            off->eyes = false;
        }
        detail::VoiceTextNotSentYet(w);
        return off;
    }

    /// <summary>↩ Undo / ↪ Redo: the words and the ones kept beside them trade places. The text's files stay as they are.</summary>
    /// <param name="w">The text's words.</param>
    /// <returns>False when there is nothing to go back to.</returns>
    inline bool UndoVoiceTextWords(VoiceTextWords& w) noexcept
    {
        if (w.other.empty())
        {
            return false;
        }
        w.text.swap(w.other);
        w.otherIsNewer = !w.otherIsNewer;
        detail::VoiceTextNotSentYet(w); // the other words may never have been sent
        w.unseen = true;
        return true;
    }

    // ===== a text's look =============================================================================================

    namespace detail
    {
        /// <summary>Whether a character ends a sentence (the ASCII ones, the ellipsis, the full-width ones).</summary>
        /// <param name="c">The character.</param>
        /// <returns>True for an end mark.</returns>
        inline constexpr bool VoiceTextEndMark(wchar_t c) noexcept
        {
            return c == L'.' || c == L'!' || c == L'?' || c == L'\x2026' || c == L'\x3002' || c == L'\xFF01' || c == L'\xFF1F';
        }

        /// <summary>
        /// Where the last one or two sentences start: the last one, or the last two when both together fit `room`. A sentence ends at an end
        /// mark that white space follows ("v1.2" and "file.cpp" end nothing) and at a line break (each merged note is lines of its own).
        /// </summary>
        /// <param name="text">The text, without white space at its end.</param>
        /// <param name="room">How many characters two sentences may take together.</param>
        /// <returns>The offset; 0 when the text is one sentence.</returns>
        inline size_t VoiceTextLastSentences(std::wstring_view text, size_t room) noexcept
        {
            size_t before = 0; // the start of the sentence before the last
            size_t last = 0;
            for (size_t i = 0; i + 1 < text.size(); ++i)
            {
                const bool ends = text[i] == L'\n' || (VoiceTextSeamSpace(text[i + 1]) && (VoiceTextEndMark(text[i]) ||
                                                                                          // "… done.)" and "… done.\"": the mark stands before a closing sign
                                                                                          (i > 0 && VoiceTextEndMark(text[i - 1]) &&
                                                                                           (text[i] == L'"' || text[i] == L'\'' || text[i] == L')' || text[i] == L'\x201D' || text[i] == L'\x2019'))));
                if (!ends)
                {
                    continue;
                }
                size_t next = i + 1;
                while (next < text.size() && VoiceTextSeamSpace(text[next]))
                {
                    ++next;
                }
                if (next < text.size() && next > last)
                {
                    before = last;
                    last = next;
                }
                i = next > i + 1 ? next - 1 : i;
            }
            return before > 0 && text.size() - before <= room ? before : last;
        }
    }

    /// <summary>
    /// The short form of a long text, the owner's rule of 2026-12-24 ("truncate before the end and provide new line '...' and the last
    /// 1-2 sentences"): its start, a line with "...", its last sentence — the last two when they are short — in kVoiceTextCopyButtonMaxChars
    /// characters altogether. Cut between words. A text that is not longer than that comes back whole.
    /// </summary>
    /// <param name="text">The words.</param>
    /// <returns>What the message shows.</returns>
    /// <remarks>
    /// ⚠ For the eye only. Every copy, edit, merge and prompt uses the whole words, and 📋 shows them: this is the one place in the bot
    /// where the owner's words are shortened, because they asked for it here.
    /// </remarks>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring ShortVoiceText(std::wstring_view text)
    {
        constexpr std::wstring_view kGap = L"\n...\n";
        constexpr size_t kTailMax = 120; // about two spoken sentences, and never more than half of the whole
        constexpr size_t kWordMax = 40; // how far a cut looks for a word's edge: a longer token (a URL, a language without spaces) is cut inside
        if (text.size() <= kVoiceTextCopyButtonMaxChars)
        {
            return std::wstring{ text };
        }
        size_t tail = detail::VoiceTextLastSentences(text, kTailMax);
        if (text.size() - tail > kTailMax)
        {
            tail = text.size() - kTailMax;
            size_t word = tail;
            while (word < text.size() && word < tail + kWordMax && !VoiceTextSeamSpace(text[word - 1]))
            {
                ++word;
            }
            if (word < tail + kWordMax && word < text.size())
            {
                tail = word;
            }
            else if (text[tail] >= 0xDC00 && text[tail] <= 0xDFFF)
            {
                ++tail; // never the second half of a pair alone
            }
        }
        const std::wstring_view end = text.substr(tail);
        const size_t room = kVoiceTextCopyButtonMaxChars - kGap.size() - end.size();
        std::wstring_view head = detail::TgPrefixUnits(text, room);
        if (head.size() < text.size() && !VoiceTextSeamSpace(text[head.size()]))
        {
            size_t cut = head.size();
            while (cut > 0 && head.size() - cut < kWordMax && !VoiceTextSeamSpace(head[cut - 1]))
            {
                --cut;
            }
            if (cut > 0 && head.size() - cut < kWordMax)
            {
                head = head.substr(0, cut);
            }
        }
        while (!head.empty() && VoiceTextSeamSpace(head.back()))
        {
            head.remove_suffix(1);
        }
        std::wstring out{ head };
        out.append(kGap);
        out.append(end);
        return out;
    }

    /// <summary>
    /// Words in typewriter letters: Telegram's apps copy a whole typewriter text at ONE tap on it (measured in their sources: the text,
    /// with its line breaks, and nothing around it), which is what makes every text here a one-tap copy.
    /// </summary>
    /// <param name="words">The words.</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextOneTapHtml(std::wstring_view words)
    {
        return L"<code>" + TgEscapeHtml(words) + L"</code>";
    }

    /// <summary>
    /// A text that no single message can show whole, as the messages that do, each copied by one tap. Never cut: a message ends between
    /// two words and the next one goes on.
    /// </summary>
    /// <param name="text">The words.</param>
    /// <returns>The messages' HTML, in order; one when they fit one.</returns>
    /// <exception cref="std::bad_alloc">If the pages cannot be allocated.</exception>
    inline std::vector<std::wstring> VoiceTextCopyPages(std::wstring_view text)
    {
        std::vector<std::wstring> pages = TgSplitWords(TgWordsLinesOf(L"", text, TgWordsStyle::Plain), kVoiceTextOneTapMaxChars, kVoiceTextOneTapMaxChars);
        for (auto& page : pages)
        {
            page = L"<code>" + page + L"</code>"; // escaped already, one plain line after another
        }
        return pages;
    }

    /// <summary>Where a button's work is done.</summary>
    enum class VoiceTextButtonKind
    {
        Callback, // the bot hears the tap (callback_data)
        CopyText, // the app copies `data` by itself (copy_text): instant, and the bot never hears of it
        InputBox, // the app puts "@bot " + `data` into the input box (switch_inline_query_current_chat); the bot never hears of it
    };

    /// <summary>One button under a text.</summary>
    struct VoiceTextButton
    {
        std::wstring label;
        VoiceTextButtonKind kind{ VoiceTextButtonKind::Callback };
        std::wstring data; // the callback data, the text to copy, or the text for the input box
        std::wstring_view style; // Telegram's button color: "success" (green), "danger" (red); "" = the app's own
    };

    /// <summary>What a text's message shows: its words and its buttons.</summary>
    struct VoiceTextView
    {
        std::wstring html;
        std::vector<std::vector<VoiceTextButton>> rows;
    };

    /// <summary>What every text's look depends on besides its own record.</summary>
    struct VoiceTextLook
    {
        /// <summary>"/words": the buttons carry words beside their signs, in three rows (MessagingState::voiceTextWordButtons).</summary>
        bool wordButtons{ false };
        /// <summary>
        /// ✏️ can fill the input box: true while the bot's INLINE MODE is off (getMe's supports_inline_queries). With it on, Telegram's apps
        /// take the same button for a search of the bot's inline results and offer no way to send the text.
        /// </summary>
        bool inputBox{ true };
    };

    /// <summary>
    /// What a text's message must show NOW: the words, whole in typewriter letters or short (see the file's header), and the buttons its
    /// place and its state call for. The single source of every message in the topic: a post, an edit and a check all use it.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <param name="index">The text.</param>
    /// <param name="look">The topic's settings.</param>
    /// <param name="nowMs">The wall clock (a question and an unfolded text end by themselves).</param>
    /// <returns>The view.</returns>
    /// <exception cref="std::bad_alloc">If the view cannot be allocated.</exception>
    inline VoiceTextView BuildVoiceTextView(const std::vector<VoiceTextEntry>& entries, size_t index, const VoiceTextLook& look, int64_t nowMs);

    /// <summary>
    /// What ✏️ puts after the bot's name in the input box: an invisible MARKER that names the text and the words handed out, then the words.
    /// </summary>
    /// <param name="w">The text's words.</param>
    /// <returns>The marker and the words.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextBoxText(const VoiceTextWords& w);

    /// <summary>
    /// A view's fingerprint, over everything the message shows and every button does: the service edits a message only when this differs
    /// from what Telegram confirmed (VoiceTextEntry::shown). Saved, so it must not change between builds that draw the same thing.
    /// </summary>
    /// <param name="v">The view.</param>
    /// <returns>The hash, never 0 (0 means "not known").</returns>
    inline uint32_t VoiceTextViewHash(const VoiceTextView& v) noexcept
    {
        constexpr std::wstring_view kSeparator = L"\x001F"; // so ("ab","c") and ("a","bc") differ
        uint32_t h = VoiceTextMix(VoiceTextMix(2166136261u, v.html), kSeparator);
        for (const auto& row : v.rows)
        {
            for (const auto& b : row)
            {
                h = VoiceTextMix(VoiceTextMix(h, b.label), kSeparator);
                h = VoiceTextMix(VoiceTextMix(h, b.data), kSeparator);
                h = VoiceTextMix(VoiceTextMix(h, b.style), kSeparator);
                h = (h ^ static_cast<uint32_t>(b.kind)) * 16777619u;
            }
            h = VoiceTextMix(h, L"|");
        }
        return h == 0 ? 1u : h;
    }

    /// <summary>A view's buttons as Telegram's inline keyboard (reply_markup).</summary>
    /// <param name="rows">The rows.</param>
    /// <returns>The markup object.</returns>
    /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
    inline json::Value VoiceTextKeyboard(const std::vector<std::vector<VoiceTextButton>>& rows)
    {
        auto keyboard = json::Value::MkArr();
        for (const auto& row : rows)
        {
            auto r = json::Value::MkArr();
            for (const auto& b : row)
            {
                auto o = json::Value::MkObj();
                o.Set(L"text", json::Value::MkStr(b.label));
                switch (b.kind)
                {
                case VoiceTextButtonKind::CopyText:
                {
                    auto copy = json::Value::MkObj();
                    copy.Set(L"text", json::Value::MkStr(b.data));
                    o.Set(L"copy_text", std::move(copy));
                    break;
                }
                case VoiceTextButtonKind::InputBox:
                    o.Set(L"switch_inline_query_current_chat", json::Value::MkStr(b.data));
                    break;
                case VoiceTextButtonKind::Callback:
                default:
                    o.Set(L"callback_data", json::Value::MkStr(b.data));
                    break;
                }
                if (!b.style.empty())
                {
                    o.Set(L"style", json::Value::MkStr(std::wstring{ b.style }));
                }
                r.Push(std::move(o));
            }
            keyboard.Push(std::move(r));
        }
        auto markup = json::Value::MkObj();
        markup.Set(L"inline_keyboard", std::move(keyboard));
        return markup;
    }

    // ===== ⬆️ ⬇️ and 🔗 ===============================================================================================

    /// <summary>What a tap with a neighbor can do (PlanVoiceTextMove, PlanVoiceTextMerge).</summary>
    enum class VoiceTextNeighborVerdict
    {
        Go, // both texts are there and free
        Unknown, // the bot keeps no record of the tapped message: merged, deleted, past the cap, or a topic made again since
        NoNeighbor, // there is no text on that side
        Busy, // a step with one of the two waits for Telegram, or the neighbor's message is not where the list has it yet
        TooLong, // a merge would pass kVoiceTextMergedMaxChars
        TooManyFiles, // a merge would pass kVoiceTextFilesMax
    };

    /// <summary>A move's or a merge's plan: the verdict, and the two records it is about.</summary>
    struct VoiceTextNeighborPlan
    {
        VoiceTextNeighborVerdict verdict{ VoiceTextNeighborVerdict::Unknown };
        size_t tapped{ std::wstring::npos }; // the tapped text's record (found for every verdict but Unknown)
        size_t neighbor{ std::wstring::npos }; // the record beside it (Go, TooLong, TooManyFiles)
        std::wstring merged; // the words of both (a merge's Go only)
    };

    /// <summary>
    /// The text whose message stands right above, or right below, a message in the CHAT. While the texts below a moved one still follow it
    /// (FirstVoiceTextToPostAgain), that can be another one than the list has there.
    /// </summary>
    /// <param name="entries">The records.</param>
    /// <param name="messageId">The message.</param>
    /// <param name="up">Above it; false = below it.</param>
    /// <returns>Its index; std::wstring::npos when there is none.</returns>
    inline size_t VoiceTextBesideInChat(const std::vector<VoiceTextEntry>& entries, int64_t messageId, bool up) noexcept
    {
        size_t nearest = std::wstring::npos;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const int64_t id = entries[i].messageId;
            const bool thatSide = id > 0 && (up ? id < messageId : id > messageId);
            if (thatSide && (nearest == std::wstring::npos || (up ? id > entries[nearest].messageId : id < entries[nearest].messageId)))
            {
                nearest = i;
            }
        }
        return nearest;
    }

    /// <summary>
    /// What ⬆️ or ⬇️ under `messageId` does: the text and its neighbor on that side, both posted and free, trade places
    /// (VoiceTextMovePosts says how). The neighbor must be the one the user SEES there: while the chat still catches up with an earlier
    /// move, the tap is told to wait, or it would move or merge another text than they meant. So is one on a text that a step has: its
    /// buttons may already be those of its new place, which the list does not know yet.
    /// </summary>
    /// <param name="entries">The records, top to bottom.</param>
    /// <param name="messageId">The message the tapped button sits on.</param>
    /// <param name="up">⬆️; false = ⬇️.</param>
    /// <returns>The plan (never TooLong or TooManyFiles).</returns>
    inline VoiceTextNeighborPlan PlanVoiceTextMove(const std::vector<VoiceTextEntry>& entries, int64_t messageId, bool up) noexcept
    {
        VoiceTextNeighborPlan plan;
        plan.tapped = FindVoiceTextEntry(entries, messageId);
        if (plan.tapped == std::wstring::npos)
        {
            return plan;
        }
        if (entries[plan.tapped].busy)
        {
            plan.verdict = VoiceTextNeighborVerdict::Busy;
            return plan;
        }
        if (up ? plan.tapped == 0 : plan.tapped + 1 >= entries.size())
        {
            plan.verdict = VoiceTextNeighborVerdict::NoNeighbor;
            return plan;
        }
        plan.neighbor = up ? plan.tapped - 1 : plan.tapped + 1;
        const bool free = !entries[plan.neighbor].busy && VoiceTextBesideInChat(entries, messageId, up) == plan.neighbor;
        plan.verdict = free ? VoiceTextNeighborVerdict::Go : VoiceTextNeighborVerdict::Busy;
        return plan;
    }

    /// <summary>
    /// What 🔗 under `messageId` does: its words go to the end of the text right ABOVE it, on a new line (JoinVoiceText). Both must be
    /// posted and free.
    /// </summary>
    /// <param name="entries">The records, oldest first.</param>
    /// <param name="messageId">The message the tapped button sits on.</param>
    /// <returns>The plan.</returns>
    /// <exception cref="std::bad_alloc">If the merged text cannot be allocated.</exception>
    inline VoiceTextNeighborPlan PlanVoiceTextMerge(const std::vector<VoiceTextEntry>& entries, int64_t messageId)
    {
        VoiceTextNeighborPlan plan = PlanVoiceTextMove(entries, messageId, true);
        if (plan.verdict != VoiceTextNeighborVerdict::Go)
        {
            return plan;
        }
        if (entries[plan.neighbor].words.files.size() + entries[plan.tapped].words.files.size() > kVoiceTextFilesMax)
        {
            plan.verdict = VoiceTextNeighborVerdict::TooManyFiles;
            return plan;
        }
        std::wstring merged = JoinVoiceText(entries[plan.neighbor].words.text, entries[plan.tapped].words.text);
        if (merged.size() > kVoiceTextMergedMaxChars)
        {
            plan.verdict = VoiceTextNeighborVerdict::TooLong;
            return plan;
        }
        plan.merged = std::move(merged);
        return plan;
    }

    /// <summary>
    /// How a move of two neighbors is done. True: their MESSAGES trade places. The upper text is posted again below the lower one, and after
    /// it, one by one, every text that stands below the two (each stands above the new message then); the old messages go together at the
    /// end, and every text goes on answering its own voice note. False: their WORDS trade places in the two messages (SwapVoiceTextWords),
    /// since that would be too many posts (kVoiceTextRepostMax), or an old message among them could not be deleted afterwards and its words
    /// would stand there twice.
    /// </summary>
    /// <typeparam name="MayDelete">`bool(int64_t postedMs)`.</typeparam>
    /// <param name="entries">The records, top to bottom.</param>
    /// <param name="upper">The upper text of the two.</param>
    /// <param name="mayDelete">Whether a bot may still delete a message posted at that time (Telegram: 48 hours).</param>
    /// <returns>True when the messages move.</returns>
    template<class MayDelete>
    inline bool VoiceTextMovePosts(const std::vector<VoiceTextEntry>& entries, size_t upper, const MayDelete& mayDelete)
    {
        const size_t lower = upper + 1; // it stays where it is: the new messages come below it
        if (lower >= entries.size() || entries.size() - lower > kVoiceTextRepostMax)
        {
            return false;
        }
        for (size_t i = upper; i < entries.size(); ++i)
        {
            if (i != lower && entries[i].messageId > 0 && !mayDelete(entries[i].postedMs))
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>
    /// The first text whose message stands ABOVE one the list has before it: a move put it further down, and Telegram adds messages at the
    /// end only, so it must be posted again, and after it every text the list has below it, whatever those messages show now.
    /// </summary>
    /// <param name="entries">The records, top to bottom.</param>
    /// <returns>Its index; std::wstring::npos when every message is in its place (nearly always).</returns>
    /// <remarks>Telegram numbers a chat's messages as they come, so the ids alone say which one stands above. A text without a message is
    /// skipped: its post goes to the end anyway.</remarks>
    inline size_t FirstVoiceTextToPostAgain(const std::vector<VoiceTextEntry>& entries) noexcept
    {
        int64_t lowest = 0; // the lowest message so far
        for (size_t i = 0; i < entries.size(); ++i)
        {
            if (entries[i].messageId <= 0)
            {
                continue;
            }
            if (entries[i].messageId < lowest)
            {
                return i;
            }
            lowest = entries[i].messageId;
        }
        return std::wstring::npos;
    }

    /// <summary>
    /// Puts the list back into the order the chat shows, for a message Telegram does not let the bot post again: that answer would be the
    /// same at every look, so what the owner sees becomes what the bot remembers. Texts without a message stay last.
    /// </summary>
    /// <param name="entries">The records.</param>
    inline void PutVoiceTextsInChatOrder(std::vector<VoiceTextEntry>& entries)
    {
        const auto place = [](const VoiceTextEntry& e) noexcept { return e.messageId > 0 ? e.messageId : INT64_MAX; };
        std::stable_sort(entries.begin(), entries.end(), [place](const VoiceTextEntry& a, const VoiceTextEntry& b) noexcept { return place(a) < place(b); });
    }

    /// <summary>
    /// The step of a move that posts nothing (VoiceTextMovePosts): two texts trade their words, and with them everything that belongs to the
    /// words (✅, ↩ Undo, the linked files). Any question or unfolded look ends: it was about the words that left. ⚠ Each message goes on answering the voice
    /// note it was posted for, which is the other text's now.
    /// </summary>
    /// <param name="a">One text.</param>
    /// <param name="b">The other.</param>
    inline void SwapVoiceTextWords(VoiceTextEntry& a, VoiceTextEntry& b) noexcept
    {
        std::swap(a.words, b.words);
        for (VoiceTextEntry* e : { &a, &b })
        {
            e->ask = VoiceTextAsk::None;
            e->askUntilMs = 0;
            e->unfoldUntilMs = 0;
        }
    }

    /// <summary>
    /// The step of a merge: the upper text takes the words, the files and the notes of the lower one. It is a new text: never sent, with
    /// nothing to undo (the lower message is deleted, so an undo could not bring it back).
    /// </summary>
    /// <param name="above">The upper text (changed).</param>
    /// <param name="below">The lower one (left as it is; its record goes next).</param>
    /// <param name="merged">The words of both (the plan's).</param>
    /// <exception cref="std::bad_alloc">If a note's id or a file cannot be added (`above` keeps its words then).</exception>
    inline void MergeVoiceTextWords(VoiceTextEntry& above, const VoiceTextEntry& below, std::wstring merged)
    {
        auto& w = above.words;
        std::vector<DropFile> files = w.files; // these two are the only steps that can throw: nothing is half merged
        files.insert(files.end(), below.words.files.begin(), below.words.files.end());
        w.mergedNotes.reserve(w.mergedNotes.size() + below.words.mergedNotes.size() + 1);
        w.mergedNotes.push_back(below.words.noteMessageId);
        w.mergedNotes.insert(w.mergedNotes.end(), below.words.mergedNotes.begin(), below.words.mergedNotes.end());
        w.files.swap(files);
        w.text = std::move(merged);
        w.other.clear();
        w.otherIsNewer = false;
        detail::VoiceTextNotSentYet(w);
        above.ask = VoiceTextAsk::None;
        above.askUntilMs = 0;
        above.unfoldUntilMs = 0;
    }

    /// <summary>Whether Telegram refused an edit because its message is gone ("message to edit not found": the user deleted it).</summary>
    /// <param name="httpStatus">The call's HTTP status.</param>
    /// <param name="description">Telegram's description.</param>
    /// <returns>True for that refusal only.</returns>
    inline bool VoiceTextEditTargetGone(int httpStatus, std::wstring_view description) noexcept
    {
        return httpStatus == 400 && description.find(L"message to edit not found") != std::wstring_view::npos;
    }

    /// <summary>Whether Telegram refused a copy because the message to copy is gone ("message to copy not found": the user deleted it). It is why a
    /// text is posted again as a COPY of its message: a plain post would bring back what the user threw away.</summary>
    /// <param name="httpStatus">The call's HTTP status.</param>
    /// <param name="description">Telegram's description.</param>
    /// <returns>True for that refusal only.</returns>
    inline bool VoiceTextCopySourceGone(int httpStatus, std::wstring_view description) noexcept
    {
        return httpStatus == 400 && description.find(L"message to copy not found") != std::wstring_view::npos;
    }

    /// <summary>Whether Telegram refused a delete because the message is gone already ("message to delete not found": nothing left to do).</summary>
    /// <param name="httpStatus">The call's HTTP status.</param>
    /// <param name="description">Telegram's description.</param>
    /// <returns>True for that refusal only.</returns>
    inline bool VoiceTextDeleteTargetGone(int httpStatus, std::wstring_view description) noexcept
    {
        return httpStatus == 400 && description.find(L"message to delete not found") != std::wstring_view::npos;
    }

    // ===== ✏️ the input box ===========================================================================================

    /// <summary>The marker's edges and its two digits: three characters that no app draws and that Telegram keeps in a button's text
    /// (measured 2026-12-24 with U+2060, U+200B and U+200C).</summary>
    inline constexpr wchar_t kVoiceTextMarkEdge = L'\x2060';
    inline constexpr wchar_t kVoiceTextMarkZero = L'\x200B';
    inline constexpr wchar_t kVoiceTextMarkOne = L'\x200C';

    namespace detail
    {
        /// <summary>Whether a character is one of the marker's.</summary>
        /// <param name="c">The character.</param>
        /// <returns>True for an edge or a digit.</returns>
        inline constexpr bool VoiceTextMarkChar(wchar_t c) noexcept
        {
            return c == kVoiceTextMarkEdge || c == kVoiceTextMarkZero || c == kVoiceTextMarkOne;
        }

        /// <summary>Writes a number in the marker's two digits, highest first, then an edge.</summary>
        /// <param name="out">The marker so far.</param>
        /// <param name="n">The number (0 writes one zero).</param>
        /// <exception cref="std::bad_alloc">If the text cannot grow.</exception>
        inline void VoiceTextMarkNumber(std::wstring& out, uint64_t n)
        {
            int bits = 1;
            while (bits < 64 && (n >> bits) != 0)
            {
                ++bits;
            }
            for (int b = bits - 1; b >= 0; --b)
            {
                out += ((n >> b) & 1u) ? kVoiceTextMarkOne : kVoiceTextMarkZero;
            }
            out += kVoiceTextMarkEdge;
        }

        /// <summary>Reads one number of the marker and the edge after it.</summary>
        /// <param name="s">The text; moves past what was read only on success.</param>
        /// <param name="n">Receives the number.</param>
        /// <returns>False when the text does not start with 1 to 62 digits and an edge.</returns>
        inline bool VoiceTextReadMarkNumber(std::wstring_view& s, uint64_t& n) noexcept
        {
            uint64_t value = 0;
            size_t i = 0;
            while (i < s.size() && i <= 62 && (s[i] == kVoiceTextMarkZero || s[i] == kVoiceTextMarkOne))
            {
                value = (value << 1) | (s[i] == kVoiceTextMarkOne ? 1u : 0u);
                ++i;
            }
            if (i == 0 || i > 62 || i >= s.size() || s[i] != kVoiceTextMarkEdge)
            {
                return false;
            }
            n = value;
            s.remove_prefix(i + 1);
            return true;
        }
    }

    inline std::wstring VoiceTextBoxText(const VoiceTextWords& w)
    {
        std::wstring out;
        out.reserve(w.text.size() + 64);
        out += kVoiceTextMarkEdge;
        detail::VoiceTextMarkNumber(out, static_cast<uint64_t>((std::max)(int64_t{ 0 }, w.noteMessageId)));
        detail::VoiceTextMarkNumber(out, VoiceTextBase(w.text));
        out += w.text;
        return out;
    }

    /// <summary>A message that came back from the input box (ReadVoiceTextBoxEdit).</summary>
    struct VoiceTextBoxEdit
    {
        bool isEdit{ false }; // it begins with the bot's name, or with a whole marker
        bool marked{ false }; // the marker came back whole: `noteMessageId` and `base` are real
        int64_t noteMessageId{ 0 };
        uint32_t base{ 0 };
        std::wstring words; // the owner's words, without the name and the marker
    };

    /// <summary>
    /// Reads a message typed in the topic as an edit ✏️ began: "@bot", the invisible marker, the changed words. A marker the owner deleted
    /// into (their cursor passes through characters they cannot see) still leaves an edit, without its address: ClosestVoiceText then
    /// finds the text by its words. Any other message is none.
    /// </summary>
    /// <param name="message">The message's text.</param>
    /// <param name="botUsername">The bot's username, without '@' ("" = not known yet: only a whole marker counts).</param>
    /// <returns>The edit; isEdit false for a message that is none.</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline VoiceTextBoxEdit ReadVoiceTextBoxEdit(std::wstring_view message, std::wstring_view botUsername)
    {
        VoiceTextBoxEdit edit;
        std::wstring_view rest = message;
        while (!rest.empty() && VoiceTextSeamSpace(rest.front()))
        {
            rest.remove_prefix(1);
        }
        const auto lower = [](wchar_t c) noexcept { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; };
        if (!botUsername.empty() && rest.size() > botUsername.size() && rest.front() == L'@')
        {
            bool same = true;
            for (size_t i = 0; same && i < botUsername.size(); ++i)
            {
                same = lower(rest[i + 1]) == lower(botUsername[i]); // usernames are ASCII and case does not matter
            }
            const std::wstring_view after = rest.substr(botUsername.size() + 1);
            // "@bot2 hello" names another bot: the name must end here.
            if (same && (after.empty() || VoiceTextSeamSpace(after.front()) || detail::VoiceTextMarkChar(after.front())))
            {
                edit.isEdit = true;
                rest = after;
                while (!rest.empty() && VoiceTextSeamSpace(rest.front()))
                {
                    rest.remove_prefix(1);
                }
            }
        }
        if (!rest.empty() && rest.front() == kVoiceTextMarkEdge)
        {
            std::wstring_view mark = rest.substr(1);
            uint64_t note = 0;
            uint64_t base = 0;
            if (detail::VoiceTextReadMarkNumber(mark, note) && detail::VoiceTextReadMarkNumber(mark, base) && note > 0 && base <= 0xFFFFFFu)
            {
                edit.isEdit = true;
                edit.marked = true;
                edit.noteMessageId = static_cast<int64_t>(note);
                edit.base = static_cast<uint32_t>(base);
                rest = mark;
            }
        }
        if (!edit.isEdit)
        {
            return edit;
        }
        if (!edit.marked)
        {
            while (!rest.empty() && (detail::VoiceTextMarkChar(rest.front()) || VoiceTextSeamSpace(rest.front())))
            {
                rest.remove_prefix(1); // what is left of a marker is no part of the words
            }
        }
        edit.words = NormalizeVoiceTextWords(rest);
        return edit;
    }

    /// <summary>
    /// The text an edit without a marker is most likely about: the one it shares the most words with. Only a clear winner counts — most of
    /// the words shared, and clearly more than with any other text — since a wrong guess would overwrite the wrong text.
    /// </summary>
    /// <param name="entries">The records.</param>
    /// <param name="words">The edited words.</param>
    /// <returns>Its index, or std::wstring::npos when no text is clearly it.</returns>
    /// <exception cref="std::bad_alloc">If the word lists cannot be allocated.</exception>
    inline size_t ClosestVoiceText(const std::vector<VoiceTextEntry>& entries, std::wstring_view words)
    {
        const auto split = [](std::wstring_view text) {
            std::vector<std::wstring_view> out;
            size_t i = 0;
            while (i < text.size())
            {
                while (i < text.size() && VoiceTextSeamSpace(text[i]))
                {
                    ++i;
                }
                const size_t begin = i;
                while (i < text.size() && !VoiceTextSeamSpace(text[i]))
                {
                    ++i;
                }
                if (i > begin)
                {
                    out.push_back(text.substr(begin, i - begin));
                }
            }
            std::sort(out.begin(), out.end());
            return out;
        };
        const auto mine = split(words);
        double best = 0;
        double second = 0;
        size_t at = std::wstring::npos;
        for (size_t i = 0; i < entries.size(); ++i)
        {
            const auto theirs = split(entries[i].words.text);
            if (mine.empty() || theirs.empty())
            {
                continue;
            }
            size_t shared = 0; // the sorted lists walked side by side: a word that comes twice in both counts twice
            for (size_t a = 0, b = 0; a < mine.size() && b < theirs.size();)
            {
                if (mine[a] == theirs[b])
                {
                    ++shared;
                    ++a;
                    ++b;
                }
                else
                {
                    (mine[a] < theirs[b] ? a : b)++;
                }
            }
            const double score = 2.0 * static_cast<double>(shared) / static_cast<double>(mine.size() + theirs.size());
            if (score > best)
            {
                second = best;
                best = score;
                at = i;
            }
            else if (score > second)
            {
                second = score;
            }
        }
        return best >= 0.6 && best - second >= 0.15 ? at : std::wstring::npos;
    }

    // ===== 📝 the editor page =========================================================================================

    /// <summary>
    /// The editor: one static page on the project's GitHub Pages (its source: pages/voice2text in the repository), which Telegram opens over
    /// the chat. ⚠ The words go into the address AFTER its '#', which a browser never sends to the site, and come back through Telegram
    /// itself: GitHub sees that somebody opened the page, never a word of the text.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextSheetPage = L"https://nucs.github.io/Agentmaster/voice2text/";

    /// <summary>What the editor's address and its answer start with. A page or a bot of another version does not know the other's tag and says
    /// so, instead of reading the words wrong.</summary>
    inline constexpr std::wstring_view kVoiceTextSheetTag = L"v2t1";

    /// <summary>The words on the button that opens the editor, below the input box (Telegram opens a page that can answer only from there).</summary>
    inline constexpr std::wstring_view kVoiceTextSheetButtonLabel = L"\U0001F4DD Open the editor";

    namespace detail
    {
        /// <summary>A text as UTF-8; a lone half of a surrogate pair becomes U+FFFD, so the result is always valid.</summary>
        /// <param name="s">The text.</param>
        /// <returns>The bytes.</returns>
        /// <exception cref="std::bad_alloc">If the bytes cannot be allocated.</exception>
        inline std::string VoiceTextUtf8(std::wstring_view s)
        {
            std::string out;
            out.reserve(s.size() + s.size() / 2);
            for (size_t i = 0; i < s.size(); ++i)
            {
                uint32_t c = static_cast<uint32_t>(s[i]);
                if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF)
                {
                    c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint32_t>(s[++i]) - 0xDC00);
                }
                else if (c >= 0xD800 && c <= 0xDFFF)
                {
                    c = 0xFFFD;
                }
                if (c < 0x80)
                {
                    out += static_cast<char>(c);
                }
                else if (c < 0x800)
                {
                    out += static_cast<char>(0xC0 | (c >> 6));
                    out += static_cast<char>(0x80 | (c & 0x3F));
                }
                else if (c < 0x10000)
                {
                    out += static_cast<char>(0xE0 | (c >> 12));
                    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (c & 0x3F));
                }
                else
                {
                    out += static_cast<char>(0xF0 | (c >> 18));
                    out += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
                    out += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (c & 0x3F));
                }
            }
            return out;
        }

        /// <summary>Bytes in base64url without padding: letters, digits, '-' and '_' only, so nothing in an address needs escaping.</summary>
        /// <param name="bytes">The bytes.</param>
        /// <returns>The text.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        inline std::wstring VoiceTextBase64Url(std::string_view bytes)
        {
            constexpr std::wstring_view kDigits = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
            std::wstring out;
            out.reserve((bytes.size() * 4 + 2) / 3);
            for (size_t i = 0; i < bytes.size(); i += 3)
            {
                const size_t n = (std::min)(bytes.size() - i, size_t{ 3 });
                uint32_t v = 0;
                for (size_t k = 0; k < 3; ++k)
                {
                    v = (v << 8) | (k < n ? static_cast<unsigned char>(bytes[i + k]) : 0u);
                }
                for (size_t k = 0; k <= n; ++k)
                {
                    out += kDigits[(v >> (18 - 6 * k)) & 0x3Fu];
                }
            }
            return out;
        }

        /// <summary>A run of ASCII digits as a number.</summary>
        /// <param name="s">The digits, and nothing else.</param>
        /// <param name="n">Receives the number.</param>
        /// <returns>False for an empty text, one over 15 digits, or any other character.</returns>
        inline bool VoiceTextNumber(std::wstring_view s, int64_t& n) noexcept
        {
            if (s.empty() || s.size() > 15)
            {
                return false;
            }
            int64_t value = 0;
            for (const wchar_t c : s)
            {
                if (c < L'0' || c > L'9')
                {
                    return false;
                }
                value = value * 10 + (c - L'0');
            }
            n = value;
            return true;
        }
    }

    /// <summary>Whether the editor could send a text of this length back (kVoiceTextSheetDataMaxBytes), its first line included.</summary>
    /// <param name="words">The words.</param>
    /// <returns>True when they fit.</returns>
    /// <exception cref="std::bad_alloc">If the bytes cannot be allocated.</exception>
    inline bool VoiceTextFitsSheet(std::wstring_view words)
    {
        constexpr size_t kFirstLine = 40; // "v2t1:<note>:<base>" and its line break, with room to spare
        return detail::VoiceTextUtf8(words).size() + kFirstLine <= kVoiceTextSheetDataMaxBytes;
    }

    /// <summary>The editor's address for one text: the page, then after '#' the tag, the note, the base and the words.</summary>
    /// <param name="w">The text's words.</param>
    /// <returns>The address (under 5,600 characters for any text that fits the editor; Telegram takes 8,000, measured).</returns>
    /// <exception cref="std::bad_alloc">If the address cannot be allocated.</exception>
    inline std::wstring VoiceTextSheetUrl(const VoiceTextWords& w)
    {
        // Dots between the parts: Telegram adds its own "tgWebApp…" parameters behind the '#', and the page reads up to the first
        // character that is not one of ours.
        std::wstring url{ kVoiceTextSheetPage };
        url += L'#';
        url.append(kVoiceTextSheetTag);
        url += L'.' + std::to_wstring(w.noteMessageId) + L'.' + std::to_wstring(VoiceTextBase(w.text)) + L'.' + detail::VoiceTextBase64Url(detail::VoiceTextUtf8(w.text));
        return url;
    }

    /// <summary>The keyboard that opens the editor: one button below the input box, gone after its first use.</summary>
    /// <param name="url">The editor's address.</param>
    /// <returns>The markup object (a REPLY keyboard: only a page opened from one may answer the bot).</returns>
    /// <exception cref="std::bad_alloc">If it cannot be allocated.</exception>
    inline json::Value VoiceTextSheetKeyboard(const std::wstring& url)
    {
        auto page = json::Value::MkObj();
        page.Set(L"url", json::Value::MkStr(url));
        auto button = json::Value::MkObj();
        button.Set(L"text", json::Value::MkStr(std::wstring{ kVoiceTextSheetButtonLabel }));
        button.Set(L"web_app", std::move(page));
        auto row = json::Value::MkArr();
        row.Push(std::move(button));
        auto keyboard = json::Value::MkArr();
        keyboard.Push(std::move(row));
        auto markup = json::Value::MkObj();
        markup.Set(L"keyboard", std::move(keyboard));
        markup.Set(L"resize_keyboard", json::Value::MkBool(true));
        markup.Set(L"one_time_keyboard", json::Value::MkBool(true));
        return markup;
    }

    /// <summary>What the editor sent back (ReadVoiceTextSheetData).</summary>
    struct VoiceTextSheetEdit
    {
        bool ok{ false };
        int64_t noteMessageId{ 0 };
        uint32_t base{ 0 };
        std::wstring words;
    };

    /// <summary>Reads the editor's answer: "v2t1:&lt;note&gt;:&lt;base&gt;", a line break, the words.</summary>
    /// <param name="data">web_app_data's `data`.</param>
    /// <returns>The edit; ok false for anything else (another version's page).</returns>
    /// <exception cref="std::bad_alloc">If the words cannot be allocated.</exception>
    inline VoiceTextSheetEdit ReadVoiceTextSheetData(std::wstring_view data)
    {
        VoiceTextSheetEdit edit;
        const size_t line = data.find(L'\n');
        if (line == std::wstring_view::npos || data.substr(0, kVoiceTextSheetTag.size()) != kVoiceTextSheetTag)
        {
            return edit;
        }
        std::wstring_view head = data.substr(kVoiceTextSheetTag.size(), line - kVoiceTextSheetTag.size());
        const size_t second = head.size() > 1 && head.front() == L':' ? head.find(L':', 1) : std::wstring_view::npos;
        int64_t note = 0;
        int64_t base = 0;
        if (second == std::wstring_view::npos || !detail::VoiceTextNumber(head.substr(1, second - 1), note) || !detail::VoiceTextNumber(head.substr(second + 1), base) ||
            note <= 0 || base > 0xFFFFFF)
        {
            return edit;
        }
        edit.ok = true;
        edit.noteMessageId = note;
        edit.base = static_cast<uint32_t>(base);
        edit.words = NormalizeVoiceTextWords(data.substr(line + 1));
        return edit;
    }

    // ===== the view ==================================================================================================

    /// <summary>What the 📎 row under a text says: the one file's name ("photo" for a picture, which has none), or how many there are.</summary>
    /// <param name="files">The text's files (not empty).</param>
    /// <returns>The words behind the 📎.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextFilesLabel(const std::vector<DropFile>& files)
    {
        return files.size() == 1 ? DropShownName(files.front().name) : std::to_wstring(files.size()) + L" files";
    }

    inline VoiceTextView BuildVoiceTextView(const std::vector<VoiceTextEntry>& entries, size_t index, const VoiceTextLook& look, int64_t nowMs)
    {
        VoiceTextView v;
        const VoiceTextEntry& e = entries[index];
        const VoiceTextWords& w = e.words;
        const auto tap = [](std::wstring label, VoiceTextTap t, std::wstring_view style = {}) {
            return VoiceTextButton{ std::move(label), VoiceTextButtonKind::Callback, std::wstring{ VoiceTextTapData(t) }, style };
        };

        // The words. Typewriter letters mean "one tap copies all of it", so the short form never wears them: a tap on it would copy the
        // start, the dots and the end.
        const bool isShort = w.text.size() <= kVoiceTextCopyButtonMaxChars;
        const std::wstring whole = VoiceTextOneTapHtml(w.text);
        const bool fits = whole.size() <= kTelegramMessageMaxChars;
        v.html = isShort || (fits && nowMs < e.unfoldUntilMs) ? whole : TgEscapeHtml(ShortVoiceText(w.text));

        // The list of the files ends by itself once the last one was taken out: there is nothing left to list.
        const bool asks = e.ask != VoiceTextAsk::None && nowMs < e.askUntilMs && (e.ask != VoiceTextAsk::Files || !w.files.empty());
        if (asks && e.ask == VoiceTextAsk::Files)
        {
            // One file to a row while they are few, so a long name can be read; then two, or the list would push the text off the screen.
            const size_t perRow = w.files.size() <= 8 ? 1 : 2;
            for (size_t i = 0; i < w.files.size(); ++i)
            {
                if (i % perRow == 0)
                {
                    v.rows.emplace_back();
                }
                v.rows.back().push_back(VoiceTextButton{ L"\x2716 " + std::to_wstring(i + 1) + L". " + DropShownName(w.files[i].name),
                                                         VoiceTextButtonKind::Callback, VoiceTextUnlinkData(w.files[i].messageId), {} });
            }
            v.rows.push_back({ tap(L"\x25C0 Back", VoiceTextTap::Keep) });
            return v;
        }
        if (asks)
        {
            // A question takes the buttons' place, so the next tap can only answer it.
            if (e.ask == VoiceTextAsk::Delete)
            {
                v.rows.push_back({ tap(L"\x274C Yes, delete it", VoiceTextTap::DeleteYes, L"danger"), tap(L"\x25C0 Keep", VoiceTextTap::Keep) });
            }
            else
            {
                v.rows.push_back({ tap(L"\U0001F680 Yes, send again", VoiceTextTap::SendAgain, L"success"), tap(L"\x25C0 No", VoiceTextTap::Keep) });
            }
            return v;
        }

        const bool above = index > 0;
        const bool below = index + 1 < entries.size();
        const bool words = look.wordButtons;
        const auto label = [words](const wchar_t* sign, const wchar_t* word) { return words ? std::wstring{ sign } + L" " + word : std::wstring{ sign }; };
        if (!w.files.empty())
        {
            // Right under the words, and never IN them: the message holds the owner's words alone, so a copy takes nothing else along.
            v.rows.push_back({ tap(L"\U0001F4CE " + VoiceTextFilesLabel(w.files), VoiceTextTap::Files) });
        }
        if (!w.other.empty())
        {
            // A row of its own, with its word in either look: it is there only after a change, and it must be found at once.
            v.rows.push_back({ tap(w.otherIsNewer ? L"\x21AA Redo" : L"\x21A9 Undo", VoiceTextTap::Undo) });
        }
        std::vector<VoiceTextButton> place;
        if (above)
        {
            place.push_back(tap(label(L"\x2B06\xFE0F", L"Up"), VoiceTextTap::Up));
        }
        if (below)
        {
            place.push_back(tap(label(L"\x2B07\xFE0F", L"Down"), VoiceTextTap::Down));
        }
        if (above)
        {
            place.push_back(tap(words ? std::wstring{ L"\U0001F517 Merge \x2191" } : std::wstring{ L"\U0001F517" }, VoiceTextTap::Merge));
        }
        std::vector<VoiceTextButton> change;
        if (isShort)
        {
            change.push_back({ label(L"\U0001F4CB", L"Copy"), VoiceTextButtonKind::CopyText, w.text, {} });
        }
        else
        {
            change.push_back(tap(label(L"\U0001F4CB", L"Copy"), VoiceTextTap::Copy));
        }
        if (look.inputBox && w.text.size() <= kVoiceTextBoxMaxChars)
        {
            change.push_back({ label(L"\x270F\xFE0F", L"Edit"), VoiceTextButtonKind::InputBox, VoiceTextBoxText(w), {} });
        }
        else
        {
            change.push_back(tap(label(L"\x270F\xFE0F", L"Edit"), VoiceTextTap::BoxOff));
        }
        change.push_back(tap(label(L"\U0001F4DD", L"Editor"), VoiceTextTap::Sheet));
        std::vector<VoiceTextButton> last;
        if (w.sentMs > 0)
        {
            last.push_back(tap(label(L"\x2705", L"Sent"), VoiceTextTap::Send));
        }
        else
        {
            last.push_back(tap(label(L"\U0001F680", L"Send"), VoiceTextTap::Send, L"success"));
        }
        last.push_back(tap(label(L"\x274C", L"Delete"), VoiceTextTap::Delete));
        if (words)
        {
            if (!place.empty())
            {
                v.rows.push_back(std::move(place));
            }
            v.rows.push_back(std::move(change));
            v.rows.push_back(std::move(last));
        }
        else
        {
            // The owner's pick, "Icons, one row".
            for (auto* part : { &change, &last })
            {
                for (auto& b : *part)
                {
                    place.push_back(std::move(b));
                }
            }
            v.rows.push_back(std::move(place));
        }
        return v;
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
    /// words come back as they wrote them. (The one at the start of a typed message is TypedVoiceTextWords'.)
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

    /// <summary>
    /// What a merged-away text's message becomes when Telegram no longer lets the bot DELETE it (older than 48 h, CardTooOldToDelete's
    /// rule, or a refused delete): the bot may still edit its own message at any age, so its words go and this line stays, with no
    /// button. Telegram HTML.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextMergedAwayHtml = L"\U0001F517 <i>merged into the text above</i>";

    /// <summary>What a deleted text's message becomes when Telegram no longer lets the bot delete it (see kVoiceTextMergedAwayHtml).</summary>
    inline constexpr std::wstring_view kVoiceTextDeletedHtml = L"\x274C <i>deleted</i>";

    /// <summary>What the old message of a text that was posted again becomes when Telegram no longer lets the bot delete it (see
    /// kVoiceTextMergedAwayHtml). Rare: a move that would leave one trades the words instead (VoiceTextMovePosts).</summary>
    inline constexpr std::wstring_view kVoiceTextMovedHtml = L"\x2B07\xFE0F <i>moved below</i>";

    /// <summary>What a message that should leave says when the bot can only empty it.</summary>
    /// <param name="why">Why it should.</param>
    /// <returns>Telegram HTML.</returns>
    inline constexpr std::wstring_view VoiceTextLeftHtml(VoiceTextLeft why) noexcept
    {
        return why == VoiceTextLeft::Merged ? kVoiceTextMergedAwayHtml : why == VoiceTextLeft::Deleted ? kVoiceTextDeletedHtml : kVoiceTextMovedHtml;
    }

    /// <summary>
    /// The member a message of the topic carries once it had to WAIT before it is read (a voice note until it is transcribed, a typed message
    /// behind one): the note of the text it replied to when it came (MessagingService::_voiceTextRepliedTo). The text may have moved, and so
    /// have another message, by the time it is read. Telegram never sends an "am_" member, so none can come from the chat.
    /// </summary>
    inline constexpr std::wstring_view kVoiceTextRepliedToKey = L"am_voice_text_note";

    /// <summary>The reaction an instruction wears while Claude changes the text: ✍ (written without U+FE0F, as Telegram's list has it).</summary>
    inline constexpr std::wstring_view kVoiceTextWorkingReaction = L"\x270D";

    /// <summary>The reaction of an instruction that was carried out: 👌. The voice note itself stays: a bot cannot give a deleted recording
    /// back. (A typed reply is no instruction. Its words are in the text, so its message goes.)</summary>
    inline constexpr std::wstring_view kVoiceTextDoneReaction = L"\U0001F44C";

    /// <summary>The toast of a tap on a text the bot keeps no record of.</summary>
    inline constexpr std::wstring_view kVoiceTextUnknownToast = L"I do not keep this text any more: it was merged or deleted, or it is too old.";

    /// <summary>The toast of a tap while a step with the text (or its neighbor) waits for Telegram.</summary>
    inline constexpr std::wstring_view kVoiceTextBusyToast = L"The last change is still on its way \x2014 tap again in a moment.";

    /// <summary>The toast ⬆️ or ⬇️ answers with.</summary>
    /// <param name="verdict">The plan's verdict.</param>
    /// <param name="up">⬆️; false = ⬇️.</param>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextMoveToast(VoiceTextNeighborVerdict verdict, bool up)
    {
        switch (verdict)
        {
        case VoiceTextNeighborVerdict::Go:
            return up ? L"\x2B06\xFE0F Moved up" : L"\x2B07\xFE0F Moved down";
        case VoiceTextNeighborVerdict::NoNeighbor:
            return up ? L"It is the first text already." : L"It is the last text already.";
        case VoiceTextNeighborVerdict::Busy:
            return std::wstring{ kVoiceTextBusyToast };
        case VoiceTextNeighborVerdict::Unknown:
        case VoiceTextNeighborVerdict::TooLong:
        case VoiceTextNeighborVerdict::TooManyFiles:
        default:
            return std::wstring{ kVoiceTextUnknownToast };
        }
    }

    /// <summary>The toast 🔗 answers with (Telegram shows it over the chat; plain text, short).</summary>
    /// <param name="verdict">The plan's verdict.</param>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextMergeToast(VoiceTextNeighborVerdict verdict)
    {
        switch (verdict)
        {
        case VoiceTextNeighborVerdict::Go:
            return L"\U0001F517 Merged into the text above";
        case VoiceTextNeighborVerdict::NoNeighbor:
            return L"There is no text above to merge into.";
        case VoiceTextNeighborVerdict::Busy:
            return std::wstring{ kVoiceTextBusyToast };
        case VoiceTextNeighborVerdict::TooLong:
            return L"Too long to merge: together they pass " + std::to_wstring(kVoiceTextMergedMaxChars) + L" characters.";
        case VoiceTextNeighborVerdict::TooManyFiles:
            return L"Too many files to merge: a text takes " + std::to_wstring(kVoiceTextFilesMax) + L" at most.";
        case VoiceTextNeighborVerdict::Unknown:
        default:
            return std::wstring{ kVoiceTextUnknownToast };
        }
    }

    /// <summary>The toast of ✏️ when it cannot fill the input box: the text is too long for one message, or the bot's inline mode is on.</summary>
    /// <param name="inputBox">VoiceTextLook::inputBox.</param>
    /// <returns>The toast: what to use instead.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextBoxOffToast(bool inputBox)
    {
        return inputBox ? L"Too long for your input box: Telegram sends at most 4,096 letters at once. Reply to this text with a voice note that says what to change." :
                          L"\x270F\xFE0F needs the bot's inline mode off (@BotFather, Bot Settings, Inline Mode). Use \U0001F4DD, or reply with a voice note that says what to change.";
    }

    /// <summary>The toast of 📝 for a text its page could not send back whole (VoiceTextFitsSheet).</summary>
    inline constexpr std::wstring_view kVoiceTextSheetOffToast =
        L"Too long for the editor: Telegram takes about 4,000 letters back from it. Reply to this text with a voice note that says what to change.";

    /// <summary>The toast of the yes to ❌. What a text came from stays in the chat, a recording as well as a typed message: it was never the bot's.</summary>
    inline constexpr std::wstring_view kVoiceTextDeletedToast = L"Deleted. Your own message stays.";

    /// <summary>The toast of 📎: what the list that takes the buttons' place is for.</summary>
    inline constexpr std::wstring_view kVoiceTextFilesToast = L"Tap a file to take it off this text.";

    /// <summary>The toast of a ✖ whose file is not on the text any more (a list drawn before it went).</summary>
    inline constexpr std::wstring_view kVoiceTextNoSuchFileToast = L"That file is not on this text any more.";

    /// <summary>The toast of a file's ✖.</summary>
    /// <param name="name">The name it was sent under ("" for a picture).</param>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextUnlinkedToast(std::wstring_view name)
    {
        return L"\x2716 " + DropShownName(name) + L" is off this text. Its message stays.";
    }

    /// <summary>The question the ✅ of a sent text asks, over the chat (the buttons below it answer it).</summary>
    /// <param name="sentMs">When it was sent.</param>
    /// <param name="nowMs">The wall clock.</param>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextSendAgainToast(int64_t sentMs, int64_t nowMs)
    {
        return L"Again? Are you sure? You sent this text at " + TgClockText(sentMs, nowMs) + L" already.";
    }

    /// <summary>
    /// The words of a sent text as the new session's thread shows them: the bot's "👤 You" line, then the words, whole, and its linked files
    /// by their names. They are the session's first prompt, and this message is that prompt's (its reactions and its ticket land here).
    /// </summary>
    /// <param name="nowMs">The wall clock.</param>
    /// <param name="prompt">The prompt: the words, and the files' mentions behind them (AddDropMentions). Escaped here.</param>
    /// <returns>Telegram HTML.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextPromptHtml(int64_t nowMs, std::wstring_view prompt)
    {
        return L"\U0001F464 You \x00B7 " + TgClockText(nowMs, nowMs) + L" \x00B7 from " + std::wstring{ kVoiceTextTopicName } + L"\n" + TgEscapeHtml(DropTextForDisplay(prompt));
    }

    /// <summary>
    /// The message that carries the editor's button (deleted once the text is back, or after kVoiceTextSheetStaysMs). Telegram HTML. It says
    /// where the button stands: the app keeps such a keyboard per topic, and the owner may have tapped 📝 in the "All" view, which shows
    /// this message too but never the button.
    /// </summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextSheetHtml()
    {
        return L"Tap <b>" + std::wstring{ kVoiceTextSheetButtonLabel } + L"</b> below your input box. The button stands only in this topic, not in \x201C" L"All\x201D.";
    }

    /// <summary>The toast 📝 answers with: the same, over the chat (a callback does not say which view it was tapped in).</summary>
    /// <returns>The toast.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextSheetToast()
    {
        return L"Tap \x201C" + std::wstring{ kVoiceTextSheetButtonLabel } + L"\x201D below your input box (in the voice2text topic, not in \x201C" L"All\x201D).";
    }

    /// <summary>What the bot says when new words were not used, each time with where those words are now. Telegram HTML.</summary>
    /// <param name="result">Why. TooLong is said about a typed reply alone: only its words are added to a text.</param>
    /// <param name="from">Where the words came from. Unless VoiceTextMessageStays, the words follow in messages of their own; a typed reply's
    /// (Append) become a text of their own, as the answer says.</param>
    /// <returns>The text; "" when there is nothing to say (Changed, and Same for words the owner wrote themselves).</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNotChangedHtml(VoiceTextChangeResult result, VoiceTextChangeFrom from)
    {
        switch (result)
        {
        case VoiceTextChangeResult::Empty:
            return L"There are no words in it, so the text stays as it is. \x274C deletes a text.";
        case VoiceTextChangeResult::MovedOn:
            switch (from)
            {
            case VoiceTextChangeFrom::Sheet:
                return L"That text changed after you opened the editor, so what you saved was not used. Here it is, to copy:";
            case VoiceTextChangeFrom::Elsewhere:
                return L"That text changed after you started your edit, so the edit was not used. Here it is, to copy:";
            case VoiceTextChangeFrom::Reply:
                return L"That text changed while Claude was working on it, so Claude's words were not used. Say it again to start from the text as it is now.";
            case VoiceTextChangeFrom::Files:
                return L"That text changed after you started this edit, so neither the edit nor what you sent with it was used. Your words are still in your message: tap \x270F\xFE0F again to start from the text as it is now, and reply to the text with the file.";
            case VoiceTextChangeFrom::Box:
            default:
                return L"That text changed after you started this edit, so the edit was not used. Your words are still in your message: tap \x270F\xFE0F again to start from the text as it is now.";
            }
        case VoiceTextChangeResult::Same:
            // The owner sees at once that their own edit changed nothing; an instruction that did nothing must be told.
            return from == VoiceTextChangeFrom::Reply ? L"Claude found nothing to change in it." : L"";
        case VoiceTextChangeResult::TooLong:
            return L"Too long to add to that text: together they pass " + std::to_wstring(kVoiceTextMergedMaxChars) + L" characters. Your words are a text of their own.";
        case VoiceTextChangeResult::TooManyFiles: // files alone meet it, and VoiceTextFilesHtml speaks for them
        case VoiceTextChangeResult::Changed:
        default:
            return {};
        }
    }

    /// <summary>What became of files sent in the topic when they were not simply linked (VoiceTextFilesHtml).</summary>
    enum class VoiceTextFilesAnswer
    {
        NoText, // they reply to no text, and have no caption to make one of: nothing has them
        Gone, // the text they reply to is not kept any more
        TooLong, // the text cannot take their caption (kVoiceTextMergedMaxChars)
        TooMany, // the text cannot take so many files (kVoiceTextFilesMax)
        SentWithout, // they are linked, but the text had gone to its session before they came
    };

    /// <summary>
    /// What the bot says about files that were not simply linked to a text: where they are now, and what to do. A caption is never lost: its
    /// words become a text of their own, which has the files. Telegram HTML.
    /// </summary>
    /// <param name="answer">What happened.</param>
    /// <param name="one">There is one file (false = an album).</param>
    /// <param name="ownText">Their caption became a text of its own, with the files (Gone, TooLong and TooMany only).</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextFilesHtml(VoiceTextFilesAnswer answer, bool one, bool ownText)
    {
        const std::wstring notLinked = one ? L"the file was not linked. Reply with it to another text." : L"the files were not linked. Reply with them to another text.";
        const std::wstring now = ownText ? std::wstring{ L"your caption is a text of its own, with the " } + (one ? L"file." : L"files.") : notLinked;
        switch (answer)
        {
        case VoiceTextFilesAnswer::Gone:
            return L"That text is not here any more (deleted, or too old), so " + now;
        case VoiceTextFilesAnswer::TooLong:
            return L"Together with that text it would pass " + std::to_wstring(kVoiceTextMergedMaxChars) + L" characters, so " + now;
        case VoiceTextFilesAnswer::TooMany:
            return L"A text takes " + std::to_wstring(kVoiceTextFilesMax) + L" files at most, so " + now;
        case VoiceTextFilesAnswer::SentWithout:
            return one ? L"\U0001F4CE That text went to its session before the file came. \U0001F680 sends it again, with the file." :
                         L"\U0001F4CE That text went to its session before the files came. \U0001F680 sends it again, with the files.";
        case VoiceTextFilesAnswer::NoText:
        default:
            return one ? L"\U0001F4CE No text has this file yet. Send it as a <b>reply</b> to a text to link it, or reply to it with words: they become a text that has the file." :
                         L"\U0001F4CE No text has these files yet. Send them as a <b>reply</b> to a text to link them, or with a caption: it becomes a text that has the files.";
        }
    }

    /// <summary>The answer to new words whose text the bot keeps no more. Telegram HTML.</summary>
    /// <param name="from">Where the words came from. Unless VoiceTextMessageStays, the words follow in messages of their own; a typed reply's
    /// (Append) become a text of their own, as the answer says.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextGoneHtml(VoiceTextChangeFrom from)
    {
        switch (from)
        {
        case VoiceTextChangeFrom::Sheet:
            return L"The text you edited is not here any more (deleted, or too old). Here is what you saved, to copy:";
        case VoiceTextChangeFrom::Elsewhere:
            return L"The text you edited is not here any more (deleted, or too old). Here are your words, to copy:";
        case VoiceTextChangeFrom::Reply:
            return L"That text is not here any more (deleted, or too old), so nothing was changed.";
        case VoiceTextChangeFrom::Append:
            return L"That text is not here any more (deleted, or too old), so your words are a text of their own.";
        case VoiceTextChangeFrom::Files: // whether they have a caption decides what is said: VoiceTextFilesHtml, never this
        case VoiceTextChangeFrom::Box:
        default:
            return L"The text you edited is not here any more (deleted, or too old). Your words are still in your message.";
        }
    }

    /// <summary>The answer to an edit from the input box that lost its marker and is clearly about none of the texts. Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextEditLostHtml()
    {
        return L"I cannot tell which text this edit is for: its beginning was changed. Tap \x270F\xFE0F again, or reply to the text with a voice note that says what to change.";
    }

    /// <summary>The answer to an edit that Telegram's apps cut in two at their 4,096 characters. Its end is a message like any other typed in
    /// the topic, so it stands below as a text of its own. Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextEditSplitHtml()
    {
        return L"That edit is longer than one Telegram message, so its end came separately and it was not used. Reply to the text with a voice note that says what to change instead.";
    }

    /// <summary>The remark after a typed reply to a message of the bot that is no text of this list (its help, a text of long ago): it was meant
    /// to be added somewhere, and it stands alone. Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextReplyLostHtml()
    {
        return L"That message is not one of the texts I keep, so your words are a text of their own. To add to a text, reply to one that has buttons under it.";
    }

    /// <summary>The answer under an instruction Claude could not carry out. Telegram HTML.</summary>
    /// <param name="why">Why (plain text; escaped here).</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNotRewrittenHtml(std::wstring_view why)
    {
        return L"\x26A0\xFE0F The text was not changed: " + TgEscapeHtml(why);
    }

    /// <summary>The answer to /words and /icons. It names the topic, since both may be typed in the chat's "All" view. Telegram HTML.</summary>
    /// <param name="words">/words; false = /icons.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextButtonsHtml(bool words)
    {
        return words ? L"The voice2text buttons have words now. /icons brings the icons back." : L"The voice2text buttons are icons now. /words puts words on them.";
    }

    namespace detail
    {
        /// <summary>What each button does, one per line: shared by the topic's opening message and its /help.</summary>
        /// <returns>Telegram HTML.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        inline std::wstring VoiceTextButtonsGuide()
        {
            return L"\x2B06\xFE0F \x2B07\xFE0F  move the text up or down\n"
                   L"\U0001F517  merge it into the text above, on a new line\n"
                   L"\U0001F4CB  copy it (a long text shows whole first: tap its words)\n"
                   L"\x270F\xFE0F  edit it in your input box, then send\n"
                   L"\U0001F4DD  edit it in a full-screen editor\n"
                   L"\U0001F680  start a new session with it\n"
                   L"\x274C  delete it\n"
                   L"Or <b>reply</b> to a text: words you type are added to it, on a new line; a picture, a file or a video is linked to it and goes with it "
                   L"when you \U0001F680 it (\U0001F4CE lists the files, and takes one off again); a voice note says what to change, and Claude changes it. "
                   L"\x21A9 brings the old words back.\n"
                   L"/words puts words on the buttons, /icons brings the icons back.";
        }
    }

    /// <summary>The message that opens a new voice2text topic (posted once, when the bot made it). Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextIntroHtml()
    {
        return L"<b>voice2text</b> \x2014 send a voice note here and it comes back as text: transcribed and corrected like a voice "
               L"note in a session's topic, with your sessions' folders and tab titles as its vocabulary. A message you type here becomes a text "
               L"too, at once and as you wrote it. Nothing goes to a session until you send it. The text is a message of its own with nothing else in it.\n\n" +
               detail::VoiceTextButtonsGuide() + L"\n\nPin this topic at the top of the list to keep it at hand (Telegram has no way for a bot to do it).";
    }

    /// <summary>The topic's /help (and the answer to any other command typed there). Telegram HTML.</summary>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextHelpHtml()
    {
        return L"<b>voice2text</b> \x2014 a voice note here comes back as text, and a message you type, or a file's caption, becomes one as you wrote it. Under each text:\n" +
               detail::VoiceTextButtonsGuide() +
               L"\n\n/newsession opens a new session's thread; /search &lt;words&gt; asks the \U0001F50E Search topic. Sessions take voice notes in "
               L"their own topics, and the Search topic takes one as a search.";
    }

    /// <summary>The answer under a message that holds no words: a voice note's transcript (silence, noise), or a typed microphone alone
    /// (TypedVoiceTextWords). Telegram HTML.</summary>
    /// <param name="typed">The message was typed; false = a voice note.</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNoWordsHtml(bool typed = false)
    {
        return typed ? L"There are no words in this message." : L"I heard no words in this voice note.";
    }

    /// <summary>
    /// The message after a text whose CORRECTION failed: the words are the speech engine's own then, so a misheard one is likelier, and the
    /// reason tells the owner what to fix (Claude Code missing, a timeout). A message of its own, because a session's echo puts this
    /// under the words, where a copy would take it along. Telegram HTML.
    /// </summary>
    /// <param name="why">Why the correction failed (plain text; escaped here).</param>
    /// <returns>The text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    inline std::wstring VoiceTextNotCorrectedHtml(std::wstring_view why)
    {
        return L"\x26A0\xFE0F Not corrected, so a word may be misheard: " + TgEscapeHtml(why);
    }
}
