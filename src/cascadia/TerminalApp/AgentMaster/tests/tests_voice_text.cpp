// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — MESSAGING.md §21.66: the 🎤 VOICE2TEXT topic's pure half (MessagingVoiceText.h):
//   1. the topic: its name exactly "voice2text", its 🎤 icon id, a creation color of Telegram's six that is not Search's, and a
//      ⬆️ Merge callback data no other button family's prefix can take;
//   2. the MERGE's text (JoinVoiceText): ONE new line between the two transcripts — never an empty line, never the second glued
//      to the end of the first's row (the owner's rule) — whatever white space sits at the seam, with everything inside kept;
//   3. the merge's PLAN (PlanVoiceTextMerge): the tapped transcript goes into the one right above it in the records; the first
//      has nothing above; busy, unposted and long records refuse; two that would not fit one message refuse; a chain of merges
//      grows one message;
//   4. the records: their state-file JSON (an unposted record is never written, busy is never saved, the newest
//      kVoiceTextEntriesMax are kept), the cap of the live list (a busy record is never dropped), the lookups;
//   5. the look (the owner, 2026-12-23: "no microphone emoji inside … This way we can just copy paste everything as easy as possible"):
//      a transcript's message is its words and NOTHING else, never cut; which transcript of an earlier build is cleaned next; no text
//      of the bot in this topic carries the 🎤; the button row, the toasts, Telegram's "gone" refusals;
//   6. the voice ROUTE of the topic's thread (MessagingVoice.h: TranscribeForText, never a new session's thread) and the main
//      view's answer naming the topic;
//   7. the STATE round trip (MessagingModels.h): the thread and the records come back; records without a topic do not.
// TestVoiceTextService: the REAL MessagingService (messaging_test_peer.h: no thread, no network) from a transcribed note, a tap, a
//      refusal or a tick to the message Telegram gets — what a copy of the message gives is what this test reads.

#include "m5_tests.h"

#include <chrono>
#include <iterator> // std::size
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../Json.h"
#include "../Messaging.h"
#include "../MessagingDirectory.h" // kDirectoryFrontCallbackPrefix: a prefix the merge data must not share
#include "../MessagingModels.h" // MessagingState, StateToJson / StateFromJson, the Search topic's callback data
#include "../MessagingNewThread.h" // kNewThreadCallbackPrefix
#include "../MessagingQueueTickets.h" // kQueueCallbackPrefix
#include "../MessagingVoice.h" // DecideVoiceNoteRoute, VoiceNoteRouteRefusalText, VoiceNoteUnreadableText, BuildVoiceEchoPages
#include "../MessagingVoiceSlot.h" // VoiceNotTranscribedHtml: a failed note's answer, worded once for every topic
#include "../MessagingVoiceText.h"
#include "../Scheduler.h"
#include "../SessionRegistry.h"
#include "messaging_test_peer.h" // MessagingServiceTestPeer: the way into the service (shared with tests_messaging_cardedits.cpp)

namespace
{
    /// <summary>A posted, idle, one-message record with the given message, note and words (the shape most cases start from).</summary>
    /// <param name="messageId">The bot's message.</param>
    /// <param name="text">The words.</param>
    /// <returns>The record (its note id is messageId - 1, its button set when it is not the first in its test).</returns>
    Msg::VoiceTextEntry Entry(int64_t messageId, const std::wstring& text)
    {
        Msg::VoiceTextEntry e;
        e.messageId = messageId;
        e.noteMessageId = messageId - 1;
        e.text = text;
        e.mergeButton = true;
        e.whole = true;
        e.plain = true;
        e.postedMs = 1'700'000'000'000 + messageId;
        return e;
    }

    /// <summary>The same record as a build before 2026-12-23 left it: its message shows the 🎤 and italics.</summary>
    /// <param name="messageId">The bot's message.</param>
    /// <param name="text">The words.</param>
    /// <returns>The record.</returns>
    Msg::VoiceTextEntry OldEntry(int64_t messageId, const std::wstring& text)
    {
        Msg::VoiceTextEntry e = Entry(messageId, text);
        e.plain = false;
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

    /// <summary>Applies a Merge plan the way the service does once Telegram took the edit: the target holds the words, the source leaves.</summary>
    /// <param name="entries">The records.</param>
    /// <param name="plan">A Merge plan of them.</param>
    void ApplyMerge(std::vector<Msg::VoiceTextEntry>& entries, const Msg::VoiceTextMergePlan& plan)
    {
        entries[plan.target].text = plan.merged;
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(plan.source));
    }
}

