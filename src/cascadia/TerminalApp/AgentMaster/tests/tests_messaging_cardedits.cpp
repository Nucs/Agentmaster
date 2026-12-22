// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster M5 — MESSAGING.md §21.67: which EDITS are worth a call to Telegram (the user's request of 2026-12-22: "Every start
// re-edits every Telegram card for nothing, which delays alerts [...] tackle telegram effectiveness of edits and dedup so we dont
// ask for redundant edits") —
//   1. the pure rules (MessagingCardEdits.h): what a restart loses is what the card showed, the context size's steps, the draft, the
//      verdict for every combination of its inputs, an edit's print and the last gate's table;
//   2. the card's FACTS (CardExtras::factsOnly): every fact the card shows moves them, and nothing that is only drawn differently;
//   3. the record: the new keys across a save, an older file without them;
//   4. the REAL MessagingService, through a test peer that does what its send loop does (the pick's order, the last gate, the
//      callback) with no thread, no clock to wait for and no network: a start edits nothing, a card that changes back costs nothing,
//      a ticking context size is not an edit, a queued edit is brought up to date in its place, a ring goes first behind its own
//      topic's posts, a re-post replaces the edit before it, and what happens when Telegram refuses, loses or never answers one.
// The send loop's own thread is not run here: MESSAGING.md §21.67 has the measurement of the whole service against a stand-in for
// Telegram.

#include "m5_tests.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "../Messaging.h"
#include "../MessagingCardEdits.h"
#include "../MessagingModels.h"
#include "../Scheduler.h"
#include "../SessionRegistry.h"

using namespace Agentmaster;
using namespace Agentmaster::Msg;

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
    };
}

namespace
{
    using Peer = MessagingServiceTestPeer;

    /// <summary>Telegram's yes to a post or an edit of a rich message.</summary>
    /// <param name="messageId">The message.</param>
    /// <returns>The answer.</returns>
    TgResult Yes(int64_t messageId = 5000)
    {
        TgResult r;
        r.ok = true;
        r.httpStatus = 200;
        r.result = json::Value::MkObj();
        r.result.Set(L"message_id", json::Value::MkNum(static_cast<double>(messageId)));
        r.result.Set(L"rich_message", json::Value::MkObj());
        return r;
    }

    /// <summary>A refusal.</summary>
    /// <param name="status">The HTTP status (0 = no answer at all).</param>
    /// <param name="why">Telegram's words.</param>
    /// <returns>The answer.</returns>
    TgResult No(int status, const wchar_t* why)
    {
        TgResult r;
        r.httpStatus = status;
        r.transportFailed = status == 0;
        r.description = why;
        return r;
    }

    /// <summary>The wall clock, as the service reads it.</summary>
    /// <returns>Unix ms.</returns>
    int64_t Now()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    /// <summary>A session at rest whose claude runs: every fact of the place line is known.</summary>
    /// <param name="id">Its id.</param>
    /// <returns>The record.</returns>
    SessionInfo Resting(const std::wstring& id)
    {
        SessionInfo s = MakeSession(id, SessionState::WaitingForInput);
        s.title = L"card " + id;
        s.workingDir = L"K:\\source\\Agentmaster";
        s.branch = L"main";
        s.live = true;
        s.started = true;
        s.tabToken = L"tab-" + id;
        s.model = L"claude-sonnet-5-5";
        s.currentModel = L"claude-opus-5-5";
        s.effort = L"max";
        s.contextTokens = 427'300;
        s.turnStartUnixMs = Now() - 3'600'000;
        s.turnEndUnixMs = Now() - 3'000'000;
        return s;
    }

    /// <summary>The same session as the registry holds it right after a restart: the running claude's facts are gone.</summary>
    /// <param name="s">The session.</param>
    /// <returns>The record.</returns>
    SessionInfo AfterRestart(SessionInfo s)
    {
        s.currentModel.clear();
        s.effort.clear();
        s.contextTokens = 0;
        return s;
    }

    /// <summary>One bot with its chat: sessions, topics whose cards were posted an hour ago, and no thread.</summary>
    struct Chat
    {
        std::shared_ptr<SessionRegistry> registry = std::make_shared<SessionRegistry>();
        std::shared_ptr<Scheduler> scheduler = std::make_shared<Scheduler>(registry);
        std::shared_ptr<MessagingService> bot = std::make_shared<MessagingService>(registry, scheduler, L"Q:\\does-not-exist\\am-test", ServiceHooks{});

        /// <summary>Adds a session with its topic; the card's text is unknown until something says it.</summary>
        /// <param name="s">The session.</param>
        /// <param name="n">Numbers the topic: thread 100 + n, card message 1000 + n.</param>
        void Add(const SessionInfo& s, int n)
        {
            registry->Upsert(s);
            TopicRecord t;
            t.sessionId = s.id;
            t.threadId = 100 + n;
            t.cardMessageId = 1000 + n;
            t.title = s.title;
            t.cardPostedMs = Now() - 3'600'000;
            t.lastPostedMs = Now() - 7'200'000;
            t.cardRich = true;
            t.cardLinked = true;
            Peer::AddTopic(*bot, t);
        }

        /// <summary>Sends everything queued, each answered with a yes.</summary>
        /// <returns>How many calls were made.</returns>
        int SendAll()
        {
            int calls = 0;
            while (auto item = Peer::Take(*bot))
            {
                calls += Peer::Finish(*bot, *item, Yes(item->params.I64At(L"message_id", 9000 + calls))) ? 1 : 0;
            }
            return calls;
        }

        /// <summary>Brings the card to what the session says, as Telegram confirmed it.</summary>
        /// <param name="id">The session.</param>
        void Settle(const std::wstring& id)
        {
            Peer::Refresh(*bot, id, true);
            SendAll();
            Peer::PassGap(*bot, id);
        }

        /// <summary>Changes the session as the scanner or a hook would.</summary>
        /// <param name="id">The session.</param>
        /// <param name="change">The change.</param>
        void Change(const std::wstring& id, const std::function<void(SessionInfo&)>& change)
        {
            registry->Update(id, change);
        }
    };

    /// <summary>What an edit item would show: its rich or classic text.</summary>
    /// <param name="item">The item.</param>
    /// <returns>The HTML.</returns>
    std::wstring TextOf(const Peer::Item& item)
    {
        const auto* rich = item.params.Find(L"rich_message");
        return rich ? rich->StrAt(L"html") : item.params.StrAt(L"text");
    }

