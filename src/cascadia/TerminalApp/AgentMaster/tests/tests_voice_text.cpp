// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — MESSAGING.md §21.66: the 🎤 VOICE2TEXT topic, its texts and their buttons.
//   TestVoiceTextTopic   the pure half's facts (MessagingVoiceText.h): the topic, the buttons' data, the words (the one-new-line merge, an
//                        edit's base, undo, typed words and the microphone they lose, a typed reply added to a text), the records and their
//                        JSON, the topic's voice route, the state round trip.
//   TestVoiceTextLook    what a text's message shows: the short form of a long text (against strings from a second implementation), the
//                        buttons for every place and state, the view's hash (pinned), the plans, ✏️'s marker, 📝's address, every text.
//   TestVoiceTextService the REAL MessagingService (messaging_test_peer.h: no thread, no network) against a stand-in for Telegram that
//                        keeps a chat and checks every call as Telegram does. The test reads what the chat shows and presses only the
//                        buttons it finds there: move, merge, copy, the three edits, send, delete, undo, /words, the same from the
//                        chat's "All" view, typed words and typed replies, and what Telegram may refuse.
//   TestVoiceTextCrash   the same service stopped after each single call of each step: the next start finds every word and shows it.
//   TestVoiceTextChat    a user who presses anything, in any order, for hundreds of short sessions, and in the later ones types as well, beside a
//                        plain model of the texts.
//
// ⚠ The rule behind all of them: the words are the owner's. Whatever is pressed, refused, deleted or cut off, no text may be lost, shown
// twice, or shown in a message that acts on other words.

#include "m5_tests.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator> // std::size
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "../Json.h"
#include "../Messaging.h"
#include "../MessagingDirectory.h" // kDirectoryFrontCallbackPrefix: a prefix the buttons' data must not share
#include "../MessagingDrop.h" // kDropCallbackSend / kDropCallbackForget
#include "../MessagingModels.h" // MessagingState, StateToJson / StateFromJson, the Search topic's callback data
#include "../MessagingNewThread.h" // kNewThreadCallbackPrefix
#include "../MessagingQueueTickets.h" // kQueueCallbackPrefix
#include "../MessagingVoice.h" // DecideVoiceNoteRoute, VoiceNoteRouteRefusalText, VoiceNoteUnreadableText, BuildVoiceEchoPages
#include "../MessagingVoiceSlot.h" // VoiceNotTranscribedHtml: a failed note's answer, worded once for every topic
#include "../MessagingVoiceText.h"
#include "../Scheduler.h"
#include "../SessionRegistry.h"
#include "messaging_test_peer.h" // MessagingServiceTestPeer: the way into the service (shared with the other service tests)

namespace
{
    /// <summary>A text as a run of this build leaves it: posted, free, its note one id below its message.</summary>
    /// <param name="messageId">The bot's message (0 = not posted; the note is then 9000).</param>
    /// <param name="text">The words.</param>
    /// <returns>The record.</returns>
    Msg::VoiceTextEntry Entry(int64_t messageId, const std::wstring& text)
    {
        Msg::VoiceTextEntry e;
        e.messageId = messageId;
        e.postedMs = messageId > 0 ? 1'700'000'000'000 + messageId : 0;
        e.words.noteMessageId = messageId > 0 ? messageId - 1 : 9000;
        e.words.text = text;
        return e;
    }

    /// <summary>Whether a text of the bot holds a 🎤.</summary>
    /// <param name="s">The text.</param>
    /// <returns>True when it does.</returns>
    bool HasMicrophone(std::wstring_view s) noexcept
    {
        return s.find(L"\U0001F3A4") != std::wstring_view::npos;
    }

    /// <summary>Whether `s` starts with `prefix`.</summary>
    /// <param name="s">The text.</param>
    /// <param name="prefix">The prefix.</param>
    /// <returns>True when it does.</returns>
    bool StartsWith(std::wstring_view s, std::wstring_view prefix) noexcept
    {
        return s.size() >= prefix.size() && s.substr(0, prefix.size()) == prefix;
    }

    /// <summary>A text repeated.</summary>
    /// <param name="piece">The piece.</param>
    /// <param name="times">How often.</param>
    /// <returns>The pieces, joined.</returns>
    std::wstring Times(std::wstring_view piece, int times)
    {
        std::wstring out;
        for (int i = 0; i < times; ++i)
        {
            out.append(piece);
        }
        return out;
    }

    /// <summary>Whether a text holds half a surrogate pair (a cut through an emoji).</summary>
    /// <param name="s">The text.</param>
    /// <returns>True when it does.</returns>
    bool HalfPair(std::wstring_view s) noexcept
    {
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] >= 0xD800 && s[i] <= 0xDBFF)
            {
                if (i + 1 >= s.size() || s[i + 1] < 0xDC00 || s[i + 1] > 0xDFFF)
                {
                    return true;
                }
                ++i;
            }
            else if (s[i] >= 0xDC00 && s[i] <= 0xDFFF)
            {
                return true;
            }
        }
        return false;
    }

    /// <summary>A view's buttons as one line: the labels of a row side by side, " | " between the rows.</summary>
    /// <param name="v">The view.</param>
    /// <returns>The line.</returns>
    std::wstring Labels(const Msg::VoiceTextView& v)
    {
        std::wstring out;
        for (const auto& row : v.rows)
        {
            out += out.empty() ? L"" : L" | ";
            for (size_t i = 0; i < row.size(); ++i)
            {
                out += (i ? L", " : L"") + row[i].label;
            }
        }
        return out;
    }

    /// <summary>The view of one text with the usual look, at a moment.</summary>
    /// <param name="entries">The records.</param>
    /// <param name="index">The text.</param>
    /// <param name="words">/words.</param>
    /// <param name="nowMs">The clock.</param>
    /// <returns>The view.</returns>
    Msg::VoiceTextView ViewOf(const std::vector<Msg::VoiceTextEntry>& entries, size_t index, bool words = false, int64_t nowMs = 1000)
    {
        Msg::VoiceTextLook look;
        look.wordButtons = words;
        return Msg::BuildVoiceTextView(entries, index, look, nowMs);
    }

    /// <summary>Telegram HTML as the app shows it: the tags gone, the entities back. Also how a copy reads.</summary>
    /// <param name="html">The HTML.</param>
    /// <returns>The text.</returns>
    std::wstring Shown(std::wstring_view html)
    {
        static constexpr std::pair<std::wstring_view, wchar_t> kEntities[] = { { L"&lt;", L'<' }, { L"&gt;", L'>' }, { L"&amp;", L'&' }, { L"&quot;", L'"' } };
        std::wstring out;
        for (size_t i = 0; i < html.size(); ++i)
        {
            if (html[i] == L'<')
            {
                i = (std::min)(html.find(L'>', i), html.size());
                continue;
            }
            if (html[i] == L'&')
            {
                bool known = false;
                for (const auto& [entity, c] : kEntities)
                {
                    if (html.substr(i, entity.size()) == entity)
                    {
                        out += c;
                        i += entity.size() - 1;
                        known = true;
                        break;
                    }
                }
                if (known)
                {
                    continue;
                }
            }
            out += html[i];
        }
        return out;
    }

    /// <summary>The editor page's reading of its address, written apart from the header's writer: base64url, then UTF-8.</summary>
    /// <param name="text">The address's last part.</param>
    /// <returns>The words.</returns>
    std::wstring PageReads(std::wstring_view text)
    {
        std::string bytes;
        uint32_t held = 0;
        int bits = 0;
        for (const wchar_t c : text)
        {
            const int v = c >= L'A' && c <= L'Z' ? c - L'A' : c >= L'a' && c <= L'z' ? c - L'a' + 26 : c >= L'0' && c <= L'9' ? c - L'0' + 52 : c == L'-' ? 62 : c == L'_' ? 63 : -1;
            if (v < 0)
            {
                break; // the page stops at the first character that is not one of its own: Telegram adds "&tgWebApp…" behind it
            }
            held = (held << 6) | static_cast<uint32_t>(v);
            bits += 6;
            if (bits >= 8)
            {
                bits -= 8;
                bytes += static_cast<char>((held >> bits) & 0xFF);
            }
        }
        const int size = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>(size), L'\0');
        ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), out.data(), size);
        return out;
    }
}

void TestVoiceTextTopic()
{
    std::wprintf(L"\n== TestVoiceTextTopic (MESSAGING.md 21.66: the voice2text topic - its name, the buttons' data, the words, the records, the route, the state) ==\n");
    using Msg::JoinVoiceText;
    using Msg::NormalizeVoiceTextWords;
    using Msg::ReplaceVoiceTextPart;
    using Msg::VoiceTextBase;
    using Msg::VoiceTextChangeResult;
    using Msg::VoiceTextEntry;
    using Msg::VoiceTextTap;
    using Msg::VoiceTextWords;

    // ---- 1. the topic, and the data of its buttons ----
    CHECK(Msg::kVoiceTextTopicName == L"voice2text", "the topic is named exactly voice2text (together, no spaces: the owner's words)");
    CHECK(Msg::kVoiceTextTopicIconId == L"5382003830487523366" && Msg::kVoiceTextTopicIconEmoji == L"\U0001F3A4",
          "the icon is Telegram's own microphone topic icon (one of the 112 a bot may set)");
    {
        bool known = false;
        for (const uint32_t c : Msg::kTelegramTopicColors)
        {
            known = known || c == Msg::VoiceTextTopicColor();
        }
        CHECK(known, "the creation color is one of the six Telegram takes");
        CHECK(Msg::VoiceTextTopicColor() != Msg::kTelegramTopicColors[0], "the color is not the Search topic's blue (the directory's two chips tell apart)");
    }
    {
        bool good = true;
        std::set<std::wstring_view> seen;
        for (const auto& [tap, data] : Msg::kVoiceTextTapData)
        {
            good = good && StartsWith(data, Msg::kVoiceTextCallbackPrefix) && data.size() > Msg::kVoiceTextCallbackPrefix.size() && data.size() <= 64 && seen.insert(data).second &&
                   Msg::ParseVoiceTextTap(data) == tap && Msg::VoiceTextTapData(tap) == data;
        }
        CHECK(good && seen.size() == 13, "every button has data of its own behind the topic's prefix, within Telegram's 64 bytes, and reads back as itself");
        CHECK(Msg::ParseVoiceTextTap(L"v2t:") == VoiceTextTap::None && Msg::ParseVoiceTextTap(L"v2t:later") == VoiceTextTap::None && Msg::ParseVoiceTextTap(L"") == VoiceTextTap::None &&
                  Msg::VoiceTextTapData(VoiceTextTap::None).empty(),
              "data this build does not know is no tap");
        CHECK(Msg::ParseVoiceTextTap(L"v2t:merge") == VoiceTextTap::Merge, "the Merge button of the messages an earlier build posted still merges");
        bool foreign = false;
        for (const std::wstring_view other : { std::wstring_view{ L"q:" }, Msg::kQueueCallbackPrefix, std::wstring_view{ L"tm:" }, std::wstring_view{ L"dl:" }, std::wstring_view{ L"c:" },
                                               std::wstring_view{ L"t:" }, Msg::kSearchPickPrefix, Msg::kDirectoryFrontCallbackPrefix, Msg::kNewThreadCallbackPrefix, Msg::kDropCallbackSend,
                                               Msg::kDropCallbackForget, Msg::kSearchClearCallbackData })
        {
            foreign = foreign || StartsWith(Msg::kVoiceTextCallbackPrefix, other) || StartsWith(other, Msg::kVoiceTextCallbackPrefix);
        }
        CHECK(!foreign, "no other button family can take these buttons, and these take none of theirs");
    }

    // ---- 2. the merge's text: one new line, nothing more ----
    CHECK(JoinVoiceText(L"Let's move the deploy to Thursday.", L"And tell Dana the build is ready.") == L"Let's move the deploy to Thursday.\nAnd tell Dana the build is ready.",
          "two texts join with ONE line break: the second starts its own row");
    CHECK(JoinVoiceText(L"first\n", L"second") == L"first\nsecond" && JoinVoiceText(L"first\r\n\r\n", L"second") == L"first\nsecond",
          "a first text ending in line breaks never makes an empty line between the two");
    CHECK(JoinVoiceText(L"first  ", L"  \n second") == L"first\nsecond", "white space at the seam goes (no row ends in spaces, none starts with them)");
    CHECK(JoinVoiceText(L"one\n\ncaption", L"two\nthree") == L"one\n\ncaption\ntwo\nthree", "line breaks INSIDE either text stay as they were");
    CHECK(JoinVoiceText(L"", L"second") == L"second" && JoinVoiceText(L"first", L"") == L"first" && JoinVoiceText(L" \n", L"\t") == L"",
          "an empty side gives the other side alone, with no stray line break");
    CHECK(JoinVoiceText(L"caf\x00E9\x00A0", L"\x3000ok") == L"caf\x00E9\nok", "the no-break and ideographic spaces count as seam space too");

    // ---- 3. new words for a text ----
    CHECK(NormalizeVoiceTextWords(L" \n two  words\t\r\nnext\rlast\n ") == L"two  words\t\nnext\nlast" && NormalizeVoiceTextWords(L" \r\n\t").empty() && NormalizeVoiceTextWords(L"").empty(),
          "words are kept as they came but for the white space around them, and every line break is one");
    CHECK(VoiceTextBase(L"Move it to Thursday & tell Dana.") == 5621078, "an edit's base is what a second implementation computes");
    {
        std::set<uint32_t> bases;
        bool inRange = true;
        for (int i = 0; i < 3000; ++i)
        {
            const uint32_t b = VoiceTextBase(L"text number " + std::to_wstring(i));
            inRange = inRange && b != 0 && b <= 0xFFFFFF;
            bases.insert(b);
        }
        CHECK(inRange && bases.size() >= 2998, "a base is 24 bits, never 0, and tells texts apart");
    }
    {
        const std::wstring merged = L"alpha one\nbeta two\nbeta three\ngamma";
        CHECK(ReplaceVoiceTextPart(L"alpha", VoiceTextBase(L"alpha"), L"ALPHA") == L"ALPHA", "an edit of a text replaces it");
        CHECK(ReplaceVoiceTextPart(merged, VoiceTextBase(L"beta two\nbeta three"), L"BETA") == L"alpha one\nBETA\ngamma" &&
                  ReplaceVoiceTextPart(merged, VoiceTextBase(L"alpha one"), L"A\nB") == L"A\nB\nbeta two\nbeta three\ngamma" &&
                  ReplaceVoiceTextPart(merged, VoiceTextBase(L"gamma"), L"G") == L"alpha one\nbeta two\nbeta three\nG",
              "an edit begun before a merge replaces its own lines of the merged text and nothing else");
        CHECK(!ReplaceVoiceTextPart(merged, VoiceTextBase(L"beta"), L"x") && !ReplaceVoiceTextPart(L"other", VoiceTextBase(L"alpha"), L"x"), "words that are not there any more are not guessed at");
        CHECK(!ReplaceVoiceTextPart(Times(L"line\n", 250) + L"alpha", VoiceTextBase(L"alpha"), L"x") &&
                  ReplaceVoiceTextPart(Times(L"line\n", 250) + L"alpha", VoiceTextBase(Times(L"line\n", 250) + L"alpha"), L"x") == L"x",
              "a text of very many lines is replaced whole or not at all");
    }
    {
        VoiceTextWords w;
        w.text = L"old words";
        w.sentMs = 5;
        const uint32_t base = VoiceTextBase(w.text);
        CHECK(Msg::ChangeVoiceTextWords(w, base, L" new words\r\n") == VoiceTextChangeResult::Changed && w.text == L"new words" && w.other == L"old words" && !w.otherIsNewer &&
                  w.sentMs == 0 && w.unseen,
              "a change keeps the old words for an undo, forgets that the text was sent, and counts as not in the chat yet");
        CHECK(Msg::ChangeVoiceTextWords(w, base, L"late") == VoiceTextChangeResult::MovedOn && w.text == L"new words" && w.other == L"old words",
              "a second edit begun from the old words does not wipe out the first");
        CHECK(Msg::ChangeVoiceTextWords(w, VoiceTextBase(L"new words"), L"new words ") == VoiceTextChangeResult::Same &&
                  Msg::ChangeVoiceTextWords(w, VoiceTextBase(L"new words"), L" \n") == VoiceTextChangeResult::Empty && w.other == L"old words",
              "the same words, or none, change nothing (a text is deleted with its button)");
        w.sentMs = 7;
        CHECK(Msg::UndoVoiceTextWords(w) && w.text == L"old words" && w.other == L"new words" && w.otherIsNewer && w.sentMs == 0, "an undo brings the old words back and keeps the change");
        CHECK(Msg::UndoVoiceTextWords(w) && w.text == L"new words" && w.other == L"old words" && !w.otherIsNewer, "and a second one brings the change back");
        VoiceTextWords fresh;
        fresh.text = L"never changed";
        CHECK(!Msg::UndoVoiceTextWords(fresh) && fresh.text == L"never changed", "a text that was never changed has nothing to undo");
    }
    {
        // A message typed in the topic.
        using Msg::TypedVoiceTextWords;
        CHECK(TypedVoiceTextWords(L"Book the room.") == L"Book the room." && TypedVoiceTextWords(L" two  words\r\nnext \n") == L"two  words\nnext", "typed words are a text as they are, but for the white space around them");
        CHECK(TypedVoiceTextWords(L"\U0001F3A4 Book it") == L"Book it" && TypedVoiceTextWords(L"\U0001F3A4Book it") == L"Book it" && TypedVoiceTextWords(L" \n\U0001F3A4\n\n Book it") == L"Book it",
              "a microphone at their start goes, and the white space on either side of it");
        CHECK(TypedVoiceTextWords(L"\U0001F399\xFE0F Book it") == L"Book it" && TypedVoiceTextWords(L"\U0001F399 Book it") == L"Book it" &&
                  TypedVoiceTextWords(L"\U0001F399\xFE0E\U0001F3A4 \U0001F3A4Book it") == L"Book it",
              "the studio microphone too, with or without the character that only says how it is drawn, and several of them");
        CHECK(TypedVoiceTextWords(L"Say \U0001F3A4 twice \U0001F3A4") == L"Say \U0001F3A4 twice \U0001F3A4" && TypedVoiceTextWords(L"\U0001F3A5 a film") == L"\U0001F3A5 a film",
              "one further in is the owner's word, and so is any other picture");
        CHECK(TypedVoiceTextWords(L"\U0001F3A4").empty() && TypedVoiceTextWords(L" \U0001F3A4 \U0001F399\xFE0F\n").empty() && TypedVoiceTextWords(L"").empty(), "microphones alone say nothing");
    }
    {
        // A typed reply: its words go to the end of the text, as a merge would put them there.
        VoiceTextWords w;
        w.text = L"Move the deploy.";
        w.sentMs = 5;
        const uint32_t base = VoiceTextBase(w.text);
        CHECK(Msg::AppendVoiceTextWords(w, L" \n tell Dana\r\ntoday ") == VoiceTextChangeResult::Changed && w.text == L"Move the deploy.\ntell Dana\ntoday" && w.other == L"Move the deploy." &&
                  !w.otherIsNewer && w.sentMs == 0 && w.unseen,
              "added words stand on ONE new line, and are a change like any other: with an undo, never sent, not in the chat yet");
        CHECK(Msg::UndoVoiceTextWords(w) && w.text == L"Move the deploy." && Msg::UndoVoiceTextWords(w) && w.text == L"Move the deploy.\ntell Dana\ntoday", "an undo takes them out, a second one brings them back");
        CHECK(Msg::ChangeVoiceTextWords(w, base, L"Move it.") == VoiceTextChangeResult::Changed && w.text == L"Move it.\ntell Dana\ntoday", "an edit begun before they came changes its own words and keeps the added ones");
        const std::wstring text = w.text;
        const std::wstring other = w.other;
        CHECK(Msg::AppendVoiceTextWords(w, L" \r\n\t") == VoiceTextChangeResult::Empty && Msg::AppendVoiceTextWords(w, std::wstring(Msg::kVoiceTextMergedMaxChars, L'x')) == VoiceTextChangeResult::TooLong &&
                  w.text == text && w.other == other,
              "no words, and more than a merge may make, change nothing");
        w.text = std::wstring(Msg::kVoiceTextMergedMaxChars - 2, L'x');
        CHECK(Msg::AppendVoiceTextWords(w, L"yz") == VoiceTextChangeResult::TooLong && Msg::AppendVoiceTextWords(w, L"y") == VoiceTextChangeResult::Changed && w.text.size() == Msg::kVoiceTextMergedMaxChars,
              "the limit is the merge's, to the character");
    }
    {
        // Files linked to a text (21.69).
        const Msg::DropFile pdf{ 40, L"fa", L"ua", L"a.pdf", L"C:\\Temp\\agentmaster\\3f2a\\40-a.pdf", true };
        const Msg::DropFile photo{ 41, L"fb", L"ub", L"", L"C:\\Temp\\agentmaster\\3f2a\\41.jpg", false };
        VoiceTextWords w;
        w.text = L"the invoice";
        w.sentMs = 5;
        w.sentThreadId = 9;
        w.sentMessageId = 10;
        CHECK(Msg::LinkVoiceTextFiles(w, { pdf, photo }, L"") == VoiceTextChangeResult::Changed && w.files.size() == 2 && w.text == L"the invoice" && w.sentMs == 0 && w.sentThreadId == 0 && w.sentMessageId == 0 && w.other.empty(),
              "linking changes no word, and the text was never sent with these files");
        CHECK(Msg::LinkVoiceTextFiles(w, {}, L"and this") == VoiceTextChangeResult::Changed && w.text == L"the invoice\nand this" && w.other == L"the invoice", "a caption alone is added like any typed reply's words");
        w.sentMs = 7;
        CHECK(Msg::LinkVoiceTextFiles(w, {}, L"") == VoiceTextChangeResult::Changed && w.sentMs == 7, "with no file and no word, the text is what was sent still");
        CHECK(Msg::LinkVoiceTextFiles(w, std::vector<Msg::DropFile>(Msg::kVoiceTextFilesMax, pdf), L"more") == VoiceTextChangeResult::TooManyFiles && w.files.size() == 2 && w.text == L"the invoice\nand this",
              "more files than a text takes: nothing changes, not even the words");
        CHECK(Msg::LinkVoiceTextFiles(w, { pdf }, std::wstring(Msg::kVoiceTextMergedMaxChars, L'x')) == VoiceTextChangeResult::TooLong && w.files.size() == 2, "nor when the caption is too long to add");
        CHECK(Msg::LinkVoiceTextFiles(w, { pdf }, L"edited", VoiceTextBase(L"the invoice")) == VoiceTextChangeResult::MovedOn && w.files.size() == 2, "nor when an edit's words are no longer there");

        auto off = Msg::UnlinkVoiceTextFile(w, 40);
        CHECK(off && off->name == L"a.pdf" && w.files.size() == 1 && w.files[0].eyes && !off->eyes, "a cross takes one file; the next of its album takes over the mark");
        CHECK(!Msg::UnlinkVoiceTextFile(w, 40) && !Msg::UnlinkVoiceTextFile(w, 0), "a file that is not there");
        off = Msg::UnlinkVoiceTextFile(w, 41);
        CHECK(off && off->eyes && w.files.empty(), "the last one's mark comes off");

        std::vector<VoiceTextEntry> two{ Entry(10, L"alpha"), Entry(20, L"beta") };
        Msg::LinkVoiceTextFiles(two[1].words, { pdf }, L"");
        CHECK(Msg::FindVoiceTextEntryByNote(two, 40) == 1 && Msg::FindVoiceTextEntryByNote(two, 41) == std::wstring::npos, "a reply to a linked file is about its text");
        const auto plan = Msg::PlanVoiceTextMerge(two, 20);
        CHECK(plan.verdict == Msg::VoiceTextNeighborVerdict::Go, "the two merge");
        Msg::MergeVoiceTextWords(two[0], two[1], plan.merged);
        CHECK(two[0].words.files.size() == 1 && two[0].words.files[0].messageId == 40, "a merge takes the files along");
        std::vector<VoiceTextEntry> full{ Entry(10, L"alpha"), Entry(20, L"beta") };
        full[0].words.files.assign(Msg::kVoiceTextFilesMax, pdf);
        full[1].words.files.push_back(photo);
        CHECK(Msg::PlanVoiceTextMerge(full, 20).verdict == Msg::VoiceTextNeighborVerdict::TooManyFiles && !Msg::VoiceTextMergeToast(Msg::VoiceTextNeighborVerdict::TooManyFiles).empty(), "and is refused when they are too many");

        two[0].words.sentMs = 5;
        two[0].words.sentThreadId = 9;
        two[0].words.sentMessageId = 10;
        const json::Value saved = Msg::VoiceTextEntriesToJson({ two[0] });
        const auto read = Msg::VoiceTextEntriesFromJson(&saved);
        CHECK(read.size() == 1 && read[0].words.files.size() == 1 && read[0].words.files[0].path == pdf.path && read[0].words.files[0].eyes && read[0].words.sentThreadId == 9 && read[0].words.sentMessageId == 10,
              "the files and the sent prompt's address come back from the saved state");

        CHECK(Msg::VoiceTextUnlinkData(40) == L"v2t:unlink:40" && Msg::ParseVoiceTextUnlink(L"v2t:unlink:40") == 40 && Msg::ParseVoiceTextUnlink(L"v2t:unlink:x") == 0 &&
                  Msg::ParseVoiceTextUnlink(L"v2t:up") == 0 && Msg::ParseVoiceTextTap(L"v2t:files") == Msg::VoiceTextTap::Files && Msg::ParseVoiceTextTap(L"v2t:unlink:40") == Msg::VoiceTextTap::None,
              "a cross names its file by message, and no tap of the other buttons reads as one");

        std::vector<VoiceTextEntry> shown{ Entry(10, L"alpha") };
        shown[0].words.files = { pdf, photo };
        const auto view = ViewOf(shown, 0);
        CHECK(view.html == L"<code>alpha</code>" && !view.rows.empty() && view.rows[0].size() == 1 && view.rows[0][0].label == L"\U0001F4CE 2 files" && view.rows[0][0].data == L"v2t:files",
              "the words hold nothing but words; a row under them says what goes with them");
        shown[0].ask = Msg::VoiceTextAsk::Files;
        shown[0].askUntilMs = 5000;
        const auto list = ViewOf(shown, 0);
        CHECK(list.rows.size() == 3 && list.rows[0][0].label == L"\x2716 1. a.pdf" && list.rows[0][0].data == L"v2t:unlink:40" && list.rows[1][0].label == L"\x2716 2. photo" && list.rows[2][0].data == L"v2t:keep",
              "the list: a cross a file, and back");
    }

    // ---- 4. the records ----
    std::vector<VoiceTextEntry> entries{ Entry(10, L"alpha"), Entry(20, L"beta"), Entry(30, L"gamma") };
    {
        std::vector<VoiceTextEntry> saved = entries;
        saved[0].shown = 0xFFFFFFFF;
        saved[1].busy = true;
        saved[1].shown = 77;
        saved[1].queued = 88; // its edit is on its way
        saved[1].words.other = L"before";
        saved[1].words.otherIsNewer = true;
        saved[1].words.mergedNotes = { 5, 6 };
        saved[2].words.sentMs = 1'700'000'000'123;
        saved[2].ask = Msg::VoiceTextAsk::Delete;
        saved[2].askUntilMs = 99;
        saved.push_back(Entry(0, L"not posted yet"));
        saved[3].posting = true;
        saved[3].words.unseen = true;
        const json::Value arr = Msg::VoiceTextEntriesToJson(saved);
        const auto back = Msg::VoiceTextEntriesFromJson(&arr);
        bool same = back.size() == 4;
        for (size_t i = 0; same && i < back.size(); ++i)
        {
            const auto& a = back[i];
            const auto& b = saved[i];
            same = a.messageId == b.messageId && a.postedMs == b.postedMs && a.words.noteMessageId == b.words.noteMessageId && a.words.mergedNotes == b.words.mergedNotes &&
                   a.words.text == b.words.text && a.words.other == b.words.other && a.words.otherIsNewer == b.words.otherIsNewer && a.words.sentMs == b.words.sentMs &&
                   a.words.unseen == b.words.unseen && !a.busy && !a.posting && a.queued == 0 && a.ask == Msg::VoiceTextAsk::None;
        }
        CHECK(same, "the records come back field for field, one that is not posted yet included; what only waited for Telegram does not");
        CHECK(back.size() == 4 && back[0].shown == 0xFFFFFFFF && back[1].shown == 0, "what a message shows comes back too, but not when an edit was on its way: that message is edited again");
        CHECK(Msg::VoiceTextEntriesFromJson(nullptr).empty(), "a file without records reads as none");
    }
    {
        // What production's build wrote (the merge button's flag, the look's flags): kept, with a look to bring up to date.
        const auto old = json::Parse(LR"([{"messageId":10,"noteMessageId":9,"text":"alpha","mergeButton":false,"whole":true,"postedMs":5},
                                          {"messageId":20,"noteMessageId":19,"text":"beta","mergeButton":true,"whole":true,"plain":true,"postedMs":6},
                                          {"messageId":30,"noteMessageId":29,"text":"a very long one","mergeButton":true,"whole":false,"postedMs":7},
                                          "not an object",{"text":"no message and no note"},{"messageId":40,"noteMessageId":39,"text":""}])");
        const auto back = Msg::VoiceTextEntriesFromJson(old ? &*old : nullptr);
        CHECK(back.size() == 2 && back[0].messageId == 10 && back[0].words.text == L"alpha" && back[0].words.noteMessageId == 9 && back[0].shown == 0 && back[1].messageId == 20 && back[1].shown == 0,
              "an earlier build's texts are kept, each to be edited once to today's look; the ones that build spread over several messages are left alone");
        auto many = json::Value::MkArr();
        for (int i = 1; i <= static_cast<int>(Msg::kVoiceTextEntriesMax) + 5; ++i)
        {
            auto o = json::Value::MkObj();
            o.Set(L"messageId", json::Value::MkNum(i));
            o.Set(L"text", json::Value::MkStr(std::to_wstring(i)));
            many.Push(std::move(o));
        }
        const auto capped = Msg::VoiceTextEntriesFromJson(&many);
        CHECK(capped.size() == Msg::kVoiceTextEntriesMax && capped.front().messageId == 6 && capped.back().messageId == static_cast<int64_t>(Msg::kVoiceTextEntriesMax) + 5,
              "reading keeps the NEWEST kVoiceTextEntriesMax, in order");
    }
    {
        std::vector<VoiceTextEntry> list;
        for (int i = 1; i <= static_cast<int>(Msg::kVoiceTextEntriesMax); ++i)
        {
            Msg::AppendVoiceTextEntry(list, Entry(i, L"x"));
        }
        Msg::AppendVoiceTextEntry(list, Entry(1000, L"newest"));
        CHECK(list.size() == Msg::kVoiceTextEntriesMax && list.front().messageId == 2 && list.back().messageId == 1000, "a new text goes last and the oldest is forgotten past the cap");
        list.front().busy = true;
        Msg::AppendVoiceTextEntry(list, Entry(1001, L"newer"));
        CHECK(list.size() == Msg::kVoiceTextEntriesMax + 1 && list.front().messageId == 2, "one that a step is under way with is never forgotten: the list stays over the cap meanwhile");
        list.front().busy = false;
        list.front().words.unseen = true;
        Msg::AppendVoiceTextEntry(list, Entry(1002, L"newer still"));
        CHECK(list.front().messageId == 2, "nor one whose words are not in the chat yet");
        CHECK(Msg::FindVoiceTextEntry(list, 1002) == list.size() - 1 && Msg::FindVoiceTextEntry(list, 0) == std::wstring::npos && Msg::FindVoiceTextEntry(list, 5000) == std::wstring::npos,
              "a text is found by its message; 0 and unknown ids find nothing");
        list[3].words.mergedNotes = { 7777 };
        CHECK(Msg::FindVoiceTextEntryByNote(list, 1001) == list.size() - 1 && Msg::FindVoiceTextEntryByNote(list, 7777) == 3 && Msg::FindVoiceTextEntryByNote(list, 0) == std::wstring::npos,
              "and by its note, one that was merged into it included");
    }
    {
        std::vector<VoiceTextEntry> list = entries;
        list.push_back(Entry(0, L"not posted yet"));
        list[0].queued = 5;
        list[0].shown = 4;
        list[1].busy = true;
        list[1].shown = 6;
        list[2].unfoldUntilMs = 9;
        list[3].posting = true;
        std::vector<Msg::VoiceTextLeaving> leaving{ { 50, 49, 1000, Msg::VoiceTextLeft::Moved, 5, true }, { 60, 59, 2000, Msg::VoiceTextLeft::Deleted, 6, false } };
        Msg::ForgetVoiceTextSteps(list, leaving);
        CHECK(list[0].queued == 0 && list[0].shown == 0 && list[1].shown == 6 && !list[1].busy && list[2].unfoldUntilMs == 0 && !list[3].posting,
              "a new run waits for nothing of the last one, and does not trust a message whose edit was cut off");
        CHECK(leaving.size() == 2 && !leaving[0].asked && leaving[0].sinceMs == 0 && leaving[1].sinceMs == 0, "and it asks again for the messages that were to leave");
        Msg::ForgetPostedVoiceTexts(list);
        CHECK(list.size() == 1 && list[0].words.text == L"not posted yet", "a topic that is gone takes its messages' texts along, but not one that was never posted");
    }

    {
        using Msg::VoiceTextLeft;
        const std::vector<Msg::VoiceTextLeaving> leaving{ { 50, 49, 1000, VoiceTextLeft::Moved, 5, true }, { 60, 59, 0, VoiceTextLeft::Merged, 6, false }, { 70, 69, 2000, VoiceTextLeft::Deleted, 7, true } };
        const json::Value arr = Msg::VoiceTextLeavingToJson(leaving);
        const auto back = Msg::VoiceTextLeavingFromJson(&arr);
        bool same = back.size() == 3;
        for (size_t i = 0; same && i < 3; ++i)
        {
            same = back[i].messageId == leaving[i].messageId && back[i].noteMessageId == leaving[i].noteMessageId && back[i].postedMs == leaving[i].postedMs && back[i].why == leaving[i].why &&
                   !back[i].asked && back[i].sinceMs == 0;
        }
        CHECK(same, "the messages that are to leave come back too, each with its reason; what was asked of Telegram does not");
        const auto odd = json::Parse(LR"([{"messageId":5,"why":"a reason of a newer build"},{"why":"moved"},"not an object"])");
        const auto read = Msg::VoiceTextLeavingFromJson(odd ? &*odd : nullptr);
        CHECK(read.size() == 1 && read[0].messageId == 5 && read[0].why == VoiceTextLeft::Moved && Msg::VoiceTextLeavingFromJson(nullptr).empty(),
              "what names no message is skipped, and a reason this build does not know reads as a move");
    }

    // ---- 5. the route of the topic's thread ----
    {
        using Msg::DecideVoiceNoteRoute;
        using Msg::VoiceNoteRoute;
        constexpr int64_t kSearch = 5;
        constexpr int64_t kText = 7;
        constexpr int64_t kOther = 37860;
        CHECK(DecideVoiceNoteRoute(false, false, kText, kSearch, false, kText) == VoiceNoteRoute::TranscribeForText, "a note in the voice2text topic is transcribed and posted back as text");
        CHECK(DecideVoiceNoteRoute(false, false, kText, kSearch, true, kText) == VoiceNoteRoute::TranscribeForText, "the voice2text topic is read before the orphan mark, like Search");
        CHECK(DecideVoiceNoteRoute(false, false, kOther, kSearch, false, kText) == VoiceNoteRoute::HoldForNewThread, "any other thread no session owns still holds its note for a new session");
        CHECK(DecideVoiceNoteRoute(false, false, kSearch, kSearch, false, kText) == VoiceNoteRoute::TranscribeForSearch, "the Search topic still searches");
        CHECK(DecideVoiceNoteRoute(false, false, 0, kSearch, false, 0) == VoiceNoteRoute::RefuseMainView &&
                  DecideVoiceNoteRoute(false, false, kOther, kSearch, false, 0) == VoiceNoteRoute::HoldForNewThread,
              "with no voice2text topic (0), the main view refuses and a new thread holds, as before");
        CHECK(DecideVoiceNoteRoute(true, false, kText, kSearch, false, kText) == VoiceNoteRoute::Transcribe, "a session's topic is a session's first");
        CHECK(DecideVoiceNoteRoute(false, false, kOther, kSearch, false) == VoiceNoteRoute::HoldForNewThread, "the five-argument call reads as before (no voice2text topic)");
        CHECK(Msg::VoiceNoteRouteRefusalText(VoiceNoteRoute::TranscribeForText).empty(), "the voice2text route takes the note: no refusal");
        const std::wstring mainView = Msg::VoiceNoteRouteRefusalText(VoiceNoteRoute::RefuseMainView);
        CHECK(mainView.find(L"voice2text") != std::wstring::npos && mainView.find(L"Search") != std::wstring::npos && mainView.find(L"new thread") != std::wstring::npos &&
                  mainView.find_first_of(L"<>&") == std::wstring::npos,
              "the main view's answer names the voice2text topic among the places a note is read (plain text, no markup)");
    }

    // ---- 6. the state round trip ----
    {
        Msg::MessagingState s;
        s.voiceTextThreadId = 4242;
        s.voiceTextEntries = entries;
        s.voiceTextWordButtons = true;
        s.voiceTextSheetMessageId = 55;
        s.voiceTextSheetPostedMs = 1'700'000'000'000;
        s.voiceTextLeaving = { { 50, 49, 1000, Msg::VoiceTextLeft::Merged } };
        const json::Value doc = Msg::StateToJson(s);
        const auto back = Msg::StateFromJson(doc);
        CHECK(back && back->voiceTextThreadId == 4242 && back->voiceTextEntries.size() == 3 && back->voiceTextEntries[1].words.text == L"beta" && back->voiceTextWordButtons &&
                  back->voiceTextSheetMessageId == 55 && back->voiceTextSheetPostedMs == 1'700'000'000'000 && back->voiceTextLeaving.size() == 1 && back->voiceTextLeaving[0].messageId == 50,
              "the topic, its texts, the messages that are to leave it, the buttons' look and the editor's button survive a save and a load");
        const json::Value emptyDoc = Msg::StateToJson(Msg::MessagingState{});
        CHECK(emptyDoc.Find(L"voiceTextEntries") == nullptr && emptyDoc.Find(L"voiceTextLeaving") == nullptr && emptyDoc.Find(L"voiceTextWordButtons") == nullptr &&
                  emptyDoc.Find(L"voiceTextSheetMessageId") == nullptr && emptyDoc.I64At(L"voiceTextThreadId", -1) == 0,
              "with no topic, the id is 0 and nothing else is written");
        const auto withThread = [&doc](double thread) {
            json::Value copy = doc;
            for (auto& m : copy.members)
            {
                if (m.first == L"voiceTextThreadId")
                {
                    m.second = json::Value::MkNum(thread);
                }
            }
            return Msg::StateFromJson(copy);
        };
        CHECK(withThread(0) && withThread(0)->voiceTextEntries.empty() && withThread(0)->voiceTextLeaving.empty() && withThread(0)->voiceTextSheetMessageId == 0 && withThread(-3)->voiceTextThreadId == 0,
              "what names messages of no topic is not kept, and a negative thread (a damaged file) reads as no topic, so the tick makes one");
        s.voiceTextThreadId = 0;
        s.voiceTextEntries.push_back(Entry(0, L"not posted yet"));
        const auto waiting = Msg::StateFromJson(Msg::StateToJson(s));
        CHECK(waiting && waiting->voiceTextEntries.size() == 1 && waiting->voiceTextEntries[0].words.text == L"not posted yet", "a text without a message waits for the topic made next");
        CHECK(Msg::StateFromJson(json::Value::MkObj())->voiceTextThreadId == 0 && !Msg::StateFromJson(json::Value::MkObj())->voiceTextWordButtons,
              "a state file written before all this has no voice2text topic yet, and icons on the buttons");
    }
}

