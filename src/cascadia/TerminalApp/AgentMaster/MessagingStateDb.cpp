// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (the vcxproj marks it NotUsing and the standalone test harness
// compiles it directly). See MessagingStateDb.h for the design (MESSAGING.md §21.64, PRESSURE_POINTS.md §7).
#define NOMINMAX
#include "MessagingStateDb.h"

#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException

#include <windows.h>

#include <sqlite3.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <unordered_set>
#include <utility>

namespace
{
    using namespace Agentmaster;
    using namespace Agentmaster::Msg;

    // UTF-16 → UTF-8 for SQLite (file names, bound text). A lone surrogate becomes U+FFFD, as every state file's writer makes
    // it — the fleet store's rule (FleetDb.cpp): SQLite's own UTF-16 entry points join a lone high surrogate with the unit that
    // follows it and so swallow a character. Throws std::bad_alloc only.
    std::string ToUtf8(std::wstring_view s)
    {
        if (s.empty())
        {
            return {};
        }
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
        std::string out(static_cast<size_t>(n > 0 ? n : 0), '\0');
        if (n > 0)
        {
            ::WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
        }
        return out;
    }

    // UTF-8 → UTF-16 (a column's text, SQLite's messages). Invalid bytes become U+FFFD. Throws std::bad_alloc only.
    std::wstring ToUtf16(std::string_view s)
    {
        if (s.empty())
        {
            return {};
        }
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring out(static_cast<size_t>(n > 0 ? n : 0), L'\0');
        if (n > 0)
        {
            ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
        }
        return out;
    }

    // Whether a FILE (not a folder) exists. Never throws.
    bool FileExists(const std::wstring& path) noexcept
    {
        const DWORD a = ::GetFileAttributesW(path.c_str());
        return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
    }

    // The wall clock in Unix milliseconds (the 'created' meta row). Never throws.
    int64_t WallUnixMs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // SQLite's last error on a connection, as text. Never throws: an allocation failure is logged (Rule #18) and gives "".
    std::wstring SqliteError(sqlite3* db) noexcept
    {
        try
        {
            const char* m = db ? sqlite3_errmsg(db) : nullptr;
            return m ? ToUtf16(m) : std::wstring{ L"(no connection)" };
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb SqliteError"); // Rule #18. Recovery: an empty message; the caller still reports the failure
            return {};
        }
    }

