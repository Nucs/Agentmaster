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
//   5. the look: a transcript is the session echo's pages (BuildVoiceEchoPages: 🎤 and italics, never cut), the button row, the
//      toasts and the texts, Telegram's "gone" refusals;
//   6. the voice ROUTE of the topic's thread (MessagingVoice.h: TranscribeForText, never a new session's thread) and the main
//      view's answer naming the topic;
//   7. the STATE round trip (MessagingModels.h): the thread and the records come back; records without a topic do not.

#include "m5_tests.h"

#include <iterator> // std::size
#include <string>
#include <vector>

#include "../Json.h"
#include "../MessagingDirectory.h" // kDirectoryFrontCallbackPrefix: a prefix the merge data must not share
#include "../MessagingModels.h" // MessagingState, StateToJson / StateFromJson, the Search topic's callback data
#include "../MessagingNewThread.h" // kNewThreadCallbackPrefix
#include "../MessagingQueueTickets.h" // kQueueCallbackPrefix
#include "../MessagingVoice.h" // DecideVoiceNoteRoute, VoiceNoteRouteRefusalText, BuildVoiceEchoPages, kVoiceEchoPageMaxChars
#include "../MessagingVoiceText.h"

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
        e.postedMs = 1'700'000'000'000 + messageId;
        return e;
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
        big[1].text = std::wstring(Msg::kVoiceEchoPageMaxChars - 600, L'a');
        big[2].text = std::wstring(900, L'b');
        CHECK(PlanVoiceTextMerge(big, 30).verdict == VoiceTextMergeVerdict::TooLong && PlanVoiceTextMerge(big, 30).merged.empty(),
              "two that would not fit ONE message refuse (the merged text is never cut)");
        big[2].text = std::wstring(300, L'b');
        CHECK(PlanVoiceTextMerge(big, 30).verdict == VoiceTextMergeVerdict::Merge, "two that still fit one message merge");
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
        const json::Value arr = Msg::VoiceTextEntriesToJson(saved);
        CHECK(arr.type == json::Value::Type::Arr && arr.arr.size() == 3, "a record whose post was never answered is not written");
        const auto back = Msg::VoiceTextEntriesFromJson(&arr);
        bool same = back.size() == 3;
        for (size_t i = 0; same && i < back.size(); ++i)
        {
            same = back[i].messageId == saved[i].messageId && back[i].noteMessageId == saved[i].noteMessageId && back[i].text == saved[i].text &&
                   back[i].mergeButton == saved[i].mergeButton && back[i].whole == saved[i].whole && back[i].postedMs == saved[i].postedMs && !back[i].busy;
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
        const std::wstring words = L"a <tag> & \"quotes\"\nsecond line";
        const auto pages = Msg::VoiceTextPages(words, L"");
        CHECK(pages == Msg::BuildVoiceEchoPages(words, L""), "a transcript is exactly the session echo's messages (the owner's pick of the look)");
        CHECK(pages.size() == 1 && pages[0].find(L"\U0001F3A4") == 0 && pages[0].find(L"<i>") != std::wstring::npos &&
                  pages[0].find(L"&lt;tag&gt; &amp;") != std::wstring::npos,
              "one message: the microphone, the words in italics, escaped for Telegram's HTML");
        CHECK(Msg::VoiceTextPages(words, L"claude not found").front().find(L"not corrected: claude not found") != std::wstring::npos,
              "a failed correction says so under the words, as in a session's echo");
        std::wstring longWords; // about twice what one message holds, in words (a page break falls between two of them)
        while (longWords.size() < Msg::kVoiceEchoPageMaxChars * 2)
        {
            longWords += L"spoken words ";
        }
        CHECK(Msg::VoiceTextPages(longWords, L"").size() >= 2 && !Msg::VoiceTextFitsOneMessage(longWords) && Msg::VoiceTextFitsOneMessage(words),
              "a long transcript goes over several messages (never cut) and is no one-message transcript");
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