    /// <summary>A plain post into a thread, as a remark or a work log's first message is queued.</summary>
    /// <param name="thread">The thread.</param>
    /// <param name="words">Its text.</param>
    /// <param name="prio">Its priority.</param>
    /// <returns>The item.</returns>
    Peer::Item Post(int64_t thread, const wchar_t* words, SendPriority prio)
    {
        Peer::Item item;
        item.prio = prio;
        item.method = L"sendMessage";
        item.params = json::Value::MkObj();
        item.params.Set(L"message_thread_id", json::Value::MkNum(static_cast<double>(thread)));
        item.params.Set(L"text", json::Value::MkStr(words));
        return item;
    }

    /// <summary>An edit of one message's text.</summary>
    /// <param name="message">The message.</param>
    /// <param name="words">The text.</param>
    /// <param name="key">The outbox key.</param>
    /// <param name="prio">The priority.</param>
    /// <returns>The item.</returns>
    Peer::Item Edit(int64_t message, const wchar_t* words, const wchar_t* key = L"", SendPriority prio = SendPriority::CardEdit)
    {
        Peer::Item item;
        item.prio = prio;
        item.key = key;
        item.method = L"editMessageText";
        item.params = json::Value::MkObj();
        item.params.Set(L"message_id", json::Value::MkNum(static_cast<double>(message)));
        item.params.Set(L"text", json::Value::MkStr(words));
        return item;
    }

    /// <summary>The hash of the card's facts, as the service takes it (without the buttons).</summary>
    /// <param name="s">The session.</param>
    /// <param name="extras">The card's extras.</param>
    /// <param name="nowMs">The clock.</param>
    /// <param name="idleLeavesAtMs">When an idle topic leaves (0 = not idle).</param>
    /// <param name="paused">The global pause.</param>
    /// <returns>The hash.</returns>
    uint32_t Facts(const SessionInfo& s, CardExtras extras, int64_t nowMs, int64_t idleLeavesAtMs = 0, bool paused = false)
    {
        extras.factsOnly = true;
        return CardTextHash(BuildCardText(s, nowMs, idleLeavesAtMs, paused, &extras));
    }

    // ===== 1. the pure rules ===========================================================================================

    void Rules()
    {
        // ---- what a restart loses is what the card showed ----
        const SessionInfo full = Resting(L"s-1");
        TopicRecord t;
        const CardPlaceFacts own = CardPlaceFactsOf(full);
        CHECK(own.model == L"opus-5-5" && own.effort == L"max" && own.contextK == 427, "place: the session's own facts, in the card's form");
        t.cardModel = own.model;
        t.cardEffort = own.effort;
        t.cardContextK = own.contextK;
        const SessionInfo lost = AfterRestart(full);
        const CardPlaceFacts bare = CardPlaceFactsOf(lost);
        CHECK(bare.model == L"sonnet-5-5" && bare.effort.empty() && bare.contextK == 0, "place: after a restart the session alone knows the LAUNCH model and nothing else");
        const CardPlaceFacts filled = CardPlaceFactsFor(lost, t);
        CHECK(filled.model == L"opus-5-5" && filled.effort == L"max" && filled.contextK == 427, "place: ... and the topic's card fills every gap with what it showed");
        SessionInfo partly = lost;
        partly.contextTokens = 431'000;
        CHECK(CardPlaceFactsFor(partly, t).contextK == 431 && CardPlaceFactsFor(partly, t).effort == L"max", "place: a fact this run has read wins, fact by fact");
        SessionInfo switched = lost;
        switched.currentModel = L"claude-haiku-5-5";
        CHECK(CardPlaceFactsFor(switched, t).model == L"haiku-5-5", "place: ... the model too");
        CHECK(CardPlaceFactsFor(lost, TopicRecord{}).model == L"sonnet-5-5" && CardPlaceFactsFor(lost, TopicRecord{}).contextK == 0,
              "place: a card that remembers nothing shows what the session knows, as before");
        CHECK(CardPlaceFactsOf(MakeSession(L"x")).model.empty(), "place: an unknown model stays unknown");

        // ---- the draft ----
        SessionInfo typing = full;
        CHECK(CardDraftHash(typing) == 0 && CardDraftWords(typing).empty(), "draft: nothing unsent has no identity");
        typing.pendingInput = std::wstring(80, L'a') + L"b";
        const uint32_t before = CardDraftHash(typing);
        typing.pendingInput += L" and a lot more typed past what the card quotes";
        CHECK(before != 0 && CardDraftHash(typing) == before, "draft: typing past the words the card quotes is no change");
        typing.pendingInput = L"other words";
        CHECK(CardDraftHash(typing) != before, "draft: other words are");

        // ---- the context size ----
        CHECK(!CardContextWorthAnEdit(427, 428, false) && !CardContextWorthAnEdit(427, 427 + kCardContextStepK - 1, false), "context: inside the step a moving number is no edit");
        CHECK(CardContextWorthAnEdit(427, 427 + kCardContextStepK, false), "context: the step is");
        CHECK(CardContextWorthAnEdit(923, 27, false), "context: a compaction takes it down, and that is one too");
        CHECK(CardContextWorthAnEdit(427, 428, true) && !CardContextWorthAnEdit(427, 427, true), "context: settled at rest any difference is worth it, none is none");
        CHECK(!CardContextWorthAnEdit(0, 427, true) && !CardContextWorthAnEdit(427, 0, true), "context: a first number, and an unknown one, wait for the card's next change");

        // ---- the verdict, over every combination, against the rules said another way ----
        int wrong = 0;
        for (int bits = 0; bits < (1 << 9); ++bits)
        {
            CardEditInput in;
            in.urgent = bits & 1;
            in.tapWaits = bits & 2;
            in.factsChanged = bits & 4;
            in.draftChanged = bits & 8;
            in.draftHeldMs = bits & 16 ? kCardDraftSettleMs : kCardDraftSettleMs - 1;
            in.contextSettled = !(bits & 32);
            in.shownContextK = 100;
            in.contextK = bits & 64 ? 110 : 100;
            in.repostComing = bits & 128;
            in.behindForMs = kCardEditRepostWaitMs - 1;
            in.gapPassed = bits & 256;
            const bool worth = in.factsChanged || (in.draftChanged && (bits & 16)) || ((bits & 64) && !(bits & 32));
            CardEditVerdict want = CardEditVerdict::Slow;
            if (in.tapWaits)
            {
                want = CardEditVerdict::Now;
            }
            else if (in.repostComing)
            {
                want = CardEditVerdict::Later;
            }
            else if (!worth && (in.draftChanged || (bits & 64)))
            {
                want = CardEditVerdict::Ride; // urgent or not: a ticking number and a half-typed draft wait for company
            }
            else if (in.urgent || (worth && in.gapPassed))
            {
                want = CardEditVerdict::Now;
            }
            else if (worth)
            {
                want = CardEditVerdict::Later;
            }
            wrong += DecideCardEdit(in) == want ? 0 : 1;
        }
        CHECK(wrong == 0, "verdict: all 512 combinations agree with the rules");
        CardEditInput chased;
        chased.repostComing = true;
        chased.urgent = true;
        chased.behindForMs = kCardEditRepostWaitMs;
        CHECK(DecideCardEdit(chased) == CardEditVerdict::Now, "verdict: a topic whose messages never stop gets its edit after the bound");
        CardEditInput unknownK;
        unknownK.contextK = 427;
        CHECK(DecideCardEdit(unknownK) == CardEditVerdict::Slow, "verdict: a card that shows no number does not hold the slow lane's edit back");

        // ---- the last gate ----
        CHECK(IsMessageEdit(L"editMessageText") && IsMessageEdit(L"editMessageReplyMarkup") && !IsMessageEdit(L"editForumTopic") && !IsMessageEdit(L"sendMessage") && !IsMessageEdit(L"edit"),
              "gate: only edits of messages are watched");
        const auto a = Edit(7, L"one");
        auto b = Edit(7, L"one");
        CHECK(EditPrint(a.method, a.params) == EditPrint(b.method, b.params), "gate: the same edit has the same print");
        b.params.Set(L"reply_markup", json::Value::MkObj());
        CHECK(EditPrint(a.method, a.params) != EditPrint(b.method, b.params), "gate: other buttons make another");
        CHECK(EditPrint(L"editMessageCaption", a.params) != EditPrint(a.method, a.params), "gate: and so does another method");
        ShownEdits shown;
        CHECK(!shown.ShowsAlready(7, 1), "gate: an unknown message shows nothing known");
        shown.NoteShown(7, 1);
        CHECK(shown.ShowsAlready(7, 1) && !shown.ShowsAlready(7, 2) && !shown.ShowsAlready(8, 1), "gate: one print per message");
        shown.NoteShown(7, 2);
        CHECK(!shown.ShowsAlready(7, 1), "gate: ... the last one");
        shown.Forget(7);
        CHECK(!shown.ShowsAlready(7, 2), "gate: a forgotten message is unknown again");
        shown.NoteShown(0, 5);
        shown.NoteShown(-1, 5);
        CHECK(shown.Size() == 0, "gate: a message without an id is never kept");
        for (size_t i = 1; i <= ShownEdits::kMax; ++i)
        {
            shown.NoteShown(static_cast<int64_t>(i), i);
        }
        shown.NoteShown(3, 33);
        CHECK(shown.Size() == ShownEdits::kMax && shown.ShowsAlready(3, 33), "gate: a known message is updated at the bound");
        shown.NoteShown(999999, 1);
        CHECK(shown.Size() == 1 && shown.ShowsAlready(999999, 1), "gate: a new one past it starts the table over");
    }