void TestVoiceTextTopic()
{
    std::wprintf(L"\n== TestVoiceTextTopic (MESSAGING.md 21.66: the voice2text topic - its name, icon, records, the one-new-line MERGE, the route, the state) ==\n");
    using Msg::JoinVoiceText;
    using Msg::PlanVoiceTextMerge;
    using Msg::VoiceTextEntry;
    using Msg::VoiceTextMergeVerdict;

    // ---- 1. the topic ----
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
        const std::wstring_view data = Msg::kVoiceTextMergeCallbackData;
        CHECK(!data.empty() && data.size() <= 64, "the merge data fits Telegram's 64 bytes of callback data");
        bool foreign = false;
        for (const std::wstring_view prefix : { std::wstring_view{ L"q:" }, Msg::kQueueCallbackPrefix, std::wstring_view{ L"tm:" }, std::wstring_view{ L"dl:" },
                                                std::wstring_view{ L"c:" }, std::wstring_view{ L"t:" }, Msg::kSearchPickPrefix, Msg::kDirectoryFrontCallbackPrefix,
                                                Msg::kNewThreadCallbackPrefix })
        {
            foreign = foreign || StartsWith(data, prefix);
        }
        CHECK(!foreign && data != Msg::kSearchClearCallbackData, "no other button family's dispatch can take the merge data first");
        const auto rows = Msg::VoiceTextMergeButtonRows();
        CHECK(rows.size() == 1 && rows[0].size() == 1 && rows[0][0].second == data, "the keyboard is ONE button carrying the merge data");
        CHECK(rows.size() == 1 && rows[0].size() == 1 && StartsWith(rows[0][0].first, L"\x2B06\xFE0F") && rows[0][0].first.find(L"Merge") != std::wstring::npos,
              "the button reads an up arrow, then the word Merge (the owner's words)");
    }

    // ---- 2. the merge's text: one new line, nothing more ----
    CHECK(JoinVoiceText(L"Let's move the deploy to Thursday.", L"And tell Dana the build is ready.") ==
              L"Let's move the deploy to Thursday.\nAnd tell Dana the build is ready.",
          "two transcripts join with ONE line break: the second starts its own row");
    CHECK(JoinVoiceText(L"first\n", L"second") == L"first\nsecond" && JoinVoiceText(L"first\r\n\r\n", L"second") == L"first\nsecond",
          "a first transcript ending in line breaks never makes an empty line between the two");
    CHECK(JoinVoiceText(L"first  ", L"  \n second") == L"first\nsecond", "white space at the seam goes (no row ends in spaces, none starts with them)");
    CHECK(JoinVoiceText(L"one\n\ncaption", L"two\nthree") == L"one\n\ncaption\ntwo\nthree", "line breaks INSIDE either text stay as they were");
    CHECK(JoinVoiceText(L"", L"second") == L"second" && JoinVoiceText(L"first", L"") == L"first" && JoinVoiceText(L" \n", L"\t") == L"",
          "an empty side gives the other side alone, with no stray line break");
    CHECK(JoinVoiceText(L"caf\x00E9\x00A0", L"\x3000ok") == L"caf\x00E9\nok", "the no-break and ideographic spaces count as seam space too");

    // ---- 3. the plan ----
    std::vector<VoiceTextEntry> entries{ Entry(10, L"alpha"), Entry(20, L"beta"), Entry(30, L"gamma") };
    entries[0].mergeButton = false; // the first transcript of the topic has no button
    {
        const auto plan = PlanVoiceTextMerge(entries, 30);
        CHECK(plan.verdict == VoiceTextMergeVerdict::Merge && plan.source == 2 && plan.target == 1 && plan.merged == L"beta\ngamma",
              "a tap merges the transcript into the one RIGHT ABOVE it in the records, with one new line");
    }
    CHECK(PlanVoiceTextMerge(entries, 10).verdict == VoiceTextMergeVerdict::NothingAbove, "the first transcript has nothing above to merge into");
    CHECK(PlanVoiceTextMerge(entries, 99).verdict == VoiceTextMergeVerdict::Unknown && PlanVoiceTextMerge(entries, 0).verdict == VoiceTextMergeVerdict::Unknown &&
              PlanVoiceTextMerge(entries, -1).verdict == VoiceTextMergeVerdict::Unknown,
          "a message the records do not hold (merged already, too old) - or no message - is Unknown");
    {
        auto busy = entries;
        busy[1].busy = true;
        CHECK(PlanVoiceTextMerge(busy, 30).verdict == VoiceTextMergeVerdict::Busy, "a target whose own merge waits for Telegram refuses (Busy)");
        CHECK(PlanVoiceTextMerge(busy, 20).verdict == VoiceTextMergeVerdict::Busy, "a source whose merge waits refuses a second tap (Busy)");
        auto pending = entries;
        pending[1].messageId = 0;
        CHECK(PlanVoiceTextMerge(pending, 30).verdict == VoiceTextMergeVerdict::Busy, "a target whose post is not answered yet refuses for a moment (Busy)");
        auto pages = entries;
        pages[1].whole = false;
        CHECK(PlanVoiceTextMerge(pages, 30).verdict == VoiceTextMergeVerdict::TooLong && PlanVoiceTextMerge(pages, 20).verdict == VoiceTextMergeVerdict::TooLong,
              "a transcript of several messages takes no part in a merge, either way");
        auto big = entries;
        big[1].text = std::wstring(Msg::kVoiceTextPageMaxChars - 600, L'a');
        big[2].text = std::wstring(900, L'b');
        CHECK(PlanVoiceTextMerge(big, 30).verdict == VoiceTextMergeVerdict::TooLong && PlanVoiceTextMerge(big, 30).merged.empty(),
              "two that would not fit ONE message refuse (the merged text is never cut)");
        big[2].text = std::wstring(599, L'b'); // with the one line break: exactly Telegram's 4,096
        CHECK(PlanVoiceTextMerge(big, 30).verdict == VoiceTextMergeVerdict::Merge && PlanVoiceTextMerge(big, 30).merged.size() == Msg::kTelegramMessageMaxChars,
              "two that fill one message to its last character still merge (nothing else is in it)");
        big[2].text += L'b';
        CHECK(PlanVoiceTextMerge(big, 30).verdict == VoiceTextMergeVerdict::TooLong, "one character more does not fit");
    }
    {
        // A chain: gamma into beta, then (beta+gamma) into alpha - one message grows, the others leave.
        auto chain = entries;
        auto plan = PlanVoiceTextMerge(chain, 30);
        ApplyMerge(chain, plan);
        CHECK(chain.size() == 2 && chain[1].messageId == 20 && chain[1].text == L"beta\ngamma", "after a merge the target holds both, the tapped one is gone");
        CHECK(PlanVoiceTextMerge(chain, 30).verdict == VoiceTextMergeVerdict::Unknown, "a second tap on a merged-away transcript finds nothing to merge");
        plan = PlanVoiceTextMerge(chain, 20);
        CHECK(plan.verdict == VoiceTextMergeVerdict::Merge && plan.merged == L"alpha\nbeta\ngamma", "a merged message can itself be merged up: one text grows");
        ApplyMerge(chain, plan);
        CHECK(chain.size() == 1 && chain[0].messageId == 10 && chain[0].text == L"alpha\nbeta\ngamma", "three notes became the first transcript's message");
    }
    {
        // A target the user deleted: the service drops its record, and the next plan goes one transcript up.
        auto gone = entries;
        gone.erase(gone.begin() + 1);
        const auto plan = PlanVoiceTextMerge(gone, 30);
        CHECK(plan.verdict == VoiceTextMergeVerdict::Merge && plan.target == 0 && plan.merged == L"alpha\ngamma",
              "with the one above gone, the merge goes into the nearest transcript still there");
    }

    // ---- 4. the records ----
    {
        std::vector<VoiceTextEntry> saved = entries;
        VoiceTextEntry unposted = Entry(0, L"on its way");
        unposted.noteMessageId = 41;
        saved.push_back(unposted);
        saved[1].busy = true;
        saved[2].plain = false; // one an earlier build posted, not cleaned yet
        const json::Value arr = Msg::VoiceTextEntriesToJson(saved);
        CHECK(arr.type == json::Value::Type::Arr && arr.arr.size() == 3, "a record whose post was never answered is not written");
        const auto back = Msg::VoiceTextEntriesFromJson(&arr);
        bool same = back.size() == 3;
        for (size_t i = 0; same && i < back.size(); ++i)
        {
            same = back[i].messageId == saved[i].messageId && back[i].noteMessageId == saved[i].noteMessageId && back[i].text == saved[i].text &&
                   back[i].mergeButton == saved[i].mergeButton && back[i].whole == saved[i].whole && back[i].plain == saved[i].plain &&
                   back[i].postedMs == saved[i].postedMs && !back[i].busy;
        }
        CHECK(same, "the records come back field for field, none of them busy (a wait never outlives its run)");
        CHECK(Msg::VoiceTextEntriesFromJson(nullptr).empty(), "a file without records reads as none");
        auto odd = json::Value::MkArr();
        odd.Push(json::Value::MkStr(L"not an object"));
        auto noId = json::Value::MkObj();
        noId.Set(L"text", json::Value::MkStr(L"no message"));
        odd.Push(std::move(noId));
        CHECK(Msg::VoiceTextEntriesFromJson(&odd).empty(), "an element that is not an object, or names no message, is skipped");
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
        CHECK(!capped.front().plain && capped.front().whole, "a record written before the key existed still shows the old look (it is cleaned once)");
    }
    {
        std::vector<VoiceTextEntry> list;
        for (int i = 1; i <= static_cast<int>(Msg::kVoiceTextEntriesMax); ++i)
        {
            Msg::AppendVoiceTextEntry(list, Entry(i, L"x"));
        }
        Msg::AppendVoiceTextEntry(list, Entry(1000, L"newest"));
        CHECK(list.size() == Msg::kVoiceTextEntriesMax && list.front().messageId == 2 && list.back().messageId == 1000,
              "a new transcript goes last and the oldest is forgotten past the cap");
        list.front().busy = true;
        Msg::AppendVoiceTextEntry(list, Entry(1001, L"newer"));
        CHECK(list.size() == Msg::kVoiceTextEntriesMax + 1 && list.front().messageId == 2,
              "a busy record is never forgotten (its merge's answer must find it): the list stays one over the cap meanwhile");
        CHECK(Msg::FindVoiceTextEntry(list, 1001) == list.size() - 1 && Msg::FindVoiceTextEntry(list, 0) == std::wstring::npos &&
                  Msg::FindVoiceTextEntry(list, 5000) == std::wstring::npos,
              "a record is found by its message; 0 and unknown ids find nothing");
        CHECK(Msg::FindVoiceTextEntryByNote(list, 999) == list.size() - 2 && Msg::FindVoiceTextEntryByNote(list, 0) == std::wstring::npos,
              "a record is found by its NOTE until its message id is known");
    }

    // ---- 5. the look, the toasts, the texts ----
    {
        CHECK(Msg::VoiceTextPages(L"Tell Dana the build is ready.") == std::vector<std::wstring>{ L"Tell Dana the build is ready." },
              "a transcript's message is the words and nothing else: a copy of it is ready to paste (the owner's rule)");
        const std::wstring words = L"a <tag> & \"quotes\"\nsecond line\n\na caption";
        const auto pages = Msg::VoiceTextPages(words);
        CHECK(pages.size() == 1 && pages[0] == L"a &lt;tag&gt; &amp; \"quotes\"\nsecond line\n\na caption",
              "no microphone, no italics, no tag at all: the words escaped for Telegram's HTML (it shows and copies them unescaped), every line break kept");
        CHECK(!HasMicrophone(pages[0]) && HasMicrophone(Msg::BuildVoiceEchoPages(words, L"").front()), "a session's echo keeps its microphone: only this topic drops it");

        std::wstring longWords; // about twice what one message holds, in words (a page break falls between two of them)
        while (longWords.size() < Msg::kVoiceTextPageMaxChars * 2)
        {
            longWords += L"spoken words ";
        }
        const auto longPages = Msg::VoiceTextPages(longWords);
        std::wstring together;
        bool fits = true;
        for (const auto& page : longPages)
        {
            together += page;
            fits = fits && page.size() <= Msg::kTelegramMessageMaxChars;
        }
        while (!longWords.empty() && longWords.back() == L' ')
        {
            longWords.pop_back(); // blanks at the very end show nothing: they are not posted
        }
        CHECK(longPages.size() >= 2 && fits && together == longWords,
              "a very long transcript goes over several messages that hold its words and nothing else: no 'continued' line, no word lost, none twice");
        CHECK(!Msg::VoiceTextFitsOneMessage(longWords) && Msg::VoiceTextFitsOneMessage(words) && Msg::VoiceTextFitsOneMessage(std::wstring(Msg::kTelegramMessageMaxChars, L'a')) &&
                  !Msg::VoiceTextFitsOneMessage(std::wstring(Msg::kTelegramMessageMaxChars + 1, L'a')),
              "one message holds Telegram's whole 4,096 characters of words");
    }
    {
        // The transcripts an earlier build posted: the oldest first, one at a time, never beside a merge.
        std::vector<VoiceTextEntry> look{ Entry(10, L"new"), OldEntry(20, L"old"), OldEntry(30, L"old too") };
        CHECK(Msg::NextVoiceTextToMakePlain(look) == 1, "the oldest transcript with the old look goes first");
        look[1].plain = true;
        CHECK(Msg::NextVoiceTextToMakePlain(look) == 2, "then the next one");
        look[0].busy = true;
        CHECK(Msg::NextVoiceTextToMakePlain(look) == std::wstring::npos, "nothing while an edit of any transcript is on its way (a merge, or the last of these)");
        look[0].busy = false;
        look[2].whole = false;
        CHECK(Msg::NextVoiceTextToMakePlain(look) == std::wstring::npos, "one that went over several messages stays as it is (only its first message is known)");
        look[2].whole = true;
        look[2].messageId = 0;
        CHECK(Msg::NextVoiceTextToMakePlain(look) == std::wstring::npos && Msg::NextVoiceTextToMakePlain({}) == std::wstring::npos,
              "one with no message yet, or no transcript at all: nothing to edit");
    }
    {
        // Nothing the bot says in this topic carries the microphone: its own texts, and the ones worded once for every topic.
        CHECK(Msg::WithoutMicrophone(L"\U0001F3A4 one \U0001F3A4 two\U0001F3A4") == L"one two" && Msg::WithoutMicrophone(L"no glyph, as it is") == L"no glyph, as it is" &&
                  Msg::WithoutMicrophone(L"").empty() && Msg::WithoutMicrophone(L"\U0001F3A4\U0001F3A4  x") == L" x",
              "every microphone goes with the ONE space after it; the rest stays as it was");
        bool clean = !HasMicrophone(Msg::VoiceTextIntroHtml()) && !HasMicrophone(Msg::VoiceTextHelpHtml()) && !HasMicrophone(Msg::VoiceTextNoWordsHtml()) &&
                     !HasMicrophone(Msg::kVoiceTextMergedAwayHtml) && !HasMicrophone(Msg::kVoiceTextMergeLabel) && !HasMicrophone(Msg::VoiceTextNotCorrectedHtml(L"why"));
        CHECK(clean, "the opening message, the help, 'no words', 'not corrected', the button and the merged mark carry no microphone");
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
        CHECK(Msg::VoiceTextNotCorrectedHtml(L"no <claude>").find(L"no &lt;claude&gt;") != std::wstring::npos, "why a correction failed is escaped in its own message");
    }
    {
        const VoiceTextMergeVerdict all[] = { VoiceTextMergeVerdict::Merge, VoiceTextMergeVerdict::Unknown, VoiceTextMergeVerdict::NothingAbove,
                                              VoiceTextMergeVerdict::Busy, VoiceTextMergeVerdict::TooLong };
        bool filled = true;
        bool distinct = true;
        for (size_t i = 0; i < std::size(all); ++i)
        {
            const std::wstring t = Msg::VoiceTextMergeToast(all[i]);
            filled = filled && !t.empty() && t.size() <= 200;
            for (size_t j = i + 1; j < std::size(all); ++j)
            {
                distinct = distinct && t != Msg::VoiceTextMergeToast(all[j]);
            }
        }
        CHECK(filled && distinct, "every verdict has its own short toast");
    }
    CHECK(Msg::VoiceTextEditTargetGone(400, L"Bad Request: message to edit not found") && !Msg::VoiceTextEditTargetGone(400, L"Bad Request: message is not modified") &&
              !Msg::VoiceTextEditTargetGone(429, L"message to edit not found"),
          "only Telegram's 'message to edit not found' reads as a target the user deleted");
    CHECK(Msg::VoiceTextDeleteTargetGone(400, L"Bad Request: message to delete not found") && !Msg::VoiceTextDeleteTargetGone(400, L"Bad Request: message can't be deleted"),
          "only 'message to delete not found' reads as already gone; any other refused delete edits the message instead");
    CHECK(Msg::VoiceTextIntroHtml().find(L"voice2text") != std::wstring::npos && Msg::VoiceTextIntroHtml().find(L"Merge") != std::wstring::npos &&
              Msg::VoiceTextHelpHtml().find(L"Merge") != std::wstring::npos && !Msg::VoiceTextNoWordsHtml().empty() &&
              Msg::kVoiceTextMergedAwayHtml.find(L"merged") != std::wstring_view::npos,
          "the opening message, the help and the merged mark say what the topic does");

    // ---- 6. the route of the topic's thread ----
    {
        using Msg::DecideVoiceNoteRoute;
        using Msg::VoiceNoteRoute;
        constexpr int64_t kSearch = 5;
        constexpr int64_t kText = 7;
        constexpr int64_t kOther = 37860;
        CHECK(DecideVoiceNoteRoute(false, false, kText, kSearch, false, kText) == VoiceNoteRoute::TranscribeForText,
              "a note in the voice2text topic is transcribed and posted back as text");
        CHECK(DecideVoiceNoteRoute(false, false, kText, kSearch, true, kText) == VoiceNoteRoute::TranscribeForText,
              "the voice2text topic is read before the orphan mark, like Search");
        CHECK(DecideVoiceNoteRoute(false, false, kOther, kSearch, false, kText) == VoiceNoteRoute::HoldForNewThread,
              "any other thread no session owns still holds its note for a new session");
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

    // ---- 7. the state round trip ----
    {
        Msg::MessagingState s;
        s.voiceTextThreadId = 4242;
        s.voiceTextEntries = entries;
        const json::Value doc = Msg::StateToJson(s);
        const auto back = Msg::StateFromJson(doc);
        bool same = back && back->voiceTextThreadId == 4242 && back->voiceTextEntries.size() == entries.size();
        for (size_t i = 0; same && i < entries.size(); ++i)
        {
            same = back->voiceTextEntries[i].messageId == entries[i].messageId && back->voiceTextEntries[i].text == entries[i].text &&
                   back->voiceTextEntries[i].mergeButton == entries[i].mergeButton;
        }
        CHECK(same, "the voice2text topic and its transcripts survive a save and a load");
        Msg::MessagingState empty;
        const json::Value emptyDoc = Msg::StateToJson(empty);
        CHECK(emptyDoc.Find(L"voiceTextEntries") == nullptr && emptyDoc.I64At(L"voiceTextThreadId", -1) == 0,
              "with no topic, the id is 0 and no records are written");
        auto noTopic = doc;
        for (auto& m : noTopic.members)
        {
            if (m.first == L"voiceTextThreadId")
            {
                m.second = json::Value::MkNum(0);
            }
        }
        const auto orphaned = Msg::StateFromJson(noTopic);
        CHECK(orphaned && orphaned->voiceTextThreadId == 0 && orphaned->voiceTextEntries.empty(), "records without a topic are not kept (they name messages of no topic)");
        auto negative = doc;
        for (auto& m : negative.members)
        {
            if (m.first == L"voiceTextThreadId")
            {
                m.second = json::Value::MkNum(-3);
            }
        }
        const auto damaged = Msg::StateFromJson(negative);
        CHECK(damaged && damaged->voiceTextThreadId == 0, "a negative thread id (a damaged file) reads as no topic, so the tick makes one");
        CHECK(Msg::StateFromJson(json::Value::MkObj())->voiceTextThreadId == 0, "a state file written before 21.66 has no voice2text topic yet");
    }
}