void TestVoiceTextLook()
{
    std::wprintf(L"\n== TestVoiceTextLook (MESSAGING.md 21.66.8: what a text's message shows - the short form, the buttons, the plans, the edits' addresses, every text) ==\n");
    using Msg::ShortVoiceText;
    using Msg::VoiceTextAsk;
    using Msg::VoiceTextEntry;
    using Msg::VoiceTextNeighborVerdict;

    // ---- 1. the short form (every expected string comes from a second implementation of the owner's rule) ----
    const std::wstring longText =
        L"I want to write a longer prompt in pieces. First I say the main idea, then I remember a detail and say it in a second note, and then I notice that the detail "
        L"belongs before the main idea. So I move it up, merge the two, fix one word that was heard wrong, and only then copy the whole thing or send it to a new session. "
        L"The copy has to take all of it, because I paste it into other places too.";
    CHECK(ShortVoiceText(longText) ==
              L"I want to write a longer prompt in pieces. First I say the main idea, then I remember a detail and say it in a second note, and then I notice that the detail "
              L"belongs before the\n...\nThe copy has to take all of it, because I paste it into other places too.",
          "a long text shows its start, a line with three dots, and its last sentence, cut between two words");
    CHECK(ShortVoiceText(Times(L"word ", 60) + L"end of it. Check the tests. Then tell me.") == Times(L"word ", 43) + L"word\n...\nCheck the tests. Then tell me.",
          "two short sentences at the end are both shown");
    CHECK(ShortVoiceText(Times(L"first note ", 30) + L"goes on\nand the second note comes last") == Times(L"first note ", 19) + L"first note\n...\nand the second note comes last",
          "a merged note starts a sentence of its own");
    CHECK(ShortVoiceText(Times(L"word ", 60) + L"and v1.2 of file.cpp stays as it is") == Times(L"word ", 25) + L"word\n...\n" + Times(L"word ", 17) + L"and v1.2 of file.cpp stays as it is",
          "a point inside a version or a file name ends no sentence; a text without an end mark shows its last 120 characters, from a word on");
    CHECK(ShortVoiceText(Times(L"word ", 60) + L"he said \"it is done.\" Then he left (at last.) And now this") == Times(L"word ", 42) + L"word\n...\nThen he left (at last.) And now this",
          "a closing quote or bracket belongs to its sentence");
    {
        const std::wstring exactly(Msg::kVoiceTextCopyButtonMaxChars, L'a');
        CHECK(ShortVoiceText(exactly) == exactly && ShortVoiceText(exactly + L"a").size() <= 256 && ShortVoiceText(exactly + L"a").find(L"\n...\n") != std::wstring::npos && ShortVoiceText(L"").empty(),
              "256 characters are shown whole, 257 are not");
        std::wstring emoji;
        for (int i = 0; i < 400; ++i)
        {
            emoji += L"\U0001F600";
        }
        CHECK(!HalfPair(ShortVoiceText(emoji)) && !HalfPair(ShortVoiceText(L"x" + emoji)), "no emoji is cut in half");

        // Any text: the short form is a start of it, the dots, and an end of it, within the limit.
        std::mt19937 rng{ 20261224 };
        const std::wstring_view pieces[] = { L"word", L"another", L" ", L" ", L" ", L". ", L"? ", L"!\n", L"\n", L"\n\n", L"\x05E9\x05DC\x05D5\x05DD ", L"\U0001F680", L"aVeryLongTokenWithoutAnySpaceInItAtAllReally", L"3.14 ", L"\x2026 ", L"\") " };
        bool good = true;
        for (int round = 0; good && round < 3000; ++round)
        {
            std::wstring text = L"start";
            const size_t size = 240 + rng() % 900;
            while (text.size() < size)
            {
                text.append(pieces[rng() % std::size(pieces)]);
            }
            text = Msg::NormalizeVoiceTextWords(text + L" end");
            const std::wstring got = ShortVoiceText(text);
            if (text.size() <= 256)
            {
                good = got == text;
                continue;
            }
            const size_t gap = got.rfind(L"\n...\n");
            good = gap != std::wstring::npos && gap > 0 && got.size() <= 256 && got.size() >= 120 && StartsWith(text, got.substr(0, gap)) && gap + 5 < got.size() &&
                   text.size() >= got.size() - gap - 5 && text.substr(text.size() - (got.size() - gap - 5)) == got.substr(gap + 5) && !HalfPair(got);
        }
        CHECK(good, "3,000 random texts: a start, the dots, an end, never over 256 characters, no pair cut");
    }

    // ---- 2. the words of a message ----
    std::vector<VoiceTextEntry> entries{ Entry(101, L"Move it to Thursday & tell Dana."), Entry(103, longText), Entry(105, L"<b>\"third\"</b>") };
    CHECK(ViewOf(entries, 0).html == L"<code>Move it to Thursday &amp; tell Dana.</code>" && ViewOf(entries, 2).html == L"<code>&lt;b&gt;\"third\"&lt;/b&gt;</code>",
          "a short text's message is its words in typewriter letters and nothing else: one tap copies them all");
    CHECK(ViewOf(entries, 1).html == Msg::TgEscapeHtml(ShortVoiceText(longText)) && ViewOf(entries, 1).html.find(L"<code>") == std::wstring::npos,
          "a long one shows its short form, not in typewriter letters: a tap would copy the short form");
    {
        auto open = entries;
        open[1].unfoldUntilMs = 2000;
        CHECK(ViewOf(open, 1, false, 1999).html == L"<code>" + longText + L"</code>" && ViewOf(open, 1, false, 2000).html == ViewOf(entries, 1).html, "after the copy button it shows whole, for its time");
        open[1].words.text = std::wstring(5000, L'a');
        CHECK(ViewOf(open, 1, false, 1000).html == Msg::TgEscapeHtml(ShortVoiceText(open[1].words.text)), "a text no single message holds stays short: it is copied from messages of its own");
        std::wstring many;
        while (many.size() < 9000)
        {
            many += L"spoken & words ";
        }
        many = Msg::NormalizeVoiceTextWords(many);
        std::wstring together;
        bool fits = true;
        const auto pages = Msg::VoiceTextCopyPages(many);
        for (const auto& page : pages)
        {
            fits = fits && page.size() <= Msg::kTelegramMessageMaxChars && StartsWith(page, L"<code>") && page.size() > 13 && page.substr(page.size() - 7) == L"</code>";
            together += Shown(page);
        }
        CHECK(pages.size() >= 3 && fits && together == many, "those messages hold every character of it, once, each copied by one tap");
        CHECK(Msg::VoiceTextCopyPages(L"short") == std::vector<std::wstring>{ L"<code>short</code>" }, "a text that fits one message is one");
    }

    // ---- 3. the buttons ----
    CHECK(Labels(ViewOf(entries, 0)) == L"\x2B07\xFE0F, \U0001F4CB, \x270F\xFE0F, \U0001F4DD, \U0001F680, \x274C", "the top text has no up and no merge (the owner's rule)");
    CHECK(Labels(ViewOf(entries, 1)) == L"\x2B06\xFE0F, \x2B07\xFE0F, \U0001F517, \U0001F4CB, \x270F\xFE0F, \U0001F4DD, \U0001F680, \x274C", "a text between two others has all eight, in one row");
    CHECK(Labels(ViewOf(entries, 2)) == L"\x2B06\xFE0F, \U0001F517, \U0001F4CB, \x270F\xFE0F, \U0001F4DD, \U0001F680, \x274C", "the bottom one has no down");
    CHECK(Labels(ViewOf({ entries[0] }, 0)) == L"\U0001F4CB, \x270F\xFE0F, \U0001F4DD, \U0001F680, \x274C", "a text alone has neither");
    CHECK(Labels(ViewOf(entries, 1, true)) ==
              L"\x2B06\xFE0F Up, \x2B07\xFE0F Down, \U0001F517 Merge \x2191 | \U0001F4CB Copy, \x270F\xFE0F Edit, \U0001F4DD Editor | \U0001F680 Send, \x274C Delete",
          "/words puts a word beside every sign, in three rows");
    CHECK(Labels(ViewOf({ entries[0] }, 0, true)) == L"\U0001F4CB Copy, \x270F\xFE0F Edit, \U0001F4DD Editor | \U0001F680 Send, \x274C Delete", "with no empty row for a text alone");
    {
        const auto v = ViewOf(entries, 0);
        CHECK(v.rows[0][1].kind == Msg::VoiceTextButtonKind::CopyText && v.rows[0][1].data == entries[0].words.text, "a short text's copy button copies all of it, in the app itself");
        CHECK(ViewOf(entries, 1).rows[0][3].kind == Msg::VoiceTextButtonKind::Callback && ViewOf(entries, 1).rows[0][3].data == L"v2t:copy", "a long one's asks the bot, which shows it whole");
        CHECK(v.rows[0][2].kind == Msg::VoiceTextButtonKind::InputBox && v.rows[0][2].data == Msg::VoiceTextBoxText(entries[0].words), "the pencil puts the marked words into the input box");
        CHECK(v.rows[0][4].style == L"success" && v.rows[0][5].style.empty(), "the rocket is green");
        auto big = entries;
        big[0].words.text = std::wstring(Msg::kVoiceTextBoxMaxChars, L'a');
        CHECK(ViewOf(big, 0).rows[0][2].kind == Msg::VoiceTextButtonKind::InputBox, "4,000 characters still go into the input box");
        big[0].words.text += L'a';
        CHECK(ViewOf(big, 0).rows[0][2].kind == Msg::VoiceTextButtonKind::Callback && ViewOf(big, 0).rows[0][2].data == L"v2t:box", "a longer text could come back in two halves: its pencil only explains");
        Msg::VoiceTextLook inlineOn;
        inlineOn.inputBox = false;
        CHECK(Msg::BuildVoiceTextView(entries, 0, inlineOn, 1000).rows[0][2].data == L"v2t:box", "with the bot's inline mode on, every pencil only explains");

        auto state = entries;
        state[1].words.sentMs = 5;
        CHECK(Labels(ViewOf(state, 1)).find(L"\x2705, \x274C") != std::wstring::npos && Labels(ViewOf(state, 1)).find(L"\U0001F680") == std::wstring::npos &&
                  Labels(ViewOf(state, 1, true)).find(L"\x2705 Sent") != std::wstring::npos,
              "a sent text wears a check mark in the rocket's place");
        state[1].words.other = L"before";
        CHECK(StartsWith(Labels(ViewOf(state, 1)), L"\x21A9 Undo | \x2B06"), "a changed one has Undo in a row above");
        state[1].words.otherIsNewer = true;
        CHECK(StartsWith(Labels(ViewOf(state, 1)), L"\x21AA Redo | \x2B06"), "and Redo after it was used");
        state[1].ask = VoiceTextAsk::Delete;
        state[1].askUntilMs = 2000;
        CHECK(Labels(ViewOf(state, 1, false, 1999)) == L"\x274C Yes, delete it, \x25C0 Keep" && ViewOf(state, 1, false, 1999).rows[0][0].style == L"danger" &&
                  StartsWith(Labels(ViewOf(state, 1, false, 2000)), L"\x21AA Redo"),
              "a question stands in the buttons' place, and goes by itself");
        state[1].ask = VoiceTextAsk::SendAgain;
        CHECK(Labels(ViewOf(state, 1, true, 1999)) == L"\U0001F680 Yes, send again, \x25C0 No", "the same for a second send");
    }

    // ---- 4. the keyboard Telegram gets, and the look's fingerprint ----
    {
        const std::wstring dump = json::Dump(Msg::VoiceTextKeyboard(ViewOf(entries, 0).rows));
        const auto keyboard = json::Parse(dump);
        const json::Value* rows = keyboard ? keyboard->Find(L"inline_keyboard") : nullptr;
        CHECK(rows && rows->arr.size() == 1 && rows->arr[0].arr.size() == 6 && rows->arr[0].arr[0].StrAt(L"callback_data") == L"v2t:down" &&
                  rows->arr[0].arr[1].Find(L"copy_text") && rows->arr[0].arr[1].Find(L"copy_text")->StrAt(L"text") == entries[0].words.text &&
                  rows->arr[0].arr[2].StrAt(L"switch_inline_query_current_chat") == Msg::VoiceTextBoxText(entries[0].words) && rows->arr[0].arr[4].StrAt(L"style") == L"success" &&
                  !rows->arr[0].arr[5].Find(L"style"),
              "each kind of button is written the way the Bot API names it");
        // ⚠ Saved with every text: a hash that changed between two builds would edit every message once more for nothing.
        CHECK(Msg::VoiceTextViewHash(ViewOf({ entries[0], entries[1] }, 0)) == 1939458810u, "the look's fingerprint is what a second implementation computes");
        auto asked = entries;
        asked[0].ask = VoiceTextAsk::Delete;
        asked[0].askUntilMs = 2000;
        CHECK(Msg::VoiceTextViewHash(ViewOf(asked, 0)) == 3827346346u, "and for a question");
        std::set<uint32_t> seen;
        Msg::VoiceTextView v = ViewOf(entries, 0);
        const auto differs = [&seen](const Msg::VoiceTextView& changed) { return seen.insert(Msg::VoiceTextViewHash(changed)).second; };
        bool all = differs(v);
        const auto with = [&v](const std::function<void(Msg::VoiceTextView&)>& change) {
            Msg::VoiceTextView copy = v;
            change(copy);
            return copy;
        };
        all = all && differs(with([](auto& c) { c.html += L'.'; })) && differs(with([](auto& c) { c.rows[0][0].label += L'.'; })) && differs(with([](auto& c) { c.rows[0][1].data += L'.'; })) &&
              differs(with([](auto& c) { c.rows[0][0].style = L"primary"; })) && differs(with([](auto& c) { c.rows[0][0].kind = Msg::VoiceTextButtonKind::CopyText; })) &&
              differs(with([](auto& c) { c.rows[0].pop_back(); })) && differs(with([](auto& c) { c.rows.push_back({}); })) &&
              differs(with([](auto& c) { c.rows.push_back({ c.rows[0].back() }); c.rows[0].pop_back(); }));
        CHECK(all, "any change of the words, a label, an address, a color, a kind or the rows changes it");
    }

    // ---- 5. the plans of a move and a merge ----
    {
        std::vector<VoiceTextEntry> list{ Entry(10, L"alpha"), Entry(20, L"beta"), Entry(30, L"gamma") };
        auto plan = Msg::PlanVoiceTextMove(list, 20, true);
        CHECK(plan.verdict == VoiceTextNeighborVerdict::Go && plan.tapped == 1 && plan.neighbor == 0, "up trades with the text right above");
        plan = Msg::PlanVoiceTextMove(list, 20, false);
        CHECK(plan.verdict == VoiceTextNeighborVerdict::Go && plan.tapped == 1 && plan.neighbor == 2, "down with the one right below");
        CHECK(Msg::PlanVoiceTextMove(list, 10, true).verdict == VoiceTextNeighborVerdict::NoNeighbor && Msg::PlanVoiceTextMove(list, 30, false).verdict == VoiceTextNeighborVerdict::NoNeighbor,
              "the top one cannot go up, the bottom one cannot go down");
        CHECK(Msg::PlanVoiceTextMove(list, 99, true).verdict == VoiceTextNeighborVerdict::Unknown && Msg::PlanVoiceTextMove(list, 0, true).verdict == VoiceTextNeighborVerdict::Unknown,
              "a message the bot keeps no record of is nobody's neighbor");
        const auto merge = Msg::PlanVoiceTextMerge(list, 30);
        CHECK(merge.verdict == VoiceTextNeighborVerdict::Go && merge.neighbor == 1 && merge.merged == L"beta\ngamma", "a merge goes into the text right above, on one new line");
        CHECK(Msg::PlanVoiceTextMerge(list, 10).verdict == VoiceTextNeighborVerdict::NoNeighbor, "the top text has nothing to merge into");
        auto busy = list;
        busy[1].busy = true;
        auto unposted = list;
        unposted[1].messageId = 0;
        CHECK(Msg::PlanVoiceTextMove(busy, 30, true).verdict == VoiceTextNeighborVerdict::Busy && Msg::PlanVoiceTextMove(busy, 20, false).verdict == VoiceTextNeighborVerdict::Busy &&
                  Msg::PlanVoiceTextMerge(busy, 30).verdict == VoiceTextNeighborVerdict::Busy && Msg::PlanVoiceTextMove(unposted, 10, false).verdict == VoiceTextNeighborVerdict::Busy,
              "a step with either text waits for the last one's end, and for a post that is on its way");
        busy[0].busy = busy[2].busy = true;
        CHECK(Msg::PlanVoiceTextMove(busy, 10, true).verdict == VoiceTextNeighborVerdict::Busy && Msg::PlanVoiceTextMove(busy, 30, false).verdict == VoiceTextNeighborVerdict::Busy,
              "even the first or the last text of the list: in a moment it may not be that any more");
        auto big = list;
        big[1].words.text = std::wstring(Msg::kVoiceTextMergedMaxChars - 6, L'a');
        CHECK(Msg::PlanVoiceTextMerge(big, 30).verdict == VoiceTextNeighborVerdict::Go, "a merge may fill the limit");
        big[1].words.text += L'a';
        CHECK(Msg::PlanVoiceTextMerge(big, 30).verdict == VoiceTextNeighborVerdict::TooLong && Msg::PlanVoiceTextMerge(big, 30).merged.empty(), "and never pass it");

        // Which way a move goes, and what is left to do after it.
        const auto rows = [](std::initializer_list<int64_t> messages) {
            std::vector<VoiceTextEntry> out;
            for (const int64_t m : messages)
            {
                out.push_back(Entry(m, L"text " + std::to_wstring(m)));
                out.back().postedMs = 1000 + m;
            }
            return out;
        };
        const auto order = [](const std::vector<VoiceTextEntry>& of) {
            std::wstring out;
            for (const auto& e : of)
            {
                out += (out.empty() ? L"" : L" ") + std::to_wstring(e.messageId);
            }
            return out;
        };
        const auto always = [](int64_t) { return true; };
        const auto ten = rows({ 10, 20, 30, 40, 50, 60, 70, 80, 90, 100 });
        CHECK(Msg::VoiceTextMovePosts(ten, 8, always) && Msg::VoiceTextMovePosts(ten, 1, always) && !Msg::VoiceTextMovePosts(ten, 0, always) && Msg::kVoiceTextRepostMax == 8,
              "a move posts at most eight texts again; further up, the words trade places");
        CHECK(!Msg::VoiceTextMovePosts(ten, 9, always) && !Msg::VoiceTextMovePosts(ten, 10, always) && !Msg::VoiceTextMovePosts({}, 0, always), "the last text has nothing below it to trade with");
        const auto notBefore = [](int64_t since) { return [since](int64_t postedMs) { return postedMs >= since; }; };
        CHECK(!Msg::VoiceTextMovePosts(ten, 3, notBefore(1050)) && Msg::VoiceTextMovePosts(ten, 4, notBefore(1050)), "nor does it leave the words of an old message standing twice: a bot could not delete that one");
        CHECK(Msg::VoiceTextMovePosts(ten, 5, [](int64_t postedMs) { return postedMs != 1070; }) && !Msg::VoiceTextMovePosts(ten, 4, [](int64_t postedMs) { return postedMs != 1070; }),
              "the lower of the two may be old, since it stays where it is; a text below them may not");
        CHECK(Msg::FirstVoiceTextToPostAgain(ten) == std::wstring::npos && Msg::FirstVoiceTextToPostAgain({}) == std::wstring::npos && Msg::FirstVoiceTextToPostAgain(rows({ 20, 10 })) == 1 &&
                  Msg::FirstVoiceTextToPostAgain(rows({ 20, 70, 30, 40 })) == 2 && Msg::FirstVoiceTextToPostAgain(rows({ 20, 0, 30, 0 })) == std::wstring::npos &&
                  Msg::FirstVoiceTextToPostAgain(rows({ 20, 0, 10 })) == 2,
              "the first message that stands above one the list has before it goes again; a text without a message is on its way to the end anyway");
        auto mixed = rows({ 30, 0, 10, 20 });
        mixed[1].words.noteMessageId = 7;
        Msg::PutVoiceTextsInChatOrder(mixed);
        CHECK(order(mixed) == L"10 20 30 0" && mixed[2].words.text == L"text 30" && mixed[3].words.noteMessageId == 7, "back into the order the chat shows, the texts without a message last");
        const auto behind = rows({ 20, 70, 30, 40 }); // 70 has just gone below 20; 30 and 40 still stand between them
        CHECK(Msg::VoiceTextBesideInChat(behind, 30, true) == 0 && Msg::VoiceTextBesideInChat(behind, 40, false) == 1 && Msg::VoiceTextBesideInChat(behind, 20, true) == std::wstring::npos &&
                  Msg::VoiceTextBesideInChat(behind, 70, false) == std::wstring::npos && Msg::VoiceTextBesideInChat(rows({ 0, 20, 0 }), 20, true) == std::wstring::npos,
              "what stands beside a message in the chat is told by the messages, not by the list");
        CHECK(Msg::PlanVoiceTextMerge(behind, 30).verdict == VoiceTextNeighborVerdict::Busy && Msg::PlanVoiceTextMove(behind, 20, false).verdict == VoiceTextNeighborVerdict::Busy &&
                  Msg::PlanVoiceTextMove(behind, 40, true).verdict == VoiceTextNeighborVerdict::Go,
              "while the chat catches up with a move, only a tap whose neighbor the user sees there goes on");

        list[0].words.sentMs = 5;
        list[0].words.other = L"before";
        list[1].ask = VoiceTextAsk::Delete;
        list[1].askUntilMs = 9;
        Msg::SwapVoiceTextWords(list[0], list[1]);
        CHECK(list[0].messageId == 10 && list[0].words.text == L"beta" && list[1].messageId == 20 && list[1].words.text == L"alpha" && list[1].words.sentMs == 5 &&
                  list[1].words.other == L"before" && list[1].ask == VoiceTextAsk::None,
              "a trade carries everything that belongs to the words, and ends a question about the ones that left");
        list[2].words.mergedNotes = { 1, 2 };
        Msg::MergeVoiceTextWords(list[1], list[2], L"alpha\ngamma");
        CHECK(list[1].words.text == L"alpha\ngamma" && list[1].words.sentMs == 0 && list[1].words.other.empty() && (list[1].words.mergedNotes == std::vector<int64_t>{ 29, 1, 2 }),
              "a merge makes a new text: never sent, nothing to undo, found by every note in it");
    }
    CHECK(Msg::VoiceTextEditTargetGone(400, L"Bad Request: message to edit not found") && !Msg::VoiceTextEditTargetGone(400, L"Bad Request: message is not modified") &&
              !Msg::VoiceTextEditTargetGone(429, L"message to edit not found"),
          "only Telegram's 'message to edit not found' reads as a message the user deleted");
    CHECK(Msg::VoiceTextDeleteTargetGone(400, L"Bad Request: message to delete not found") && !Msg::VoiceTextDeleteTargetGone(400, L"Bad Request: message can't be deleted"),
          "only 'message to delete not found' reads as already gone; any other refused delete edits the message instead");
    CHECK(Msg::VoiceTextCopySourceGone(400, L"Bad Request: message to copy not found") && !Msg::VoiceTextCopySourceGone(400, L"Bad Request: message can't be copied") &&
              !Msg::VoiceTextCopySourceGone(429, L"message to copy not found"),
          "only 'message to copy not found' reads as a text the user threw away");

    // ---- 6. the pencil's marker ----
    {
        Msg::VoiceTextWords w;
        w.noteMessageId = 100;
        w.text = L"Move it to Thursday & tell Dana.";
        const std::wstring box = Msg::VoiceTextBoxText(w);
        CHECK(box == std::wstring{ L"\x2060\x200C\x200C\x200B\x200B\x200C\x200B\x200B\x2060"
                                   L"\x200C\x200B\x200C\x200B\x200C\x200B\x200C\x200C\x200C\x200B\x200B\x200B\x200C\x200B\x200C\x200B\x200C\x200B\x200C\x200B\x200C\x200C\x200B\x2060" } +
                         w.text,
              "the marker is what a second implementation writes: the note and the base, in characters nobody sees");
        auto read = Msg::ReadVoiceTextBoxEdit(L"@Standin_Bot " + box + L" And Tom.", L"standin_bot");
        CHECK(read.isEdit && read.marked && read.noteMessageId == 100 && read.base == Msg::VoiceTextBase(w.text) && read.words == w.text + L" And Tom.",
              "what comes back from the box names its text, whatever the case of the bot's name");
        read = Msg::ReadVoiceTextBoxEdit(box.substr(0, 20) + L"x", L"standin_bot");
        CHECK(!read.isEdit, "half a marker without the bot's name is no edit");
        read = Msg::ReadVoiceTextBoxEdit(L"  " + box, L"");
        CHECK(read.isEdit && read.marked && read.words == w.text, "a whole marker is enough when the name was deleted, or is not known yet");
        read = Msg::ReadVoiceTextBoxEdit(L"@standin_bot " + box.substr(9), L"standin_bot");
        CHECK(read.isEdit && !read.marked && read.words == w.text, "a damaged marker still leaves an edit, with no trace of it in the words");
        read = Msg::ReadVoiceTextBoxEdit(L"@standin_bot\nnew words", L"standin_bot");
        CHECK(read.isEdit && !read.marked && read.words == L"new words", "and so does a deleted one");
        CHECK(!Msg::ReadVoiceTextBoxEdit(L"@standin_bot2 hello", L"standin_bot").isEdit && !Msg::ReadVoiceTextBoxEdit(L"hello @standin_bot", L"standin_bot").isEdit &&
                  !Msg::ReadVoiceTextBoxEdit(L"/words", L"standin_bot").isEdit && !Msg::ReadVoiceTextBoxEdit(L"", L"standin_bot").isEdit && !Msg::ReadVoiceTextBoxEdit(L"@", L"").isEdit,
              "any other message is none");
        CHECK(Msg::ReadVoiceTextBoxEdit(L"@standin_bot", L"standin_bot").isEdit && Msg::ReadVoiceTextBoxEdit(L"@standin_bot " + box.substr(0, box.size() - w.text.size()), L"standin_bot").words.empty(),
              "an edit with all its words deleted is an edit without words");
        bool round = true;
        for (const int64_t note : { int64_t{ 1 }, int64_t{ 2 }, int64_t{ 255 }, int64_t{ 1234567 }, int64_t{ INT32_MAX }, int64_t{ 1 } << 52 })
        {
            w.noteMessageId = note;
            w.text = L"text " + std::to_wstring(note) + L"\nwith \x200Dtwo lines \U0001F469\x200D\U0001F4BB";
            const auto back = Msg::ReadVoiceTextBoxEdit(L"@standin_bot " + Msg::VoiceTextBoxText(w), L"standin_bot");
            round = round && back.marked && back.noteMessageId == note && back.base == Msg::VoiceTextBase(w.text) && back.words == w.text;
        }
        CHECK(round, "every message id survives, and so do line breaks and joined emoji in the words");

        std::vector<VoiceTextEntry> list{ Entry(10, L"move the deploy to Thursday and tell Dana"), Entry(20, L"book the big room for the team"), Entry(30, L"book the small room for the team") };
        CHECK(Msg::ClosestVoiceText(list, L"move the deploy to Tuesday and tell Dana") == 0 && Msg::ClosestVoiceText({ list[0], list[1] }, L"book the big room for the whole team") == 1,
              "an edit without its marker is about the text it shares the most words with");
        CHECK(Msg::ClosestVoiceText(list, L"book the room for the team") == std::wstring::npos && Msg::ClosestVoiceText(list, L"something else entirely") == std::wstring::npos &&
                  Msg::ClosestVoiceText(list, L"") == std::wstring::npos && Msg::ClosestVoiceText({}, L"book") == std::wstring::npos,
              "two that fit alike, or none that fits, are not guessed at");
    }

    // ---- 7. the editor page's address and answer ----
    {
        Msg::VoiceTextWords w;
        w.noteMessageId = 100;
        w.text = L"\x05E9\x05DC\x05D5\x05DD \x2014 caf\x00E9 \U0001F600?";
        const std::wstring url = Msg::VoiceTextSheetUrl(w);
        CHECK(url == std::wstring{ Msg::kVoiceTextSheetPage } + L"#v2t1.100.12155606.16nXnNeV150g4oCUIGNhZsOpIPCfmIA_", "the address is what a second implementation writes, the words behind the '#'");
        CHECK(PageReads(url.substr(url.rfind(L'.') + 1) + L"&tgWebAppVersion=8.0") == w.text && StartsWith(url, L"https://"), "and the page reads the words back, whatever Telegram adds behind them");
        bool round = true;
        std::mt19937 rng{ 7 };
        for (int i = 0; i < 300; ++i)
        {
            w.text.clear();
            for (size_t n = rng() % 60; n > 0; --n)
            {
                const std::wstring_view any[] = { L"a", L" ", L"\n", L"\x00E9", L"\x05D0", L"\xFFFD", L"\U0001F600", L"?", L"/", L"+" };
                w.text.append(any[rng() % std::size(any)]);
            }
            const std::wstring address = Msg::VoiceTextSheetUrl(w);
            round = round && PageReads(address.substr(address.rfind(L'.') + 1)) == w.text;
        }
        CHECK(round, "300 random texts of any length come back from the address");
        CHECK(Msg::VoiceTextFitsSheet(std::wstring(4056, L'a')) && !Msg::VoiceTextFitsSheet(std::wstring(4057, L'a')) && Msg::VoiceTextFitsSheet(std::wstring(2028, L'\x05D0')) &&
                  !Msg::VoiceTextFitsSheet(std::wstring(2029, L'\x05D0')),
              "a text fits when the page can send it back in 4,096 bytes");
        w.text = std::wstring(2028, L'\x05D0');
        CHECK(Msg::VoiceTextSheetUrl(w).size() < 6000, "and its address stays well under the 8,000 characters Telegram takes");
        auto got = Msg::ReadVoiceTextSheetData(L"v2t1:100:12155606\nnew words\r\nsecond line ");
        CHECK(got.ok && got.noteMessageId == 100 && got.base == 12155606 && got.words == L"new words\nsecond line", "the page's answer names its text");
        CHECK(Msg::ReadVoiceTextSheetData(L"v2t1:100:5\n").ok && Msg::ReadVoiceTextSheetData(L"v2t1:100:5\n").words.empty(), "an emptied text is an answer without words");
        bool refused = true;
        for (const wchar_t* bad : { L"", L"v2t1", L"v2t1:100:5", L"v2t2:100:5\nx", L"v2t1:100\nx", L"v2t1:0:5\nx", L"v2t1:-1:5\nx", L"v2t1:100:16777216\nx", L"v2t1:100:\nx", L"v2t1::5\nx", L"v2t1:1a:5\nx",
                                    L"v2t1:1234567890123456:5\nx", L"hello\nx" })
        {
            refused = refused && !Msg::ReadVoiceTextSheetData(bad).ok;
        }
        CHECK(refused, "anything else is no answer of this page");
        const auto keyboard = Msg::VoiceTextSheetKeyboard(L"https://x");
        const json::Value* rows = keyboard.Find(L"keyboard");
        CHECK(rows && rows->arr.size() == 1 && rows->arr[0].arr.size() == 1 && rows->arr[0].arr[0].StrAt(L"text") == Msg::kVoiceTextSheetButtonLabel &&
                  rows->arr[0].arr[0].Find(L"web_app")->StrAt(L"url") == L"https://x" && keyboard.BoolAt(L"one_time_keyboard", false) && keyboard.BoolAt(L"resize_keyboard", false) &&
                  !keyboard.Find(L"inline_keyboard"),
              "its button stands below the input box: only a page opened from there may answer the bot");
    }

    // ---- 8. the texts ----
    {
        using Msg::VoiceTextChangeFrom;
        using Msg::VoiceTextChangeResult;
        CHECK(Msg::WithoutMicrophone(L"\U0001F3A4 one \U0001F3A4 two\U0001F3A4") == L"one two" && Msg::WithoutMicrophone(L"no glyph, as it is") == L"no glyph, as it is" &&
                  Msg::WithoutMicrophone(L"").empty() && Msg::WithoutMicrophone(L"\U0001F3A4\U0001F3A4  x") == L" x",
              "every microphone goes with the ONE space after it; the rest stays as it was");
        std::vector<std::wstring> said{ Msg::VoiceTextIntroHtml(),
                                        Msg::VoiceTextHelpHtml(),
                                        Msg::VoiceTextNoWordsHtml(),
                                        Msg::VoiceTextNoWordsHtml(true),
                                        Msg::VoiceTextNotCorrectedHtml(L"why"),
                                        Msg::VoiceTextSheetHtml(),
                                        Msg::VoiceTextSheetToast(),
                                        Msg::VoiceTextEditLostHtml(),
                                        Msg::VoiceTextEditSplitHtml(),
                                        Msg::VoiceTextReplyLostHtml(),
                                        Msg::VoiceTextNotRewrittenHtml(L"why"),
                                        Msg::VoiceTextButtonsHtml(true),
                                        Msg::VoiceTextButtonsHtml(false),
                                        std::wstring{ Msg::kVoiceTextMergedAwayHtml },
                                        std::wstring{ Msg::kVoiceTextMovedHtml },
                                        std::wstring{ Msg::kVoiceTextDeletedHtml } };
        for (const auto from : { VoiceTextChangeFrom::Box, VoiceTextChangeFrom::Elsewhere, VoiceTextChangeFrom::Sheet, VoiceTextChangeFrom::Reply })
        {
            said.push_back(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::MovedOn, from));
            said.push_back(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Empty, from));
            said.push_back(Msg::VoiceTextGoneHtml(from));
        }
        said.push_back(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Same, VoiceTextChangeFrom::Reply));
        said.push_back(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::TooLong, VoiceTextChangeFrom::Append));
        said.push_back(Msg::VoiceTextGoneHtml(VoiceTextChangeFrom::Append));
        bool clean = true;
        for (const auto& s : said)
        {
            clean = clean && !s.empty() && !HasMicrophone(s) && s.size() <= Msg::kTelegramMessageMaxChars;
        }
        CHECK(clean, "everything the bot says in this topic is there, fits a message and carries no microphone");
        CHECK(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Changed, VoiceTextChangeFrom::Reply).empty() && Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Same, VoiceTextChangeFrom::Box).empty() &&
                  Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Same, VoiceTextChangeFrom::Sheet).empty() && Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Same, VoiceTextChangeFrom::Elsewhere).empty(),
              "words that were used need no remark, and neither does an edit that changed nothing");
        bool pointsRight = true;
        for (const auto from : { VoiceTextChangeFrom::Box, VoiceTextChangeFrom::Elsewhere, VoiceTextChangeFrom::Sheet })
        {
            for (const std::wstring& s : { Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::MovedOn, from), Msg::VoiceTextGoneHtml(from) })
            {
                pointsRight = pointsRight && (Msg::VoiceTextMessageStays(from) ? s.find(L"still in your message") != std::wstring::npos : s.back() == L':');
            }
        }
        CHECK(pointsRight && Msg::VoiceTextMessageStays(VoiceTextChangeFrom::Reply), "words that were not used: the answer points at the message that has them, or announces them below");
        bool ownText = Msg::VoiceTextMessageStays(VoiceTextChangeFrom::Append);
        for (const std::wstring& s : { Msg::VoiceTextReplyLostHtml(), Msg::VoiceTextGoneHtml(VoiceTextChangeFrom::Append), Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::TooLong, VoiceTextChangeFrom::Append) })
        {
            ownText = ownText && s.find(L"our words are a text of their own") != std::wstring::npos;
        }
        CHECK(ownText, "a typed reply that could not be added: every answer says where its words are, a text of their own");
        bool spoken = true;
        for (const std::wstring& s : { Msg::VoiceTextBoxOffToast(true), Msg::VoiceTextBoxOffToast(false), std::wstring{ Msg::kVoiceTextSheetOffToast }, Msg::VoiceTextEditLostHtml(), Msg::VoiceTextEditSplitHtml() })
        {
            spoken = spoken && s.find(L"with a voice note that says what to change") != std::wstring::npos;
        }
        CHECK(spoken, "every advice to SAY a change asks for a voice note: typed words would be added to the text");
        for (const std::wstring& s : { Msg::VoiceTextSheetHtml(), Msg::VoiceTextSheetToast() })
        {
            pointsRight = pointsRight && s.find(Msg::kVoiceTextSheetButtonLabel) != std::wstring::npos && s.find(L"topic") != std::wstring::npos && s.find(L"not in \x201C" L"All\x201D") != std::wstring::npos;
        }
        CHECK(pointsRight, "the editor's message and toast name its button and say where it stands: the All view never shows it");
        bool distinct = true;
        bool shortEnough = true;
        std::set<std::wstring> toasts;
        for (const auto verdict : { VoiceTextNeighborVerdict::Go, VoiceTextNeighborVerdict::NoNeighbor })
        {
            for (const std::wstring& t : { Msg::VoiceTextMoveToast(verdict, true), Msg::VoiceTextMoveToast(verdict, false), Msg::VoiceTextMergeToast(verdict) })
            {
                distinct = distinct && toasts.insert(t).second;
                shortEnough = shortEnough && !t.empty() && t.size() <= Msg::kTapToastMaxChars;
            }
        }
        for (const std::wstring& t : { Msg::VoiceTextMergeToast(VoiceTextNeighborVerdict::TooLong), std::wstring{ Msg::kVoiceTextBusyToast }, std::wstring{ Msg::kVoiceTextUnknownToast },
                                       Msg::VoiceTextBoxOffToast(true), Msg::VoiceTextBoxOffToast(false), Msg::VoiceTextSheetToast(),
                                       std::wstring{ Msg::kVoiceTextSheetOffToast }, std::wstring{ Msg::kVoiceTextDeletedToast },
                                       Msg::VoiceTextSendAgainToast(1'700'000'000'000, 1'700'000'000'000 + 86'400'000) })
        {
            distinct = distinct && toasts.insert(t).second;
            shortEnough = shortEnough && !t.empty() && t.size() <= Msg::kTapToastMaxChars;
        }
        CHECK(distinct && shortEnough, "every answer over the chat is its own and fits Telegram's toast");
        CHECK(StartsWith(Msg::VoiceTextSendAgainToast(1'700'000'000'000, 1'700'000'000'000), L"Again? Are you sure?"), "the second send asks in the owner's words");
        for (const wchar_t* sign : { L"\x2B06\xFE0F", L"\x2B07\xFE0F", L"\U0001F517", L"\U0001F4CB", L"\x270F\xFE0F", L"\U0001F4DD", L"\U0001F680", L"\x274C", L"/words", L"/icons", L"reply" })
        {
            distinct = distinct && Msg::VoiceTextIntroHtml().find(sign) != std::wstring::npos && Msg::VoiceTextHelpHtml().find(sign) != std::wstring::npos;
        }
        CHECK(distinct, "the opening message and the help explain every button, the two commands and the reply");
        CHECK(Msg::VoiceTextNotCorrectedHtml(L"no <claude>").find(L"no &lt;claude&gt;") != std::wstring::npos && Msg::VoiceTextNotRewrittenHtml(L"<x>").find(L"&lt;x&gt;") != std::wstring::npos,
              "a reason is escaped");
        const std::wstring refusals[] = { Msg::VoiceNoteUnreadableText(false, true, false, true, 0), Msg::VoiceNoteUnreadableText(true, false, false, true, 0),
                                          Msg::VoiceNoteUnreadableText(true, true, true, true, 0), Msg::VoiceNoteUnreadableText(true, true, false, false, 0),
                                          Msg::VoiceNoteUnreadableText(true, true, false, true, static_cast<int64_t>(Msg::kVoiceMaxBytes) + 1), Msg::VoiceNotTranscribedHtml(L"no <answer>") };
        bool stripped = true;
        for (const auto& r : refusals)
        {
            const std::wstring here = Msg::WithoutMicrophone(r);
            stripped = stripped && StartsWith(r, L"\U0001F3A4 ") && !HasMicrophone(here) && here == r.substr(3); // the glyph is two units, then a space
        }
        CHECK(stripped, "every refusal and the failure of a voice note read the same here, without their microphone");
        CHECK(HasMicrophone(Msg::BuildVoiceEchoPages(L"words", L"").front()), "a session's echo keeps its microphone: only this topic drops it");
        const std::wstring prompt = Msg::VoiceTextPromptHtml(1'700'000'000'000, L"a < b\nnext");
        CHECK(StartsWith(prompt, L"\U0001F464 You \x00B7 ") && prompt.find(L"from voice2text\na &lt; b\nnext") != std::wstring::npos, "a sent text stands in its new thread as the user's words");
    }
}

