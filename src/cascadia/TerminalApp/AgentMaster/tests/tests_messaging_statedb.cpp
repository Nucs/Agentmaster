// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: the Telegram bot's STATE STORE (MESSAGING.md §21.64, PRESSURE_POINTS.md §7) -
// state.db, the bot's state document in SQLite, a save writing only the rows that changed. Shared CHECK/fixtures/decls live
// in m5_tests.h; the runner (m5_tests.cpp) calls TestMessagingStateDb. See run-m5-tests.bat.
#include "m5_tests.h"

#include "../Messaging.h" // LoadMessagingStateStoreIn, MessagingStateStoreLoad, MessagingStateRoundTrip
#include "../MessagingStateDb.h"
#include "../Persistence.h" // ResetStateDocumentsForTests
#include "../ProfileBootstrap.h" // Profiles::detail::WideToUtf8 / Utf8ToWide
#include "../StateCompat.h" // ApplyResidue (the residue the store's load hands the save)
#include "../StateFileGuard.h" // ResetStateFileGuardForTests

#include <fstream>

using namespace Agentmaster::Msg;

namespace
{
    // Writes `bytes` to `path` (the folder must exist). Returns whether every byte was written. Never throws (beyond
    // std::bad_alloc from the stream).
    bool WriteAllBytes(const std::wstring& path, const std::string& bytes)
    {
        std::ofstream f(std::filesystem::path{ path }, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return static_cast<bool>(f);
    }

    // A topic record for the fixtures: the session id, a thread and a cursor (what a progress save moves).
    TopicRecord FixtureTopic(const std::wstring& sid, int64_t threadId, int64_t cursor)
    {
        TopicRecord t;
        t.sessionId = sid;
        t.threadId = threadId;
        t.title = L"topic " + sid;
        t.cursor = cursor;
        return t;
    }

    // A state with `n` topics (sessions "s0".."s<n-1>"), as the bot holds it.
    MessagingState FixtureState(int n)
    {
        MessagingState s;
        s.updateOffset = 77;
        for (int i = 0; i < n; ++i)
        {
            const std::wstring sid = L"s" + std::to_wstring(i);
            s.topics[sid] = FixtureTopic(sid, 1000 + i, 10 * i);
        }
        return s;
    }

    // The topic rows of a document, key → text (the order-free comparison the migration's read-back makes).
    std::map<std::wstring, std::wstring> TopicTexts(const json::Value& doc)
    {
        std::map<std::wstring, std::wstring> out;
        for (auto& row : SplitStateDocument(doc).topics)
        {
            out.emplace(row.key, row.text);
        }
        return out;
    }

    // Whether any file in `folder` starts with `prefix` (a store set aside). Never throws (error_code overloads).
    bool AnyFileStartsWith(const std::wstring& folder, const std::wstring& prefix)
    {
        std::error_code ec;
        for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ folder }, ec })
        {
            if (e.path().filename().wstring().rfind(prefix, 0) == 0)
            {
                return true;
            }
        }
        return false;
    }
}