namespace
{
    using Peer = Msg::MessagingServiceTestPeer;

    /// <summary>The voice2text topic's thread in the service test.</summary>
    constexpr int64_t kTextThread = 62;
    /// <summary>A session's topic, for the texts that keep their 🎤 there.</summary>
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
    Msg::TgResult Refused(int status, const wchar_t* why)
    {
        Msg::TgResult r;
        r.httpStatus = status;
        r.transportFailed = status == 0;
        r.description = why;
        return r;
    }

    /// <summary>A voice note as Telegram's update carries it.</summary>
    /// <param name="messageId">Its message.</param>
    /// <returns>The message.</returns>
    json::Value VoiceMessage(int64_t messageId)
    {
        auto voice = json::Value::MkObj();
        voice.Set(L"file_id", json::Value::MkStr(L"file"));
        voice.Set(L"duration", json::Value::MkNum(3));
        voice.Set(L"file_size", json::Value::MkNum(9000));
        auto msg = json::Value::MkObj();
        msg.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
        msg.Set(L"date", json::Value::MkNum(static_cast<double>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count())));
        msg.Set(L"voice", std::move(voice));
        return msg;
    }

    /// <summary>A message typed by the owner.</summary>
    /// <param name="messageId">Its message.</param>
    /// <param name="text">Its words.</param>
    /// <returns>The message.</returns>
    json::Value TypedMessage(int64_t messageId, const wchar_t* text)
    {
        auto msg = json::Value::MkObj();
        msg.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
        msg.Set(L"text", json::Value::MkStr(text));
        return msg;
    }

    /// <summary>A transcript that came out well, or one whose correction failed.</summary>
    /// <param name="words">The words.</param>
    /// <param name="notCorrected">Why the correction failed ("" = it did not).</param>
    /// <returns>The transcriber's result.</returns>
    Voice::VoiceTranscript Heard(const std::wstring& words, const wchar_t* notCorrected = L"")
    {
        Voice::VoiceTranscript r;
        r.ok = true;
        r.text = words;
        r.correctionError = notCorrected;
        return r;
    }

    /// <summary>One bot that was never started: no thread, no network, a state of its own.</summary>
    struct VoiceTextBot
    {
        std::shared_ptr<SessionRegistry> registry = std::make_shared<SessionRegistry>();
        std::shared_ptr<Scheduler> scheduler = std::make_shared<Scheduler>(registry);
        std::shared_ptr<Msg::MessagingService> bot = std::make_shared<Msg::MessagingService>(registry, scheduler, L"Q:\\does-not-exist\\am-test", Msg::ServiceHooks{});

        /// <summary>The next call about a MESSAGE that the send loop would make (a reaction on a note is answered and passed over).</summary>
        /// <returns>The item, or nullopt when no message call waits.</returns>
        std::optional<Peer::Item> Next()
        {
            while (auto item = Peer::Take(*bot))
            {
                if (item->method != L"setMessageReaction")
                {
                    return item;
                }
                Peer::Finish(*bot, *item, Taken(0));
            }
            return std::nullopt;
        }

        /// <summary>The next message call, answered; its text is what the owner sees and copies.</summary>
        /// <param name="r">Telegram's answer.</param>
        /// <returns>The call's text ("" when none waits, or it carries none).</returns>
        std::wstring NextText(const Msg::TgResult& r)
        {
            auto item = Next();
            if (!item)
            {
                return {};
            }
            const std::wstring text = item->params.StrAt(L"text");
            Peer::Finish(*bot, *item, r);
            return text;
        }
    };

    /// <summary>The callback data of a call's first button ("" = it has no keyboard).</summary>
    /// <param name="item">The call.</param>
    /// <returns>The data.</returns>
    std::wstring ButtonOf(const Peer::Item& item)
    {
        const json::Value* markup = item.params.Find(L"reply_markup");
        const json::Value* rows = markup ? markup->Find(L"inline_keyboard") : nullptr;
        if (!rows || rows->arr.empty() || rows->arr[0].arr.empty())
        {
            return {};
        }
        return rows->arr[0].arr[0].StrAt(L"callback_data");
    }

    /// <summary>The message a post quotes (0 = none).</summary>
    /// <param name="item">The call.</param>
    /// <returns>The message id.</returns>
    int64_t QuoteOf(const Peer::Item& item)
    {
        const json::Value* reply = item.params.Find(L"reply_parameters");
        return reply ? reply->I64At(L"message_id", 0) : 0;
    }
}