namespace
{
    using Peer = Msg::MessagingServiceTestPeer;

    /// <summary>The voice2text topic's thread in the service tests.</summary>
    constexpr int64_t kTextThread = 62;
    /// <summary>A session's topic, for the answers that keep their 🎤 there.</summary>
    constexpr int64_t kSessionThread = 500;

    /// <summary>Telegram's yes, naming the message it made or edited.</summary>
    /// <param name="messageId">The message.</param>
    /// <returns>The answer.</returns>
    Msg::TgResult Taken(int64_t messageId)
    {
        Msg::TgResult r;
        r.ok = true;
        r.httpStatus = 200;
        r.result = json::Value::MkObj();
        r.result.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
        return r;
    }

    /// <summary>Telegram's no, or no answer at all.</summary>
    /// <param name="status">The HTTP status (0 = no answer).</param>
    /// <param name="why">Its words.</param>
    /// <returns>The answer.</returns>
    Msg::TgResult Refused(int status, std::wstring why)
    {
        Msg::TgResult r;
        r.httpStatus = status;
        r.transportFailed = status == 0;
        r.description = std::move(why);
        return r;
    }

    /// <summary>A button as the chat shows it.</summary>
    struct ChatButton
    {
        std::wstring label;
        std::wstring callback; // callback_data ("" = none)
        std::optional<std::wstring> copies; // copy_text
        std::optional<std::wstring> box; // switch_inline_query_current_chat
        std::wstring page; // web_app
    };

    /// <summary>The buttons of a message's markup, row after row (an inline keyboard, or the one below the input box).</summary>
    /// <param name="markup">The markup.</param>
    /// <returns>The rows.</returns>
    std::vector<std::vector<ChatButton>> ButtonsOf(const json::Value& markup)
    {
        std::vector<std::vector<ChatButton>> out;
        const json::Value* rows = markup.Find(L"inline_keyboard");
        rows = rows ? rows : markup.Find(L"keyboard");
        if (!rows)
        {
            return out;
        }
        for (const auto& row : rows->arr)
        {
            out.emplace_back();
            for (const auto& b : row.arr)
            {
                ChatButton button;
                button.label = b.StrAt(L"text");
                button.callback = b.StrAt(L"callback_data");
                if (const auto* copy = b.Find(L"copy_text"))
                {
                    button.copies = copy->StrAt(L"text");
                }
                if (const auto* box = b.Find(L"switch_inline_query_current_chat"))
                {
                    button.box = box->str;
                }
                if (const auto* page = b.Find(L"web_app"))
                {
                    button.page = page->StrAt(L"url");
                }
                out.back().push_back(std::move(button));
            }
        }
        return out;
    }

    /// <summary>The messages a call for several names (deleteMessages).</summary>
    /// <param name="params">The call's parameters.</param>
    /// <returns>Their ids.</returns>
    std::vector<int64_t> IdsOf(const json::Value& params)
    {
        std::vector<int64_t> out;
        if (const json::Value* ids = params.Find(L"message_ids"))
        {
            for (const auto& id : ids->arr)
            {
                out.push_back(static_cast<int64_t>(id.num));
            }
        }
        return out;
    }

    /// <summary>
    /// A stand-in for Telegram: it keeps the chat, refuses what Telegram refuses (every limit here was measured or is in the Bot API), and
    /// remembers the calls. What a test reads from it is what the owner would see.
    /// </summary>
    struct StandInTelegram
    {
        /// <summary>One message of the bot.</summary>
        struct Message
        {
            int64_t thread{ 0 };
            std::wstring html;
            json::Value markup;
            int64_t quotes{ 0 };
            bool silent{ false };
        };
        std::map<int64_t, Message> chat; // by id: the order they stand in
        std::map<int64_t, std::wstring> threads; // the threads the bot, or a message written in "All", opened, and their names
        std::map<int64_t, std::wstring> reactions; // "" = taken off
        std::map<std::wstring, std::wstring> toasts; // by tap
        std::map<int64_t, int64_t> owners; // the owner's own messages, still there, each with its thread (0 = outside every thread)
        std::vector<std::wstring> calls; // "edit 101", "send", … as they were made
        int64_t nextId{ 1000 };
        std::function<bool(int64_t)> kept; // the messages no bot may delete (empty = none)
        /// <summary>An answer in place of Telegram's own; the call then changes nothing. Empty = every call goes through.</summary>
        std::function<std::optional<Msg::TgResult>(const Peer::Item&)> fault;

        /// <summary>What Telegram refuses about a message's text and buttons ("" = nothing).</summary>
        /// <param name="html">The text.</param>
        /// <param name="markup">The buttons.</param>
        /// <returns>Telegram's words.</returns>
        static std::wstring Wrong(const std::wstring& html, const json::Value& markup)
        {
            std::vector<std::wstring> open;
            for (size_t i = html.find(L'<'); i != std::wstring::npos; i = html.find(L'<', i + 1))
            {
                const size_t end = html.find_first_of(L" >", i);
                const std::wstring tag = html.substr(i + 1, end - i - 1);
                if (StartsWith(tag, L"/"))
                {
                    if (open.empty() || open.back() != tag.substr(1))
                    {
                        return L"Bad Request: can't parse entities: unexpected end tag";
                    }
                    open.pop_back();
                }
                else
                {
                    open.push_back(tag);
                }
            }
            const std::wstring shown = Shown(html);
            if (!open.empty() || html.find(L"&nbsp") != std::wstring::npos)
            {
                return L"Bad Request: can't parse entities: a tag is not closed";
            }
            if (shown.find_first_not_of(L" \n") == std::wstring::npos)
            {
                return L"Bad Request: message text is empty";
            }
            if (shown.size() > 4096)
            {
                return L"Bad Request: message is too long";
            }
            for (const auto& row : ButtonsOf(markup))
            {
                if (row.empty() || row.size() > 8)
                {
                    return L"Bad Request: a row must have 1 to 8 buttons";
                }
                for (const auto& b : row)
                {
                    const int kinds = (!b.callback.empty()) + b.copies.has_value() + b.box.has_value() + (!b.page.empty());
                    if (b.label.empty() || kinds != 1)
                    {
                        return L"Bad Request: Text buttons are unallowed in the inline keyboard";
                    }
                    if (b.copies && (b.copies->empty() || b.copies->size() > 256))
                    {
                        return L"Bad Request: BUTTON_COPY_TEXT_INVALID";
                    }
                    if (b.callback.size() > 64 || b.page.size() > 8000 || (b.box && b.box->size() > 8192))
                    {
                        return L"Bad Request: BUTTON_DATA_INVALID";
                    }
                }
            }
            return {};
        }