    // Runs SQL without results. Returns false with SQLite's message on failure. Never throws.
    bool Exec(sqlite3* db, const char* sql, std::wstring& error) noexcept
    {
        char* msg = nullptr;
        const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &msg);
        if (rc == SQLITE_OK)
        {
            return true;
        }
        try
        {
            error = msg ? ToUtf16(msg) : SqliteError(db);
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb Exec (error text)"); // Rule #18. Recovery: no message; the false return still says it failed
            error.clear();
        }
        sqlite3_free(msg);
        return false;
    }

    // A prepared statement (RAII). Text is bound and read as UTF-8 converted HERE, never through SQLite's UTF-16 entry points
    // (see ToUtf8).
    class Stmt
    {
    public:
        // Prepares `sql` on `db`; Ok() says whether it worked. Never throws.
        Stmt(sqlite3* db, const char* sql) noexcept
        {
            _rc = sqlite3_prepare_v2(db, sql, -1, &_s, nullptr);
        }
        ~Stmt()
        {
            if (_s)
            {
                sqlite3_finalize(_s);
            }
        }
        Stmt(const Stmt&) = delete;
        Stmt& operator=(const Stmt&) = delete;

        // Whether the statement prepared. Never throws.
        bool Ok() const noexcept
        {
            return _rc == SQLITE_OK && _s != nullptr;
        }
        // Binds a text parameter (1-based); SQLITE_TRANSIENT copies the bytes. Throws std::bad_alloc only (the UTF-8 copy).
        void Text(int i, std::wstring_view v)
        {
            const std::string utf8 = ToUtf8(v);
            sqlite3_bind_text(_s, i, utf8.data(), static_cast<int>(utf8.size()), SQLITE_TRANSIENT);
        }
        // Steps once. Never throws.
        int Step() noexcept
        {
            return sqlite3_step(_s);
        }
        // Runs a statement that returns no rows, then resets it for the next binding. True on success. Never throws.
        bool Run() noexcept
        {
            const int rc = sqlite3_step(_s);
            sqlite3_reset(_s);
            sqlite3_clear_bindings(_s);
            return rc == SQLITE_DONE || rc == SQLITE_ROW;
        }
        // A column's text (the pointer first, then its byte count, SQLite's documented order). Throws std::bad_alloc only.
        std::wstring ColText(int c) const
        {
            const unsigned char* p = sqlite3_column_text(_s, c);
            const int n = sqlite3_column_bytes(_s, c);
            return p && n > 0 ? ToUtf16(std::string_view{ reinterpret_cast<const char*>(p), static_cast<size_t>(n) }) : std::wstring{};
        }

    private:
        sqlite3_stmt* _s{ nullptr };
        int _rc{ SQLITE_ERROR };
    };

    // The schema. Rowid tables, one row per topic keyed by its session id (a unique index), the head in a one-row table.
    constexpr const char* kSchemaSql =
        "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS head(id INTEGER PRIMARY KEY CHECK (id = 1), doc TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS topics(session_id TEXT PRIMARY KEY, doc TEXT NOT NULL);";

    // Sets one meta row (inside or outside a transaction). Never throws (an allocation failure is a failed write, logged).
    bool SetMetaRow(sqlite3* db, const std::wstring& key, const std::wstring& value) noexcept
    {
        try
        {
            Stmt s(db, "INSERT INTO meta(key, value) VALUES(?1, ?2) ON CONFLICT(key) DO UPDATE SET value = excluded.value");
            if (!s.Ok())
            {
                return false;
            }
            s.Text(1, key);
            s.Text(2, value);
            return s.Run();
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb SetMetaRow"); // Rule #18. Recovery: "not stored" — the caller treats it as a failed write
            return false;
        }
    }

    // The key a topics[] element is stored under: its "sessionId" string, else kStateDbUnkeyedPrefix + its index. Throws
    // std::bad_alloc only.
    std::wstring TopicKeyOf(const json::Value& element, size_t index)
    {
        if (element.type == json::Value::Type::Obj)
        {
            if (const auto* sid = element.Find(L"sessionId"); sid && sid->type == json::Value::Type::Str && !sid->str.empty())
            {
                return sid->str;
            }
        }
        return std::wstring{ kStateDbUnkeyedPrefix } + std::to_wstring(index);
    }
}

namespace Agentmaster::Msg
{
    // ===== the pure parts ======================================================================================================

    StateDbRows SplitStateDocument(const json::Value& doc)
    {
        StateDbRows out;
        if (doc.type != json::Value::Type::Obj)
        {
            out.head = json::Dump(json::Value::MkObj());
            return out;
        }
        json::Value head = json::Value::MkObj();
        const json::Value* topics = nullptr;
        for (const auto& [key, value] : doc.members)
        {
            if (key == L"topics" && value.type == json::Value::Type::Arr)
            {
                topics = &value; // cut out of the head: its elements are the topic rows
                continue;
            }
            head.members.emplace_back(key, value); // every other member, a non-array "topics" included, stays in the head as it is
        }
        out.head = json::Dump(head);
        if (topics)
        {
            std::unordered_map<std::wstring, size_t> at; // key → its row's index (a repeated key replaces the earlier row)
            out.topics.reserve(topics->arr.size());
            for (size_t i = 0; i < topics->arr.size(); ++i)
            {
                std::wstring key = TopicKeyOf(topics->arr[i], i);
                std::wstring text = json::Dump(topics->arr[i]);
                if (const auto it = at.find(key); it != at.end())
                {
                    out.topics[it->second].text = std::move(text);
                    continue;
                }
                at.emplace(key, out.topics.size());
                out.topics.push_back(StateDbRow{ std::move(key), std::move(text) });
            }
        }
        return out;
    }