    // ===== 2. the facts ================================================================================================

    void CardFacts()
    {
        const int64_t noon = 1'766'400'000'000; // any fixed moment
        SessionInfo s = Resting(L"s-2");
        s.turnStartUnixMs = noon - 7'200'000;
        s.turnEndUnixMs = noon - 3'600'000;
        CardExtras x;
        x.threadId = 12;
        x.recapFresh = true;
        x.recapText = L"where things stand";
        x.recapAtMs = noon - 60'000;
        const uint32_t base = Facts(s, x, noon);

        // ---- what is only drawn differently ----
        CHECK(Facts(s, x, noon + 3 * 86'400'000) == base, "facts: another day writes the clock times with their date, and changes no fact");
        CHECK(BuildCardText(s, noon, 0, false, &x) != BuildCardText(s, noon + 3 * 86'400'000, 0, false, &x), "facts: ... though it changes the text (the control)");
        SessionInfo corrected = s;
        corrected.turnEndUnixMs -= corrected.turnEndUnixMs % 60'000;
        SessionInfo late = corrected;
        late.turnEndUnixMs += 59'999;
        CHECK(Facts(corrected, x, noon) == Facts(late, x, noon), "facts: a stamp corrected within its minute is not one: the card shows the minute");
        SessionInfo later = s;
        later.contextTokens += 90'000;
        later.currentModel = L"claude-haiku-5-5";
        later.effort = L"low";
        CHECK(Facts(later, x, noon) == base, "facts: the context size, the model and the effort are not among them");
        SessionInfo typing = s;
        typing.pendingInput = L"half a sent";
        CHECK(Facts(typing, x, noon) == base, "facts: nor is a draft being typed");
        CHECK(Facts(s, x, noon, 0, true) == base, "facts: nor the global pause, for a session with nothing queued");
        CHECK(BuildCardText(s, noon, 0, true, &x) != BuildCardText(s, noon, 0, false, &x), "facts: ... though the card says it (the control)");

        // ---- every fact ----
        struct Fact
        {
            const char* name;
            std::function<void(SessionInfo&, CardExtras&)> change;
        };
        const std::vector<Fact> facts = {
            { "the state", [](SessionInfo& q, CardExtras&) { q.state = SessionState::Running; } },
            { "since when", [](SessionInfo& q, CardExtras&) { q.turnEndUnixMs += 600'000; } },
            { "the bot's pin", [](SessionInfo& q, CardExtras&) { q.pinned = true; } },
            { "the title", [](SessionInfo& q, CardExtras&) { q.title = L"renamed"; } },
            { "the color square", [](SessionInfo&, CardExtras& e) { e.colorSquare = L"\U0001F7E6"; } },
            { "the note", [](SessionInfo&, CardExtras& e) { e.noteText = L"a note"; } },
            { "a parked tab", [](SessionInfo& q, CardExtras&) { q.started = false; } },
            { "the history line", [](SessionInfo&, CardExtras& e) { e.historyPending = true; } },
            { "the folder", [](SessionInfo& q, CardExtras&) { q.inferredWorkingDir = L"D:\\elsewhere\\project"; } },
            { "the branch", [](SessionInfo& q, CardExtras&) { q.branch = L"feature"; } },
            { "the runner's mode", [](SessionInfo& q, CardExtras&) { q.autorunner.mode = q.autorunner.mode == AutorunnerMode::Full ? AutorunnerMode::Off : AutorunnerMode::Full; } },
            { "a queued prompt",
              [](SessionInfo& q, CardExtras&) {
                  QueuedPrompt p;
                  p.id = L"p1";
                  p.text = L"next";
                  p.status = PromptStatus::Pending;
                  q.queue.push_back(p);
              } },
            { "an error",
              [](SessionInfo& q, CardExtras&) {
                  q.state = SessionState::Error;
                  q.errorMessage = L"API Error: 529";
              } },
            { "the recap", [](SessionInfo&, CardExtras& e) { e.recapText = L"another recap"; } },
            { "the recap's time", [](SessionInfo&, CardExtras& e) { e.recapAtMs += 60'000; } },
        };
        for (const auto& f : facts)
        {
            SessionInfo changed = s;
            CardExtras extras = x;
            f.change(changed, extras);
            const std::string what = std::string{ "facts: a change of " } + f.name + " is one";
            CHECK(Facts(changed, extras, noon) != base, what.c_str());
        }
        CHECK(Facts(s, x, noon, noon + 600'000) != base, "facts: a change of when an idle topic leaves is one");
        SessionInfo queued = s;
        QueuedPrompt p;
        p.id = L"p1";
        p.text = L"next";
        p.status = PromptStatus::Pending;
        queued.queue.push_back(p);
        CHECK(Facts(queued, x, noon, 0, true) != Facts(queued, x, noon, 0, false), "facts: the global pause is one where a prompt waits for the runner");

        // ---- the text itself ----
        CardExtras given = x;
        TopicRecord t;
        t.cardModel = L"opus-5-5";
        t.cardEffort = L"max";
        t.cardContextK = 427;
        given.place = CardPlaceFactsFor(AfterRestart(s), t);
        CHECK(BuildCardText(AfterRestart(s), noon, 0, false, &given) == BuildCardText(s, noon, 0, false, &x),
              "text: after a restart the card renders exactly what it said before it");
        CHECK(BuildCardText(AfterRestart(s), noon, 0, false, &x) != BuildCardText(s, noon, 0, false, &x), "text: ... without the record it does not (the control: every start's edits)");
    }

    // ===== 3. the record ===============================================================================================

    void Record()
    {
        MessagingState st;
        TopicRecord t;
        t.sessionId = L"s-3";
        t.threadId = 1;
        t.cardModel = L"opus-5-5";
        t.cardEffort = L"max";
        t.cardContextK = 427;
        st.topics[t.sessionId] = t;
        const json::Value doc = StateToJson(st);
        const auto back = StateFromJson(doc);
        CHECK(back && back->topics.at(L"s-3").cardModel == L"opus-5-5" && back->topics.at(L"s-3").cardEffort == L"max" && back->topics.at(L"s-3").cardContextK == 427,
              "record: what the card's place line shows is saved with the topic");
        st.topics[t.sessionId] = TopicRecord{};
        st.topics[t.sessionId].sessionId = t.sessionId;
        const std::wstring empty = json::Dump(StateToJson(st));
        CHECK(empty.find(L"cardModel") == std::wstring::npos && empty.find(L"cardEffort") == std::wstring::npos && empty.find(L"cardContextK") == std::wstring::npos,
              "record: a card that shows none adds no key (an older file reads the same)");
        const auto older = StateFromJson(StateToJson(st));
        CHECK(older && older->topics.at(L"s-3").cardModel.empty() && older->topics.at(L"s-3").cardContextK == 0, "record: ... and reads as unknown");
        const auto damaged = json::Parse(L"{\"version\":1,\"topics\":[{\"sessionId\":\"s\",\"threadId\":1,\"cardContextK\":-5}]}");
        const auto read = damaged ? StateFromJson(*damaged) : std::nullopt;
        CHECK(read && read->topics.at(L"s").cardContextK == 0, "record: a damaged size reads as unknown");
    }

    // ===== 4. the service ==============================================================================================

    void Start()
    {
        // The last run: three cards, each edited to what its session says, confirmed.
        Chat last;
        const std::vector<SessionInfo> sessions = { Resting(L"a"), Resting(L"b"), Resting(L"c") };
        for (int i = 0; i < 3; ++i)
        {
            last.Add(sessions[static_cast<size_t>(i)], i);
            last.Settle(sessions[static_cast<size_t>(i)].id);
        }
        const TopicRecord confirmed = Peer::Topic(*last.bot, L"a");
        CHECK(confirmed.cardTextHash != 0 && confirmed.cardModel == L"opus-5-5" && confirmed.cardContextK == 427, "start: the last run recorded what Telegram confirmed");
        const auto saved = StateFromJson(Peer::Saved(*last.bot));
        CHECK(saved.has_value(), "start: ... and saved it");
        if (!saved)
        {
            return;
        }

        // This start: the same topics, the sessions without what a restart loses.
        const auto begin = [&](bool forgetful) {
            auto chat = std::make_unique<Chat>();
            for (int i = 0; i < 3; ++i)
            {
                chat->registry->Upsert(AfterRestart(sessions[static_cast<size_t>(i)]));
                TopicRecord t = saved->topics.at(sessions[static_cast<size_t>(i)].id);
                if (forgetful)
                {
                    t.cardModel.clear(); // a record an older build wrote
                    t.cardEffort.clear();
                    t.cardContextK = 0;
                }
                Peer::AddTopic(*chat->bot, t);
            }
            Peer::SlowLane(*chat->bot, Now());
            return chat;
        };
        const auto look = [&](Chat& chat) {
            for (const auto& s : sessions)
            {
                Peer::Refresh(*chat.bot, s.id);
            }
        };
        auto chat = begin(false);
        look(*chat);
        CHECK(Peer::Queued(*chat->bot) == 0, "start: the first look after a restart asks Telegram for nothing");
        for (const auto& s : sessions)
        {
            chat->Change(s.id, [](SessionInfo& q) {
                q.currentModel = L"claude-opus-5-5";
                q.contextTokens = 427'300;
            });
        }
        look(*chat);
        CHECK(Peer::Queued(*chat->bot) == 0, "start: nor does the transcripts' first read, which finds what the cards show");

        // A tab that ran when the app closed is parked now: a real difference, but one that came with the restart.
        chat->Change(L"b", [](SessionInfo& q) { q.started = false; });
        auto parked = begin(false);
        parked->Change(L"b", [](SessionInfo& q) { q.started = false; });
        look(*parked);
        CHECK(Peer::Queued(*parked->bot) == 0, "start: a parked tab's card waits for the start to settle");
        Peer::SlowLane(*parked->bot, 0);
        look(*parked);
        CHECK(Peer::Queued(*parked->bot) == 1, "start: ... then goes, one card at a time");
        const auto item = Peer::Take(*parked->bot);
        CHECK(item && item->params.I64At(L"message_id", 0) == 1001 && item->prio == SendPriority::CardEdit, "start: ... that card, behind everything else");
        auto renamed = begin(false);
        renamed->Change(L"b", [](SessionInfo& q) {
            q.started = false;
            q.state = SessionState::Idle; // its turn was cut off with the app
        });
        look(*renamed);
        CHECK(Peer::Queued(*renamed->bot) == 0, "start: a session whose STATE changed with the restart waits for its topic's new icon");
        Peer::Refresh(*renamed->bot, L"b", true);
        CHECK(Peer::Queued(*renamed->bot) == 1, "start: ... and its card follows the rename at once");

        // A record from before this build (no place line in it): what the scanner brings back is what the card shows, so the text's
        // hash alone still finds that nothing changed.
        auto older = begin(true);
        look(*older);
        CHECK(Peer::Queued(*older->bot) == 0, "start: a record without the place line edits nothing while the start settles");
        for (const auto& s : sessions)
        {
            older->Change(s.id, [&](SessionInfo& q) {
                q.currentModel = L"claude-opus-5-5";
                q.contextTokens = 427'300;
                if (s.id != L"c")
                {
                    q.effort = L"max"; // c's tab stays parked: its effort is never known again
                }
            });
        }
        Peer::SlowLane(*older->bot, 0);
        look(*older);
        CHECK(Peer::Queued(*older->bot) == 1, "start: ... and once the facts are back only the card that lost one is edited");

        // Something really happens during the start: it does not wait.
        auto busy = begin(false);
        look(*busy);
        busy->Change(L"a", [](SessionInfo& q) {
            q.state = SessionState::Running;
            q.turnStartUnixMs = Now();
        });
        Peer::Refresh(*busy->bot, L"a", true);
        CHECK(Peer::Queued(*busy->bot) == 1, "start: a session that starts to work is shown at once");
    }

    void ChangesThatPay()
    {
        Chat chat;
        chat.Add(Resting(L"a"), 0);
        chat.Settle(L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "changes: the card is what the topic shows");

        // ---- there and back ----
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"feature"; });
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 1, "back: a changed fact is queued");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"main"; });
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "back: changed back before it went, it is taken out again: no call");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "back: ... and stays out");
        const uint32_t shown = Peer::Topic(*chat.bot, L"a").cardTextHash;