        /// <summary>What a post answers. A message that is not there any more is left out when the call allows it, and refuses the call else.</summary>
        /// <param name="params">The call's parameters.</param>
        /// <returns>The message (0 = none); nullopt = Telegram refuses the call.</returns>
        std::optional<int64_t> Quoted(const json::Value& params) const
        {
            const json::Value* reply = params.Find(L"reply_parameters");
            const int64_t to = reply ? reply->I64At(L"message_id", 0) : 0;
            if (to == 0 || chat.count(to) || owners.count(to))
            {
                return to;
            }
            return reply->BoolAt(L"allow_sending_without_reply", false) ? std::optional<int64_t>{ 0 } : std::nullopt;
        }

        /// <summary>Makes one call and answers it.</summary>
        /// <param name="item">The bot's call.</param>
        /// <returns>Telegram's answer.</returns>
        Msg::TgResult Answer(const Peer::Item& item)
        {
            if (fault)
            {
                if (auto r = fault(item))
                {
                    return *r;
                }
            }
            const json::Value& p = item.params;
            const int64_t id = p.I64At(L"message_id", 0);
            const json::Value* markup = p.Find(L"reply_markup");
            if (item.method == L"sendMessage" || item.method == L"copyMessage")
            {
                // A copy is a post of the words its message shows in that moment, with its own buttons, its own reply and nothing that says it is
                // one (all of it measured 2026-12-24). Telegram's answer names the new message and nothing else.
                const auto source = item.method == L"copyMessage" ? chat.find(id) : chat.end();
                if (item.method == L"copyMessage" && source == chat.end())
                {
                    return Refused(400, L"Bad Request: message to copy not found");
                }
                const std::optional<int64_t> quotes = Quoted(p);
                if (!quotes)
                {
                    return Refused(400, L"Bad Request: message to be replied not found");
                }
                Message m;
                m.thread = p.I64At(L"message_thread_id", 0);
                m.html = source != chat.end() ? source->second.html : p.StrAt(L"text");
                m.markup = markup ? *markup : json::Value{};
                m.quotes = *quotes;
                m.silent = p.BoolAt(L"disable_notification", false);
                if (const std::wstring wrong = Wrong(m.html, m.markup); !wrong.empty())
                {
                    return Refused(400, wrong);
                }
                const int64_t made = nextId++;
                chat[made] = std::move(m);
                return Taken(made);
            }
            if (item.method == L"editMessageText")
            {
                const auto it = chat.find(id);
                if (it == chat.end())
                {
                    return Refused(400, L"Bad Request: message to edit not found");
                }
                const std::wstring html = p.StrAt(L"text");
                const json::Value buttons = markup ? *markup : json::Value{};
                if (const std::wstring wrong = Wrong(html, buttons); !wrong.empty())
                {
                    return Refused(400, wrong);
                }
                if (html == it->second.html && json::Dump(buttons) == json::Dump(it->second.markup))
                {
                    return Refused(400, L"Bad Request: message is not modified: specified new message content and reply markup are exactly the same");
                }
                it->second.html = html;
                it->second.markup = buttons;
                return Taken(id);
            }
            if (item.method == L"deleteMessage" || item.method == L"deleteMessages")
            {
                // Several at once: the ones that are gone are passed over, and one that may not be deleted refuses the whole call.
                const std::vector<int64_t> ids = item.method == L"deleteMessage" ? std::vector<int64_t>{ id } : IdsOf(p);
                if (ids.empty() || ids.size() > 100 || std::any_of(ids.begin(), ids.end(), [this](int64_t i) { return kept && kept(i) && chat.count(i); }))
                {
                    return Refused(400, L"Bad Request: message can't be deleted");
                }
                size_t gone = 0;
                for (const int64_t i : ids)
                {
                    gone += chat.erase(i) + owners.erase(i);
                }
                return gone > 0 || item.method == L"deleteMessages" ? Taken(id) : Refused(400, L"Bad Request: message to delete not found");
            }
            if (item.method == L"createForumTopic")
            {
                const int64_t made = nextId++;
                threads[made] = p.StrAt(L"name");
                Msg::TgResult r = Taken(made);
                r.result.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(made)));
                return r;
            }
            if (item.method == L"deleteForumTopic")
            {
                const int64_t thread = p.I64At(L"message_thread_id", 0);
                if (threads.erase(thread) == 0)
                {
                    return Refused(400, L"Bad Request: message thread not found");
                }
                std::erase_if(chat, [thread](const auto& m) { return m.second.thread == thread; }); // what is in it goes with it
                std::erase_if(owners, [thread](const auto& m) { return m.second == thread; });
                return Taken(0);
            }
            if (item.method == L"setMessageReaction")
            {
                const json::Value* reaction = p.Find(L"reaction");
                reactions[id] = reaction && !reaction->arr.empty() ? reaction->arr[0].StrAt(L"emoji") : std::wstring{};
                return Taken(id);
            }
            if (item.method == L"answerCallbackQuery")
            {
                toasts[p.StrAt(L"callback_query_id")] = p.StrAt(L"text");
                return Taken(0);
            }
            return Refused(404, L"Not Found: the test's Telegram does not know " + item.method);
        }
    };

    /// <summary>A transcriber that only ever changes texts: `rewrite` is Claude.</summary>
    struct StandInClaude : Voice::VoiceBridge
    {
        std::function<Voice::VoiceRewriteResult(const Voice::VoiceRewriteRequest&)> rewrite;
        std::mutex m; // the worker writes, the test reads
        std::vector<Voice::VoiceRewriteRequest> asked;

        Voice::VoiceTranscript Transcribe(const Voice::VoiceNote&) noexcept override { return {}; }
        Voice::VoiceRewriteResult Rewrite(const Voice::VoiceRewriteRequest& request) noexcept override
        {
            std::lock_guard lk{ m };
            asked.push_back(request);
            return rewrite(request);
        }
        void Configure(const Voice::VoiceEngineConfig&) noexcept override {}
        void Tick() noexcept override {}
        void Shutdown() noexcept override {}
        void ThreadEnding() noexcept override {}
        std::wstring Describe() const override { return L"a stand-in"; }
    };

    /// <summary>One bot that was never started — no thread, no network — in a chat that may outlive it (a restart).</summary>
    struct VoiceTextBot
    {
        std::shared_ptr<SessionRegistry> registry = std::make_shared<SessionRegistry>();
        std::shared_ptr<Scheduler> scheduler = std::make_shared<Scheduler>(registry);
        std::shared_ptr<Msg::MessagingService> bot;
        std::shared_ptr<StandInTelegram> tg;
        int taps{ 0 };
        std::function<bool()> answerLost; // asked for every edit and every delete: its answer never comes, and the outbox makes the call again
        std::function<bool()> tickNow; // asked before every call: the tick, which has a thread of its own, looks at the texts in that moment
        bool traded{ false }; // a move so far up in the list was made that words traded places: a message may answer another text's voice note
        std::wstring clipboard; // what the app's copy button copied
        std::wstring inputBox; // what the pencil put into the owner's input box

        /// <summary>A bot with an empty voice2text topic, or one started again in the chat of another.</summary>
        /// <param name="chat">The chat to go on in (none: a new one).</param>
        /// <param name="profile">The profile whose state file it writes ("" = it saves nothing).</param>
        explicit VoiceTextBot(std::shared_ptr<StandInTelegram> chat = nullptr, const std::wstring& profile = {}) :
            bot{ std::make_shared<Msg::MessagingService>(registry, scheduler, profile.empty() ? std::wstring{ L"Q:\\does-not-exist\\am-test" } : profile, Msg::ServiceHooks{}) },
            tg{ chat ? std::move(chat) : std::make_shared<StandInTelegram>() }
        {
            Peer::SetVoiceText(*bot, kTextThread, {});
            if (profile.empty())
            {
                Peer::NeverSave(*bot);
            }
        }

        /// <summary>Makes the next call the send loop would make.</summary>
        /// <returns>False when none waits.</returns>
        bool Step()
        {
            if (tickNow && tickNow())
            {
                Peer::VoiceTextTick(*bot);
            }
            Peer::AnswerTaps(*bot);
            auto item = Peer::Take(*bot);
            if (!item)
            {
                return false;
            }
            std::wstring what = item->method == L"editMessageText" ? L"edit " + std::to_wstring(item->params.I64At(L"message_id", 0)) :
                                item->method == L"deleteMessage"   ? L"delete " + std::to_wstring(item->params.I64At(L"message_id", 0)) :
                                item->method == L"deleteMessages"  ? std::wstring{ L"delete" } :
                                item->method == L"copyMessage"     ? L"copy " + std::to_wstring(item->params.I64At(L"message_id", 0)) :
                                item->method == L"sendMessage"     ? std::wstring{ L"send" } :
                                                                     item->method;
            for (const int64_t id : IdsOf(item->params))
            {
                what += L" " + std::to_wstring(id);
            }
            Msg::TgResult r = tg->Answer(*item);
            if (answerLost && (item->method == L"editMessageText" || StartsWith(item->method, L"delete")) && answerLost())
            {
                r = tg->Answer(*item);
            }
            if (Peer::Finish(*bot, *item, r))
            {
                tg->calls.push_back(what);
            }
            return true;
        }

        /// <summary>Makes the next call, and the app ends before its answer comes.</summary>
        /// <returns>The call's method; "" when none waits.</returns>
        std::wstring HalfStep()
        {
            auto item = Peer::Take(*bot);
            if (item)
            {
                tg->Answer(*item);
            }
            return item ? item->method : std::wstring{};
        }

        /// <summary>Makes calls until none waits, and notes every look the topic had on the way.</summary>
        /// <returns>The looks (Topic), each once per change.</returns>
        std::vector<std::wstring> Watch()
        {
            std::vector<std::wstring> seen{ Topic() };
            while (seen.size() < 200 && Step())
            {
                if (seen.back() != Topic())
                {
                    seen.push_back(Topic());
                }
            }
            return seen;
        }

        /// <summary>Makes calls until none waits.</summary>
        void Run()
        {
            for (int guard = 0; guard < 2000 && Step(); ++guard)
            {
            }
        }

        /// <summary>Ticks until every message shows what it should and nothing waits.</summary>
        void Settle()
        {
            for (int guard = 0; guard < 200; ++guard)
            {
                Run();
                if (Peer::VoiceTextLooksAt(*bot) != 0)
                {
                    return;
                }
                Peer::VoiceTextTick(*bot);
            }
        }

        /// <summary>Waits for something another thread of the service does, making its calls meanwhile.</summary>
        /// <param name="done">What to wait for.</param>
        /// <returns>False after ten seconds.</returns>
        bool WaitFor(const std::function<bool()>& done)
        {
            const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(10); // the clock, not a count: a sleep of 2 ms may take 16
            while (std::chrono::steady_clock::now() < end)
            {
                Run();
                if (done())
                {
                    Run();
                    return true;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            return false;
        }

        /// <summary>The owner or the bot, as a message names them.</summary>
        /// <param name="who">The id.</param>
        /// <param name="isBot">is_bot.</param>
        /// <returns>The user.</returns>
        static json::Value Person(int64_t who, bool isBot)
        {
            auto o = json::Value::MkObj();
            o.Set(L"id", json::Value::MkNum(static_cast<double>(who)));
            o.Set(L"is_bot", json::Value::MkBool(isBot));
            return o;
        }

        /// <summary>A message of the owner anywhere in the chat, as Telegram's update brings it.</summary>
        /// <param name="thread">The thread it names (0 = none).</param>
        /// <returns>The message, without its content.</returns>
        json::Value FromOwner(int64_t thread)
        {
            const int64_t id = tg->nextId++;
            tg->owners[id] = thread;
            auto msg = json::Value::MkObj();
            msg.Set(L"message_id", json::Value::MkNum(static_cast<double>(id)));
            if (thread != 0)
            {
                msg.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(thread)));
            }
            msg.Set(L"date", json::Value::MkNum(static_cast<double>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count())));
            msg.Set(L"from", Person(777, false));
            msg.Set(L"chat", Person(777, false));
            return msg;
        }

        /// <summary>A message of the owner in the topic, as Telegram's update brings it. ⚠ Every message of a topic carries a
        /// reply_to_message: with nothing quoted, it is the topic's creation.</summary>
        /// <param name="quotes">The message it replies to (0 = none).</param>
        /// <returns>The message, without its content.</returns>
        json::Value OwnersMessage(int64_t quotes = 0)
        {
            json::Value msg = FromOwner(kTextThread);
            auto quoted = json::Value::MkObj();
            quoted.Set(L"message_id", json::Value::MkNum(static_cast<double>(quotes > 0 ? quotes : kTextThread)));
            quoted.Set(L"from", Person(tg->owners.count(quotes) ? 777 : 1, !tg->owners.count(quotes)));
            if (quotes <= 0)
            {
                quoted.Set(L"forum_topic_created", json::Value::MkObj());
            }
            msg.Set(L"reply_to_message", std::move(quoted));
            return msg;
        }

        /// <summary>Types a message in the topic; the poll thread's whole way (_handleMessage).</summary>
        /// <param name="text">The words.</param>
        /// <param name="quotes">The message it replies to (0 = none).</param>
        /// <returns>The message's id. Nothing has been called yet.</returns>
        int64_t Type(const std::wstring& text, int64_t quotes = 0)
        {
            json::Value msg = OwnersMessage(quotes);
            msg.Set(L"text", json::Value::MkStr(text));
            Peer::Receive(*bot, msg);
            return msg.I64At(L"message_id", 0);
        }

        /// <summary>Types a message in another thread, or outside every one.</summary>
        /// <param name="text">The words.</param>
        /// <param name="thread">The thread (0 = none: an app that opens no thread for a message written in "All").</param>
        /// <returns>The message's id. Nothing has been called yet.</returns>
        int64_t TypeIn(const std::wstring& text, int64_t thread)
        {
            json::Value msg = FromOwner(thread);
            msg.Set(L"text", json::Value::MkStr(text));
            Peer::Receive(*bot, msg);
            return msg.I64At(L"message_id", 0);
        }

        /// <summary>
        /// Types a message in the chat's "All" view. The app opens a thread for it, named after its first words, and says so in a service
        /// message; then the message comes: a desktop's lies in that thread, one of Telegram for Android names no thread and lies outside.
        /// </summary>
        /// <param name="text">The words.</param>
        /// <param name="desktop">As a desktop does it; false = as Telegram for Android does.</param>
        /// <returns>The message's id and the thread's. Nothing has been called yet.</returns>
        std::pair<int64_t, int64_t> TypeInAll(const std::wstring& text, bool desktop)
        {
            json::Value opening = FromOwner(0);
            const int64_t thread = opening.I64At(L"message_id", 0); // a thread bears the id of the message that opened it
            tg->owners.erase(thread); // that one is Telegram's, not the owner's
            tg->threads[thread] = text.substr(0, 16);
            auto created = json::Value::MkObj();
            created.Set(L"name", json::Value::MkStr(tg->threads[thread]));
            created.Set(L"is_name_implicit", json::Value::MkBool(true));
            opening.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(thread)));
            opening.Set(L"forum_topic_created", std::move(created));
            Peer::Receive(*bot, opening);
            return { TypeIn(text, desktop ? thread : 0), thread };
        }

        /// <summary>Records a voice note in the topic, already transcribed.</summary>
        /// <param name="words">What it says.</param>
        /// <param name="quotes">The message it replies to (0 = none).</param>
        /// <param name="notCorrected">Why the correction failed ("" = it did not).</param>
        /// <returns>The note's id. Nothing has been called yet.</returns>
        int64_t Say(const std::wstring& words, int64_t quotes = 0, const std::wstring& notCorrected = {})
        {
            json::Value msg = OwnersMessage(quotes);
            auto voice = json::Value::MkObj();
            voice.Set(L"file_id", json::Value::MkStr(L"file"));
            msg.Set(L"voice", std::move(voice));
            Voice::VoiceTranscript heard;
            heard.ok = true;
            heard.text = words;
            heard.correctionError = notCorrected;
            Peer::DeliverVoice(*bot, kTextThread, true, L"", msg, heard);
            return msg.I64At(L"message_id", 0);
        }

        /// <summary>Records a voice note in the topic that is not transcribed yet; the poll thread's whole way. The bot needs
        /// Peer::VoiceEngineThatNeverRuns, or it answers that it cannot read voice notes.</summary>
        /// <param name="quotes">The message it replies to (0 = none).</param>
        /// <returns>The note's id. Nothing has been called yet.</returns>
        int64_t Record(int64_t quotes = 0)
        {
            json::Value msg = OwnersMessage(quotes);
            auto voice = json::Value::MkObj();
            voice.Set(L"file_id", json::Value::MkStr(L"file"));
            msg.Set(L"voice", std::move(voice));
            Peer::Receive(*bot, msg);
            return msg.I64At(L"message_id", 0);
        }

        /// <summary>Sends a file (a document) in the topic; the poll thread's whole way (_handleMessage).</summary>
        /// <param name="name">Its name; its file id is "f-" + name.</param>
        /// <param name="quotes">The message it replies to (0 = none).</param>
        /// <param name="caption">Its caption ("" = none).</param>
        /// <param name="album">Its media_group_id ("" = none).</param>
        /// <param name="size">Its size.</param>
        /// <returns>The message, as a later reply quotes it. Nothing has been called yet.</returns>
        json::Value SendFile(const std::wstring& name, int64_t quotes = 0, const std::wstring& caption = {}, const std::wstring& album = {}, int64_t size = 5000)
        {
            json::Value msg = OwnersMessage(quotes);
            auto doc = json::Value::MkObj();
            doc.Set(L"file_id", json::Value::MkStr(L"f-" + name));
            doc.Set(L"file_unique_id", json::Value::MkStr(L"u-" + name));
            doc.Set(L"file_name", json::Value::MkStr(name));
            doc.Set(L"file_size", json::Value::MkNum(static_cast<double>(size)));
            msg.Set(L"document", std::move(doc));
            if (!caption.empty())
            {
                msg.Set(L"caption", json::Value::MkStr(caption));
            }
            if (!album.empty())
            {
                msg.Set(L"media_group_id", json::Value::MkStr(album));
            }
            Peer::Receive(*bot, msg);
            return msg;
        }

        /// <summary>Types a reply that quotes a message WHOLE, as Telegram quotes one of the owner's (its file included).</summary>
        /// <param name="text">The words.</param>
        /// <param name="quoted">The message replied to.</param>
        /// <returns>The message's id. Nothing has been called yet.</returns>
        int64_t TypeAt(const std::wstring& text, const json::Value& quoted)
        {
            json::Value msg = FromOwner(kTextThread);
            msg.Set(L"reply_to_message", quoted);
            msg.Set(L"text", json::Value::MkStr(text));
            Peer::Receive(*bot, msg);
            return msg.I64At(L"message_id", 0);
        }

        /// <summary>The transcripts of all notes that wait come in, and the tick reads them and what waited behind them.</summary>
        /// <param name="words">What every one of them says.</param>
        void Hear(const std::wstring& words)
        {
            Peer::Transcribe(*bot, words);
            Peer::DropTick(*bot);
        }

        /// <summary>The texts' messages as the owner sees them: the bot's messages in the topic that carry the topic's buttons, top to bottom.</summary>
        /// <returns>Their ids.</returns>
        std::vector<int64_t> Texts() const
        {
            std::vector<int64_t> out;
            for (const auto& [id, m] : tg->chat)
            {
                bool ours = false;
                for (const auto& row : ButtonsOf(m.markup))
                {
                    for (const auto& b : row)
                    {
                        ours = ours || StartsWith(b.callback, Msg::kVoiceTextCallbackPrefix);
                    }
                }
                if (ours && m.thread == kTextThread)
                {
                    out.push_back(id);
                }
            }
            return out;
        }

        /// <summary>What the texts' messages show, top to bottom, joined by " / ".</summary>
        /// <returns>The line.</returns>
        std::wstring Topic() const
        {
            std::wstring out;
            for (const int64_t id : Texts())
            {
                out += (out.empty() ? L"" : L" / ") + Shown(tg->chat.at(id).html);
            }
            return out;
        }

        /// <summary>The labels under a message, as Labels gives them.</summary>
        /// <param name="messageId">The message.</param>
        /// <returns>The line ("" = no buttons, or no such message).</returns>
        std::wstring Under(int64_t messageId) const
        {
            std::wstring out;
            const auto it = tg->chat.find(messageId);
            for (const auto& row : it == tg->chat.end() ? std::vector<std::vector<ChatButton>>{} : ButtonsOf(it->second.markup))
            {
                out += out.empty() ? L"" : L" | ";
                for (size_t i = 0; i < row.size(); ++i)
                {
                    out += (i ? L", " : L"") + row[i].label;
                }
            }
            return out;
        }

        /// <summary>Taps a button by its data without waiting for what it sets off.</summary>
        /// <param name="data">The button's data.</param>
        /// <param name="messageId">The message.</param>
        /// <returns>The tap's id: its toast is in `tg->toasts` once everything is in.</returns>
        std::wstring Tap(std::wstring_view data, int64_t messageId)
        {
            const std::wstring id = L"tap" + std::to_wstring(++taps);
            Peer::Tap(*bot, std::wstring{ data }, kTextThread, messageId, id);
            return id;
        }

        /// <summary>
        /// The owner presses a button they SEE, and the app does its part: a copy goes to the clipboard, the pencil fills the input box, any
        /// other button is a tap that is seen through to its answer.
        /// </summary>
        /// <param name="messageId">The message.</param>
        /// <param name="sign">The start of the button's label.</param>
        /// <returns>The toast; "(no button)" when the message shows none like it.</returns>
        std::wstring Press(int64_t messageId, std::wstring_view sign)
        {
            const auto it = tg->chat.find(messageId);
            if (it == tg->chat.end())
            {
                return L"(no button)";
            }
            for (const auto& row : ButtonsOf(it->second.markup))
            {
                for (const auto& b : row)
                {
                    if (!StartsWith(b.label, sign))
                    {
                        continue;
                    }
                    if (b.copies)
                    {
                        clipboard = *b.copies;
                        return {};
                    }
                    if (b.box)
                    {
                        inputBox = L"@standin_bot " + *b.box;
                        return {};
                    }
                    const std::wstring id = Tap(b.callback, messageId);
                    Run();
                    return tg->toasts.count(id) ? tg->toasts[id] : std::wstring{ L"(no answer)" };
                }
            }
            return L"(no button)";
        }

        /// <summary>
        /// Whether every record's message shows just what it should, stands where it should and answers its own voice note, and nothing waits.
        /// </summary>
        /// <returns>"" when so, else what is wrong.</returns>
        std::wstring Wrong()
        {
            const Msg::MessagingState state = Peer::State(*bot);
            Msg::VoiceTextLook look;
            look.wordButtons = state.voiceTextWordButtons;
            const int64_t now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
            if (!state.voiceTextLeaving.empty())
            {
                return L"message " + std::to_wstring(state.voiceTextLeaving[0].messageId) + L" is still to leave";
            }
            int64_t above = 0;
            for (size_t i = 0; i < state.voiceTextEntries.size(); ++i)
            {
                const auto& e = state.voiceTextEntries[i];
                const std::wstring who = L"message " + std::to_wstring(e.messageId) + L" (" + e.words.text.substr(0, 20) + L")";
                if (e.messageId <= 0 || e.busy || e.posting || e.queued != 0)
                {
                    return who + L" still waits for something";
                }
                if (e.messageId <= std::exchange(above, e.messageId))
                {
                    return who + L" stands above the text before it";
                }
                const auto m = tg->chat.find(e.messageId);
                if (m == tg->chat.end())
                {
                    continue; // the owner deleted it: the bot cannot know before it tries to edit it
                }
                const auto view = Msg::BuildVoiceTextView(state.voiceTextEntries, i, look, now);
                if (m->second.html != view.html || json::Dump(m->second.markup) != json::Dump(Msg::VoiceTextKeyboard(view.rows)))
                {
                    return who + L" shows something else: " + m->second.html.substr(0, 60) + L" [" + Under(e.messageId) + L"]";
                }
                if (!traded && tg->owners.count(e.words.noteMessageId) && m->second.quotes != e.words.noteMessageId)
                {
                    return who + L" answers message " + std::to_wstring(m->second.quotes) + L" instead of its own voice note";
                }
            }
            return {};
        }

        /// <summary>How often the bot says exactly this.</summary>
        /// <param name="html">The message.</param>
        /// <param name="thread">Where (0 = the chat's main view).</param>
        /// <returns>The number of messages.</returns>
        size_t Says(const std::wstring& html, int64_t thread = kTextThread) const
        {
            return static_cast<size_t>(std::count_if(tg->chat.begin(), tg->chat.end(), [&](const auto& m) { return m.second.thread == thread && m.second.html == html; }));
        }

        /// <summary>The last message of the bot in the topic that is no text ("" = none): what it said.</summary>
        /// <returns>The message's HTML.</returns>
        std::wstring LastSaid() const
        {
            std::wstring out;
            const auto texts = Texts();
            for (const auto& [id, m] : tg->chat)
            {
                if (m.thread == kTextThread && std::find(texts.begin(), texts.end(), id) == texts.end())
                {
                    out = m.html;
                }
            }
            return out;
        }
    };

    /// <summary>Compares two lists of calls, or of looks, and prints both when they differ: a failure then says what happened instead.</summary>
    /// <param name="got">What there was.</param>
    /// <param name="want">What there should be.</param>
    /// <returns>Whether they are the same.</returns>
    bool Same(const std::vector<std::wstring>& got, const std::vector<std::wstring>& want)
    {
        if (got != want)
        {
            for (const auto* list : { &got, &want })
            {
                std::wprintf(list == &got ? L"  got: " : L"  not: ");
                for (const auto& s : *list)
                {
                    std::wprintf(L" [%s]", s.substr(0, 90).c_str());
                }
                std::wprintf(L"\n");
            }
        }
        return got == want;
    }

    /// <summary>A bot whose topic holds these texts, every message up to date.</summary>
    /// <param name="texts">The words, top to bottom.</param>
    /// <param name="b">The bot.</param>
    /// <returns>The messages' ids.</returns>
    std::vector<int64_t> Fill(VoiceTextBot& b, const std::vector<std::wstring>& texts)
    {
        for (const auto& t : texts)
        {
            b.Say(t);
            b.Run();
        }
        b.Settle();
        b.tg->calls.clear();
        return b.Texts();
    }
}