    std::optional<json::Value> JoinStateDocument(std::wstring_view head, const std::vector<StateDbRow>& topics)
    {
        auto doc = json::Parse(head);
        if (!doc || doc->type != json::Value::Type::Obj)
        {
            return std::nullopt;
        }
        const bool headHasTopics = doc->Find(L"topics") != nullptr;
        if (headHasTopics && topics.empty())
        {
            return doc; // a non-array "topics" kept in the head (SplitStateDocument), and no rows: the document as it was
        }
        if (headHasTopics)
        {
            // Rows exist: they are the topics. A head member of that name (never written by a build that writes rows) goes.
            doc->members.erase(std::remove_if(doc->members.begin(), doc->members.end(), [](const auto& m) { return m.first == L"topics"; }), doc->members.end());
        }
        json::Value arr = json::Value::MkArr();
        arr.arr.reserve(topics.size());
        for (const auto& row : topics)
        {
            auto element = json::Parse(row.text);
            if (!element || element->type != json::Value::Type::Obj)
            {
                return std::nullopt; // a damaged row: the caller reports the store as unreadable rather than drop a topic
            }
            arr.arr.push_back(std::move(*element));
        }
        doc->Set(L"topics", std::move(arr));
        return doc;
    }

    StateDbRowStamp StampStateDbText(std::wstring_view text) noexcept
    {
        // FNV-1a 64 over the UTF-16 units (two bytes each, low first): cheap, and with the length beside it a changed row
        // that keeps its stamp is a 1-in-2^64 event — the cost of which is one save that skips that row until it changes again.
        uint64_t h = 1469598103934665603ULL;
        for (const wchar_t c : text)
        {
            h ^= static_cast<uint64_t>(static_cast<uint16_t>(c) & 0xFFu);
            h *= 1099511628211ULL;
            h ^= static_cast<uint64_t>((static_cast<uint16_t>(c) >> 8) & 0xFFu);
            h *= 1099511628211ULL;
        }
        return StateDbRowStamp{ h, text.size() };
    }

    StateDbPlan PlanStateDbWrite(const StateDbRows& rows, bool hasHead, const StateDbRowStamp& storedHead, const std::unordered_map<std::wstring, StateDbRowStamp>& storedTopics)
    {
        StateDbPlan plan;
        plan.writeHead = !hasHead || !(StampStateDbText(rows.head) == storedHead);
        std::unordered_set<std::wstring_view> present;
        present.reserve(rows.topics.size());
        for (size_t i = 0; i < rows.topics.size(); ++i)
        {
            const auto& row = rows.topics[i];
            present.insert(row.key);
            const auto it = storedTopics.find(row.key);
            if (it == storedTopics.end() || !(it->second == StampStateDbText(row.text)))
            {
                plan.upserts.push_back(i);
            }
        }
        for (const auto& [key, stamp] : storedTopics)
        {
            if (!present.contains(std::wstring_view{ key }))
            {
                plan.deletes.push_back(key);
            }
        }
        std::sort(plan.deletes.begin(), plan.deletes.end());
        return plan;
    }

    // ===== the store ===========================================================================================================