        // ---- there, on the wire, and back ----
        Peer::PassGap(*chat.bot, L"a");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"feature"; });
        Peer::Refresh(*chat.bot, L"a");
        auto onTheWire = Peer::Take(*chat.bot);
        CHECK(onTheWire && Peer::Topic(*chat.bot, L"a").cardTextHash == shown, "wire: until Telegram answers, the topic shows the old card");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "wire: the same card is not asked for twice");
        Peer::PassGap(*chat.bot, L"a");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"main"; });
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 1, "wire: a change back is a real edit then: the first one will land");
        if (onTheWire)
        {
            Peer::Finish(*chat.bot, *onTheWire, Yes(1000));
        }
        CHECK(Peer::Topic(*chat.bot, L"a").cardTextHash != shown, "wire: ... it did");
        CHECK(chat.SendAll() == 1 && Peer::Topic(*chat.bot, L"a").cardTextHash == shown, "wire: ... and the second puts it right");

        // ---- the context size ----
        chat.Change(L"a", [](SessionInfo& s) {
            s.state = SessionState::Running;
            s.turnStartUnixMs = Now();
        });
        chat.Settle(L"a");
        int edits = 0;
        for (int i = 1; i <= 100; ++i)
        {
            chat.Change(L"a", [](SessionInfo& s) { s.contextTokens += 1'000; });
            Peer::PassGap(*chat.bot, L"a");
            Peer::Refresh(*chat.bot, L"a");
            edits += chat.SendAll();
        }
        CHECK(edits == 100 / static_cast<int>(kCardContextStepK), "context: a hundred answers of a thousand tokens are four edits, not a hundred");
        chat.Change(L"a", [](SessionInfo& s) { s.contextTokens += 7'000; });
        Peer::PassGap(*chat.bot, L"a");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "context: the last few wait");
        Peer::Refresh(*chat.bot, L"a", true);
        CHECK(Peer::Queued(*chat.bot) == 0, "context: ... even when the topic was just renamed for its state (a forced refresh)");
        Peer::Card(*chat.bot, L"a").contextSinceTickMs -= kCardContextSettleMs;
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "context: ... and while a long tool call keeps the number still: the turn goes on");
        chat.Change(L"a", [](SessionInfo& s) {
            s.state = SessionState::WaitingForInput;
            s.turnEndUnixMs = Now();
        });
        Peer::Refresh(*chat.bot, L"a", true);
        const auto rest = Peer::Take(*chat.bot);
        CHECK(rest && TextOf(*rest).find(L"534K") != std::wstring::npos, "context: ... for the turn's end, which shows the exact size");

        // A session whose state reads "at rest" while its claude still answers: the number is not at rest.
        Chat early;
        early.Add(Resting(L"e"), 0);
        early.Settle(L"e");
        edits = 0;
        for (int i = 1; i <= 24; ++i)
        {
            early.Change(L"e", [](SessionInfo& s) { s.contextTokens += 1'000; });
            Peer::PassGap(*early.bot, L"e");
            Peer::Refresh(*early.bot, L"e");
            edits += early.SendAll();
        }
        CHECK(edits == 0, "context: at rest too, a number that keeps moving waits for its step");
        Peer::Card(*early.bot, L"e").contextSinceTickMs -= kCardContextSettleMs;
        Peer::Refresh(*early.bot, L"e");
        const auto exact = Peer::Take(*early.bot);
        CHECK(exact && TextOf(*exact).find(L"451K") != std::wstring::npos, "context: ... and once it stands still the card shows the exact one");

        // ---- the draft ----
        Chat typing;
        typing.Add(Resting(L"d"), 0);
        typing.Settle(L"d");
        typing.Change(L"d", [](SessionInfo& s) { s.pendingInput = L"half a sent"; });
        Peer::Refresh(*typing.bot, L"d");
        typing.Change(L"d", [](SessionInfo& s) { s.pendingInput = L"half a sentence more"; });
        Peer::Refresh(*typing.bot, L"d");
        CHECK(Peer::Queued(*typing.bot) == 0, "draft: typing at the PC edits nothing");
        Peer::Card(*typing.bot, L"d").draftSinceTickMs -= kCardDraftSettleMs;
        Peer::Refresh(*typing.bot, L"d");
        const auto draft = Peer::Take(*typing.bot);
        CHECK(draft && TextOf(*draft).find(L"half a sentence more") != std::wstring::npos, "draft: left standing, it is shown whole");
    }

    void Queue()
    {
        Chat chat;
        chat.Add(Resting(L"a"), 0);
        chat.Add(Resting(L"b"), 1);
        chat.Settle(L"a");
        chat.Settle(L"b");

        // ---- a queued edit is brought up to date in its place ----
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"first"; });
        Peer::Refresh(*chat.bot, L"a");
        chat.Change(L"b", [](SessionInfo& s) { s.branch = L"other"; });
        Peer::Refresh(*chat.bot, L"b");
        chat.Change(L"a", [](SessionInfo& s) {
            s.branch = L"second";
            s.contextTokens += 2'000; // not worth a call of its own, but this one goes anyway
        });
        Peer::Refresh(*chat.bot, L"a"); // inside the edit gap: the call is made anyway, so it says the newest
        CHECK(Peer::Queued(*chat.bot) == 2, "place: two cards, two edits");
        auto first = Peer::Take(*chat.bot);
        CHECK(first && first->key == L"card:a" && TextOf(*first).find(L"second") != std::wstring::npos && TextOf(*first).find(L"429K") != std::wstring::npos,
              "place: the card that waited longest still goes first, with its newest text");
        chat.SendAll();

        // ---- a tapped button's edit keeps its priority when the card changes again ----
        std::vector<std::shared_ptr<TapAnswer>> taps = { std::make_shared<TapAnswer>(L"q", L"c:page", 0) };
        Chat tapped;
        tapped.Add(Resting(L"t"), 0);
        tapped.Add(Resting(L"u"), 1);
        tapped.Settle(L"t");
        tapped.Settle(L"u");
        tapped.Change(L"u", [](SessionInfo& s) { s.branch = L"other"; });
        Peer::Refresh(*tapped.bot, L"u");
        Peer::Card(*tapped.bot, L"t").page = CardPage::Session;
        Peer::Card(*tapped.bot, L"t").tapHolds.push_back(std::make_shared<TapHold>(taps[0], std::weak_ptr<TapReleaseSink>{}));
        Peer::Refresh(*tapped.bot, L"t", true, false, true);
        tapped.Change(L"t", [](SessionInfo& s) { s.branch = L"meanwhile"; });
        Peer::Refresh(*tapped.bot, L"t"); // the tick, while the tap's edit still waits
        const auto answer = Peer::Take(*tapped.bot);
        CHECK(answer && answer->key == L"card:t" && answer->prio == SendPriority::Final && answer->tapHolds.size() == 1 && TextOf(*answer).find(L"meanwhile") != std::wstring::npos,
              "tap: replaced by the card's next change, the tapped button's edit is still first and still answers the tap");

        // ---- flipping a page and back before anything went ----
        Chat flip;
        flip.Add(Resting(L"f"), 0);
        flip.Settle(L"f");
        Peer::Card(*flip.bot, L"f").page = CardPage::Session;
        Peer::Card(*flip.bot, L"f").tapHolds.push_back(std::make_shared<TapHold>(taps[0], std::weak_ptr<TapReleaseSink>{}));
        const int held = taps[0]->holds.load();
        Peer::Refresh(*flip.bot, L"f", true, false, true);
        CHECK(Peer::Queued(*flip.bot) == 1, "flip: the page is an edit");
        Peer::Card(*flip.bot, L"f").page = CardPage::Main;
        Peer::Refresh(*flip.bot, L"f", true, false, true);
        CHECK(Peer::Queued(*flip.bot) == 0 && taps[0]->holds.load() == held - 1, "flip: back again, nothing goes, and the first tap is let go to be answered");

        // ---- a ring goes first, behind its own topic's earlier posts only ----
        Chat busy;
        for (int i = 0; i < 20; ++i)
        {
            const std::wstring id = L"n" + std::to_wstring(i);
            busy.Add(Resting(id), i);
            busy.Settle(id);
            busy.Change(id, [](SessionInfo& s) { s.branch = L"later"; });
            if (i != 7)
            {
                Peer::Refresh(*busy.bot, id);
            }
        }
        Peer::Enqueue(*busy.bot, Post(107, L"what it was doing", SendPriority::New));
        Peer::Enqueue(*busy.bot, Post(103, L"another topic's remark", SendPriority::New));
        Peer::Enqueue(*busy.bot, Post(107, L"old history", SendPriority::History));
        busy.Change(L"n7", [](SessionInfo& s) { s.state = SessionState::NeedsApproval; });
        Peer::Refresh(*busy.bot, L"n7", true, true);
        const auto remark = Peer::Take(*busy.bot);
        const auto gone = Peer::Take(*busy.bot);
        const auto ring = Peer::Take(*busy.bot);
        CHECK(remark && remark->params.StrAt(L"text") == L"what it was doing", "ring: what its topic was told before it goes first");
        CHECK(gone && gone->method == L"deleteMessage" && ring && ring->key == L"card-post:n7" && !ring->params.BoolAt(L"disable_notification", true),
              "ring: then the old card goes and the ring sounds, before 19 waiting card edits and another topic's remark");
        const auto next = Peer::Take(*busy.bot);
        CHECK(next && next->params.StrAt(L"text") == L"another topic's remark", "ring: the rest keeps its order");

        // ---- ... and lifts a silent re-post of its own card that is still queued ----
        Chat late;
        late.Add(Resting(L"r"), 0);
        late.Add(Resting(L"x"), 1);
        late.Settle(L"r");
        late.Settle(L"x");
        late.Change(L"x", [](SessionInfo& s) { s.branch = L"later"; });
        Peer::Refresh(*late.bot, L"x");
        Peer::Card(*late.bot, L"r").repostWanted = true;
        Peer::Refresh(*late.bot, L"r");
        late.Change(L"r", [](SessionInfo& s) { s.state = SessionState::NeedsApproval; });
        Peer::Refresh(*late.bot, L"r", true, true);
        const auto silent = Peer::Take(*late.bot);
        CHECK(silent && silent->key == L"card-post:r" && silent->prio == SendPriority::Final, "ring: a silent post of its card, still queued, goes now, so the ring can follow its answer");
    }

    void Reposts()
    {
        Chat chat;
        chat.Add(Resting(L"a"), 0);
        chat.Settle(L"a");
        // The turn's end: the reply is posted, and the card will move below it in a few seconds.
        chat.Change(L"a", [](SessionInfo& s) {
            s.state = SessionState::Running;
            s.turnStartUnixMs = Now();
        });
        Peer::EditTopic(*chat.bot, L"a", [](TopicRecord& t) { t.lastPostedMs = Now(); });
        Peer::Refresh(*chat.bot, L"a", true);
        CHECK(Peer::Queued(*chat.bot) == 0, "re-post: a card about to be sent again at the bottom is not edited first");
        Peer::EditTopic(*chat.bot, L"a", [](TopicRecord& t) { t.lastPostedMs = Now() - 7'000; });
        Peer::Refresh(*chat.bot, L"a");
        const auto old = Peer::Take(*chat.bot);
        auto fresh = Peer::Take(*chat.bot);
        CHECK(old && old->method == L"deleteMessage" && fresh && fresh->key == L"card-post:a" && TextOf(*fresh).find(L"Running") != std::wstring::npos,
              "re-post: ... it comes with the change once the topic is quiet");
        if (fresh)
        {
            Peer::Finish(*chat.bot, *fresh, Yes(2000));
        }
        const TopicRecord after = Peer::Topic(*chat.bot, L"a");
        CHECK(after.cardMessageId == 2000 && after.cardTextHash != 0 && after.cardModel == L"opus-5-5", "re-post: its answer records what the new card shows");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "re-post: ... so nothing follows it");

        // A topic whose messages never stop.
        chat.Change(L"a", [](SessionInfo& s) {
            s.state = SessionState::WaitingForInput;
            s.turnEndUnixMs = Now();
        });
        Peer::EditTopic(*chat.bot, L"a", [](TopicRecord& t) { t.lastPostedMs = Now() + 1'000; });
        Peer::Refresh(*chat.bot, L"a", true);
        CHECK(Peer::Queued(*chat.bot) == 0, "re-post: more messages, more waiting");
        Peer::Card(*chat.bot, L"a").behindSinceTickMs -= kCardEditRepostWaitMs;
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 1, "re-post: ... but not for ever: past the bound the card is edited where it is");

        // A re-post takes the place of an edit that has not gone.
        Chat both;
        both.Add(Resting(L"b"), 0);
        both.Settle(L"b");
        both.Change(L"b", [](SessionInfo& s) { s.branch = L"feature"; });
        Peer::Refresh(*both.bot, L"b");
        CHECK(Peer::Queued(*both.bot) == 1, "re-post: an edit waits");
        Peer::EditTopic(*both.bot, L"b", [](TopicRecord& t) { t.lastPostedMs = Now() - 7'000; });
        Peer::Refresh(*both.bot, L"b");
        CHECK(Peer::Queued(*both.bot) == 2, "re-post: the card is sent again, and its edit does not go (a delete and a post are left)");
        const auto one = Peer::Take(*both.bot);
        const auto two = Peer::Take(*both.bot);
        CHECK(one && one->method == L"deleteMessage" && two && two->key == L"card-post:b", "re-post: ... those two");
    }

    void Answers()
    {
        // ---- refused for good ----
        Chat chat;
        chat.Add(Resting(L"a"), 0);
        chat.Settle(L"a");
        const uint32_t shown = Peer::Topic(*chat.bot, L"a").cardTextHash;
        const auto refuseAll = [&](const TgResult& r) {
            int calls = 0;
            while (auto item = Peer::Take(*chat.bot))
            {
                Peer::Finish(*chat.bot, *item, r);
                ++calls;
            }
            return calls;
        };
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"feature"; });
        Peer::Refresh(*chat.bot, L"a");
        CHECK(refuseAll(No(400, L"Bad Request: can't parse entities")) == 2, "refused: the rich edit, then its HTML form");
        CHECK(Peer::Topic(*chat.bot, L"a").cardTextHash == shown, "refused: the topic still shows the old card, and the record says so");
        Peer::PassGap(*chat.bot, L"a");
        Peer::Refresh(*chat.bot, L"a");
        Peer::Refresh(*chat.bot, L"a", true);
        CHECK(Peer::Queued(*chat.bot) == 0, "refused: the same text is not tried again");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"another"; });
        Peer::Refresh(*chat.bot, L"a");
        CHECK(chat.SendAll() == 1 && Peer::Topic(*chat.bot, L"a").cardTextHash != shown, "refused: another text is");

        // ---- lost ----
        Peer::PassGap(*chat.bot, L"a");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"third"; });
        Peer::Refresh(*chat.bot, L"a");
        refuseAll(No(0, L"no answer"));
        Peer::PassGap(*chat.bot, L"a");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 1, "lost: an edit that got no answer is due again");
        auto silent = Peer::Take(*chat.bot); // taken by the send loop, and never answered
        CHECK(silent.has_value(), "silent: taken");
        Peer::PassGap(*chat.bot, L"a");
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 0, "silent: while it may still be answered, nothing is asked twice");
        Peer::Card(*chat.bot, L"a").queuedAtTickMs -= kCardEditAnswerStallMs;
        Peer::Refresh(*chat.bot, L"a");
        CHECK(Peer::Queued(*chat.bot) == 1, "silent: past the bound it counts as lost, and goes again");
        chat.SendAll();

        // ---- the card is gone in Telegram ----
        Peer::PassGap(*chat.bot, L"a");
        chat.Change(L"a", [](SessionInfo& s) { s.branch = L"fourth"; });
        Peer::Refresh(*chat.bot, L"a");
        refuseAll(No(400, L"Bad Request: message to edit not found"));
        CHECK(Peer::Topic(*chat.bot, L"a").cardMessageId == 0, "deleted: the topic has no card any more");
        Peer::Refresh(*chat.bot, L"a");
        const auto again = Peer::Take(*chat.bot);
        CHECK(again && again->key == L"card-post:a", "deleted: a new one is posted");

        // ---- the last gate ----
        Chat gate;
        Peer::AddTopic(*gate.bot, TopicRecord{});
        const auto run = [&](Peer::Item item, const TgResult& r) { return Peer::Finish(*gate.bot, item, r); };
        CHECK(run(Edit(50, L"one"), Yes(50)), "gate: the first edit goes");
        CHECK(!run(Edit(50, L"one"), Yes(50)), "gate: the same one does not");
        int told = 0;
        auto asked = Edit(50, L"one");
        asked.onDone = [&told](const TgResult& r) { told += r.NotModified() ? 1 : 100; };
        CHECK(!Peer::Finish(*gate.bot, asked, Yes(50)) && told == 1, "gate: ... and its caller hears what Telegram would have said");
        CHECK(run(Edit(50, L"two"), Yes(50)) && run(Edit(50, L"one"), Yes(50)), "gate: other words go, and so does going back");
        auto keyboard = Edit(50, L"");
        keyboard.method = L"editMessageReplyMarkup";
        CHECK(run(keyboard, Yes(50)) && run(Edit(50, L"one"), Yes(50)), "gate: after another kind of edit the same words are a real edit again");
        CHECK(run(Edit(50, L"three"), No(500, L"Internal Server Error")) && run(Edit(50, L"one"), Yes(50)), "gate: after a failure nothing is certain, so the edit goes");
        CHECK(run(Edit(50, L"five"), No(500, L"Internal Server Error")) && run(Edit(50, L"five"), Yes(50)), "gate: ... and the failed edit itself, made again, goes too");
        CHECK(run(Edit(50, L"one"), Yes(50)), "gate: (the message shows the first words again)");
        CHECK(run(Edit(50, L"one"), Yes(50)) == false && run(Edit(50, L"four"), No(429, L"Too Many Requests")) && !run(Edit(50, L"one"), Yes(50)),
              "gate: a 429 changed nothing, and nothing is forgotten");
        auto picture = Edit(50, L"one");
        picture.uploadField = L"screen";
        CHECK(run(picture, Yes(50)) && run(Edit(50, L"one"), Yes(50)), "gate: an edit with a new picture always goes, and leaves nothing certain");
        CHECK(run(Post(1, L"same words", SendPriority::New), Yes()) && run(Post(1, L"same words", SendPriority::New), Yes()), "gate: a message is not an edit: the same words may be said twice");
    }

    void OtherConversation()
    {
        // The tab's conversation changed (/clear) while an edit of the old one was on the wire.
        Chat chat;
        chat.Add(Resting(L"old"), 0);
        chat.Settle(L"old");
        chat.Change(L"old", [](SessionInfo& s) { s.branch = L"feature"; });
        Peer::Refresh(*chat.bot, L"old");
        auto late = Peer::Take(*chat.bot);
        SessionInfo next = Resting(L"new");
        next.contextTokens = 0;
        next.effort.clear();
        chat.registry->Upsert(next);
        TopicRecord moved = Peer::Topic(*chat.bot, L"old");
        moved.sessionId = L"new";
        moved.cardTextHash = 0; // as _rekeyTopic leaves it
        moved.cardModel.clear();
        moved.cardEffort.clear();
        moved.cardContextK = 0;
        Peer::EditTopic(*chat.bot, L"old", [](TopicRecord& t) { t.threadId = 0; });
        Peer::AddTopic(*chat.bot, moved);
        if (late)
        {
            Peer::Finish(*chat.bot, *late, Yes(1000));
        }
        const TopicRecord record = Peer::Topic(*chat.bot, L"new");
        CHECK(record.cardTextHash == 0 && record.cardContextK == 0 && record.cardEffort.empty(), "rekey: the old conversation's late answer says nothing about the new one");
        Peer::SlowLane(*chat.bot, Now()); // even while the slow lane is closed
        Peer::Refresh(*chat.bot, L"new");
        const auto edit = Peer::Take(*chat.bot);
        CHECK(edit && edit->key == L"card:new" && TextOf(*edit).find(L"427K") == std::wstring::npos, "rekey: ... whose card is edited at once, without the old context size");
    }

    void Drawing()
    {
        // The global pause changes every card's text and no session: one card at a time.
        Chat chat;
        for (int i = 0; i < 5; ++i)
        {
            const std::wstring id = L"p" + std::to_wstring(i);
            SessionInfo s = Resting(id);
            s.autorunner.mode = AutorunnerMode::Full;
            chat.Add(s, i);
            chat.Settle(id);
        }
        QueuedPrompt p;
        p.id = L"p";
        p.text = L"next";
        p.status = PromptStatus::Pending;
        chat.Change(L"p2", [&](SessionInfo& s) { s.queue.push_back(p); });
        chat.Settle(L"p2");
        Peer::SlowLane(*chat.bot, 0);
        chat.scheduler->SetGlobalPause(true);
        for (int i = 0; i < 5; ++i)
        {
            Peer::PassGap(*chat.bot, L"p" + std::to_wstring(i));
            Peer::Refresh(*chat.bot, L"p" + std::to_wstring(i));
        }
        CHECK(Peer::Queued(*chat.bot) == 2, "pause: the card whose prompt waits for the runner, and one more");
        chat.SendAll();
        chat.scheduler->SetGlobalPause(false);
        int calls = 0;
        for (int i = 0; i < 5; ++i)
        {
            Peer::PassGap(*chat.bot, L"p" + std::to_wstring(i));
            Peer::Refresh(*chat.bot, L"p" + std::to_wstring(i));
        }
        calls = chat.SendAll();
        CHECK(calls == 1, "pause: off again, the card with the prompt follows at once, the other waits its turn");

        // A turn's reply goes at the head of the queue, and takes along what its topic was told before it.
        Chat order;
        order.Add(Resting(L"o"), 0);
        Peer::Enqueue(*order.bot, Post(300, L"another topic's remark", SendPriority::New));
        Peer::Enqueue(*order.bot, Post(100, L"a remark", SendPriority::New));
        Peer::Reply(*order.bot, L"o", L"the reply");
        const auto remark = Peer::Take(*order.bot);
        const auto reply = Peer::Take(*order.bot);
        CHECK(remark && remark->params.StrAt(L"text") == L"a remark" && reply && TextOf(*reply).find(L"the reply") != std::wstring::npos,
              "order: a remark of the same tick stays above the reply it led to, and both go before the other topics' messages");
    }
}

void TestMessagingCardEdits()
{
    // ASCII only, like the other groups' headers: the console's code page would garble a section sign.
    std::wprintf(L"== TestMessagingCardEdits (MESSAGING.md 21.67: an edit must be worth its call) ==\n");
    Rules();
    CardFacts();
    Record();
    Start();
    ChangesThatPay();
    Queue();
    Reposts();
    Answers();
    OtherConversation();
    Drawing();
}