void TestVoiceTextService()
{
    std::wprintf(L"\n== TestVoiceTextService (MESSAGING.md 21.66: the real service against a stand-in Telegram - the chat the owner sees, and only the buttons it shows) ==\n");
    using Calls = std::vector<std::wstring>;
    const std::wstring up = L"\x2B06\xFE0F";
    const std::wstring down = L"\x2B07\xFE0F";
    const std::wstring link = L"\U0001F517";
    const std::wstring copy = L"\U0001F4CB";
    const std::wstring pencil = L"\x270F\xFE0F";
    const std::wstring page = L"\U0001F4DD";
    const std::wstring rocket = L"\U0001F680";
    const std::wstring cross = L"\x274C";
    const auto sayAll = [](std::initializer_list<const wchar_t*> texts) { return std::vector<std::wstring>(texts.begin(), texts.end()); };

    // ---- 1. a note's words, and nothing else in their message ----
    {
        VoiceTextBot b;
        const int64_t note = b.Say(L"Move the deploy to Thursday & tell Dana.");
        b.Run();
        const auto first = b.Texts();
        CHECK(first.size() == 1 && b.tg->chat.size() == 1 && b.tg->chat[first[0]].html == L"<code>Move the deploy to Thursday &amp; tell Dana.</code>",
              "a voice note comes back as one message that holds its words and nothing else, copied by one tap");
        CHECK(first.size() == 1 && b.tg->chat[first[0]].quotes == note && b.tg->chat[first[0]].silent && b.tg->chat[first[0]].thread == kTextThread, "silent, in the topic, quoting its note");
        CHECK(b.Under(first[0]) == copy + L", " + pencil + L", " + page + L", " + rocket + L", " + cross, "a text alone has no move and no merge");
        b.Say(L"And book the room.");
        b.Run();
        const auto two = b.Texts();
        CHECK(two.size() == 2 && StartsWith(b.Under(two[1]), up + L", " + link + L", " + copy), "the second can go up, or into the first");
        CHECK(b.Under(first[0]) == copy + L", " + pencil + L", " + page + L", " + rocket + L", " + cross, "the first still looks alone until the next tick");
        b.tg->calls.clear();
        b.Settle();
        CHECK(StartsWith(b.Under(first[0]), down + L", " + copy) && Same(b.tg->calls, Calls{ L"edit " + std::to_wstring(first[0]) }) && b.Wrong().empty(), "which gives it its Down with one edit");
        CHECK(b.tg->reactions[note].empty(), "the note's eyes came off");
        b.Say(L"con pity is slow", 0, L"Claude Code was not found on this PC");
        b.Say(L" \n ");
        b.Settle();
        CHECK(b.Texts().size() == 3 && b.Topic() == L"Move the deploy to Thursday & tell Dana. / And book the room. / con pity is slow" && b.LastSaid() == Msg::VoiceTextNoWordsHtml(),
              "a failed correction and a note without words are told in messages of their own");
        bool told = false;
        for (const auto& [id, m] : b.tg->chat)
        {
            told = told || m.html == Msg::VoiceTextNotCorrectedHtml(L"Claude Code was not found on this PC");
        }
        CHECK(told && b.Wrong().empty(), "with the reason");
    }

    // ---- 2. up and down ----
    const auto each = [](const wchar_t* what, std::initializer_list<int64_t> messages) {
        Calls out;
        for (const int64_t m : messages)
        {
            out.push_back(what + std::wstring{ L" " } + std::to_wstring(m));
        }
        return out;
    };
    const auto joined = [](std::initializer_list<Calls> parts) {
        Calls out;
        for (const auto& part : parts)
        {
            out.insert(out.end(), part.begin(), part.end());
        }
        return out;
    };
    /// The one call that takes several messages away.
    const auto together = [](std::initializer_list<int64_t> messages) {
        std::wstring out = L"delete";
        for (const int64_t m : messages)
        {
            out += L" " + std::to_wstring(m);
        }
        return Calls{ out };
    };
    const Calls answered{ L"answerCallbackQuery" };
    /// Which voice note each text answers, top to bottom, as the owner sees it.
    const auto answers = [](const VoiceTextBot& b) {
        std::vector<int64_t> out;
        for (const int64_t id : b.Texts())
        {
            out.push_back(b.tg->chat.at(id).quotes);
        }
        return out;
    };
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const auto notes = answers(b);
        CHECK(b.Topic() == L"one / two / three" && notes.size() == 3 && notes[0] != 0 && b.tg->owners.count(notes[0]) && b.tg->owners.count(notes[1]) && b.tg->owners.count(notes[2]),
              "three notes, three texts, each the answer to its own voice note");
        CHECK(b.Press(ids[2], up) == L"\x2B06\xFE0F Moved up" && b.Topic() == L"one / three / two" &&
                  Same(b.tg->calls, joined({ each(L"copy", { ids[1] }), each(L"delete", { ids[1] }), answered })),
              "Up: the text above is posted again below, its old message goes, and the button is answered when both are in");
        CHECK(b.Texts()[1] == ids[2] && (answers(b) == std::vector<int64_t>{ notes[0], notes[2], notes[1] }) && b.tg->chat[b.Texts()[2]].silent && b.tg->chat[b.Texts()[2]].thread == kTextThread,
              "the message under the finger stays, and every text still answers its own voice note");
        b.Settle();
        CHECK(b.Wrong().empty() && b.tg->calls.size() == 4 && b.tg->calls[3] == L"edit " + std::to_wstring(ids[2]), "then one edit gives the moved text its Down, and nothing else is asked for");
        b.tg->calls.clear();
        CHECK(b.Press(ids[2], up) == L"\x2B06\xFE0F Moved up", "a second Up on the same message moves the same text on");
        b.Settle();
        CHECK(b.Topic() == L"three / one / two" && b.Texts()[0] == ids[2] && b.Wrong().empty() && (answers(b) == std::vector<int64_t>{ notes[2], notes[0], notes[1] }), "to the top, and the texts below it follow in their order");
        CHECK(b.Under(ids[2]).find(up) == std::wstring::npos && b.Under(b.Texts()[2]).find(down) == std::wstring::npos, "the one at the top has no Up, the one at the bottom no Down");
        const std::wstring tap = b.Tap(L"v2t:up", ids[2]); // from an app that has not shown the last edit yet
        b.Run();
        CHECK(b.tg->toasts[tap] == L"It is the first text already." && b.Topic() == L"three / one / two", "a tap from an outdated screen changes nothing");
        const std::wstring old = b.Tap(L"v2t:up", ids[1]);
        b.Run();
        CHECK(b.tg->toasts[old] == Msg::kVoiceTextUnknownToast, "nor does one on a message that is gone");
    }
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const auto notes = answers(b);
        b.tickNow = [] { return true; }; // the tick thread is never far away
        const std::wstring tap = b.Tap(L"v2t:down", ids[0]);
        const Calls seen = b.Watch();
        CHECK(b.tg->toasts[tap] == L"\x2B07\xFE0F Moved down" && Same(seen, Calls{ L"one / two / three", L"one / two / three / one", L"one / two / three / one / three", L"two / one / three" }),
              "Down: the text goes below its neighbor, and the one that stood below the two follows; the old order stands until the last of them is in, and then it goes at once");
        CHECK(Same(b.tg->calls, joined({ each(L"edit", { ids[1] }), each(L"copy", { ids[0], ids[2] }), together({ ids[0], ids[2] }), answered })),
              "one call for each of them and one that takes the old messages away, and before all of it the edit that tells whether the neighbor is there");
        b.Settle();
        CHECK((answers(b) == std::vector<int64_t>{ notes[1], notes[0], notes[2] }) && b.Wrong().empty() && b.tg->calls.size() == 5,
              "every text answers its own voice note, every new message has the look of its place, and nothing is left to edit");
    }
    {
        // Nine texts: the most a move posts again. Ten: the words trade places instead (far up in a list, further down in this test).
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9" }));
        const auto notes = answers(b);
        CHECK(b.Press(ids[1], up) == L"\x2B06\xFE0F Moved up" && b.Topic() == L"2 / 1 / 3 / 4 / 5 / 6 / 7 / 8 / 9" &&
                  Same(b.tg->calls, joined({ each(L"copy", { ids[0], ids[2], ids[3], ids[4], ids[5], ids[6], ids[7], ids[8] }),
                                           together({ ids[0], ids[2], ids[3], ids[4], ids[5], ids[6], ids[7], ids[8] }),
                                           answered })),
              "the second of nine: eight posts and one call more, and the button is answered when everything stands in its place");
        b.Settle();
        CHECK((answers(b) == std::vector<int64_t>{ notes[1], notes[0], notes[2], notes[3], notes[4], notes[5], notes[6], notes[7], notes[8] }) && b.Texts()[0] == ids[1] && b.Wrong().empty(),
              "all nine answer their own voice notes");
    }
    {
        // Taps while the texts below a moved one still follow it: the screen shows 1 2 3 4 5 6 1, the list is 2 1 3 4 5 6.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4", L"5", L"6" }));
        const std::wstring first = b.Tap(L"v2t:up", ids[1]);
        b.Step();
        CHECK(b.Topic() == L"1 / 2 / 3 / 4 / 5 / 6 / 1", "for a moment a text stands there twice");
        const std::wstring old = b.Tap(L"v2t:send", ids[0]);
        const std::wstring below = b.Tap(L"v2t:down", ids[1]);
        const std::wstring last = b.Tap(L"v2t:up", ids[5]);
        const Calls seen = b.Watch();
        CHECK(b.tg->toasts[old] == Msg::kVoiceTextBusyToast && b.tg->threads.empty(), "a tap on a message that is about to go is told to wait");
        CHECK(b.tg->toasts[below] == Msg::kVoiceTextBusyToast, "and so is a move past the text that stands there now but not in the end");
        CHECK(b.tg->toasts[first] == L"\x2B06\xFE0F Moved up" && b.tg->toasts[last] == L"\x2B06\xFE0F Moved up", "a move of two texts that stand together goes on");
        bool whole = true;
        for (size_t i = 0; i + 1 < seen.size(); ++i)
        {
            whole = whole && StartsWith(seen[i], L"1 / 2 / 3 / 4 / 5 / 6");
        }
        CHECK(whole && seen.back() == L"2 / 1 / 3 / 4 / 6 / 5", "with two moves at once, too, nothing is taken away before the last text stands in its place");
        b.Settle();
        CHECK(b.Wrong().empty() && b.Texts()[0] == ids[1], "and then every message is right");
    }
    {
        // The rest of a move is held up (Telegram parks a post): what has gone down must not stand there twice for long.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4" }));
        b.Tap(L"v2t:up", ids[1]);
        b.Step();
        auto held = Peer::Take(*b.bot);
        CHECK(held && held->method == L"copyMessage" && held->params.I64At(L"message_id", 0) == ids[2], "the next text's post is held");
        Peer::VoiceTextTick(*b.bot);
        b.Run();
        CHECK(b.Topic() == L"1 / 2 / 3 / 4 / 1" && Peer::VoiceTextLooksAt(*b.bot) != INT64_MAX, "the old message waits for the rest of the move");
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextLeaving[0].sinceMs = 1; }); // fifteen seconds later
        Peer::VoiceTextTick(*b.bot);
        b.Run();
        CHECK(b.Topic() == L"2 / 3 / 4 / 1", "but not for ever");
        if (held)
        {
            Peer::Finish(*b.bot, *held, b.tg->Answer(*held)); // Telegram takes posts again
        }
        b.Settle();
        CHECK(b.Topic() == L"2 / 1 / 3 / 4" && b.Wrong().empty(), "and the move goes on where it stopped");
    }
    {
        // The app ends in the middle of a move: the next start finishes it the same way.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4" }));
        b.Tap(L"v2t:up", ids[1]);
        b.Step();
        VoiceTextBot next{ b.tg };
        Peer::Restart(*next.bot, Peer::Saved(*b.bot), false);
        next.tickNow = [] { return true; };
        const Calls seen = next.Watch();
        CHECK(Same(seen, Calls{ L"1 / 2 / 3 / 4 / 1", L"1 / 2 / 3 / 4 / 1 / 3", L"1 / 2 / 3 / 4 / 1 / 3 / 4", L"2 / 1 / 3 / 4" }), "a move that a crash cut off goes on, and no wrong order shows on the way");
        next.Settle();
        CHECK(next.Wrong().empty(), "with every message right in the end");
    }
    {
        // Two taps at once: the second finds the first still on its way.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const std::wstring first = b.Tap(L"v2t:down", ids[0]);
        const std::wstring second = b.Tap(L"v2t:down", ids[0]);
        const std::wstring neighbor = b.Tap(L"v2t:down", ids[1]);
        b.Run();
        CHECK(b.tg->toasts[first] == L"\x2B07\xFE0F Moved down" && b.tg->toasts[second] == Msg::kVoiceTextBusyToast && b.tg->toasts[neighbor] == Msg::kVoiceTextBusyToast,
              "a second tap on either text while they trade places is refused, not guessed at");
        b.Settle();
        CHECK(b.Topic() == L"two / one / three" && b.Wrong().empty(), "and the first one is done once");
        // The same for a text that follows a moved one.
        const auto now = b.Texts();
        b.Tap(L"v2t:up", now[1]);
        b.Step(); // "two" stands below, and "three" is on its way there
        const std::wstring send = b.Tap(L"v2t:send", now[2]);
        const std::wstring drop = b.Tap(L"v2t:delyes", now[2]);
        b.Run();
        CHECK(b.tg->toasts[send] == Msg::kVoiceTextBusyToast && b.tg->toasts[drop] == Msg::kVoiceTextBusyToast && b.tg->threads.empty(), "so is any other tap on a message that is being replaced");
        b.Settle();
        CHECK(b.Topic() == L"one / two / three" && b.Wrong().empty(), "which loses nothing");
    }
    {
        // The owner deleted a neighbor in Telegram, which tells the bot nothing.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three", L"four" }));
        b.tg->chat.erase(ids[1]);
        b.tg->chat.erase(ids[2]);
        CHECK(b.Press(ids[3], up) == L"\x2B06\xFE0F Moved up" && b.Topic() == L"four / one", "a move goes past messages that are gone, to the nearest one that is there");
        b.Settle();
        CHECK(Peer::VoiceTexts(*b.bot).size() == 2 && b.Wrong().empty() && b.Topic() == L"four / one", "and the gone ones are forgotten: a text the owner threw away never comes back");
        const int64_t one = b.Texts()[1];
        b.tg->chat.erase(ids[3]);
        CHECK(b.Press(one, up) == L"It is the first text already." && b.Topic() == L"one", "with nothing left above, it is the first");
        b.Settle();
        CHECK(b.Under(one).find(up) == std::wstring::npos && b.Wrong().empty(), "and its Up goes");
    }
    {
        // Down past a gone one. In the middle of a list the neighbor's look does not change, so only Telegram can say that it is gone.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"zero", L"one", L"two", L"three", L"four" }));
        b.tg->chat.erase(ids[2]);
        CHECK(b.Press(ids[1], down) == L"\x2B07\xFE0F Moved down", "Down with the next text gone");
        b.Settle();
        CHECK(b.Topic() == L"zero / three / one / four" && b.Wrong().empty() && Peer::VoiceTexts(*b.bot).size() == 4, "goes below the nearest one that is there");
        // One further down is gone: it is found out when it should follow.
        const auto now = b.Texts();
        b.tg->chat.erase(now[3]);
        b.Press(now[1], up);
        b.Settle();
        CHECK(b.Topic() == L"three / zero / one" && b.Wrong().empty() && Peer::VoiceTexts(*b.bot).size() == 3, "a deleted text further down is not posted again either");
    }
    {
        // The tapped message is deleted while its neighbor is asked for.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const std::wstring tap = b.Tap(L"v2t:down", ids[0]);
        b.Step();
        b.tg->chat.erase(ids[0]);
        b.Settle();
        CHECK(b.tg->toasts[tap] == Msg::kVoiceTextUnknownToast && b.Topic() == L"two / three" && b.Wrong().empty(), "a text deleted in the middle of its own move is gone, and nothing else moved");
    }
    {
        // Telegram refuses the move.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const auto refuse = [&b](std::wstring_view method, int64_t message, int status, const wchar_t* why) {
            b.tg->fault = [method, message, status, why](const Peer::Item& item) {
                return item.method == method && (message == 0 || item.params.I64At(L"message_id", 0) == message) ? std::optional{ Refused(status, why) } : std::nullopt;
            };
        };
        refuse(L"copyMessage", 0, 403, L"Forbidden: bot was blocked by the user");
        CHECK(b.Press(ids[1], up) == L"Telegram did not take the move: Forbidden: bot was blocked by the user" && b.Topic() == L"one / two / three", "a refused move is told, and nothing moved");
        CHECK(b.Press(ids[0], down) == L"Telegram did not take the move: Forbidden: bot was blocked by the user" && b.Topic() == L"one / two / three", "Down, after the neighbor took its new look, the same");
        refuse(L"editMessageText", 0, 403, L"Forbidden: bot was blocked by the user");
        CHECK(b.Press(ids[0], down) == L"Telegram did not take the move: Forbidden: bot was blocked by the user" && b.Topic() == L"one / two / three", "and when already that is refused");
        b.tg->fault = nullptr;
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {}); // ten minutes later
        b.Settle();
        CHECK(b.Wrong().empty() && b.Topic() == L"one / two / three", "every message gets its own look back");
        // One of the texts that should follow is refused: once and for all, or only now.
        refuse(L"copyMessage", ids[2], 400, L"Bad Request: message can't be copied");
        CHECK(b.Press(ids[1], up) == L"\x2B06\xFE0F Moved up", "the two trade places");
        b.Settle();
        CHECK(b.Topic() == L"two / three / one" && b.Wrong().empty(), "a text that Telegram does not let follow stays, and the bot remembers the order the chat shows");
        const size_t made = b.tg->calls.size();
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {});
        b.Settle();
        CHECK(b.tg->calls.size() == made, "without asking for it again and again");
        const auto now = b.Texts();
        refuse(L"copyMessage", now[2], 403, L"Forbidden: bot was blocked by the user");
        b.Press(now[1], up);
        b.Settle();
        CHECK(b.Topic() == L"three / one / two", "one refused only for now stands in its old place");
        const size_t asked = b.tg->calls.size();
        b.Settle();
        CHECK(b.tg->calls.size() == asked && Peer::VoiceTextLooksAt(*b.bot) > 0, "and is not asked for again at once");
        b.tg->fault = nullptr;
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {}); // ten minutes later
        b.Settle();
        CHECK(b.Topic() == L"three / two / one" && b.Wrong().empty(), "and follows when Telegram takes it");
        // An old message that no bot may delete: its words must not stand there twice, and it must not keep the others there.
        const auto last = b.Texts();
        b.tg->kept = [&last](int64_t id) { return id == last[0]; };
        b.tg->calls.clear();
        b.Press(last[1], up);
        CHECK(b.tg->chat[last[0]].html == Msg::kVoiceTextMovedHtml && b.Under(last[0]).empty() && b.Topic() == L"two / three / one", "it is emptied, with no button left, and the others go");
        CHECK(Same(b.tg->calls, joined({ each(L"copy", { last[0], last[2] }), together({ last[0], last[2] }), each(L"delete", { last[0], last[2] }), each(L"edit", { last[0] }), answered })),
              "Telegram refuses all of them for one, so they are asked for one by one");
        b.Settle();
        CHECK(b.Wrong().empty(), "and every message is right after it");
        b.Press(b.Texts()[2], up);
        b.Settle();
        CHECK(b.Topic() == L"two / one / three" && b.Wrong().empty() && b.tg->chat.count(last[0]) == 1, "the emptied one stays where it is and is in nobody's way");
    }
    {
        // What a text wears goes down with it: a question, a long text shown whole, a look that is still on its way.
        VoiceTextBot b;
        const std::wstring spoken = Times(L"a longer sentence of spoken words. ", 20) + L"It ends here.";
        const auto ids = Fill(b, { spoken, L"two", L"three" });
        b.Press(ids[0], copy);
        b.Press(ids[1], up);
        b.Settle();
        const int64_t whole = b.Texts()[1];
        CHECK(b.tg->chat[whole].html == L"<code>" + spoken + L"</code>" && b.Wrong().empty(), "a text shown whole stays whole below");
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[1].unfoldUntilMs = 1; }); // two minutes later
        b.Settle();
        CHECK(Shown(b.tg->chat[whole].html) == Msg::ShortVoiceText(spoken) && b.Wrong().empty(), "for its time");
        b.Press(whole, cross);
        b.Press(b.Texts()[2], up);
        const int64_t asking = b.Texts()[2];
        CHECK(b.Under(asking) == L"\x274C Yes, delete it, \x25C0 Keep" && b.Press(asking, cross) == Msg::kVoiceTextDeletedToast, "a question goes along, and its answer is about the same text");
        b.Settle();
        CHECK(b.Topic() == L"two / three" && b.Wrong().empty(), "and no other");
        b.Say(L"four");
        b.Settle();
        const auto now = b.Texts();
        b.tg->calls.clear();
        b.Type(L"/words");
        b.Tap(L"v2t:up", now[1]); // before any message has its new look
        b.Settle();
        CHECK(b.Topic() == L"three / two / four" && b.Under(b.Texts()[0]).find(L"Down") != std::wstring::npos && b.Wrong().empty(), "a look that is still to come reaches the new messages");
        CHECK(std::find(b.tg->calls.begin(), b.tg->calls.end(), L"edit " + std::to_wstring(now[2])) == b.tg->calls.end(), "and no message is edited that is about to be replaced");
    }
    {
        // The same with the tick looking between any two calls, and more texts to follow.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4", L"5", L"6" }));
        b.Tap(L"v2t:up", ids[1]);
        b.Step();
        b.Type(L"/words");
        b.tickNow = [] { return true; };
        b.Settle();
        CHECK(b.Topic() == L"2 / 1 / 3 / 4 / 5 / 6" && b.Wrong().empty(), "every message gets the new look");
        CHECK(std::none_of(b.tg->calls.begin(), b.tg->calls.end(), [&ids](const std::wstring& c) { return StartsWith(c, L"edit") && c != L"edit " + std::to_wstring(ids[1]) && c <= L"edit " + std::to_wstring(ids[5]); }),
              "and no call is spent on one that is about to be replaced");
        // A look that is on its way to the text above when that one is posted again.
        const auto now = b.Texts();
        b.tickNow = nullptr;
        b.Type(L"/icons");
        while (Peer::VoiceTexts(*b.bot)[4].queued == 0) // the newest first: the last text has its new look, the one above it is next
        {
            Peer::VoiceTextTick(*b.bot);
            if (Peer::VoiceTexts(*b.bot)[4].queued == 0)
            {
                b.Step();
            }
        }
        b.Tap(L"v2t:up", now[5]);
        b.Settle();
        CHECK(b.Topic() == L"2 / 1 / 3 / 4 / 6 / 5" && b.Wrong().empty(), "its new message waits for no answer about the old one");
    }
    {
        // Words that could not be shown yet: the message still says the old ones, and so does a copy of it.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.Press(ids[0], pencil);
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"editMessageText" ? std::optional{ Refused(403, L"Forbidden: bot was blocked by the user") } : std::nullopt; };
        b.Type(b.inputBox + L" more");
        b.Run();
        b.tg->fault = nullptr;
        b.Press(ids[1], up);
        CHECK(b.Topic() == L"two / one", "a text is posted again with the words its message shows");
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {}); // ten minutes later
        b.Settle();
        CHECK(b.Topic() == L"two / one more" && b.Wrong().empty(), "and gets the ones it should show afterwards");
    }
    {
        // Words that change while their message is replaced.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.Press(ids[0], pencil);
        const std::wstring box = b.inputBox;
        b.Tap(L"v2t:up", ids[1]);
        const int64_t sent = b.Type(box + L" more");
        CHECK(b.tg->owners.count(sent) == 1, "wait for the end of the move");
        b.Settle();
        CHECK(b.Topic() == L"two / one more" && b.tg->owners.count(sent) == 0 && b.Wrong().empty(), "and then go to their text");
        // An edit that is still on its way when the text is copied: the copy may have either words.
        const auto now = b.Texts();
        b.Press(now[0], pencil);
        b.Type(b.inputBox + L" too");
        b.Tap(L"v2t:up", now[1]);
        b.Settle();
        CHECK(b.Topic() == L"one more / two too" && b.Wrong().empty(), "an edit just before the move is not lost either");
    }
    {
        // The recording is gone: the text cannot answer it any more, and goes all the same.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.tg->owners.erase(b.tg->chat[ids[0]].quotes);
        b.Press(ids[1], up);
        b.Settle();
        CHECK(b.Topic() == L"two / one" && b.tg->chat[b.Texts()[1]].quotes == 0 && b.Wrong().empty(), "a text whose voice note was deleted moves without it");
    }
    {
        // Far up in a long list, or with a message no bot can delete any more, the words trade places and the messages stay.
        VoiceTextBot b;
        b.traded = true;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10" }));
        CHECK(b.Press(ids[0], down) == L"\x2B07\xFE0F Moved down" && b.Topic() == L"2 / 1 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10" && b.Texts() == ids &&
                  Same(b.tg->calls, joined({ each(L"edit", { ids[1], ids[0] }), answered })),
              "in two edits, the neighbor's first, and the button is answered when both are in");
        b.Settle();
        CHECK(b.Wrong().empty() && b.tg->calls.size() == 3, "and nothing else has to change");
        // Between the two halves: the neighbor already shows its new words, the tapped one does not.
        b.Tap(L"v2t:up", ids[1]);
        b.Step();
        const std::wstring half = b.Tap(L"v2t:send", ids[1]);
        b.Run();
        CHECK(b.tg->toasts[half] == Msg::kVoiceTextBusyToast && b.Topic() == L"1 / 2 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10", "a tap on a message that still shows the old words is refused: it would act on the new ones");
        // The tapped message is deleted while its words change place: the neighbor's words lose their message.
        b.Tap(L"v2t:up", ids[1]);
        b.Step(); // "2" is in the first message now
        b.tg->chat.erase(ids[1]);
        b.Settle();
        CHECK(b.Topic() == L"2 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10 / 1" && b.Wrong().empty(), "words that lost their message on the way are posted again, never lost");
        // The second half is refused: the words are in no message, until the rest is over.
        const auto now = b.Texts();
        b.Tap(L"v2t:up", now[1]);
        b.Step();
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"editMessageText" ? std::optional{ Refused(403, L"Forbidden: bot was blocked by the user") } : std::nullopt; };
        b.Run();
        b.tg->fault = nullptr;
        CHECK(b.Topic() == L"3 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10 / 1", "a trade cut in its middle leaves one text twice");
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {}); // ten minutes later
        b.Settle();
        CHECK(b.Topic() == L"3 / 2 / 4 / 5 / 6 / 7 / 8 / 9 / 10 / 1" && b.Wrong().empty(), "and the next look puts the other one back");
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"editMessageText" ? std::optional{ Refused(403, L"Forbidden: bot was blocked by the user") } : std::nullopt; };
        CHECK(b.Press(now[1], up) == L"Telegram did not take the move: Forbidden: bot was blocked by the user" && b.Topic() == L"3 / 2 / 4 / 5 / 6 / 7 / 8 / 9 / 10 / 1", "a refused trade is told, and nothing moved");
    }
    {
        // A tap on the message whose words are about to be replaced.
        VoiceTextBot b;
        b.traded = true;
        const std::wstring spoken = Times(L"a longer sentence of spoken words. ", 20) + L"It ends here.";
        const auto ids = Fill(b, { L"1", spoken, L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10" });
        b.Tap(L"v2t:up", ids[1]);
        b.Tap(L"v2t:copy", ids[1]);
        b.Settle();
        CHECK(StartsWith(b.Topic(), Msg::ShortVoiceText(spoken) + L" / 1 / 3 / 4") && b.Wrong().empty() && Same(b.tg->calls, joined({ answered, each(L"edit", { ids[0], ids[1] }), answered })),
              "asks for no look of its own: the end of the trade shows what is right");
    }
    {
        // Two messages that answer each other's voice notes since a trade.
        VoiceTextBot b;
        b.traded = true;
        const auto ids = Fill(b, sayAll({ L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10" }));
        const auto notes = answers(b);
        b.Press(ids[0], down);
        for (int i = 0; i < 2; ++i)
        {
            b.Press(b.Texts()[2], cross);
            b.Press(b.Texts()[2], cross);
        }
        b.Settle();
        CHECK(b.Topic() == L"2 / 1 / 5 / 6 / 7 / 8 / 9 / 10" && answers(b)[0] == notes[0], "a message goes on answering what it was posted for");
        b.Press(b.Texts()[0], down);
        b.Settle();
        CHECK(b.Topic() == L"1 / 2 / 5 / 6 / 7 / 8 / 9 / 10" && answers(b)[1] == notes[1] && b.Wrong().empty(), "but a text that is posted again answers its own voice note, whatever its old message answered");
    }
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[0].postedMs = 1; }); // 48 hours ago and more
        b.traded = true;
        CHECK(b.Press(ids[1], up) == L"\x2B06\xFE0F Moved up" && b.Topic() == L"two / one / three" && b.Texts() == ids, "a text whose old message could not be deleted trades its words");
        b.Settle();
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[0].postedMs = s.voiceTextEntries[1].postedMs; s.voiceTextEntries[1].postedMs = 1; });
        b.tg->calls.clear();
        b.Press(ids[1], up);
        CHECK(b.tg->calls[0] == L"copy " + std::to_wstring(ids[0]), "the tapped text's own age does not matter when it stays where it is");
        b.Settle();
        CHECK(b.Topic() == L"one / two / three" && b.Wrong().empty(), "and everything is in order after it");
    }

    // ---- 3. merge ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const auto notes = answers(b);
        CHECK(b.Press(ids[2], link) == L"\U0001F517 Merged into the text above" && b.Topic() == L"one / two\nthree" &&
                  Same(b.tg->calls, Calls{ L"edit " + std::to_wstring(ids[1]), L"delete " + std::to_wstring(ids[2]), L"answerCallbackQuery" }),
              "a merge appends the text to the one above on ONE new line, then deletes its message");
        b.Settle();
        CHECK(b.Wrong().empty() && b.Under(ids[1]).find(down) == std::wstring::npos, "the merged text is the last one now");
        CHECK((answers(b) == std::vector<int64_t>{ notes[0], notes[1] }), "and it goes on answering the first of its two voice notes");
        CHECK(b.Press(ids[1], link) == L"\U0001F517 Merged into the text above" && b.Topic() == L"one\ntwo\nthree" && b.Texts().size() == 1, "and can be merged again: one text grows");
        b.Settle();
        CHECK(b.Wrong().empty() && Peer::VoiceTexts(*b.bot)[0].words.mergedNotes.size() == 2 && answers(b) == std::vector<int64_t>{ notes[0] }, "it knows every note in it, and answers the first");
        const std::wstring gone = b.Tap(L"v2t:merge", ids[2]);
        b.Run();
        CHECK(b.tg->toasts[gone] == Msg::kVoiceTextUnknownToast, "a tap on a message that was merged away says so");
    }
    {
        // What the merge replaces depends on the order the owner made: "change what merges with what".
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        const auto notes = answers(b);
        b.Press(ids[2], up);
        CHECK(b.Press(ids[2], link) == L"\U0001F517 Merged into the text above" && b.Topic() == L"one\nthree / two", "moved first, then merged: the third goes into the first");
        b.Settle();
        CHECK(b.Wrong().empty() && (answers(b) == std::vector<int64_t>{ notes[0], notes[1] }), "every message is right after it, and answers its own voice note");
        b.Press(b.Texts()[0], down);
        b.Settle();
        CHECK(b.Topic() == L"two / one\nthree" && b.Wrong().empty() && (answers(b) == std::vector<int64_t>{ notes[1], notes[0] }), "a merged text that moves is posted again under the first of its notes");
        b.Press(b.Texts()[1], link);
        b.Settle();
        CHECK(b.Topic() == L"two\none\nthree" && b.Wrong().empty() && answers(b) == std::vector<int64_t>{ notes[1] }, "the text merged INTO decides, not which note was spoken first");
    }
    {
        // A message past 48 hours cannot be deleted by a bot; and one Telegram refuses to delete.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[2].postedMs = 1; });
        b.tg->calls.clear();
        b.Press(ids[2], link);
        CHECK(b.tg->chat[ids[2]].html == Msg::kVoiceTextMergedAwayHtml && b.Under(ids[2]).empty() && b.Topic() == L"one / two\nthree" && b.tg->calls[1] == L"edit " + std::to_wstring(ids[2]),
              "an old message is emptied instead of deleted, with no button left");
        b.tg->kept = [](int64_t) { return true; };
        b.Press(ids[1], link);
        CHECK(b.tg->chat[ids[1]].html == Msg::kVoiceTextMergedAwayHtml && b.Topic() == L"one\ntwo\nthree", "and so is one whose delete is refused");
        b.Settle();
        b.Press(ids[0], cross);
        CHECK(b.Press(ids[0], cross) == Msg::kVoiceTextDeletedToast && b.tg->chat[ids[0]].html == Msg::kVoiceTextDeletedHtml && b.Texts().empty() && b.Wrong().empty(), "or a deleted text's");
    }
    {
        // An edit begun before the merge.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        b.Press(ids[2], pencil);
        const std::wstring box = b.inputBox;
        b.Press(ids[2], link);
        b.Press(ids[1], link);
        const int64_t sent = b.Type(box + L" and more");
        b.Settle();
        CHECK(b.Topic() == L"one\ntwo\nthree and more" && b.tg->owners.count(sent) == 0 && b.Wrong().empty(), "changes its own lines of the merged text, and nothing the merge brought in");
    }

    // ---- 4. copy ----
    const std::wstring longText = Times(L"a longer sentence of spoken words. ", 20) + L"It ends <here>.";
    {
        VoiceTextBot b;
        const auto ids = Fill(b, { L"short & sweet", longText, std::wstring(5000, L'x') + L" end" });
        CHECK(b.Press(ids[0], copy).empty() && b.clipboard == L"short & sweet" && b.tg->calls.empty(), "a short text is copied by the app itself, whole, with no call");
        CHECK(Shown(b.tg->chat[ids[1]].html) == Msg::ShortVoiceText(longText), "a long one is shown short");
        CHECK(b.Press(ids[1], copy) == L"Now tap the words: that copies all of them." && b.tg->chat[ids[1]].html == L"<code>" + Msg::TgEscapeHtml(longText) + L"</code>",
              "its copy button shows it whole, in letters that one tap copies");
        CHECK(b.Press(ids[1], copy).empty() && Shown(b.tg->chat[ids[1]].html) == Msg::ShortVoiceText(longText), "a second tap makes it short again");
        b.Press(ids[1], copy);
        CHECK(Peer::VoiceTextLooksAt(*b.bot) != INT64_MAX, "the bot remembers to look again");
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[1].unfoldUntilMs = 1; }); // two minutes later
        b.Settle();
        CHECK(Shown(b.tg->chat[ids[1]].html) == Msg::ShortVoiceText(longText) && b.Wrong().empty(), "and so does time");
        const size_t before = b.tg->chat.size();
        const std::wstring toast = b.Press(ids[2], copy);
        std::wstring together;
        for (const auto& [id, m] : b.tg->chat)
        {
            together += id > ids[2] ? Shown(m.html) : std::wstring{};
        }
        CHECK(StartsWith(toast, L"The whole text is below, in 2 messages.") && b.tg->chat.size() == before + 2 && together == std::wstring(5000, L'x') + L" end" && b.Texts().size() == 3,
              "a text no single message holds is posted whole below, and those messages are no texts of their own");
    }

    // ---- 5. the pencil ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, { L"we meet on Tuesday", longText });
        b.Press(ids[0], pencil);
        CHECK(b.inputBox.find(L"we meet on Tuesday") != std::wstring::npos && b.tg->calls.empty(), "the whole text is in the input box at once, with no call");
        int64_t sent = b.Type(L"@standin_bot " + b.inputBox.substr(13, b.inputBox.size() - 13 - 7) + L"Friday");
        b.Run();
        CHECK(b.Topic() == L"we meet on Friday / " + Msg::ShortVoiceText(longText) && b.tg->owners.count(sent) == 0, "what the owner sends back replaces the text in its place, and their message is gone");
        CHECK(StartsWith(b.Under(ids[0]), L"\x21A9 Undo | ") && b.Wrong().empty(), "with an Undo above the buttons");
        CHECK(b.Press(ids[0], L"\x21A9") == L"\x21A9 The old words are back." && StartsWith(b.Topic(), L"we meet on Tuesday") && StartsWith(b.Under(ids[0]), L"\x21AA Redo"), "that brings the old words back");
        CHECK(b.Press(ids[0], L"\x21AA") == L"\x21AA The change is back." && StartsWith(b.Topic(), L"we meet on Friday") && b.Wrong().empty(), "and the change again");
        b.Press(ids[1], pencil);
        const std::wstring box = b.inputBox;
        CHECK(box.size() > longText.size() && box.substr(box.size() - longText.size()) == longText, "a long text goes into the box whole, not as it is shown");
        b.Press(ids[1], up); // moved after the edit began
        b.Type(box.substr(0, box.size() - 7) + L"there.");
        b.Settle();
        CHECK(Peer::VoiceTexts(*b.bot)[0].words.text == longText.substr(0, longText.size() - 7) + L"there." && b.Wrong().empty(), "an edit finds its text after a move");
        const auto now = b.Texts();

        // The marker was damaged: the words tell which text it is. When they do not, the owner hears of it.
        sent = b.Type(L"@standin_bot we meet on Friday at noon");
        b.Settle();
        CHECK(b.Topic().find(L"we meet on Friday at noon") != std::wstring::npos && b.tg->owners.count(sent) == 0, "an edit that lost its marker is matched by its words");
        sent = b.Type(L"@standin_bot something else entirely");
        b.Run();
        CHECK(b.LastSaid() == Msg::VoiceTextEditLostHtml() && b.tg->owners.count(sent) == 1, "one that fits no text is told, and stays in the chat");
        b.Press(now[0], pencil);
        sent = b.Type(b.inputBox + std::wstring(4090, L'z'));
        b.Run();
        CHECK(b.LastSaid() == Msg::VoiceTextEditSplitHtml() && b.tg->owners.count(sent) == 1, "one the app cut in two is not used");
        b.Press(now[1], pencil);
        sent = b.Type(b.inputBox.substr(0, b.inputBox.size() - std::wstring{ L"we meet on Friday at noon" }.size()));
        b.Run();
        CHECK(b.LastSaid() == Msg::VoiceTextNotChangedHtml(Msg::VoiceTextChangeResult::Empty, Msg::VoiceTextChangeFrom::Box) && b.Topic().find(L"we meet on Friday at noon") != std::wstring::npos,
              "an edit without words deletes nothing");

        // Two edits of one text, from the same words.
        b.Press(now[1], pencil);
        const std::wstring same = b.inputBox;
        b.Type(same + L" sharp");
        sent = b.Type(same + L" or later");
        b.Settle();
        CHECK(b.Topic().find(L"we meet on Friday at noon sharp") != std::wstring::npos &&
                  b.LastSaid() == Msg::VoiceTextNotChangedHtml(Msg::VoiceTextChangeResult::MovedOn, Msg::VoiceTextChangeFrom::Box) && b.tg->owners.count(sent) == 1,
              "the second does not wipe out the first: it is told, and stays in the chat");
        b.Press(now[1], pencil);
        const std::wstring late = b.inputBox;
        b.Press(now[1], cross);
        b.Press(now[1], cross);
        b.Type(late + L"!");
        b.Settle();
        CHECK(b.LastSaid() == Msg::VoiceTextGoneHtml(Msg::VoiceTextChangeFrom::Box) && b.Texts().size() == 1, "an edit of a text that was deleted meanwhile is told");
    }
    {
        // New words that come in the middle of a move wait for its end.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.Press(ids[0], pencil);
        const std::wstring box = b.inputBox;
        b.Tap(L"v2t:down", ids[0]);
        const int64_t sent = b.Type(box + L" more");
        CHECK(b.tg->owners.count(sent) == 1, "nothing is thrown away yet");
        b.Settle();
        CHECK(b.Topic() == L"two / one more" && b.tg->owners.count(sent) == 0 && b.Wrong().empty(), "then they go to their text, where it is now");
        b.Press(b.Texts()[1], pencil);
        const std::wstring other = b.inputBox;
        b.Tap(L"v2t:merge", b.Texts()[1]);
        b.Type(other + L" word");
        b.Settle();
        CHECK(b.Topic() == L"two\none more word" && b.Wrong().empty(), "and in the middle of a merge: they change their own lines of the merged text");
        b.Say(L"three");
        b.Settle();
        Peer::SetInlineMode(*b.bot, true);
        b.Settle();
        CHECK(b.Press(b.Texts()[0], pencil) == Msg::VoiceTextBoxOffToast(false), "with the bot's inline mode on, the pencil says what to do instead");
    }

    // ---- 6. the editor page ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, { L"first words", L"other words", std::wstring(4500, L'x') });
        const auto openPage = [&b](int64_t text) {
            b.Press(text, L"\U0001F4DD");
            std::pair<int64_t, std::wstring> found{ 0, L"" };
            for (const auto& [id, m] : b.tg->chat)
            {
                for (const auto& row : ButtonsOf(m.markup))
                {
                    found = !row.empty() && !row[0].page.empty() ? std::pair{ id, row[0].page } : found;
                }
            }
            return found;
        };
        const auto pageSaves = [&b](const std::wstring& url, const std::wstring& words) {
            // What the page does with its address, and Telegram with its answer: a service message in the MAIN view.
            const std::wstring rest = url.substr(url.find(L'#') + 1);
            const size_t note = rest.find(L'.');
            const size_t base = rest.find(L'.', note + 1);
            const size_t text = rest.find(L'.', base + 1);
            json::Value msg = b.OwnersMessage();
            std::vector<std::pair<std::wstring, json::Value>> members;
            for (auto& m : msg.members)
            {
                if (m.first != L"message_thread_id" && m.first != L"reply_to_message")
                {
                    members.push_back(std::move(m));
                }
            }
            msg.members = std::move(members);
            auto data = json::Value::MkObj();
            data.Set(L"data", json::Value::MkStr(L"v2t1:" + rest.substr(note + 1, base - note - 1) + L":" + rest.substr(base + 1, text - base - 1) + L"\n" + words));
            data.Set(L"button_text", json::Value::MkStr(L"x"));
            msg.Set(L"web_app_data", std::move(data));
            Peer::Receive(*b.bot, msg);
            b.Settle();
            return msg.I64At(L"message_id", 0);
        };
        const auto [helper, url] = openPage(ids[0]);
        CHECK(helper > 0 && b.tg->chat[helper].html == Msg::VoiceTextSheetHtml() && PageReads(url.substr(url.rfind(L'.') + 1)) == L"first words", "the editor's button stands below the input box, its page holds the text");
        CHECK(b.tg->toasts[L"tap" + std::to_wstring(b.taps)] == Msg::VoiceTextSheetToast(), "and the tap says where to look for it");
        const int64_t service = pageSaves(url, L"first words, edited\nin the page");
        CHECK(b.Topic().find(L"first words, edited\nin the page / other words") == 0 && !b.tg->chat.count(helper) && !b.tg->owners.count(service) && b.Wrong().empty(),
              "what the page saves replaces the text; the button and Telegram's service message are gone");
        const auto second = openPage(ids[1]);
        const auto third = openPage(ids[0]);
        CHECK(second.first > 0 && third.first > 0 && !b.tg->chat.count(second.first) && b.tg->chat.count(third.first), "one button stands at a time");
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextSheetPostedMs = 1; }); // a quarter of an hour later
        b.Settle();
        CHECK(!b.tg->chat.count(third.first), "and it goes by itself when nobody uses it");
        CHECK(StartsWith(b.Press(ids[2], page), L"Too long for the editor") && b.tg->chat.size() == 3, "a text the page could not send back never opens it");

        // Saved after the text changed, or was deleted: those words are nowhere in the chat, so they are posted.
        const auto fourth = openPage(ids[1]);
        b.Press(ids[1], pencil);
        b.Type(b.inputBox + L"!");
        b.Run();
        pageSaves(fourth.second, L"typed in the page");
        CHECK(b.Topic().find(L"other words!") != std::wstring::npos && b.LastSaid() == L"<code>typed in the page</code>", "words that came too late are shown, never dropped");
        const auto fifth = openPage(ids[1]);
        b.Press(ids[1], cross);
        b.Press(ids[1], cross);
        pageSaves(fifth.second, L"for a text that is gone");
        CHECK(b.LastSaid() == L"<code>for a text that is gone</code>" && b.Texts().size() == 2 && b.Wrong().empty(), "and so are the ones for a text that is gone");
        json::Value odd = b.OwnersMessage();
        auto data = json::Value::MkObj();
        data.Set(L"data", json::Value::MkStr(L"something of another version"));
        odd.Set(L"web_app_data", std::move(data));
        Peer::Receive(*b.bot, odd);
        b.Run();
        CHECK(b.LastSaid().find(L"another version") != std::wstring::npos, "an answer this app cannot read is told");
    }

    // ---- 7. saying the change ----
    {
        VoiceTextBot b;
        const auto claude = std::make_shared<StandInClaude>();
        claude->rewrite = [](const Voice::VoiceRewriteRequest& r) {
            Voice::VoiceRewriteResult out;
            out.ok = r.instruction != L"impossible";
            out.text = r.instruction == L"nothing" ? r.text : r.text + L" [" + r.instruction + L"]";
            out.error = L"there is no <second> part";
            return out;
        };
        Peer::SetTranscriber(*b.bot, claude);
        const auto done = [&b] { return Peer::RewritesDone(*b.bot); };
        const int64_t note = b.Say(L"one");
        const auto ids = Fill(b, sayAll({ L"two" }));
        const int64_t spoken = b.Say(L"shorter", ids[0]);
        CHECK(b.WaitFor(done) && b.Topic() == L"one [shorter] / two" && b.tg->reactions[spoken] == Msg::kVoiceTextDoneReaction && b.tg->owners.count(spoken) == 1 && b.Texts().size() == 2,
              "a voice note that replies to a text says what to change; Claude changes it, the note becomes no text, and the recording stays with a done mark");
        CHECK(StartsWith(b.Under(ids[0]), L"\x21A9 Undo") && b.Wrong().empty(), "with an Undo");
        b.Say(L"politer", ids[1]);
        b.Say(L"first", note);
        b.Say(L"second", ids[0]);
        CHECK(b.WaitFor(done) && b.Topic() == L"one [shorter] [first] [second] / two [politer]", "a reply to the text's own voice note is about that text too; several instructions follow each other");
        const int64_t failed = b.Say(L"impossible", ids[1]);
        CHECK(b.WaitFor(done) && b.LastSaid() == Msg::VoiceTextNotRewrittenHtml(L"there is no <second> part") && b.tg->reactions[failed].empty() && b.Topic().find(L"two [politer]") != std::wstring::npos,
              "what Claude could not do is told under it, and the text stays");
        b.Say(L"nothing", ids[1]);
        CHECK(b.WaitFor(done) && b.LastSaid() == Msg::VoiceTextNotChangedHtml(Msg::VoiceTextChangeResult::Same, Msg::VoiceTextChangeFrom::Reply), "and so is a change that changed nothing");
        const size_t asked = claude->asked.size();
        b.Say(L" ", ids[0]);
        b.Run();
        CHECK(claude->asked.size() == asked && b.LastSaid() == Msg::VoiceTextNoWordsHtml(), "a silent voice note changes nothing");
        b.Say(L"a new thought", b.tg->chat.rbegin()->first);
        b.Settle();
        CHECK(claude->asked.size() == asked && b.Topic() == L"one [shorter] [first] [second] / two [politer] / a new thought", "one that replies to something of the bot's that is no text is a text like any other");

        // The text changes while Claude works.
        claude->rewrite = [&b, &ids](const Voice::VoiceRewriteRequest& r) {
            b.Tap(L"v2t:undo", ids[1]);
            Voice::VoiceRewriteResult out;
            out.ok = true;
            out.text = r.text + L" late";
            return out;
        };
        b.Say(L"anything", ids[1]);
        CHECK(b.WaitFor(done) && b.Topic().find(L"/ two") != std::wstring::npos && b.Topic().find(L"late") == std::wstring::npos &&
                  b.LastSaid() == Msg::VoiceTextNotChangedHtml(Msg::VoiceTextChangeResult::MovedOn, Msg::VoiceTextChangeFrom::Reply),
              "words made from a text that is no longer there are not used");
        b.Settle();
        CHECK(b.Wrong().empty(), "every message is right after all that");
    }

    for (const bool inPlace : { false, true }) // the text it is about gets another message, or its message gets another text
    {
        // A reply that has to wait - a voice note until it is transcribed, a typed one behind a voice note - is about the text the owner replied to,
        // whatever moved meanwhile.
        VoiceTextBot b;
        b.traded = inPlace;
        const auto claude = std::make_shared<StandInClaude>();
        claude->rewrite = [](const Voice::VoiceRewriteRequest& r) {
            Voice::VoiceRewriteResult out;
            out.ok = true;
            out.text = r.text + L" [" + r.instruction + L"]";
            return out;
        };
        Peer::SetTranscriber(*b.bot, claude);
        Peer::VoiceEngineThatNeverRuns(*b.bot);
        const auto done = [&b] { return Peer::RewritesDone(*b.bot); };
        const auto ids = Fill(b, inPlace ? sayAll({ L"one", L"two", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10" }) : sayAll({ L"one", L"two" }));
        const std::wstring rest = inPlace ? L" / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10" : L"";
        const int64_t spoken = b.Record(ids[0]);
        b.Press(ids[1], up);
        b.Settle();
        CHECK(b.Topic() == L"two / one" + rest && b.tg->reactions[spoken] == L"\U0001F440" && b.tg->chat.count(ids[0]) == (inPlace ? 1u : 0u), "a text moves while a voice note that replies to it is transcribed");
        b.Hear(L"shorter");
        CHECK(b.WaitFor(done) && b.Topic() == L"two / one [shorter]" + rest && b.tg->reactions[spoken] == Msg::kVoiceTextDoneReaction, "the note changes that text, not the one that took its place, and becomes no text itself");
        b.Settle();
        b.Record();
        const int64_t typed = b.Type(L"longer", b.Texts()[1]);
        b.Press(b.Texts()[1], up);
        b.Settle();
        CHECK(b.Topic() == L"one [shorter] / two" + rest && b.tg->owners.count(typed) == 1, "a typed reply waits behind a voice note, too, and its text moves meanwhile");
        b.Hear(L"last");
        CHECK(b.WaitFor(done) && b.Topic() == L"one [shorter]\nlonger / two" + rest + L" / last" && b.tg->owners.count(typed) == 0, "its words are added to that text, not to the one that took its place");
        b.Settle();
        CHECK(b.Wrong().empty(), "and every message is right after it");
        const int64_t late = b.Record(b.Texts()[0]);
        b.Press(b.Texts()[0], cross);
        b.Press(b.Texts()[0], cross);
        b.Hear(L"politer");
        CHECK(b.WaitFor(done) && b.LastSaid() == Msg::VoiceTextGoneHtml(Msg::VoiceTextChangeFrom::Reply) && b.tg->reactions[late].empty() && b.Topic() == L"two" + rest + L" / last",
              "one whose text was deleted meanwhile says so: an instruction never becomes a text");
        if (!inPlace)
        {
            // A reply that was begun before the move, and comes while the old message still stands there.
            b.Say(L"end");
            b.Settle();
            const auto now = b.Texts();
            CHECK(b.Topic() == L"two / last / end", "three texts");
            b.Tap(L"v2t:up", now[1]);
            b.Step();
            const int64_t reply = b.Type(L"now", now[0]);
            const int64_t said = b.Say(L"then", now[0]);
            CHECK(b.WaitFor(done) && b.Topic() == L"last / two\nnow [then] / end" && b.tg->owners.count(reply) == 0 && b.tg->reactions[said] == Msg::kVoiceTextDoneReaction,
                  "a reply to a message its text has just left is about that text, typed or spoken");
            b.Settle();
            CHECK(b.Wrong().empty(), "wherever it stands");
        }
    }

    // ---- 8. /words, /icons and the other commands ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        b.Type(L"/words");
        b.Settle();
        CHECK(b.Under(ids[1]) == L"\x2B06\xFE0F Up, \x2B07\xFE0F Down, \U0001F517 Merge \x2191 | \U0001F4CB Copy, \x270F\xFE0F Edit, \U0001F4DD Editor | \U0001F680 Send, \x274C Delete" &&
                  b.LastSaid() == Msg::VoiceTextButtonsHtml(true) && b.Wrong().empty(),
              "/words puts words on every text's buttons");
        CHECK(b.tg->calls.size() == 4 && b.tg->calls[1] == L"edit " + std::to_wstring(ids[2]), "with one edit each, the newest text first");
        CHECK(Peer::State(*b.bot).voiceTextWordButtons && b.Press(ids[1], L"\x2B06\xFE0F Up") == L"\x2B06\xFE0F Moved up", "the choice is kept, and the buttons work the same");
        b.Say(L"four");
        b.Settle();
        CHECK(b.Under(b.Texts().back()).find(L"Send") != std::wstring::npos, "a new text has them too");
        b.Type(L"/icons");
        b.Settle();
        CHECK(StartsWith(b.Under(b.Texts()[1]), up + L", " + down) && b.LastSaid() == Msg::VoiceTextButtonsHtml(false) && b.Wrong().empty(), "/icons brings the icons back");
        b.Type(L"/help");
        b.Run();
        CHECK(b.LastSaid() == Msg::VoiceTextHelpHtml(), "/help explains the topic");
        const size_t messages = b.tg->chat.size();
        b.Type(L"/compact");
        b.Run();
        CHECK(b.LastSaid() == Msg::VoiceTextHelpHtml() && b.tg->chat.size() == messages + 1, "and so does a command that belongs to a session");
    }

    // ---- 9. delete ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        CHECK(b.Press(ids[1], cross) == L"Delete this text?" && b.Under(ids[1]) == L"\x274C Yes, delete it, \x25C0 Keep" && b.Topic() == L"one / two / three", "the cross asks first");
        CHECK(b.Press(ids[1], L"\x25C0").empty() && b.Under(ids[1]).find(cross + L" Yes") == std::wstring::npos && b.Texts().size() == 3 && b.Wrong().empty(), "Keep keeps it");
        b.Press(ids[1], cross);
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[1].askUntilMs = 1; }); // two minutes later
        b.Settle();
        CHECK(b.Under(ids[1]).find(L"Yes") == std::wstring::npos && b.Texts().size() == 3, "a question nobody answers goes away");
        b.Press(ids[2], cross);
        CHECK(b.Press(ids[2], cross) == Msg::kVoiceTextDeletedToast && b.Topic() == L"one / two" && b.tg->owners.size() == 3, "Yes deletes the text; the voice note stays");
        b.Settle();
        CHECK(b.Under(ids[1]).find(down) == std::wstring::npos && b.Wrong().empty(), "and the one above it is the last now");
    }

    // ---- 10. a new session ----
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"fix the login & tell me", L"two" }));
        CHECK(StartsWith(b.Press(ids[0], rocket), L"\U0001F680 Sent.") && b.tg->threads.size() == 1 && b.tg->threads.begin()->second == L"fix the login & tell me",
              "the rocket opens a new thread, named after the words");
        const int64_t thread = b.tg->threads.empty() ? 0 : b.tg->threads.begin()->first;
        const auto held = [&b, thread] {
            const auto h = Peer::HeldIn(*b.bot, thread);
            return h && h->size() == 1 && b.tg->chat.rbegin()->second.thread == thread && !b.Under(b.tg->chat.rbegin()->first).empty();
        };
        CHECK(b.WaitFor(held), "the thread holds one message, and asks for the folder under it");
        const auto h = Peer::HeldIn(*b.bot, thread);
        const int64_t prompt = h && !h->empty() ? (*h)[0].I64At(L"message_id", 0) : 0;
        CHECK(h && !h->empty() && (*h)[0].StrAt(L"text") == L"fix the login & tell me" && b.tg->chat[prompt].thread == thread && Shown(b.tg->chat[prompt].html).find(L"from voice2text\nfix the login & tell me") != std::wstring::npos,
              "that message is the words, whole: the session's first prompt");
        CHECK(b.Under(ids[0]).find(L"\x2705") != std::wstring::npos && b.Topic() == L"fix the login & tell me / two" && b.tg->reactions[prompt] == L"\U0001F440", "the text stays, marked as sent");
        CHECK(StartsWith(b.Press(ids[0], L"\x2705"), L"Again? Are you sure?") && b.Under(ids[0]) == L"\U0001F680 Yes, send again, \x25C0 No" && b.tg->threads.size() == 1, "one more tap asks first");
        CHECK(b.Press(ids[0], L"\x25C0").empty() && b.Under(ids[0]).find(L"\x2705") != std::wstring::npos && b.tg->threads.size() == 1, "No leaves it");
        b.Press(ids[0], L"\x2705");
        CHECK(StartsWith(b.Press(ids[0], rocket), L"\U0001F680 Sent.") && b.tg->threads.size() == 2, "Yes opens a second thread");
        const int64_t again = b.tg->threads.rbegin()->first;
        b.WaitFor([&] { return Peer::HeldIn(*b.bot, again) && Peer::HeldIn(*b.bot, again)->size() == 1 && b.tg->chat.rbegin()->second.thread == again && !b.Under(b.tg->chat.rbegin()->first).empty(); });
        b.Press(ids[0], down);
        const auto moved = b.Texts();
        CHECK(b.Under(moved[1]).find(L"\x2705") != std::wstring::npos && b.Under(moved[0]).find(L"\x2705") == std::wstring::npos, "the mark moves with the words");
        b.Press(moved[1], pencil);
        b.Type(b.inputBox + L" now");
        b.Settle();
        CHECK(b.Under(moved[1]).find(rocket) != std::wstring::npos && b.Wrong().empty(), "changed words were never sent: the rocket is back");
    }
    {
        // What can go wrong on the way.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one" }));
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"createForumTopic" ? std::optional{ Refused(400, L"Bad Request: not enough rights") } : std::nullopt; };
        CHECK(b.Press(ids[0], rocket) == L"No thread could be opened: Bad Request: not enough rights" && b.Under(ids[0]).find(rocket) != std::wstring::npos && b.Wrong().empty(), "a refused thread is told, and the text can be sent again");
        b.tg->fault = [](const Peer::Item& item) {
            return item.method == L"sendMessage" && item.params.I64At(L"message_thread_id", 0) != kTextThread ? std::optional{ Refused(400, L"Bad Request: message thread not found") } : std::nullopt;
        };
        CHECK(StartsWith(b.Press(ids[0], rocket), L"The text could not be sent: ") && b.Under(ids[0]).find(rocket) != std::wstring::npos && b.Wrong().empty(), "and so is a thread that did not take the words");
        b.tg->fault = nullptr;
        const std::wstring first = b.Tap(L"v2t:send", ids[0]);
        const std::wstring second = b.Tap(L"v2t:send", ids[0]);
        b.Run();
        CHECK(StartsWith(b.tg->toasts[first], L"\U0001F680 Sent.") && b.tg->toasts[second] == Msg::kVoiceTextBusyToast, "two quick taps open one session");
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) {
            s.topicCreatePausedSinceMs = 1;
            s.topicCreatePauseUntilMs = INT64_MAX / 2;
            s.voiceTextEntries[0].words.sentMs = 0;
        });
        b.Settle();
        const size_t threads = b.tg->threads.size();
        CHECK(StartsWith(b.Press(ids[0], rocket), L"Telegram refuses new threads right now.") && b.tg->threads.size() == threads && b.Wrong().empty(), "while Telegram refuses topics for the chat, none is asked for");
        b.WaitFor([&b] { return Peer::HeldIn(*b.bot, b.tg->threads.rbegin()->first).has_value(); }); // the worker of the send above is done with the bot
    }

    // ---- 11. what Telegram may answer to a post or an edit ----
    {
        VoiceTextBot b;
        b.tg->fault = [](const Peer::Item& item) { return item.params.Find(L"reply_markup") ? std::optional{ Refused(400, L"Bad Request: BUTTON_TYPE_INVALID") } : std::nullopt; };
        b.Say(L"one");
        b.Settle();
        CHECK(b.LastSaid() == L"<code>one</code>" && Peer::VoiceTexts(*b.bot).empty(), "a message Telegram refuses for its buttons goes up without them: the words matter");
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"sendMessage" ? std::optional{ Refused(403, L"Forbidden: bot was blocked by the user") } : std::nullopt; };
        b.Say(L"two");
        b.Settle();
        CHECK(Peer::VoiceTexts(*b.bot).size() == 1 && b.Texts().empty(), "one that could not go at all waits");
        b.tg->fault = nullptr;
        b.Settle();
        CHECK(b.Texts().empty(), "for ten minutes, not a second");
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {});
        b.Settle();
        CHECK(b.Topic() == L"two" && b.Wrong().empty(), "and then it is there");

        // An edit that is refused for good: never asked for again, and its words still reach the owner.
        const auto ids = b.Texts();
        b.Press(ids[0], pencil);
        b.tg->fault = [](const Peer::Item& item) { return item.method == L"editMessageText" ? std::optional{ Refused(400, L"Bad Request: message can't be edited") } : std::nullopt; };
        b.Type(b.inputBox + L" and a half");
        b.Settle();
        b.tg->calls.clear();
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {});
        b.Settle();
        CHECK(b.LastSaid() == L"<code>two and a half</code>" && b.tg->calls.empty(), "new words whose message cannot be edited are posted, and the edit is not tried for ever");
    }
    {
        // A text the owner deletes in Telegram is theirs to throw away, unless it held words they had not seen.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.tg->chat.erase(ids[1]);
        b.Type(L"/words");
        b.Settle();
        CHECK(b.Topic() == L"one" && Peer::VoiceTexts(*b.bot).size() == 1, "a message deleted in Telegram takes its text along");
        b.Press(ids[0], pencil);
        b.tg->chat.erase(ids[0]);
        b.Type(b.inputBox + L" more");
        b.Settle();
        CHECK(b.Topic() == L"one more" && b.Wrong().empty(), "words that were never shown come back in a new message");
    }

    // ---- 12. an earlier build's texts ----
    {
        VoiceTextBot b;
        const std::wstring merge = L"\x2B06\xFE0F Merge";
        const auto oldLook = [&b, &merge](int64_t id, const wchar_t* words, bool button) {
            StandInTelegram::Message m;
            m.thread = kTextThread;
            m.html = std::wstring{ L"\U0001F3A4 <i>" } + words + L"</i>";
            if (button)
            {
                m.markup = Msg::VoiceTextKeyboard({ { Msg::VoiceTextButton{ merge, Msg::VoiceTextButtonKind::Callback, L"v2t:merge", {} } } });
            }
            b.tg->chat[id] = m;
        };
        oldLook(10, L"alpha", false);
        oldLook(20, L"beta", true);
        oldLook(30, L"gamma", true);
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) {
            s.voiceTextEntries = { Entry(10, L"alpha"), Entry(20, L"beta"), Entry(30, L"gamma") };
            for (auto& e : s.voiceTextEntries)
            {
                e.postedMs = 0; // young enough to delete (Entry's date is years ago: 3, "a message past 48 hours")
            }
        });
        Peer::VoiceTextTick(*b.bot, false);
        CHECK(!b.Step(), "nothing is edited before the start's check has found the topic");
        CHECK(b.Press(20, merge) == L"\U0001F517 Merged into the text above" && b.tg->chat[10].html == L"<code>alpha\nbeta</code>" && !b.tg->chat.count(20), "their Merge button still works");
        b.tg->calls.clear();
        b.Settle();
        CHECK(b.Topic() == L"alpha\nbeta / gamma" && b.tg->calls.size() == 1 && b.Wrong().empty(), "and each message gets today's look with one edit");
        b.tg->calls.clear();
        Peer::EditState(*b.bot, [](Msg::MessagingState&) {});
        b.Settle();
        CHECK(b.tg->calls.empty(), "once: a start with nothing to change makes no call");
    }

    // ---- 13. the answers under a note that could not be read: no microphone here, as before in a session's topic ----
    {
        VoiceTextBot b;
        Voice::VoiceTranscript failed;
        failed.error = L"the engine did not answer";
        const json::Value note = b.OwnersMessage();
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", note, failed);
        b.Run();
        const std::wstring here = b.LastSaid();
        Peer::DeliverVoice(*b.bot, kSessionThread, false, L"s-1", b.OwnersMessage(), failed);
        b.Run();
        const std::wstring session = b.tg->chat.rbegin()->second.html;
        CHECK(!here.empty() && !HasMicrophone(here) && here == Msg::WithoutMicrophone(session), "a failed transcription says why here without the microphone");
        CHECK(session == Msg::VoiceNotTranscribedHtml(L"the engine did not answer") && HasMicrophone(session), "a session's topic keeps its own look, microphone included");
        const auto voiceNote = [&b] {
            json::Value msg = b.OwnersMessage();
            auto voice = json::Value::MkObj();
            voice.Set(L"file_id", json::Value::MkStr(L"file"));
            voice.Set(L"duration", json::Value::MkNum(3));
            voice.Set(L"file_size", json::Value::MkNum(9000));
            msg.Set(L"voice", std::move(voice));
            return msg;
        };
        CHECK(Peer::TakeVoice(*b.bot, kTextThread, L"", voiceNote(), false), "a note there while voice notes are off is answered");
        b.Run();
        const std::wstring off = b.LastSaid();
        CHECK(Peer::TakeVoice(*b.bot, kTextThread, L"", voiceNote(), true), "a note there with no transcriber is answered");
        b.Run();
        const std::wstring noEngine = b.LastSaid();
        Peer::TakeVoice(*b.bot, kSessionThread, L"s-1", voiceNote(), false);
        b.Run();
        const std::wstring sessionOff = b.tg->chat.rbegin()->second.html;
        CHECK(!off.empty() && !HasMicrophone(off) && !noEngine.empty() && !HasMicrophone(noEngine) && HasMicrophone(sessionOff) && off == Msg::WithoutMicrophone(sessionOff),
              "a refused note gets the usual words without the microphone here, and with it in a session's topic");
    }

    // ---- 14. the chat's "All" view: it shows the texts and their buttons too, but what is sent from it opens a thread of its own ----
    for (const bool desktop : { false, true })
    {
        using Msg::VoiceTextChangeFrom;
        using Msg::VoiceTextChangeResult;
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"we meet on Tuesday", L"two" }));
        const auto gone = [&b](const std::pair<int64_t, int64_t>& sent) { return b.tg->owners.count(sent.first) == 0 && b.tg->threads.count(sent.second) == 0 && !Peer::HeldIn(*b.bot, sent.second); };
        b.Press(ids[0], pencil);
        const std::wstring old = b.inputBox;
        const std::wstring start = old.substr(0, old.size() - 7);
        auto sent = b.TypeInAll(start + L"Friday", desktop);
        b.Settle();
        CHECK(b.Topic() == L"we meet on Friday / two" && StartsWith(b.Under(ids[0]), L"\x21A9 Undo | ") && b.Wrong().empty(), "an edit sent from the All view changes its text");
        CHECK(gone(sent) && b.tg->threads.empty() && b.tg->chat.size() == 2, "its message and the thread it opened are gone, and no session was begun");
        sent = b.TypeInAll(start + L"Monday", desktop);
        b.Settle();
        CHECK(b.Topic() == L"we meet on Friday / two" && b.Says(Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::MovedOn, VoiceTextChangeFrom::Elsewhere)) == 1 &&
                  b.LastSaid() == L"<code>we meet on Monday</code>" && gone(sent),
              "a second one from the old words is not used: the topic says so and shows them, since their message goes with its thread");
        b.Press(ids[1], pencil);
        const std::wstring late = b.inputBox;
        b.Press(ids[1], cross);
        b.Press(ids[1], cross);
        sent = b.TypeInAll(late + L" more", desktop);
        b.Settle();
        CHECK(b.Says(Msg::VoiceTextGoneHtml(VoiceTextChangeFrom::Elsewhere)) == 1 && b.LastSaid() == L"<code>two more</code>" && gone(sent), "and so are the words for a text that was deleted meanwhile");
        b.Press(ids[0], pencil);
        sent = b.TypeInAll(b.inputBox.substr(0, b.inputBox.size() - std::wstring{ L"we meet on Friday" }.size()), desktop);
        b.Settle();
        CHECK(b.LastSaid() == Msg::VoiceTextNotChangedHtml(VoiceTextChangeResult::Empty, VoiceTextChangeFrom::Elsewhere) && b.Topic() == L"we meet on Friday" && gone(sent), "an edit without words deletes nothing");

        // While a step has the text, the words are nowhere but in their message: it stays, and so does its thread.
        b.Say(L"three");
        b.Settle();
        b.Press(ids[0], pencil);
        const std::wstring now = b.inputBox;
        b.Tap(L"v2t:down", ids[0]);
        const size_t queued = Peer::Queued(*b.bot);
        sent = b.TypeInAll(now + L" or later", desktop);
        CHECK(Peer::Queued(*b.bot) == queued && !gone(sent), "while the text is being moved, nothing is thrown away");
        b.Settle();
        CHECK(b.Topic() == L"three / we meet on Friday or later" && gone(sent) && b.tg->threads.empty() && b.Wrong().empty(), "then the words go to their text, where it is now, and message and thread go");

        // Cut in two by the app: the rest comes to the same thread.
        b.Press(b.Texts()[1], pencil);
        sent = b.TypeInAll(b.inputBox + std::wstring(4090, L'z'), desktop);
        b.Settle();
        CHECK(b.LastSaid() == Msg::VoiceTextEditSplitHtml() && b.tg->chat.rbegin()->second.quotes == 0 && !gone(sent) && b.tg->threads.count(sent.second) == 1 && b.Topic() == L"three / we meet on Friday or later",
              "one the app cut in two is not used, and keeps its thread");
    }
    for (const int app : { 0, 1, 2 }) // Telegram for Android, a desktop, an app that opens no thread
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        const auto write = [&b, app](const std::wstring& command) {
            app == 2 ? b.TypeIn(command, 0) : b.TypeInAll(command, app == 1).first;
            b.Settle();
        };
        write(L"/words");
        CHECK(b.Under(ids[0]).find(L"Send") != std::wstring::npos && b.Says(Msg::VoiceTextButtonsHtml(true), 0) == 1 && b.LastSaid().empty() && b.tg->threads.empty() && b.Wrong().empty(),
              "/words typed in the All view does the same, is answered there, and leaves no thread");
        write(L"/icons");
        CHECK(b.Under(ids[0]).find(L"Send") == std::wstring::npos && b.Says(Msg::VoiceTextButtonsHtml(false), 0) == 1 && b.LastSaid().empty() && b.tg->threads.empty() && b.Wrong().empty(), "and so does /icons");
        b.Press(ids[0], pencil);
        write(b.inputBox + L"!");
        CHECK(b.Topic() == L"one! / two" && b.tg->threads.empty() && b.Wrong().empty(), "the pencil works there in every app");
    }
    {
        // What is none of the topic's business, and a thread that is more than an edit's.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"we meet on Tuesday" }));
        const auto picker = [&b](int64_t thread, size_t messages) {
            const auto held = Peer::HeldIn(*b.bot, thread);
            return held && held->size() == messages && b.tg->chat.rbegin()->second.thread == thread && !b.Under(b.tg->chat.rbegin()->first).empty();
        };
        const int64_t thread = b.TypeInAll(L"@standin_bot we meet on Tuesday", false).second;
        CHECK(b.WaitFor([&] { return picker(thread, 1); }) && b.Topic() == L"we meet on Tuesday" && b.LastSaid().empty(), "words without the marker begin a new session, as any words in the All view do");
        b.Press(ids[0], pencil);
        const int64_t edit = b.TypeIn(b.inputBox + L" at noon", thread);
        b.Settle();
        CHECK(b.Topic() == L"we meet on Tuesday at noon" && b.tg->owners.count(edit) == 0 && b.tg->threads.count(thread) == 1 && picker(thread, 1), "an edit sent into that thread is used, and the session being set up there stays");
        b.TypeIn(L"/words", thread);
        b.Settle();
        CHECK(!Peer::State(*b.bot).voiceTextWordButtons, "a command written there is that session's");
        SessionInfo s = MakeSession(L"s-1", SessionState::WaitingForInput);
        s.live = true;
        s.started = true;
        b.registry->Upsert(s);
        Msg::TopicRecord topic;
        topic.sessionId = L"s-1";
        topic.threadId = kSessionThread;
        topic.title = s.title;
        Peer::AddTopic(*b.bot, topic);
        b.TypeIn(L"/words", kSessionThread);
        b.Settle();
        CHECK(!Peer::State(*b.bot).voiceTextWordButtons && b.registry->Get(L"s-1")->queue.size() == 1, "and so is one in a session's topic");
        b.Press(ids[0], pencil);
        b.TypeIn(b.inputBox + L" sharp", kSessionThread);
        b.Settle();
        CHECK(b.Topic() == L"we meet on Tuesday at noon sharp" && b.registry->Get(L"s-1")->queue.size() == 1 && b.Wrong().empty(), "an edit pasted into a session's topic changes its text, and the session gets nothing");
        b.WaitFor([&] { return picker(thread, 2); }); // the worker that set up the thread is done with the bot
    }

    // ---- 15. typed words: a text at once, or added to the text they reply to ----
    const auto neverAsked = [](const Voice::VoiceRewriteRequest&) { return Voice::VoiceRewriteResult{}; }; // a Claude whose `asked` has to stay empty
    {
        VoiceTextBot b;
        const auto claude = std::make_shared<StandInClaude>();
        claude->rewrite = neverAsked;
        Peer::SetTranscriber(*b.bot, claude);
        const int64_t typed = b.Type(L"Move the deploy to Thursday & tell Dana.");
        b.Run();
        const auto first = b.Texts();
        CHECK(first.size() == 1 && b.tg->chat.size() == 1 && b.tg->chat[first[0]].html == L"<code>Move the deploy to Thursday &amp; tell Dana.</code>",
              "a typed message comes back at once as a text that holds its words and nothing else");
        CHECK(first.size() == 1 && b.tg->chat[first[0]].quotes == typed && b.tg->chat[first[0]].silent && b.tg->chat[first[0]].thread == kTextThread && b.tg->owners.count(typed) == 1,
              "silent, in the topic, quoting the message, which stays");
        CHECK(first.size() == 1 && b.Under(first[0]) == copy + L", " + pencil + L", " + page + L", " + rocket + L", " + cross && b.Wrong().empty(), "with the buttons of a voice note's text");

        // Words copied from the chat bring the microphone of the bot's echo along.
        b.Type(L"\U0001F3A4 And book the room.");
        b.Type(L"\U0001F399\xFE0F \U0001F3A4\nTest the \U0001F3A4 first, \U0001F3A4");
        b.Settle();
        CHECK(b.Topic() == L"Move the deploy to Thursday & tell Dana. / And book the room. / Test the \U0001F3A4 first, \U0001F3A4" && b.Wrong().empty(),
              "a microphone in front of the words goes, two of them as well; any other is a word of the owner's");
        const int64_t alone = b.Type(L"\U0001F3A4");
        b.Settle();
        CHECK(b.Texts().size() == 3 && b.LastSaid() == Msg::VoiceTextNoWordsHtml(true) && b.tg->owners.count(alone) == 1, "a microphone alone is no text, and is told so");

        // Changed in Telegram afterwards, as nobody can change a recording.
        json::Value edit = b.OwnersMessage();
        for (auto& member : edit.members)
        {
            if (member.first == L"message_id")
            {
                member.second = json::Value::MkNum(static_cast<double>(typed));
            }
        }
        edit.Set(L"text", json::Value::MkStr(L"Move it to Friday."));
        Peer::Receive(*b.bot, edit, true);
        b.Settle();
        CHECK(StartsWith(b.Topic(), L"Move the deploy to Thursday & tell Dana. / And book") && b.Texts().size() == 3, "an edit of the message changes nothing: its text has buttons for that");
        b.Type(longText);
        b.Settle();
        CHECK(b.Texts().size() == 4 && Shown(b.tg->chat[b.Texts()[3]].html) == Msg::ShortVoiceText(longText) && Peer::VoiceTexts(*b.bot)[3].words.text == longText && b.Wrong().empty(),
              "a long one is kept whole and shown short");
        CHECK(claude->asked.empty() && Peer::RewritesDone(*b.bot), "and Claude is asked for nothing");
    }
    {
        // The message that brought the words is their note: whatever goes with a voice note goes with it too.
        VoiceTextBot b;
        const int64_t one = b.Type(L"one");
        const int64_t two = b.Say(L"two");
        const int64_t three = b.Type(L"three");
        b.Settle();
        CHECK(b.Topic() == L"one / two / three" && (answers(b) == std::vector<int64_t>{ one, two, three }) && b.Wrong().empty(), "typed and spoken words make one list, each text the answer to its own message");
        b.Press(b.Texts()[2], up);
        b.Settle();
        CHECK(b.Topic() == L"one / three / two" && (answers(b) == std::vector<int64_t>{ one, three, two }) && b.Wrong().empty(), "their texts move");
        b.Press(b.Texts()[1], link);
        b.Settle();
        CHECK(b.Topic() == L"one\nthree / two" && answers(b)[0] == one && b.Wrong().empty(), "and merge");
        const int64_t late = b.Type(L"four", three);
        b.Settle();
        CHECK(b.Topic() == L"one\nthree\nfour / two" && b.tg->owners.count(late) == 0 && b.tg->owners.count(three) == 1 && b.Wrong().empty(), "a reply to a message whose text was merged away is added to the merged text");
        b.Press(b.Texts()[0], cross);
        CHECK(b.Press(b.Texts()[0], cross) == Msg::kVoiceTextDeletedToast && b.Topic() == L"two" && b.tg->owners.size() == 3, "a deleted text leaves the messages it came from in the chat");
    }
    {
        // A typed reply does what the merge does, with the message it is.
        VoiceTextBot b;
        const auto claude = std::make_shared<StandInClaude>();
        claude->rewrite = neverAsked;
        Peer::SetTranscriber(*b.bot, claude);
        const int64_t note = b.Say(L"one");
        const auto ids = Fill(b, sayAll({ L"two" }));
        const int64_t reply = b.Type(L"\U0001F3A4 \n and lunch ", ids[0]);
        b.Run();
        CHECK(b.Topic() == L"one\nand lunch / two" && b.Texts() == ids && b.tg->chat.size() == 2 && b.tg->owners.count(reply) == 0 &&
                  Same(b.tg->calls, Calls{ L"edit " + std::to_wstring(ids[0]), L"delete " + std::to_wstring(reply) }),
              "a typed reply is added to its text on ONE new line, without its microphone; then its message goes");
        CHECK(StartsWith(b.Under(ids[0]), L"\x21A9 Undo | ") && answers(b)[0] == note && b.Wrong().empty(), "the text stays in its place, under its own voice note, with an Undo");
        CHECK(b.Press(ids[0], L"\x21A9") == L"\x21A9 The old words are back." && b.Topic() == L"one / two", "that takes the added words out again");
        CHECK(b.Press(ids[0], L"\x21AA") == L"\x21AA The change is back." && b.Topic() == L"one\nand lunch / two" && b.Wrong().empty(), "and puts them back");
        b.Type(L"at noon", note);
        b.Type(L"with Dana", ids[0]);
        b.Settle();
        CHECK(b.Topic() == L"one\nand lunch\nat noon\nwith Dana / two" && b.Wrong().empty(), "a reply to the voice note is about its text too, and the next one goes below it");
        const int64_t silent = b.Type(L"\U0001F3A4 ", ids[0]);
        b.Settle();
        CHECK(b.Topic() == L"one\nand lunch\nat noon\nwith Dana / two" && b.LastSaid() == Msg::VoiceTextNoWordsHtml(true) && b.tg->owners.count(silent) == 1, "a reply without words adds nothing, and is told so");
        CHECK(claude->asked.empty() && Peer::RewritesDone(*b.bot), "and Claude is asked for nothing");
    }
    {
        // What a text wears belongs to the words it had: the mark of a sent text, a question.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[0].words.sentMs = 5; });
        b.Settle();
        CHECK(b.Under(ids[0]).find(L"\x2705") != std::wstring::npos, "a text that was sent");
        b.Type(L"more", ids[0]);
        b.Press(ids[1], cross);
        b.Type(L"more", ids[1]);
        b.Settle();
        CHECK(b.Topic() == L"one\nmore / two\nmore" && b.Under(ids[0]).find(rocket) != std::wstring::npos && b.Under(ids[1]).find(L"Yes") == std::wstring::npos && b.Wrong().empty(),
              "with more words it was never sent, and a question about the shorter one is over");
    }
    {
        // A reply that is quicker than the text it is about.
        VoiceTextBot b;
        Peer::VoiceEngineThatNeverRuns(*b.bot);
        const int64_t note = b.Say(L"one"); // its post still waits
        b.Type(L"and lunch", note);
        b.Settle();
        CHECK(b.Topic() == L"one\nand lunch" && b.Wrong().empty(), "one to a voice note whose text is on its way is added to it");
        const int64_t recording = b.Record();
        const int64_t reply = b.Type(L"and dinner", recording);
        b.Settle();
        CHECK(b.Topic() == L"one\nand lunch" && b.tg->owners.count(reply) == 1, "one to a voice note that is still being transcribed waits for its words");
        b.Hear(L"two");
        b.Settle();
        CHECK(b.Topic() == L"one\nand lunch / two\nand dinner" && b.tg->owners.count(reply) == 0 && b.Wrong().empty(), "and is added to them");
    }
    {
        // A reply to something that is no text.
        VoiceTextBot b;
        Fill(b, sayAll({ L"one" }));
        const int64_t command = b.Type(L"/help");
        b.Run();
        const int64_t help = b.tg->chat.rbegin()->first;
        const int64_t lost = b.Type(L"a thought", help);
        b.Settle();
        CHECK(b.Topic() == L"one / a thought" && answers(b)[1] == lost && b.tg->owners.count(lost) == 1 && b.LastSaid() == Msg::VoiceTextReplyLostHtml() && b.Wrong().empty(),
              "of the bot's: the words are a text of their own, and the topic says why");
        const size_t messages = b.tg->chat.size();
        b.Type(L"about my own message", command);
        b.Settle();
        CHECK(b.Topic() == L"one / a thought / about my own message" && b.tg->chat.size() == messages + 1 && b.Wrong().empty(), "of the owner's own: a text like any other, with no remark");
    }
    {
        // Words that cannot be added are never lost.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        Peer::EditState(*b.bot, [](Msg::MessagingState& s) { s.voiceTextEntries[0].words.text = std::wstring(Msg::kVoiceTextMergedMaxChars - 3, L'x'); });
        b.Settle();
        b.Type(L"ab", ids[0]);
        b.Settle();
        CHECK(Peer::VoiceTexts(*b.bot)[0].words.text.size() == Msg::kVoiceTextMergedMaxChars && b.Texts().size() == 2 && b.Wrong().empty(), "a text takes as much as a merge may make");
        const int64_t more = b.Type(L"c", ids[0]);
        b.Settle();
        CHECK(Peer::VoiceTexts(*b.bot)[0].words.text.size() == Msg::kVoiceTextMergedMaxChars && b.Texts().size() == 3 && Shown(b.tg->chat[b.Texts()[2]].html) == L"c" && answers(b)[2] == more &&
                  b.tg->owners.count(more) == 1 && b.LastSaid() == Msg::VoiceTextNotChangedHtml(Msg::VoiceTextChangeResult::TooLong, Msg::VoiceTextChangeFrom::Append) && b.Wrong().empty(),
              "and not a letter more: the words are a text of their own, and the topic says why");
    }
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two", L"three" }));
        b.Tap(L"v2t:down", ids[0]);
        const int64_t late = b.Type(L"late", ids[0]); // waits for the end of the move
        b.tg->chat.erase(ids[0]); // the owner throws the text away in Telegram, before it could be posted again
        b.Settle();
        CHECK(b.Topic() == L"two / three / late" && answers(b)[2] == late && b.LastSaid() == Msg::VoiceTextGoneHtml(Msg::VoiceTextChangeFrom::Append) && b.Wrong().empty(),
              "words that waited for a text that is gone by then are a text of their own too");
    }
    {
        // Several replies around a step: they stand in the text in the order they were written in.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one", L"two" }));
        b.Tap(L"v2t:down", ids[0]);
        b.Type(L"first", ids[0]);
        b.Run(); // the move is over, but no tick has looked at what waits for its end
        const int64_t second = b.Type(L"second", b.Texts()[1]);
        b.Run();
        CHECK(b.Topic() == L"two / one" && b.tg->owners.count(second) == 1, "words do not get ahead of others that wait for the same text, though nothing holds the text any more");
        b.Settle();
        CHECK(b.Topic() == L"two / one\nfirst\nsecond" && b.tg->owners.count(second) == 0 && b.Wrong().empty(), "they follow them");
        b.Tap(L"v2t:merge", b.Texts()[1]);
        b.Type(L"third", b.Texts()[1]);
        b.Type(L"fourth", b.Texts()[0]);
        b.Settle();
        CHECK(b.Topic() == L"two\none\nfirst\nsecond\nthird\nfourth" && b.Wrong().empty(), "in the middle of a merge they go to the end of the merged text, whichever of the two texts they replied to");
    }

    // ---- 16. a picture, a file or a video sent as a reply is linked to the text (21.69) ----
    const std::wstring clip = L"\U0001F4CE";
    const std::wstring takeOff = L"\x2716";
    const std::wstring linked{ Msg::kDropLinkedReaction };
    {
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"the invoice", L"two" }));
        const json::Value file = b.SendFile(L"a.pdf", ids[0]);
        const int64_t fileId = file.I64At(L"message_id", 0);
        b.Settle();
        CHECK(b.Topic() == L"the invoice / two" && b.Under(ids[0]).rfind(clip + L" a.pdf | ", 0) == 0 && b.tg->reactions[fileId] == linked && b.tg->owners.count(fileId) == 1 && b.Wrong().empty(),
              "the text holds the owner's words alone; a row under them names the file, which says it is linked and stays");
        CHECK(b.Press(ids[0], clip) == Msg::kVoiceTextFilesToast && b.Under(ids[0]) == takeOff + L" 1. a.pdf | \x25C0 Back", "the row lists the files, each with a cross");
        CHECK(b.Press(ids[0], L"\x25C0").empty() && b.Under(ids[0]).rfind(clip, 0) == 0, "and back");
        b.Press(ids[0], clip);
        CHECK(b.Press(ids[0], takeOff) == Msg::VoiceTextUnlinkedToast(L"a.pdf") && b.Under(ids[0]).find(clip) == std::wstring::npos && b.tg->reactions[fileId].empty() && b.tg->owners.count(fileId) == 1 && b.Wrong().empty(),
              "the cross takes the file off the text; its message stays, without the mark");

        // Replying with it again links it again, and a deleted text leaves its files alone.
        const json::Value again = b.SendFile(L"b.pdf", ids[1]);
        b.Settle();
        b.Press(ids[1], cross);
        b.Press(ids[1], cross);
        b.Settle();
        CHECK(b.Topic() == L"the invoice" && b.tg->reactions[again.I64At(L"message_id", 0)].empty() && b.tg->owners.count(again.I64At(L"message_id", 0)) == 1, "deleted: the file's mark goes, its message stays");
    }
    {
        // An album is gathered and linked together; a caption goes to the end of the text.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"compare these" }));
        const json::Value one = b.SendFile(L"1.pdf", ids[0], L"", L"al");
        b.SendFile(L"2.pdf", 0, L"the second one is newer", L"al");
        b.SendFile(L"3.pdf", 0, L"", L"al");
        Peer::CloseGathered(*b.bot);
        Peer::DropTick(*b.bot);
        b.Settle();
        CHECK(b.Topic() == L"compare these\nthe second one is newer" && b.Under(ids[0]).find(clip + L" 3 files | ") != std::wstring::npos && b.tg->reactions[one.I64At(L"message_id", 0)] == linked && b.Wrong().empty(),
              "an album is one link with one mark, and its caption is words like any typed reply's");
        CHECK(b.Press(ids[0], L"\x21A9") == L"\x21A9 The old words are back." && b.Topic() == L"compare these" && b.Under(ids[0]).find(clip + L" 3 files | ") != std::wstring::npos, "an undo takes the words out again; the files stay");
    }
    {
        // A file with no text to link to: it waits for words, and words that reply to it make a text with it.
        VoiceTextBot b;
        const json::Value file = b.SendFile(L"pic.pdf");
        b.Settle();
        CHECK(b.Texts().empty() && b.LastSaid() == Msg::VoiceTextFilesHtml(Msg::VoiceTextFilesAnswer::NoText, true, false) && b.tg->owners.count(file.I64At(L"message_id", 0)) == 1, "a file alone, replying to nothing, is told how to be linked");
        b.TypeAt(L"about this picture", file);
        b.Settle();
        CHECK(b.Texts().size() == 1 && b.Topic() == L"about this picture" && b.Under(b.Texts()[0]).rfind(clip + L" pic.pdf | ", 0) == 0 && b.tg->reactions[file.I64At(L"message_id", 0)] == linked && b.Wrong().empty(),
              "words that reply to it become a text that has the file");
        // A caption alone makes one too.
        const json::Value captioned = b.SendFile(L"c.pdf", 0, L"look at this");
        b.Settle();
        CHECK(b.Texts().size() == 2 && b.Topic() == L"about this picture / look at this" && b.Under(b.Texts()[1]).rfind(clip + L" c.pdf | ", 0) == 0 &&
                  b.tg->chat[b.Texts()[1]].quotes == captioned.I64At(L"message_id", 0) && b.Wrong().empty(),
              "a caption with no text to link to is a text of its own, answering its file");
    }
    {
        // Too large for a bot.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"one" }));
        b.SendFile(L"big.zip", ids[0], L"", L"", static_cast<int64_t>(Msg::kDropMaxBytes) + 5);
        b.Settle();
        CHECK(b.LastSaid() == Msg::DropNotLinkedHtml({ L"big.zip: " + Msg::DropTooLargeWhy(static_cast<int64_t>(Msg::kDropMaxBytes) + 5) }) && b.Under(ids[0]).find(clip) == std::wstring::npos && b.Wrong().empty(),
              "a file a bot cannot download is refused when it arrives, and links nothing");
    }
    {
        // A file that replies to a voice note that is still being transcribed waits for its words.
        VoiceTextBot b;
        Peer::VoiceEngineThatNeverRuns(*b.bot);
        const int64_t recording = b.Record();
        const json::Value file = b.SendFile(L"v.pdf", recording);
        b.Settle();
        CHECK(b.Texts().empty() && b.LastSaid().empty(), "it waits, and nothing is said yet");
        b.Hear(L"two");
        b.Settle();
        CHECK(b.Topic() == L"two" && b.Under(b.Texts()[0]).rfind(clip + L" v.pdf | ", 0) == 0 && b.tg->reactions[file.I64At(L"message_id", 0)] == linked && b.Wrong().empty(), "then it is linked to them");
    }
    {
        // The rocket takes the files along, and one linked afterwards still gets to the prompt while it waits.
        VoiceTextBot b;
        const auto ids = Fill(b, sayAll({ L"fix the login" }));
        b.SendFile(L"log.pdf", ids[0]);
        b.Settle();
        CHECK(StartsWith(b.Press(ids[0], rocket), L"\U0001F680 Sent."), "sent");
        const int64_t thread = b.tg->threads.empty() ? 0 : b.tg->threads.begin()->first;
        const auto held = [&b, thread](size_t count) {
            return [&b, thread, count] {
                const auto h = Peer::HeldIn(*b.bot, thread);
                return h && h->size() == count;
            };
        };
        CHECK(b.WaitFor(held(1)), "the thread holds the prompt");
        auto h = Peer::HeldIn(*b.bot, thread);
        const std::wstring prompt = h && !h->empty() ? (*h)[0].StrAt(L"text") : std::wstring{};
        const int64_t post = h && !h->empty() ? (*h)[0].I64At(L"message_id", 0) : 0;
        CHECK(prompt.rfind(L"fix the login\n@\"", 0) == 0 && Msg::FindDropMentions(prompt).size() == 1, "the prompt is the words, with the file's mention on a line of its own");
        CHECK(Shown(b.tg->chat[post].html).find(L"fix the login\n\U0001F4CE log.pdf") != std::wstring::npos, "and the thread shows the file by its name, never the temporary path");
        const json::Value late = b.SendFile(L"more.pdf", ids[0]);
        b.Settle();
        CHECK(b.WaitFor(held(2)) && b.Under(ids[0]).find(L"\x2705") != std::wstring::npos && b.Wrong().empty(), "a file linked afterwards goes to the thread too, and the text stays sent");
        h = Peer::HeldIn(*b.bot, thread);
        const json::Value* quoted = h && h->size() == 2 ? Msg::QuotedMessageOf((*h)[1], thread) : nullptr;
        CHECK(quoted && quoted->I64At(L"message_id", 0) == post && (*h)[1].I64At(L"message_id", 0) == late.I64At(L"message_id", 0), "as the owner's own message, replying to the prompt");
        b.Settle();
        CHECK(Shown(b.tg->chat[post].html).find(L"\U0001F4CE more.pdf") != std::wstring::npos, "which the thread's message names now");
    }
}