    std::unique_ptr<StateDb> StateDb::Open(const std::wstring& path, bool create, std::wstring& problem, bool* damaged) noexcept
    {
        problem.clear();
        if (damaged)
        {
            *damaged = false;
        }
        try
        {
            std::unique_ptr<StateDb> self{ new StateDb() };
            self->_path = path;
            const bool exists = FileExists(path);
            if (!exists && !create)
            {
                problem = L"the file does not exist";
                return nullptr;
            }
            bool readOnly = false;
            // The one-writer lock (the fleet store's and the outbox's): no sharing, deleted when its handle closes — a dead
            // process leaves none behind, and a second process on the same profile opens the store read-only.
            const HANDLE lock = ::CreateFileW((path + L".lock").c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                                              FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
            if (lock == INVALID_HANDLE_VALUE)
            {
                const DWORD e = ::GetLastError();
                if (!exists)
                {
                    problem = L"its lock file could not be created (Windows error " + std::to_wstring(e) + L")";
                    return nullptr; // never create a store without holding its lock
                }
                readOnly = true;
                self->_readOnlyReason = e == ERROR_SHARING_VIOLATION ? std::wstring{ L"another process holds state.db.lock" } :
                                                                       (L"its lock file could not be opened (Windows error " + std::to_wstring(e) + L")");
            }
            else
            {
                self->_lock = lock;
            }
            const int flags = readOnly ? SQLITE_OPEN_READONLY : (SQLITE_OPEN_READWRITE | (exists ? 0 : SQLITE_OPEN_CREATE));
            const std::string name = ToUtf8(path);
            if (sqlite3_open_v2(name.c_str(), &self->_db, flags, nullptr) != SQLITE_OK)
            {
                problem = L"SQLite could not open it: " + SqliteError(self->_db);
                return nullptr; // the destructor closes the half-made handle and the lock
            }
            sqlite3_busy_timeout(self->_db, 5000); // a reader's checkpoint never fails a call outright
            std::wstring err;
            if (!exists)
            {
                // A new file: WAL (persistent in the header), then the schema and the meta rows in one transaction.
                const bool made = Exec(self->_db, "PRAGMA journal_mode=WAL", err) && Exec(self->_db, "BEGIN IMMEDIATE", err) &&
                                  Exec(self->_db, kSchemaSql, err) && SetMetaRow(self->_db, L"format", std::to_wstring(kStateDbFormat)) &&
                                  SetMetaRow(self->_db, L"created", std::to_wstring(WallUnixMs())) && Exec(self->_db, "COMMIT", err);
                if (!made)
                {
                    problem = L"its schema could not be created: " + (err.empty() ? SqliteError(self->_db) : err);
                    return nullptr;
                }
            }
            Exec(self->_db, "PRAGMA trusted_schema=OFF", err); // no SQL function in a schema we did not write may run
            // The format record, read here with SQLite's result code: a file that is NO store is told apart from one that is
            // only unavailable now. Not a database (SQLITE_NOTADB), damaged (SQLITE_CORRUPT), no meta table (SQLITE_ERROR: a
            // schema-less leftover of a creation a crash interrupted) or a meta table without the record: damaged, which the
            // bot sets aside and makes again. Anything else (busy, locked, an I/O error, no memory): unavailable, left as it is.
            std::wstring format;
            int formatRc = SQLITE_OK;
            {
                sqlite3_stmt* st = nullptr;
                formatRc = sqlite3_prepare_v2(self->_db, "SELECT value FROM meta WHERE key = 'format'", -1, &st, nullptr);
                if (formatRc == SQLITE_OK)
                {
                    formatRc = sqlite3_step(st);
                    if (formatRc == SQLITE_ROW)
                    {
                        const unsigned char* p = sqlite3_column_text(st, 0);
                        const int n = sqlite3_column_bytes(st, 0);
                        try
                        {
                            format = p && n > 0 ? ToUtf16(std::string_view{ reinterpret_cast<const char*>(p), static_cast<size_t>(n) }) : std::wstring{};
                        }
                        catch (...)
                        {
                            LogSwallowedException(L"StateDb::Open (format record)"); // Rule #18. Recovery: an unreadable record = unavailable
                            sqlite3_finalize(st);
                            problem = L"its format record could not be read (an exception, logged)";
                            return nullptr;
                        }
                    }
                }
                sqlite3_finalize(st);
            }
            if (format.empty())
            {
                const int primary = formatRc & 0xFF;
                const bool noStore = primary == SQLITE_NOTADB || primary == SQLITE_CORRUPT || primary == SQLITE_ERROR || primary == SQLITE_DONE ||
                                     primary == SQLITE_ROW;
                if (damaged)
                {
                    *damaged = noStore;
                }
                problem = noStore ? (L"it holds no state store's format record (not a state store, or a damaged one: " + SqliteError(self->_db) + L")") :
                                    (L"its format record could not be read: " + SqliteError(self->_db));
                return nullptr;
            }
            if (std::wcstol(format.c_str(), nullptr, 10) > kStateDbFormat && !readOnly)
            {
                // PERSISTENCE.md §17's format guard: a newer build's store is read, never overwritten.
                readOnly = true;
                self->_readOnlyReason = L"its format (" + format + L") is newer than this build's (" + std::to_wstring(kStateDbFormat) + L")";
            }
            self->_readOnly = readOnly;
            return self;
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::Open"); // Rule #18. Recovery: no connection; the bot falls back to state.json
            problem = L"it could not be opened (an exception, logged)";
            return nullptr;
        }
    }

    StateDb::~StateDb()
    {
        Close();
    }

    void StateDb::Close() noexcept
    {
        std::lock_guard lk{ _mtx };
        if (_db)
        {
            sqlite3_close_v2(_db); // v2: a statement left open cannot keep the file busy (none should be)
            _db = nullptr;
        }
        if (_lock)
        {
            ::CloseHandle(static_cast<HANDLE>(_lock)); // FILE_FLAG_DELETE_ON_CLOSE removes the lock file
            _lock = nullptr;
        }
    }

    size_t StateDb::TopicRowCount() const noexcept
    {
        std::lock_guard lk{ _mtx };
        return _topicStamps.size();
    }

    std::wstring StateDb::Meta(const std::wstring& key) noexcept
    {
        std::lock_guard lk{ _mtx };
        try
        {
            Stmt s(_db, "SELECT value FROM meta WHERE key = ?1");
            if (!s.Ok())
            {
                return {};
            }
            s.Text(1, key);
            return s.Step() == SQLITE_ROW ? s.ColText(0) : std::wstring{};
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::Meta"); // Rule #18. Recovery: "" — the caller reads it as absent
            return {};
        }
    }

    bool StateDb::SetMeta(const std::wstring& key, const std::wstring& value) noexcept
    {
        std::lock_guard lk{ _mtx };
        if (!_db || _readOnly)
        {
            return false;
        }
        std::wstring err;
        if (!Exec(_db, "PRAGMA synchronous=FULL", err) || !Exec(_db, "BEGIN IMMEDIATE", err))
        {
            return false;
        }
        if (!SetMetaRow(_db, key, value) || !Exec(_db, "COMMIT", err))
        {
            Exec(_db, "ROLLBACK", err);
            return false;
        }
        return true;
    }

    bool StateDb::QuickCheck(std::wstring& problem) noexcept
    {
        std::lock_guard lk{ _mtx };
        problem.clear();
        try
        {
            Stmt s(_db, "PRAGMA quick_check");
            if (!s.Ok())
            {
                problem = L"the check could not run: " + SqliteError(_db);
                return false;
            }
            if (s.Step() != SQLITE_ROW)
            {
                problem = L"the check gave no answer: " + SqliteError(_db);
                return false;
            }
            const std::wstring first = s.ColText(0);
            if (first != L"ok")
            {
                problem = first;
                return false;
            }
            return true;
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::QuickCheck"); // Rule #18. Recovery: "not sound" — the caller sets the store aside
            problem = L"the check failed (an exception, logged)";
            return false;
        }
    }

    bool StateDb::Checkpoint(bool truncate) noexcept
    {
        std::lock_guard lk{ _mtx };
        if (!_db || _readOnly)
        {
            return false;
        }
        return sqlite3_wal_checkpoint_v2(_db, nullptr, truncate ? SQLITE_CHECKPOINT_TRUNCATE : SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr) == SQLITE_OK;
    }

    std::optional<json::Value> StateDb::Read(std::wstring& problem) noexcept
    {
        std::lock_guard lk{ _mtx };
        problem.clear();
        try
        {
            std::wstring headText;
            bool hasHead = false;
            {
                Stmt s(_db, "SELECT doc FROM head WHERE id = 1");
                if (!s.Ok())
                {
                    problem = L"its head row could not be read: " + SqliteError(_db);
                    return std::nullopt;
                }
                const int rc = s.Step();
                if (rc == SQLITE_ROW)
                {
                    headText = s.ColText(0);
                    hasHead = true;
                }
                else if (rc != SQLITE_DONE)
                {
                    problem = L"its head row could not be read: " + SqliteError(_db);
                    return std::nullopt;
                }
            }
            std::vector<StateDbRow> rows;
            {
                Stmt s(_db, "SELECT session_id, doc FROM topics ORDER BY session_id");
                if (!s.Ok())
                {
                    problem = L"its topic rows could not be read: " + SqliteError(_db);
                    return std::nullopt;
                }
                int rc = SQLITE_ROW;
                while ((rc = s.Step()) == SQLITE_ROW)
                {
                    rows.push_back(StateDbRow{ s.ColText(0), s.ColText(1) });
                }
                if (rc != SQLITE_DONE)
                {
                    problem = L"its topic rows could not be read: " + SqliteError(_db);
                    return std::nullopt;
                }
            }
            if (!hasHead)
            {
                // A store made but never filled (its first save never committed). Rows without a head would be a damaged store.
                if (!rows.empty())
                {
                    problem = L"it holds topic rows but no head row";
                }
                _hasHead = false;
                _topicStamps.clear();
                return std::nullopt;
            }
            auto doc = JoinStateDocument(headText, rows);
            if (!doc)
            {
                problem = L"a row is not a JSON object (a damaged row)";
                return std::nullopt;
            }
            // Prime the stamps: the next Write compares with exactly what was read.
            _hasHead = true;
            _headStamp = StampStateDbText(headText);
            _topicStamps.clear();
            _topicStamps.reserve(rows.size());
            for (const auto& row : rows)
            {
                _topicStamps[row.key] = StampStateDbText(row.text);
            }
            return doc;
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::Read"); // Rule #18. Recovery: unreadable — the bot sets the store aside and uses state.json
            problem = L"it could not be read (an exception, logged)";
            return std::nullopt;
        }
    }

    bool StateDb::_writeRowsLocked(const StateDbRows& rows, const StateDbPlan& plan, std::wstring& error)
    {
        if (plan.writeHead)
        {
            Stmt s(_db, "INSERT INTO head(id, doc) VALUES(1, ?1) ON CONFLICT(id) DO UPDATE SET doc = excluded.doc");
            if (!s.Ok())
            {
                error = SqliteError(_db);
                return false;
            }
            s.Text(1, rows.head);
            if (!s.Run())
            {
                error = SqliteError(_db);
                return false;
            }
        }
        if (!plan.upserts.empty())
        {
            Stmt s(_db, "INSERT INTO topics(session_id, doc) VALUES(?1, ?2) ON CONFLICT(session_id) DO UPDATE SET doc = excluded.doc");
            if (!s.Ok())
            {
                error = SqliteError(_db);
                return false;
            }
            for (const size_t i : plan.upserts)
            {
                s.Text(1, rows.topics[i].key);
                s.Text(2, rows.topics[i].text);
                if (!s.Run())
                {
                    error = SqliteError(_db);
                    return false;
                }
            }
        }
        if (!plan.deletes.empty())
        {
            Stmt s(_db, "DELETE FROM topics WHERE session_id = ?1");
            if (!s.Ok())
            {
                error = SqliteError(_db);
                return false;
            }
            for (const auto& key : plan.deletes)
            {
                s.Text(1, key);
                if (!s.Run())
                {
                    error = SqliteError(_db);
                    return false;
                }
            }
        }
        return true;
    }

    StateDbWriteResult StateDb::Write(const json::Value& doc, bool durable) noexcept
    {
        StateDbWriteResult result;
        std::lock_guard lk{ _mtx };
        if (!_db || _readOnly)
        {
            return result; // a read-only store saves nothing (its owner, or a newer build, does)
        }
        try
        {
            const StateDbRows rows = SplitStateDocument(doc);
            const StateDbPlan plan = PlanStateDbWrite(rows, _hasHead, _headStamp, _topicStamps);
            if (plan.Empty())
            {
                return result; // nothing changed since the last write: no transaction, no WAL
            }
            std::wstring err;
            // The synchronous level is a connection setting, so it is set before BEGIN (the fleet store's order).
            if (!Exec(_db, durable ? "PRAGMA synchronous=FULL" : "PRAGMA synchronous=NORMAL", err) || !Exec(_db, "BEGIN IMMEDIATE", err))
            {
                result.ok = false;
                result.error = err;
                return result;
            }
            if (!_writeRowsLocked(rows, plan, err) || !Exec(_db, "COMMIT", err))
            {
                std::wstring ignored;
                Exec(_db, "ROLLBACK", ignored); // nothing of this write is on disk; the stamps below are not touched
                result.ok = false;
                result.error = err;
                return result;
            }
            // Committed: the stamps follow what is on disk now.
            if (plan.writeHead)
            {
                _hasHead = true;
                _headStamp = StampStateDbText(rows.head);
                ++result.rowsWritten;
            }
            for (const size_t i : plan.upserts)
            {
                _topicStamps[rows.topics[i].key] = StampStateDbText(rows.topics[i].text);
            }
            for (const auto& key : plan.deletes)
            {
                _topicStamps.erase(key);
            }
            result.rowsWritten += plan.upserts.size();
            result.rowsDeleted = plan.deletes.size();
            return result;
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::Write"); // Rule #18. Recovery: rolled back (if a transaction was open); the bot marks the state dirty again
            std::wstring ignored;
            if (_db && !sqlite3_get_autocommit(_db))
            {
                Exec(_db, "ROLLBACK", ignored);
            }
            result.ok = false;
            result.error = L"the write failed (an exception, logged)";
            return result;
        }
    }

    StateDbWriteResult StateDb::ReplaceAll(const json::Value& doc) noexcept
    {
        StateDbWriteResult result;
        std::lock_guard lk{ _mtx };
        if (!_db || _readOnly)
        {
            result.ok = false;
            result.error = L"the store is read-only";
            return result;
        }
        try
        {
            const StateDbRows rows = SplitStateDocument(doc);
            StateDbPlan plan;
            plan.writeHead = true;
            plan.upserts.reserve(rows.topics.size());
            for (size_t i = 0; i < rows.topics.size(); ++i)
            {
                plan.upserts.push_back(i);
            }
            std::wstring err;
            if (!Exec(_db, "PRAGMA synchronous=FULL", err) || !Exec(_db, "BEGIN IMMEDIATE", err))
            {
                result.ok = false;
                result.error = err;
                return result;
            }
            if (!Exec(_db, "DELETE FROM topics", err) || !_writeRowsLocked(rows, plan, err) || !Exec(_db, "COMMIT", err))
            {
                std::wstring ignored;
                Exec(_db, "ROLLBACK", ignored);
                result.ok = false;
                result.error = err;
                return result;
            }
            result.rowsDeleted = _topicStamps.size();
            _hasHead = true;
            _headStamp = StampStateDbText(rows.head);
            _topicStamps.clear();
            _topicStamps.reserve(rows.topics.size());
            for (const auto& row : rows.topics)
            {
                _topicStamps[row.key] = StampStateDbText(row.text);
            }
            result.rowsWritten = 1 + rows.topics.size();
            return result;
        }
        catch (...)
        {
            LogSwallowedException(L"StateDb::ReplaceAll"); // Rule #18. Recovery: rolled back; the migration or import keeps state.json and retries next start
            std::wstring ignored;
            if (_db && !sqlite3_get_autocommit(_db))
            {
                Exec(_db, "ROLLBACK", ignored);
            }
            result.ok = false;
            result.error = L"the write failed (an exception, logged)";
            return result;
        }
    }
}