// MESSAGING.md §21.64: the pure cut and join of a state document into the store's rows and the write plan; the store on a
// scratch folder (an empty read, the first write, a write of nothing, one changed topic, a new and a removed one, the head,
// the reopen, the lock, the format guard, the quick check); and LoadMessagingStateStoreIn end to end on a scratch profile -
// the bot's first start (an empty store), the migration of state.json (verified, state.json kept, its stamp recorded), a
// plain reopen, the import of a state.json another build wrote since, a damaged store set aside and made again, the
// residue of a newer build's members carried, and a state.json that cannot be used left in JSON mode.
// Returns nothing; failures are counted by CHECK. Throws: std::bad_alloc; file errors fail a CHECK.
void TestMessagingStateDb()
{
    std::wprintf(L"Telegram state store (state.db, MESSAGING.md 21.64):\n");

    // --- the pure cut / join / plan ---
    {
        const json::Value doc = StateToJson(FixtureState(3));
        const StateDbRows rows = SplitStateDocument(doc);
        CHECK(rows.topics.size() == 3 && rows.topics[0].key == L"s0" && rows.topics[2].key == L"s2", "store split: one row per topic, keyed by its session id");
        const auto head = json::Parse(rows.head);
        CHECK(head && head->Find(L"topics") == nullptr && head->NumAt(L"updateOffset") == 77, "store split: the head is the document without its topics");
        const auto joined = JoinStateDocument(rows.head, rows.topics);
        CHECK(joined && TopicTexts(*joined) == TopicTexts(doc) && SplitStateDocument(*joined).head == rows.head, "store join: the inverse of the split");
        auto parsedBack = joined ? StateFromJson(*joined) : std::nullopt;
        CHECK(parsedBack && parsedBack->topics.size() == 3 && parsedBack->topics[L"s1"].threadId == 1001, "store join: the loader reads the joined document");

        json::Value odd = json::Value::MkObj();
        odd.Set(L"version", json::Value::MkNum(1));
        json::Value arr = json::Value::MkArr();
        json::Value noId = json::Value::MkObj();
        noId.Set(L"threadId", json::Value::MkNum(5));
        arr.arr.push_back(noId);
        json::Value a1 = json::Value::MkObj();
        a1.Set(L"sessionId", json::Value::MkStr(L"dup"));
        a1.Set(L"cursor", json::Value::MkNum(1));
        arr.arr.push_back(a1);
        json::Value a2 = json::Value::MkObj();
        a2.Set(L"sessionId", json::Value::MkStr(L"dup"));
        a2.Set(L"cursor", json::Value::MkNum(2));
        arr.arr.push_back(a2);
        odd.Set(L"topics", arr);
        const StateDbRows oddRows = SplitStateDocument(odd);
        CHECK(oddRows.topics.size() == 2 && oddRows.topics[0].key.rfind(std::wstring{ kStateDbUnkeyedPrefix }, 0) == 0,
              "store split: an element without a session id is kept under an unkeyed key, never dropped");
        CHECK(oddRows.topics.size() == 2 && oddRows.topics[1].key == L"dup" && oddRows.topics[1].text.find(L"\"cursor\":2") != std::wstring::npos,
              "store split: a repeated session id keeps the later element (as the loader's map does)");
        json::Value notArray = json::Value::MkObj();
        notArray.Set(L"topics", json::Value::MkStr(L"x"));
        const StateDbRows naRows = SplitStateDocument(notArray);
        const auto naJoined = JoinStateDocument(naRows.head, naRows.topics);
        CHECK(naRows.topics.empty() && naJoined && naJoined->StrAt(L"topics") == L"x", "store split: a non-array topics stays in the head as it is");
        CHECK(!JoinStateDocument(L"[1]", {}) && !JoinStateDocument(L"{}", { StateDbRow{ L"k", L"not json" } }), "store join: a damaged head or row is refused, never dropped");

        std::unordered_map<std::wstring, StateDbRowStamp> stored;
        for (const auto& r : rows.topics)
        {
            stored[r.key] = StampStateDbText(r.text);
        }
        const StateDbRowStamp headStamp = StampStateDbText(rows.head);
        CHECK(PlanStateDbWrite(rows, true, headStamp, stored).Empty(), "store plan: nothing changed -> nothing written");
        const StateDbPlan fresh = PlanStateDbWrite(rows, false, StateDbRowStamp{}, {});
        CHECK(fresh.writeHead && fresh.upserts.size() == 3 && fresh.deletes.empty(), "store plan: an empty store -> the head and every topic");
        MessagingState moved = FixtureState(3);
        moved.topics[L"s1"].cursor = 999; // a progress save: one topic's cursor
        const StateDbPlan one = PlanStateDbWrite(SplitStateDocument(StateToJson(moved)), true, headStamp, stored);
        CHECK(!one.writeHead && one.upserts.size() == 1 && one.upserts[0] == 1 && one.deletes.empty(), "store plan: one topic changed -> that row alone");
        MessagingState changed = FixtureState(3);
        changed.topics.erase(L"s0");
        changed.topics[L"s9"] = FixtureTopic(L"s9", 1009, 0);
        changed.updateOffset = 78;
        const StateDbPlan mixed = PlanStateDbWrite(SplitStateDocument(StateToJson(changed)), true, headStamp, stored);
        CHECK(mixed.writeHead && mixed.upserts.size() == 1 && mixed.deletes.size() == 1 && mixed.deletes[0] == L"s0",
              "store plan: a new topic, a removed one and a head field -> exactly those rows");
        CHECK(!(StampStateDbText(L"ab") == StampStateDbText(L"ba")) && StampStateDbText(L"ab") == StampStateDbText(L"ab"), "store stamp: the text decides");
    }

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring base = std::wstring{ tmp } + L"am_statedb_" + std::to_wstring(::GetCurrentProcessId());
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ base }, ec);
    std::filesystem::create_directories(std::filesystem::path{ base }, ec);

    // --- the store itself ---
    {
        const std::wstring path = base + L"\\direct.db";
        std::wstring problem;
        auto db = StateDb::Open(path, true, problem);
        CHECK(db && !db->ReadOnly() && problem.empty(), "store: a new store opens read-write");
        if (db)
        {
            std::wstring readProblem;
            CHECK(!db->Read(readProblem) && readProblem.empty(), "store: a new store reads as empty (no head row), with no problem");
            const json::Value doc3 = StateToJson(FixtureState(3));
            const auto first = db->Write(doc3, true);
            CHECK(first.ok && first.rowsWritten == 4 && first.rowsDeleted == 0, "store: the first write -> the head and three topics");
            const auto again = db->Write(doc3, false);
            CHECK(again.ok && again.rowsWritten == 0 && again.rowsDeleted == 0, "store: the same document again -> no row written (no transaction)");
            MessagingState moved = FixtureState(3);
            moved.topics[L"s2"].cursor = 12345;
            const auto progress = db->Write(StateToJson(moved), false);
            CHECK(progress.ok && progress.rowsWritten == 1, "store: one topic's cursor -> one row");
            moved.topics.erase(L"s0");
            moved.topics[L"s5"] = FixtureTopic(L"s5", 1005, 0);
            const auto mixed = db->Write(StateToJson(moved), true);
            CHECK(mixed.ok && mixed.rowsWritten == 1 && mixed.rowsDeleted == 1 && db->TopicRowCount() == 3, "store: a new topic and a removed one");
            CHECK(db->SetMeta(L"jsonStamp", L"1 2") && db->Meta(L"jsonStamp") == L"1 2", "store meta: set and read back");
            std::wstring checkProblem;
            CHECK(db->QuickCheck(checkProblem), "store: the quick check passes");
            // A second connection while this one holds the lock: read-only.
            std::wstring p2;
            auto second = StateDb::Open(path, false, p2);
            CHECK(second && second->ReadOnly() && !second->ReadOnlyReason().empty(), "store: a second process opens it read-only (the lock)");
            if (second)
            {
                std::wstring rp;
                const auto seen = second->Read(rp);
                CHECK(seen && TopicTexts(*seen) == TopicTexts(StateToJson(moved)), "store: ...and reads the committed rows");
                CHECK(second->Write(StateToJson(FixtureState(1)), true).rowsWritten == 0, "store: a read-only connection writes nothing");
            }
            second.reset();
            db.reset();
            // Reopen: the document is as written.
            auto reopened = StateDb::Open(path, false, problem);
            std::wstring rp;
            const auto back = reopened ? reopened->Read(rp) : std::nullopt;
            CHECK(back && TopicTexts(*back) == TopicTexts(StateToJson(moved)) && back->NumAt(L"updateOffset") == 77, "store: reopened, it holds the last document");
            CHECK(reopened && reopened->Write(StateToJson(moved), false).rowsWritten == 0, "store: a read primes the stamps (the same document writes nothing)");
            // The format guard: a newer format opens read-only.
            if (reopened)
            {
                reopened->SetMeta(L"format", std::to_wstring(kStateDbFormat + 1));
            }
            reopened.reset();
            auto newer = StateDb::Open(path, false, problem);
            CHECK(newer && newer->ReadOnly() && newer->ReadOnlyReason().find(L"newer") != std::wstring::npos, "store: a newer format opens read-only");
        }
    }

    // --- LoadMessagingStateStoreIn end to end ---
    const std::wstring profile = base + L"\\profile";
    const std::wstring folder = profile + L"\\messaging\\telegram";
    const std::wstring stateFile = folder + L"\\state.json";
    const std::wstring dbPath = folder + L"\\state.db";
    std::filesystem::create_directories(std::filesystem::path{ folder }, ec);
    ResetStateDocumentsForTests();
    ResetStateFileGuardForTests();
    {
        // The bot's first start: no state.json, no store -> an empty store.
        auto first = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(first.db && !first.saveDisabled && first.file.state.topics.empty() && std::filesystem::exists(std::filesystem::path{ dbPath }),
              "store load: the bot's first start makes an empty store");
        first.db.reset();
        std::filesystem::remove(std::filesystem::path{ dbPath }, ec);
    }
    {
        // A state.json from before the store (with a newer build's members) -> moved into a new store.
        json::Value doc = StateToJson(FixtureState(3));
        doc.Set(L"futureRootMember", json::Value::MkStr(L"R"));
        for (auto& [k, v] : doc.members)
        {
            if (k == L"topics")
            {
                v.arr[0].Set(L"futureTopicMember", json::Value::MkStr(L"T"));
            }
        }
        CHECK(WriteAllBytes(stateFile, Profiles::detail::WideToUtf8(json::Dump(doc))), "store load: (setup) a state.json of three topics");
        auto moved = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(moved.db && moved.file.state.topics.size() == 3, "store load: state.json moves into a new store (three topics)");
        CHECK(std::filesystem::exists(std::filesystem::path{ stateFile }) && !std::filesystem::exists(std::filesystem::path{ dbPath + L".migrating" }),
              "store load: state.json stays (the copy older builds read), and no temp store is left");
        bool notedMove = false;
        for (const auto& n : moved.notes)
        {
            notedMove = notedMove || n.find(L"moved into state.db") != std::wstring::npos;
        }
        CHECK(notedMove, "store load: the move is logged");
        CHECK(moved.residue != nullptr, "store load: the newer build's members are the residue");
        if (moved.residue)
        {
            json::Value fresh = StateToJson(moved.file.state);
            Agentmaster::StateCompat::ApplyResidue(fresh, *moved.residue);
            const auto* topics = fresh.Find(L"topics");
            bool topicMember = false;
            for (const auto& t : topics ? topics->arr : std::vector<json::Value>{})
            {
                topicMember = topicMember || t.StrAt(L"futureTopicMember") == L"T";
            }
            CHECK(fresh.StrAt(L"futureRootMember") == L"R" && topicMember, "store load: ...which a save puts back (root and topic members)");
        }
        if (moved.db)
        {
            std::wstring rp;
            const auto stored = moved.db->Read(rp);
            CHECK(stored && stored->StrAt(L"futureRootMember") == L"R", "store load: the store holds the document as state.json had it");
        }
        moved.db.reset();
    }
    {
        // A plain start: the store is used, state.json (unchanged) is not imported.
        auto plain = LoadMessagingStateStoreIn(profile, stateFile);
        bool imported = false;
        for (const auto& n : plain.notes)
        {
            imported = imported || n.find(L"imported") != std::wstring::npos;
        }
        CHECK(plain.db && plain.file.state.topics.size() == 3 && !imported && plain.jsonReadable, "store load: a plain start reads the store and imports nothing");
        if (plain.db)
        {
            // The run's progress: the store moves on (state.json does not). Saved the way the bot saves: the stored document's
            // residue (the newer build's members) put back first — so the head and the other topics read unchanged and only
            // the one topic's row is written.
            MessagingState run = plain.file.state;
            run.topics[L"s1"].cursor = 4242;
            json::Value saved = StateToJson(run);
            if (plain.residue)
            {
                Agentmaster::StateCompat::ApplyResidue(saved, *plain.residue);
            }
            const auto written = plain.db->Write(saved, false);
            CHECK(plain.residue && written.ok && written.rowsWritten == 1 && written.rowsDeleted == 0,
                  "store load: a progress save with the residue put back writes ONE row (the residue keeps the rest unchanged)");
        }
        plain.db.reset();
        auto after = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(after.db && after.file.state.topics[L"s1"].cursor == 4242, "store load: the next start has the store's progress (not state.json's)");
        after.db.reset();
    }
    {
        // An older build (a rollback) writes state.json: four topics, and its stamp is not the store's -> imported.
        ::Sleep(20); // a distinct write time
        CHECK(WriteAllBytes(stateFile, Profiles::detail::WideToUtf8(json::Dump(StateToJson(FixtureState(4))))), "store load: (setup) an older build's state.json");
        ResetStateDocumentsForTests();
        auto imported = LoadMessagingStateStoreIn(profile, stateFile);
        bool noted = false;
        for (const auto& n : imported.notes)
        {
            noted = noted || n.find(L"imported") != std::wstring::npos;
        }
        CHECK(imported.db && imported.file.state.topics.size() == 4 && noted, "store load: a state.json another build wrote since is imported");
        imported.db.reset();
        auto settled = LoadMessagingStateStoreIn(profile, stateFile);
        bool importedAgain = false;
        for (const auto& n : settled.notes)
        {
            importedAgain = importedAgain || n.find(L"imported") != std::wstring::npos;
        }
        CHECK(settled.db && settled.file.state.topics.size() == 4 && !importedAgain, "store load: ...once (its stamp is recorded)");
        settled.db.reset();
    }
    {
        // A damaged store: set aside with its bytes, and made again from state.json.
        CHECK(WriteAllBytes(dbPath, std::string(8192, 'x')), "store load: (setup) the store's file overwritten with garbage");
        auto rebuilt = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(rebuilt.db && rebuilt.file.state.topics.size() == 4, "store load: a damaged store is made again from state.json");
        CHECK(AnyFileStartsWith(folder, L"state.db.could-not-read-"), "store load: ...and the damaged one is kept aside, never written over");
        rebuilt.db.reset();
        // A store file left EMPTY (a creation a crash interrupted before its schema): no format record — set aside too, at once
        // after the first (a numbered name when the second's stamp repeats), and made again.
        std::filesystem::remove(std::filesystem::path{ dbPath }, ec);
        CHECK(WriteAllBytes(dbPath, std::string{}), "store load: (setup) an empty store file");
        auto again = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(again.db && again.file.state.topics.size() == 4, "store load: an empty store file (no schema) is set aside and made again");
        again.db.reset();
    }
    {
        // A state.json that cannot be used, and no store: JSON mode (no store is made from "no topics").
        std::filesystem::remove(std::filesystem::path{ dbPath }, ec);
        std::filesystem::remove(std::filesystem::path{ stateFile + L".prev" }, ec);
        CHECK(WriteAllBytes(stateFile, "{ this is not json"), "store load: (setup) a torn state.json and no backup");
        ResetStateDocumentsForTests();
        ResetStateFileGuardForTests();
        auto torn = LoadMessagingStateStoreIn(profile, stateFile);
        CHECK(!torn.db && !std::filesystem::exists(std::filesystem::path{ dbPath }), "store load: a state.json that gives nothing usable never becomes a store (JSON mode)");
    }
    ResetStateDocumentsForTests();
    ResetStateFileGuardForTests();
    std::filesystem::remove_all(std::filesystem::path{ base }, ec);
}