void TestVoiceTextService()
{
    std::wprintf(L"\n== TestVoiceTextService (MESSAGING.md 21.66: the real service from a voice note to the message Telegram gets - the words and nothing else) ==\n");
    using Msg::VoiceTextEntry;
    const std::wstring merge{ Msg::kVoiceTextMergeCallbackData };

    // ---- 1. a note's words, and nothing else in their message ----
    {
        VoiceTextBot b;
        Peer::SetVoiceText(*b.bot, kTextThread, {});
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(100), Heard(L"Move the deploy to Thursday & tell Dana."));
        auto first = b.Next();
        CHECK(first && first->method == L"sendMessage" && first->params.StrAt(L"text") == L"Move the deploy to Thursday &amp; tell Dana.",
              "the posted message is exactly the words (escaped for Telegram's HTML, which shows and copies them as they are)");
        CHECK(first && first->params.I64At(L"message_thread_id", 0) == kTextThread && QuoteOf(*first) == 100 && first->params.BoolAt(L"disable_notification", false),
              "it goes into the topic, silent, quoting its note (a quote is not part of a copy)");
        CHECK(first && ButtonOf(*first).empty(), "the first transcript has no button: there is nothing above it");
        if (first)
        {
            Peer::Finish(*b.bot, *first, Taken(101));
        }
        CHECK(!b.Next(), "one message for one note");

        // The second note gets ⬆️ Merge; the tap makes one plain text of both.
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(102), Heard(L"And book the room."));
        auto second = b.Next();
        CHECK(second && second->params.StrAt(L"text") == L"And book the room." && ButtonOf(*second) == merge, "the second transcript is its words alone too, with the Merge button under it");
        if (second)
        {
            Peer::Finish(*b.bot, *second, Taken(103));
        }
        const std::wstring toast = Peer::TapVoiceTextMerge(*b.bot, kTextThread, 103);
        auto edit = b.Next();
        CHECK(edit && edit->method == L"editMessageText" && edit->params.I64At(L"message_id", 0) == 101 &&
                  edit->params.StrAt(L"text") == L"Move the deploy to Thursday &amp; tell Dana.\nAnd book the room." && ButtonOf(*edit).empty() &&
                  toast == Msg::VoiceTextMergeToast(Msg::VoiceTextMergeVerdict::Merge),
              "the merge writes both texts into the first message with ONE line break, and nothing else");
        if (edit)
        {
            Peer::Finish(*b.bot, *edit, Taken(101));
        }
        auto gone = b.Next();
        CHECK(gone && gone->method == L"deleteMessage" && gone->params.I64At(L"message_id", 0) == 103, "then the merged-away transcript is deleted");
        const auto entries = Peer::VoiceTexts(*b.bot);
        CHECK(entries.size() == 1 && entries[0].text == L"Move the deploy to Thursday & tell Dana.\nAnd book the room." && entries[0].plain && !entries[0].busy,
              "one record is left, holding both, with nothing to clean");
    }

    // ---- 2. whatever else there is to say is a message of its own ----
    {
        VoiceTextBot b;
        Peer::SetVoiceText(*b.bot, kTextThread, {});
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(110), Heard(L"con pity is slow", L"Claude Code was not found on this PC"));
        auto words = b.Next();
        CHECK(words && words->params.StrAt(L"text") == L"con pity is slow", "a transcript whose correction failed is still only its words");
        if (words)
        {
            Peer::Finish(*b.bot, *words, Taken(111));
        }
        auto why = b.Next();
        CHECK(why && why->params.StrAt(L"text") == Msg::VoiceTextNotCorrectedHtml(L"Claude Code was not found on this PC") && QuoteOf(*why) == 110,
              "the reason comes after it in a message of its own, quoting the same note");
        if (why)
        {
            Peer::Finish(*b.bot, *why, Taken(112));
        }
        CHECK(Peer::VoiceTexts(*b.bot).size() == 1, "that message is no transcript: a merge never takes it");

        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(113), Heard(L" \n "));
        CHECK(b.NextText(Taken(114)) == Msg::VoiceTextNoWordsHtml() && Peer::VoiceTexts(*b.bot).size() == 1, "a note with no words says so, and leaves no transcript");

        std::wstring longWords;
        while (longWords.size() < Msg::kVoiceTextPageMaxChars + 500)
        {
            longWords += L"spoken words ";
        }
        longWords += L"end";
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(115), Heard(longWords));
        std::wstring together;
        int messages = 0;
        bool button = false;
        while (auto page = b.Next())
        {
            together += page->params.StrAt(L"text");
            button = button || !ButtonOf(*page).empty();
            Peer::Finish(*b.bot, *page, Taken(116 + messages));
            ++messages;
        }
        CHECK(messages == 2 && together == longWords && !button, "a note past one message goes on in the next with nothing added, and takes no part in a merge");
    }

    // ---- 3. the answers under a note that could not be read: no microphone here, as before in a session's topic ----
    {
        VoiceTextBot b;
        Peer::SetVoiceText(*b.bot, kTextThread, {});
        Voice::VoiceTranscript failed;
        failed.error = L"the engine did not answer";
        Peer::DeliverVoice(*b.bot, kTextThread, true, L"", VoiceMessage(120), failed);
        const std::wstring here = b.NextText(Taken(121));
        Peer::DeliverVoice(*b.bot, kSessionThread, false, L"s-1", VoiceMessage(122), failed);
        const std::wstring session = b.NextText(Taken(123));
        CHECK(!here.empty() && !HasMicrophone(here) && here == Msg::WithoutMicrophone(session), "a failed transcription says why here without the microphone");
        CHECK(session == Msg::VoiceNotTranscribedHtml(L"the engine did not answer") && HasMicrophone(session), "a session's topic keeps its own look, microphone included");

        CHECK(Peer::TakeVoice(*b.bot, kTextThread, L"", VoiceMessage(124), false), "a note there while voice notes are off is answered");
        const std::wstring off = b.NextText(Taken(125));
        CHECK(Peer::TakeVoice(*b.bot, kTextThread, L"", VoiceMessage(126), true), "a note there with no transcriber is answered");
        const std::wstring noEngine = b.NextText(Taken(127));
        Peer::TakeVoice(*b.bot, kSessionThread, L"s-1", VoiceMessage(128), false);
        const std::wstring sessionOff = b.NextText(Taken(129));
        CHECK(!off.empty() && !HasMicrophone(off) && !noEngine.empty() && !HasMicrophone(noEngine) && HasMicrophone(sessionOff) && off == Msg::WithoutMicrophone(sessionOff),
              "a refused note gets the usual words without the microphone here, and with it in a session's topic");

        Peer::TypeInVoiceText(*b.bot, kTextThread, TypedMessage(130, L"/help"));
        const std::wstring help = b.NextText(Taken(131));
        Peer::TypeInVoiceText(*b.bot, kTextThread, TypedMessage(132, L"a note of my own"));
        CHECK(help == Msg::VoiceTextHelpHtml() && !HasMicrophone(help) && !b.Next(), "/help is answered without a microphone; words typed there are left alone");
    }

    // ---- 4. the transcripts an earlier build posted are cleaned once ----
    {
        VoiceTextBot b;
        std::vector<VoiceTextEntry> old{ OldEntry(10, L"alpha <1>"), OldEntry(20, L"beta"), Entry(30, L"gamma") };
        old[0].mergeButton = false; // the first transcript of the topic
        Peer::SetVoiceText(*b.bot, kTextThread, old);
        Peer::VoiceTextTick(*b.bot, false);
        CHECK(!b.Next(), "nothing is edited before the start's check has found the topic");
        Peer::VoiceTextTick(*b.bot, true);
        Peer::VoiceTextTick(*b.bot, true);
        auto first = b.Next();
        CHECK(first && first->method == L"editMessageText" && first->params.I64At(L"message_id", 0) == 10 && first->params.StrAt(L"text") == L"alpha &lt;1&gt;" && ButtonOf(*first).empty(),
              "the oldest one is edited to its words alone");
        CHECK(first && first->prio == Msg::SendPriority::WorkLogEdit, "behind every post and answer: a start has more urgent things to say");
        CHECK(!b.Next(), "one at a time: the next tick waits for this edit's answer");
        CHECK(Peer::TapVoiceTextMerge(*b.bot, kTextThread, 20) == Msg::VoiceTextMergeToast(Msg::VoiceTextMergeVerdict::Busy) && !b.Next(),
              "a merge into it meanwhile is refused for a moment: two edits of one message would lose the merged words");
        if (first)
        {
            Peer::Finish(*b.bot, *first, Taken(10));
        }
        Peer::VoiceTextTick(*b.bot, true);
        auto second = b.Next();
        CHECK(second && second->params.I64At(L"message_id", 0) == 20 && second->params.StrAt(L"text") == L"beta" && ButtonOf(*second) == merge,
              "then the next one, which keeps its Merge button");
        if (second)
        {
            Peer::Finish(*b.bot, *second, Refused(400, L"Bad Request: message is not modified"));
        }
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(!b.Next(), "none is left: a transcript of this build has nothing to clean");
        const json::Value saved = Peer::Saved(*b.bot);
        const auto back = Msg::StateFromJson(saved);
        bool allPlain = back && back->voiceTextEntries.size() == 3;
        for (size_t i = 0; allPlain && i < 3; ++i)
        {
            allPlain = back->voiceTextEntries[i].plain;
        }
        CHECK(allPlain, "it is saved, so no later start edits them again");
        CHECK(Peer::TapVoiceTextMerge(*b.bot, kTextThread, 20) == Msg::VoiceTextMergeToast(Msg::VoiceTextMergeVerdict::Merge), "and the merge works again");
    }
    {
        // What Telegram may answer: the message is gone; no answer; a refusal that stays.
        VoiceTextBot b;
        Peer::SetVoiceText(*b.bot, kTextThread, { OldEntry(10, L"alpha"), OldEntry(20, L"beta"), OldEntry(30, L"gamma") });
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(b.NextText(Refused(400, L"Bad Request: message to edit not found")) == L"alpha" && Peer::VoiceTexts(*b.bot).size() == 2,
              "one the user deleted in Telegram leaves the records");
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(b.NextText(Refused(0, L"no answer")) == L"beta" && !Peer::VoiceTexts(*b.bot)[0].plain && !Peer::VoiceTexts(*b.bot)[0].busy,
              "an edit without an answer leaves the transcript to do, and free for a merge");
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(!b.Next(), "it is not asked again at the next tick");
        Peer::EndVoiceTextRest(*b.bot);
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(b.NextText(Refused(400, L"Bad Request: message can't be edited")) == L"beta" && Peer::VoiceTexts(*b.bot)[0].plain,
              "after the rest it is; a refusal that will never change ends it");
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(b.NextText(Taken(30)) == L"gamma" && Peer::VoiceTexts(*b.bot)[1].plain, "and the next transcript follows");
    }
    {
        // A merge into an old transcript cleans it by itself: its edit writes the words alone.
        VoiceTextBot b;
        Peer::SetVoiceText(*b.bot, kTextThread, { OldEntry(10, L"alpha"), OldEntry(20, L"beta") });
        Peer::TapVoiceTextMerge(*b.bot, kTextThread, 20);
        CHECK(b.NextText(Taken(10)) == L"alpha\nbeta" && Peer::VoiceTexts(*b.bot).size() == 1 && Peer::VoiceTexts(*b.bot)[0].plain,
              "a merge of two old transcripts leaves one with the words alone");
        b.Next(); // the merged-away message's delete
        Peer::VoiceTextTick(*b.bot, true);
        CHECK(!b.Next(), "nothing is left to clean after it");
    }
}