void TestVoiceTextCrash()
{
    std::wprintf(L"\n== TestVoiceTextCrash (MESSAGING.md 21.66.8: the app ends after each single call of each step; the next start shows every word) ==\n");
    // The state file is the real one here: what a crash leaves is what was on the disk at that moment.
    wchar_t temp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, temp);
    const std::filesystem::path root = std::filesystem::path{ temp } / (L"am-v2t-crash-" + std::to_wstring(::GetCurrentProcessId()));
    std::error_code ec;
    const std::filesystem::path file = root / L"messaging" / L"telegram" / L"state.json";

    /// One thing the owner does, and the topics it may leave.
    struct Deed
    {
        const char* name;
        std::function<void(VoiceTextBot&, const std::vector<int64_t>&)> act; // starts it: the calls it sets off are still to be made
        std::vector<std::wstring> outcomes; // the topic afterwards: before or after, never anything in between
        std::vector<std::wstring> texts{ L"one", L"two", L"three" }; // the topic before it
        bool trades{ false }; // it trades words between two messages: they may answer each other's voice notes
    };
    const std::wstring before = L"one / two / three";
    const std::wstring longText = Times(L"Every message must show its own words. ", 9);
    /// The middle text was something else long before the deed: its message shows that, and the disk knows it.
    const auto already = [](VoiceTextBot& b, const std::function<void(Msg::VoiceTextWords&)>& change) {
        Peer::EditState(*b.bot, [&change](Msg::MessagingState& s) { change(s.voiceTextEntries[1].words); });
        b.Settle();
        Peer::SaveNow(*b.bot);
    };
    const std::vector<Deed> deeds{
        { "up", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:up", ids[1]); }, { before, L"two / one / three" } },
        { "down", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:down", ids[1]); }, { before, L"one / three / two" } },
        { "down from the top", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:down", ids[0]); }, { before, L"two / one / three" } },
        { "up with more to follow", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:up", ids[1]); }, { L"1 / 2 / 3 / 4 / 5", L"2 / 1 / 3 / 4 / 5" }, { L"1", L"2", L"3", L"4", L"5" } },
        { "far up",
          [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:up", ids[1]); },
          { L"1 / 2 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10", L"2 / 1 / 3 / 4 / 5 / 6 / 7 / 8 / 9 / 10" },
          { L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"10" },
          true },
        { "merge", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:merge", ids[1]); }, { before, L"one\ntwo / three" } },
        { "an edit", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Press(ids[1], L"\x270F\xFE0F"); b.Type(b.inputBox + L"!"); }, { before, L"one / two! / three" } },
        { "an edit from All", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Press(ids[1], L"\x270F\xFE0F"); b.TypeInAll(b.inputBox + L"!", false); }, { before, L"one / two! / three" } },
        { "a new note", [](VoiceTextBot& b, const std::vector<int64_t>&) { b.Say(L"four"); }, { before + L" / four" } },
        { "typed words", [](VoiceTextBot& b, const std::vector<int64_t>&) { b.Type(L"\U0001F3A4 four"); }, { before + L" / four" } },
        { "a typed reply", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Type(L"more", ids[1]); }, { L"one / two\nmore / three" } },
        { "a delete", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:delyes", ids[1]); }, { before, L"one / three" } },
        { "a send", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:send", ids[1]); }, { before } },
        { "a question", [](VoiceTextBot& b, const std::vector<int64_t>& ids) { b.Tap(L"v2t:del", ids[1]); }, { before } },
        { "the question of a second send",
          [already](VoiceTextBot& b, const std::vector<int64_t>& ids) {
              already(b, [](Msg::VoiceTextWords& w) { w.sentMs = 5; });
              b.Tap(L"v2t:send", ids[1]);
          },
          { before } },
        { "a long text shown whole",
          [already, &longText](VoiceTextBot& b, const std::vector<int64_t>& ids) {
              already(b, [&longText](Msg::VoiceTextWords& w) { w.text = longText; });
              b.Tap(L"v2t:copy", ids[1]);
          },
          { L"one / " + Msg::ShortVoiceText(longText) + L" / three" } },
        { "words on the buttons",
          [](VoiceTextBot& b, const std::vector<int64_t>&) {
              b.Type(L"/words");
              Peer::VoiceTextTick(*b.bot);
          },
          { before } },
    };
    const auto readBack = [&file]() -> json::Value {
        std::ifstream in(file, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::wstring text(static_cast<size_t>(::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0)), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), static_cast<int>(text.size()));
        const auto doc = json::Parse(text);
        return doc ? *doc : json::Value{};
    };
    int cases = 0;
    std::wstring wrong;
    for (const auto& deed : deeds)
    {
        for (int cut = 0; cut < 14; ++cut)
        {
            const int calls = cut / 2; // so many calls are through
            const bool half = cut % 2 == 1; // and the next one is made, but its answer never comes
            std::filesystem::remove_all(root, ec);
            std::filesystem::create_directories(file.parent_path(), ec);
            const auto chat = std::make_shared<StandInTelegram>();
            std::wstring lost; // the call whose answer never came
            std::weak_ptr<Msg::MessagingService> ended;
            {
                VoiceTextBot b{ chat, root.wstring() };
                ended = b.bot;
                const auto ids = Fill(b, deed.texts);
                Peer::SaveNow(*b.bot);
                deed.act(b, ids);
                for (int i = 0; i < calls; ++i)
                {
                    if (!b.Step())
                    {
                        Peer::VoiceTextTick(*b.bot); // the tap's own calls are through: what the tick does after them can be cut as well
                        b.Step();
                    }
                }
                lost = half ? b.HalfStep() : std::wstring{};
                if (half && lost.empty())
                {
                    Peer::VoiceTextTick(*b.bot);
                    lost = b.HalfStep();
                }
                Peer::NeverSave(*b.bot); // the app is gone: whatever was queued is lost, and nothing more is written
            }
            for (int i = 0; i < 2000 && !ended.expired(); ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(1)); // the worker that sets up a sent text's thread still has the bot
            }
            VoiceTextBot next{ chat };
            next.traded = deed.trades;
            Peer::Restart(*next.bot, readBack(), false);
            Peer::VoiceTextTick(*next.bot, true);
            next.Settle();
            ++cases;
            const auto kept = Peer::VoiceTexts(*next.bot);
            std::wstring topic;
            for (const auto& e : kept)
            {
                const auto m = chat->chat.find(e.messageId);
                topic += m == chat->chat.end() ? std::wstring{} : (topic.empty() ? L"" : L" / ") + Shown(m->second.html);
            }
            const auto there = next.Texts();
            const auto twice = std::count_if(there.begin(), there.end(), [&kept](int64_t id) { return Msg::FindVoiceTextEntry(kept, id) == std::wstring::npos; });
            // The message of a post whose answer never came is the one thing no start can know of. Nothing else may be left behind.
            const int mayStay = lost == L"copyMessage" || lost == L"sendMessage" ? 1 : 0;
            const bool one = std::find(deed.outcomes.begin(), deed.outcomes.end(), topic) != deed.outcomes.end();
            if (!one || twice > mayStay || !next.Wrong().empty())
            {
                wrong += (wrong.empty() ? L"" : L"\n  ") + std::wstring(deed.name, deed.name + strlen(deed.name)) + L" cut after " + std::to_wstring(calls) + (half ? L" and a half" : L"") +
                         L" call(s): " + topic.substr(0, 80) + L" | " + next.Wrong() + L" | " + std::to_wstring(twice) + L" left behind";
            }
        }
    }
    std::filesystem::remove_all(root, ec);
    if (!wrong.empty())
    {
        std::wprintf(L"  %s\n", wrong.c_str());
    }
    CHECK(wrong.empty() && cases == 238,
          "every step cut off after any of its calls, answered or not, is either done or not done at the next start, every message shows its own words, and none is left behind");
}

void TestVoiceTextChat()
{
    std::wprintf(L"\n== TestVoiceTextChat (MESSAGING.md 21.66.8: anything pressed in any order, beside a plain model of the texts) ==\n");
    /// A text as anyone would describe it: the voice note it answers, its words, and the ones an undo brings back.
    struct Text
    {
        int64_t note{ 0 };
        std::wstring words;
        std::wstring other;
    };
    std::wstring wrong;
    int deeds = 0;
    int strict = 0; // the deeds after which every message had to answer its own voice note
    int typedTexts = 0; // the texts that were typed
    int typedReplies = 0; // the typed replies to a text
    std::map<std::wstring, int> pressed;
    // A longer run, by hand: AM_V2T_SEEDS=1000-4000. One session in several thousand may differ there (seed 6776, when no session typed anything),
    // because the model takes two quick taps in their order: a Down whose neighbor the owner had thrown away in Telegram looks for the next text
    // only with Telegram's answer, and goes one further when the owner's second tap has just deleted that one.
    unsigned first = 1;
    unsigned last = 330;
    if (wchar_t range[32]{}; ::GetEnvironmentVariableW(L"AM_V2T_SEEDS", range, 32) > 0)
    {
        swscanf_s(range, L"%u-%u", &first, &last);
    }
    for (unsigned seed = first; seed <= last && wrong.empty(); ++seed)
    {
        std::mt19937 rng{ seed };
        const auto dice = [&rng](size_t n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); };
        const auto chat = std::make_shared<StandInTelegram>();
        const auto lost = [&dice] { return dice(8) == 0; }; // now and then an answer is lost on its way
        auto b = std::make_unique<VoiceTextBot>(chat);
        b->answerLost = lost;
        const auto ticks = [&dice] { return dice(4) == 0; };
        b->tickNow = ticks;
        chat->kept = [](int64_t id) { return id % 11 == 0; };
        chat->fault = [](const Peer::Item& item) { return item.method == L"createForumTopic" ? std::optional{ Refused(400, L"Bad Request: not here") } : std::nullopt; };
        std::vector<Text> model; // top to bottom
        // Two of three topics stay so small that every move posts again; in the others words trade places far up.
        const bool big = seed % 3 == 0;
        const size_t most = big ? 14 : Msg::kVoiceTextRepostMax + 1;
        const bool types = seed > 250; // the owner types as well as speaks; the sessions before roll no die for it, so they stay the ones they were
        bool traded = false;
        int serial = 0;
        size_t cutInTwo = 0; // the edits from "All" that the app cut in two: their threads stay
        std::wstring story; // what was done, for a failure's sake
        const auto byNote = [&model](int64_t note) { return std::find_if(model.begin(), model.end(), [note](const Text& t) { return t.note == note; }); };
        /// The text whose words a message shows NOW: a tap is about what the owner reads above the button. Words the model does not have yet (a
        /// merge that is half done) are found by the bot's record.
        const auto noteUnder = [&](int64_t id) -> int64_t {
            const std::wstring shown = Shown(chat->chat.at(id).html);
            for (const Text& t : model)
            {
                if (shown == t.words || shown == Msg::ShortVoiceText(t.words))
                {
                    return t.note;
                }
            }
            const auto entries = Peer::VoiceTexts(*b->bot);
            const size_t at = Msg::FindVoiceTextEntry(entries, id);
            return at == std::wstring::npos ? 0 : entries[at].words.noteMessageId;
        };
        const auto change = [&](int64_t note, const std::wstring& words) {
            if (const auto t = byNote(note); t != model.end() && !words.empty() && words != t->words)
            {
                t->other = t->words;
                t->words = words;
            }
        };
        const auto someWords = [&] {
            std::wstring w = L"n" + std::to_wstring(++serial); // no two texts ever say the same
            for (int n = dice(6) == 0 ? 60 + dice(1200) : 1 + dice(8); n > 0; --n)
            {
                w += dice(12) == 0 ? L".\nThen " : dice(9) == 0 ? L" <&> " : L" word";
            }
            return Msg::NormalizeVoiceTextWords(w);
        };
        /// Brings the words of a new text, spoken or typed, and gives the message that brought them: its note.
        const auto newText = [&](const std::wstring& words) {
            // Telegram's apps cut a message past 4,096 characters in two, and each part would be a text: longer ones are always spoken here.
            if (!types || words.size() > 4000 || dice(2) == 0)
            {
                return b->Say(words);
            }
            ++typedTexts;
            return b->Type((dice(3) == 0 ? L"\U0001F3A4 " : L"") + words);
        };
        /// What a typed reply does to the text it is about: its words go to the end of it, and its message goes. When both are too long for one
        /// text, its words are a text of their own, and it stays.
        const auto add = [&](int64_t note, const std::wstring& words, int64_t reply) {
            const auto t = byNote(note);
            if (t == model.end())
            {
                wrong = L"a reply is about a text the model does not have";
                return;
            }
            const std::wstring joined = Msg::JoinVoiceText(t->words, words);
            const bool fits = joined.size() <= Msg::kVoiceTextMergedMaxChars;
            if (fits)
            {
                t->other = std::exchange(t->words, joined);
            }
            else
            {
                model.push_back({ reply, words, L"" });
            }
            if ((chat->owners.count(reply) == 0) != fits)
            {
                wrong = fits ? L"a typed reply is still there beside the text that has its words" : L"a typed reply is gone, though no text took its words";
            }
        };
        /// What a tap does to the texts, once its answer said that it was taken.
        const auto apply = [&](const std::wstring& data, int64_t note, const std::wstring& toast) {
            const auto t = byNote(note);
            if (t == model.end() || toast == Msg::kVoiceTextBusyToast || toast == Msg::kVoiceTextUnknownToast)
            {
                return;
            }
            if (data == L"v2t:up" || data == L"v2t:down")
            {
                const bool up = data == L"v2t:up";
                const bool neighbor = up ? t != model.begin() : t + 1 != model.end();
                if (toast != Msg::VoiceTextMoveToast(neighbor ? Msg::VoiceTextNeighborVerdict::Go : Msg::VoiceTextNeighborVerdict::NoNeighbor, up))
                {
                    wrong = L"a move is answered with \"" + toast + L"\"";
                }
                else if (neighbor)
                {
                    std::iter_swap(t, up ? t - 1 : t + 1);
                }
            }
            else if (data == L"v2t:merge" && t != model.begin())
            {
                const std::wstring merged = Msg::JoinVoiceText((t - 1)->words, t->words);
                if (merged.size() <= Msg::kVoiceTextMergedMaxChars)
                {
                    (t - 1)->words = merged; // and it goes on answering its own note, the first one
                    (t - 1)->other.clear();
                    model.erase(t);
                }
            }
            else if (data == L"v2t:delyes")
            {
                model.erase(t);
            }
            else if (data == L"v2t:undo" && !t->other.empty())
            {
                std::swap(t->words, t->other);
            }
        };
        for (int n = big ? 8 + dice(4) : 0; n > 0; --n)
        {
            const std::wstring words = someWords();
            model.push_back({ newText(words), words, L"" });
            b->Run();
        }
        for (int step = 0; step < 24 && wrong.empty(); ++step)
        {
            ++deeds;
            const auto ids = b->Texts();
            const size_t before = Peer::VoiceTexts(*b->bot).size();
            const int roll = dice(100);
            if (types && !ids.empty() && dice(6) == 0)
            {
                // A typed reply to a text, or to the message that brought it, sometimes while that text or another is moved. (In the middle of a
                // merge: TestVoiceTextService, 15.) Not where a move trades words: for a moment the message replied to shows the ones that are
                // about to leave it.
                std::wstring tap;
                std::wstring data;
                int64_t moving = 0;
                if (before <= Msg::kVoiceTextRepostMax + 1 && dice(2) == 0)
                {
                    const int64_t tapped = ids[static_cast<size_t>(dice(ids.size()))];
                    moving = noteUnder(tapped);
                    data = dice(2) ? L"v2t:up" : L"v2t:down";
                    tap = b->Tap(data, tapped);
                    story += L" [" + std::to_wstring(tapped) + L" " + data + L" and";
                    for (int calls = dice(6); calls > 0 && b->Step(); --calls)
                    {
                    }
                }
                const auto there = b->Texts(); // as the chat stands in this moment
                const int64_t id = there[static_cast<size_t>(dice(there.size()))];
                const int64_t note = noteUnder(id);
                const std::wstring words = Msg::NormalizeVoiceTextWords(someWords().substr(0, 4000)); // what one message of the app's can hold
                const int64_t reply = b->Type(words, dice(3) == 0 ? note : id);
                ++typedReplies;
                story += L" reply" + std::to_wstring(id);
                b->Settle(); // the words may have to wait for the end of the move
                if (!tap.empty())
                {
                    apply(data, moving, chat->toasts[tap]);
                }
                add(note, words, reply);
            }
            else if (ids.empty() || (roll < 22 && Peer::VoiceTexts(*b->bot).size() < most))
            {
                const std::wstring words = someWords();
                const int64_t note = newText(words);
                model.push_back({ note, words, L"" });
                if (dice(3) == 0)
                {
                    // It comes while a text is moved. Down on the last of the others waits for it: the new text has no message yet.
                    const auto there = b->Texts();
                    const int64_t id = there.empty() ? 0 : there[static_cast<size_t>(dice(there.size()))];
                    const int64_t moving = there.empty() ? 0 : noteUnder(id);
                    const std::wstring data = dice(2) ? L"v2t:up" : L"v2t:down";
                    const std::wstring tap = b->Tap(data, id);
                    b->Run();
                    story += L" [" + std::to_wstring(id) + L" " + data + L" and";
                    apply(data, moving, chat->toasts[tap]);
                }
                b->Run();
                story += L" note";
            }
            else if (roll < 80)
            {
                // One button of one text; sometimes a second one before the first is through, or while the texts below follow it.
                struct Open
                {
                    std::wstring tap;
                    std::wstring data;
                    int64_t note;
                };
                std::vector<Open> open;
                std::pair<int64_t, std::wstring> typed; // an edit from the input box: its text, its words
                const int taps = dice(3) == 0 ? 2 : 1;
                for (int k = 0; k < taps; ++k)
                {
                    const auto there = b->Texts(); // as the chat stands in this moment
                    if (there.empty())
                    {
                        break;
                    }
                    const int64_t id = there[static_cast<size_t>(dice(there.size()))];
                    const int64_t note = noteUnder(id);
                    const auto rows = ButtonsOf(chat->chat.at(id).markup);
                    const auto& row = rows[static_cast<size_t>(dice(rows.size()))];
                    const ChatButton button = row[static_cast<size_t>(dice(row.size()))];
                    const std::wstring what = button.callback.empty() ? (button.copies ? L"copy" : L"box") : button.callback;
                    ++pressed[what];
                    story += L" [" + std::to_wstring(id) + L" " + what + L"]";
                    if (button.copies)
                    {
                        if (k == 0 && *button.copies != byNote(note)->words)
                        {
                            wrong = L"a copy gives other words than the text has";
                        }
                        continue;
                    }
                    if (button.box)
                    {
                        if (k > 0)
                        {
                            continue; // an edit typed into a step that runs: TestVoiceTextService, 5
                        }
                        const auto read = Msg::ReadVoiceTextBoxEdit(L"@standin_bot " + *button.box, L"standin_bot");
                        if (read.words != byNote(note)->words)
                        {
                            wrong = L"the input box gets other words than the text has";
                        }
                        // The marker is what the box holds before the words; it comes back as it went.
                        const std::wstring words = dice(3) == 0 ? someWords() : read.words + L" more";
                        const std::wstring message = L"@standin_bot " + button.box->substr(0, button.box->size() - read.words.size()) + words;
                        const bool whole = message.size() < Msg::kVoiceTextBoxReplyMaxChars;
                        if (dice(3) == 0) // the pencil was pressed in the "All" view
                        {
                            b->TypeInAll(message, dice(2) == 0);
                            cutInTwo += whole ? 0 : 1;
                            story += L" from All";
                        }
                        else
                        {
                            b->Type(message);
                        }
                        if (whole)
                        {
                            typed = { note, words };
                        }
                        break;
                    }
                    open.push_back({ b->Tap(button.callback, id), button.callback, note });
                    for (int calls = dice(6); taps == 2 && k == 0 && calls > 0; --calls)
                    {
                        if (!b->Step())
                        {
                            Peer::VoiceTextTick(*b->bot); // the texts below a moved one follow it, the looks around it change
                        }
                    }
                    const auto moving = byNote(note);
                    if (taps == 2 && k == 0 && !big && moving != model.end() && (button.callback == L"v2t:up" || button.callback == L"v2t:down") && dice(3) == 0)
                    {
                        // The owner throws another text away in the middle of the move, or a message whose text stands further down already: that
                        // one takes nothing along. (The two that trade places: TestVoiceTextService, 2.)
                        const bool up = button.callback == L"v2t:up";
                        const int64_t beside = up ? (moving == model.begin() ? 0 : (moving - 1)->note) : (moving + 1 == model.end() ? 0 : (moving + 1)->note);
                        const auto standing = b->Texts();
                        const int64_t gone = standing[static_cast<size_t>(dice(standing.size()))];
                        const auto entries = Peer::VoiceTexts(*b->bot);
                        const size_t at = Msg::FindVoiceTextEntry(entries, gone);
                        const int64_t its = at == std::wstring::npos ? 0 : entries[at].words.noteMessageId;
                        if (its == 0 || (its != note && its != beside))
                        {
                            chat->chat.erase(gone);
                            if (const auto t = byNote(its); t != model.end())
                            {
                                model.erase(t);
                            }
                            story += L" [gone " + std::to_wstring(gone) + L"]";
                        }
                    }
                }
                b->Run();
                for (const Open& o : open)
                {
                    apply(o.data, o.note, chat->toasts[o.tap]);
                }
                change(typed.first, typed.second);
            }
            else if (roll < 85)
            {
                const int64_t id = ids[static_cast<size_t>(dice(ids.size()))];
                const auto t = byNote(noteUnder(id));
                chat->chat.erase(id); // the owner deletes a message in Telegram; the bot is not told
                if (t != model.end())
                {
                    model.erase(t);
                }
                story += L" gone" + std::to_wstring(id);
            }
            else if (roll < 88)
            {
                const std::wstring look = dice(2) ? L"/words" : L"/icons";
                if (dice(3) == 0)
                {
                    b->TypeInAll(look, dice(2) == 0);
                }
                else
                {
                    b->Type(look);
                }
                story += L" look";
            }
            else if (roll < 94)
            {
                Peer::EditState(*b->bot, [](Msg::MessagingState& s) {
                    for (auto& e : s.voiceTextEntries)
                    {
                        e.askUntilMs = (std::min)(e.askUntilMs, int64_t{ 1 });
                        e.unfoldUntilMs = (std::min)(e.unfoldUntilMs, int64_t{ 1 });
                    }
                });
                story += L" time";
            }
            else
            {
                const json::Value saved = Peer::Saved(*b->bot);
                b = std::make_unique<VoiceTextBot>(chat);
                b->answerLost = lost;
                b->tickNow = ticks;
                Peer::Restart(*b->bot, saved, false);
                story += L" restart";
            }
            // From a list longer than a move posts again on, words may have traded places, and messages answer other texts' notes for good.
            traded = traded || (std::max)(before, Peer::VoiceTexts(*b->bot).size()) > Msg::kVoiceTextRepostMax + 1;
            b->traded = traded;
            strict += traded ? 0 : 1;
            b->Settle();
            // What the owner sees, against the model.
            const auto entries = Peer::VoiceTexts(*b->bot);
            const auto now = b->Texts();
            if (wrong.empty())
            {
                wrong = b->Wrong();
            }
            if (wrong.empty() && chat->threads.size() != cutInTwo)
            {
                wrong = L"a thread that an edit or a command opened is still there";
            }
            if (wrong.empty() && now.size() != model.size())
            {
                wrong = L"the topic shows " + std::to_wstring(now.size()) + L" texts instead of " + std::to_wstring(model.size());
            }
            for (size_t i = 0; wrong.empty() && i < now.size(); ++i)
            {
                const size_t at = Msg::FindVoiceTextEntry(entries, now[i]);
                if (at == std::wstring::npos)
                {
                    wrong = L"message " + std::to_wstring(now[i]) + L" has buttons, but the bot does not keep its text";
                }
                else if (entries[at].words.noteMessageId != model[i].note || entries[at].words.text != model[i].words || entries[at].words.other != model[i].other)
                {
                    wrong = L"text " + std::to_wstring(i + 1) + L" is \"" + entries[at].words.text.substr(0, 60) + L"\" instead of \"" + model[i].words.substr(0, 60) + L"\"";
                }
            }
        }
        if (!wrong.empty())
        {
            std::wprintf(L"  seed %u: %s\n  after:%s\n", seed, wrong.c_str(), story.c_str());
        }
    }
    bool every = true;
    for (const auto& [tap, data] : Msg::kVoiceTextTapData)
    {
        // (Files: these random deeds send no file, so no 📎 ever stands under a text; test 16 presses it.)
        every = every && (pressed[std::wstring{ data }] > 0 || tap == Msg::VoiceTextTap::BoxOff || tap == Msg::VoiceTextTap::SendAgain || tap == Msg::VoiceTextTap::Files);
    }
    CHECK(wrong.empty(), "whatever is pressed, in whatever order, the topic shows each text once, whole, in its place, and every button acts on the words above it");
    CHECK(every && deeds > 5000 && strict > 3000, "every button was pressed on the way, and in most topics every message had to answer its own voice note");
    CHECK(typedTexts > 100 && typedReplies > 100, "and the owner typed texts and replies as well");
}
