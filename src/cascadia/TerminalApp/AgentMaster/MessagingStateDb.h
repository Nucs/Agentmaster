// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster (MESSAGING.md §21.64, PRESSURE_POINTS.md §7) — the Telegram bot's STATE STORE: the bot's state document (the
// topic map and its own fields) in a SQLite database, <profile>\messaging\telegram\state.db, instead of the whole-file
// rewrites of state.json.
//
// Why it exists: state.json held every topic (1.12 MB with 837 topics on 2026-12-04), and every save rewrote all of it. A
// five-minute sample that day: a save every ~11 s, EVERY one of them progress only — one or two topics' read cursor,
// last-message time and card hash, a few hundred bytes — plus the backup copy once a minute: ~10 GB a day written for a few
// MB of change. Here a save writes only the rows that changed: one row per topic, one row for the rest of the document.
//
// The rows are the document's own JSON, cut along its topics: the HEAD row is the document without "topics", each TOPIC row
// one element of "topics" keyed by its sessionId. A read joins them back into the document the bot's loader reads
// (StateFromJson), so everything the file format carries — a newer build's members, the writer stamp — is in the store as
// it was in the file. Kept apart from the fleet store (sessions.db) on purpose: the bot's state is its own document, with its
// own lifetime (a bot switched off keeps it) and its own writer thread.
//
// Thread model: a StateDb is internally locked (one mutex around its connection and its row stamps), so any thread may call
// it; the bot calls it from its save path only (MessagingService::_saveStateIfDirty, under `_stateSaveMtx`). Plain C++ +
// Win32 + SQLite: no WinRT, so the m5 harness compiles it.

#pragma once

#include "Json.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct sqlite3; // sqlite3.h (vcpkg's sqlite3); kept out of this header so its includers need no SQLite include path

namespace Agentmaster::Msg
{
    /// <summary>The store's file name, beside state.json in &lt;profile&gt;\messaging\telegram.</summary>
    inline constexpr const wchar_t* kStateDbFile = L"state.db";
    /// <summary>
    /// The store's format (meta 'format'). A build that finds a GREATER number opens the store read-only and saves nothing: a
    /// newer build's data is never overwritten (PERSISTENCE.md §17's format guard). Raise it only for a change older builds
    /// would misread; a member added to a row's JSON is not one (the residue keeps it).
    /// </summary>
    inline constexpr int kStateDbFormat = 1;
    /// <summary>
    /// How often the store's document is also EXPORTED as state.json while it changes (and always at the bot's Stop and the
    /// app's last window): the file an older build reads after a rollback, so it finds a topic map at most this old instead of
    /// the one the migration left behind (a stale map makes it post again every transcript line since). 1.12 MB twice an hour
    /// is ~54 MB a day, against the ~10 GB the per-save rewrites cost.
    /// </summary>
    inline constexpr int64_t kStateJsonExportGapMs = 30 * 60 * 1000;
    /// <summary>The key prefix of a topics[] element that has no sessionId (never written by this build; kept, never dropped).</summary>
    inline constexpr std::wstring_view kStateDbUnkeyedPrefix = L"~unkeyed:";

    /// <summary>One row of the store: its key (a topic's sessionId) and its JSON text.</summary>
    struct StateDbRow
    {
        std::wstring key; // the topic's sessionId (kStateDbUnkeyedPrefix + its index for an element without one)
        std::wstring text; // the element's JSON (json::Dump)
    };

    /// <summary>A state document cut into the store's rows (SplitStateDocument).</summary>
    struct StateDbRows
    {
        std::wstring head; // the document without its "topics" member, as JSON text
        std::vector<StateDbRow> topics; // one row per topics[] element, in the document's order
    };

    /// <summary>
    /// PURE: cuts a state document into the store's rows — the head (every member but "topics") and one row per element of
    /// "topics", keyed by its "sessionId" string. An element without a non-empty sessionId (no build writes one) is kept under
    /// kStateDbUnkeyedPrefix + its index; a later element with the key of an earlier one replaces it (the loader's map would
    /// keep one of them too). A "topics" that is not an array is cut as no topics and kept in the head as it is.
    /// </summary>
    /// <param name="doc">The state document (an object; anything else gives an empty head and no topics).</param>
    /// <returns>The rows.</returns>
    /// <exception cref="std::bad_alloc">The texts could not be built.</exception>
    StateDbRows SplitStateDocument(const json::Value& doc);

    /// <summary>
    /// PURE: joins the store's rows back into the state document — the head's members, then "topics" holding each row's
    /// element in the order given (the store reads them by key). The inverse of SplitStateDocument up to the place of the
    /// "topics" member (last) and the topics' order.
    /// </summary>
    /// <param name="head">The head row's JSON (an object).</param>
    /// <param name="topics">The topic rows.</param>
    /// <returns>The document; nullopt when the head or any topic row is not a JSON object (a damaged row).</returns>
    /// <exception cref="std::bad_alloc">The document could not be built.</exception>
    std::optional<json::Value> JoinStateDocument(std::wstring_view head, const std::vector<StateDbRow>& topics);

    /// <summary>The fingerprint the store keeps of each row it wrote: FNV-1a 64 over the text's UTF-16 units, and its length.</summary>
    struct StateDbRowStamp
    {
        uint64_t hash{ 0 };
        size_t length{ 0 };

        /// <summary>Whether two stamps describe the same text (hash and length both equal). Never throws.</summary>
        /// <param name="o">The other stamp.</param>
        /// <returns>True when both members are equal.</returns>
        bool operator==(const StateDbRowStamp& o) const noexcept
        {
            return hash == o.hash && length == o.length;
        }
    };

    /// <summary>PURE: the stamp of one row's text (StateDbRowStamp). Never throws.</summary>
    /// <param name="text">The row's JSON text.</param>
    /// <returns>Its hash and length.</returns>
    StateDbRowStamp StampStateDbText(std::wstring_view text) noexcept;

    /// <summary>What one save writes (PlanStateDbWrite).</summary>
    struct StateDbPlan
    {
        bool writeHead{ false }; // the head row changed (or the store has none)
        std::vector<size_t> upserts; // indexes into StateDbRows::topics: rows new or changed
        std::vector<std::wstring> deletes; // keys the store holds that the document no longer has

        /// <summary>Whether the save writes nothing. Never throws.</summary>
        /// <returns>True when no row changes.</returns>
        bool Empty() const noexcept
        {
            return !writeHead && upserts.empty() && deletes.empty();
        }
    };

    /// <summary>
    /// PURE: what a save of `rows` writes, given the stamps of what the store holds — only the rows whose text changed, the new
    /// ones, and the removal of the ones the document no longer has. A sample of 2026-12-04 saved every ~11 s with one or two
    /// topics changed of 837: this is the difference between ~1 KB and 1.12 MB per save.
    /// </summary>
    /// <param name="rows">The document's rows (SplitStateDocument).</param>
    /// <param name="hasHead">Whether the store holds a head row.</param>
    /// <param name="storedHead">The stamp of the head row it holds (ignored without one).</param>
    /// <param name="storedTopics">Key → stamp of every topic row it holds.</param>
    /// <returns>The plan (StateDbPlan); upserts in the rows' order, deletes in key order.</returns>
    /// <exception cref="std::bad_alloc">The plan could not be built.</exception>
    StateDbPlan PlanStateDbWrite(const StateDbRows& rows, bool hasHead, const StateDbRowStamp& storedHead, const std::unordered_map<std::wstring, StateDbRowStamp>& storedTopics);

    /// <summary>What a StateDb write did.</summary>
    struct StateDbWriteResult
    {
        bool ok{ true }; // false: the transaction rolled back (nothing of this write is on disk; the row stamps are unchanged)
        size_t rowsWritten{ 0 }; // rows inserted or updated, the head included
        size_t rowsDeleted{ 0 }; // topic rows deleted
        std::wstring error; // SQLite's message when !ok
    };

    /// <summary>
    /// One SQLite connection to a bot state store, with the row stamps that make a write touch only changed rows. Internally
    /// locked: any thread may call it.
    /// </summary>
    /// <remarks>
    /// The schema: meta(key, value) — 'format', 'created', 'jsonStamp' (the state.json size and time this store last exported
    /// or imported: a state.json with another stamp was written by someone else, an older build after a rollback, and is
    /// imported at the next start); head(id = 1, doc); topics(session_id, doc). WAL; a write is one transaction; a durable one
    /// (a structural change) commits with synchronous=FULL, a progress-only one with NORMAL — an app crash loses nothing either
    /// way, a power cut at most the last progress commits (the same class of loss as the save gap).
    /// One writer per profile: the store's lock file (state.db.lock, deleted with its handle) makes a second process open it
    /// read-only.
    /// </remarks>
    class StateDb
    {
    public:
        /// <summary>Opens (or creates) a state store.</summary>
        /// <param name="path">The database file.</param>
        /// <param name="create">True: create the file and its schema when missing. False: a missing file fails.</param>
        /// <param name="problem">Receives why the open failed (empty on success).</param>
        /// <param name="damaged">Optional; set true when the open failed because the file is NO usable store — not a database
        /// (SQLITE_NOTADB), a damaged one (SQLITE_CORRUPT), or one without the store's format record (a schema-less leftover of
        /// an interrupted creation) — which the caller sets aside and makes again; false for a store that is only unavailable
        /// right now (locked, unreadable, out of memory), which must be left as it is and tried again later.</param>
        /// <returns>The connection (possibly read-only: see ReadOnly), or null (problem says why).</returns>
        /// <remarks>Never throws: a failure is logged (Rule #18) and returns null.</remarks>
        static std::unique_ptr<StateDb> Open(const std::wstring& path, bool create, std::wstring& problem, bool* damaged = nullptr) noexcept;

        /// <summary>Closes the connection and releases the lock file.</summary>
        ~StateDb();
        StateDb(const StateDb&) = delete;
        StateDb& operator=(const StateDb&) = delete;

        /// <summary>Whether this connection never writes (another process holds the lock, or the store's format is newer).</summary>
        /// <returns>True when read-only. Never throws.</returns>
        bool ReadOnly() const noexcept
        {
            return _readOnly;
        }

        /// <summary>Why the connection is read-only ("" when it is not). Never throws.</summary>
        /// <returns>The reason, for the log.</returns>
        const std::wstring& ReadOnlyReason() const noexcept
        {
            return _readOnlyReason;
        }

        /// <summary>The database file this connection opened. Never throws.</summary>
        /// <returns>Its path.</returns>
        const std::wstring& Path() const noexcept
        {
            return _path;
        }

        /// <summary>
        /// Reads the whole document — the head row joined with every topic row in key order — and primes the row stamps, so the
        /// next Write writes only what differs from it.
        /// </summary>
        /// <param name="problem">Receives why it could not be read (empty when it was, or when the store is simply empty).</param>
        /// <returns>The document; nullopt when the store holds no head row yet (problem empty) or a row could not be read or
        /// parsed (problem says which).</returns>
        /// <remarks>Never throws: a failure is logged (Rule #18) and reported through problem.</remarks>
        std::optional<json::Value> Read(std::wstring& problem) noexcept;

        /// <summary>Writes the rows of `doc` that differ from what the store holds, in one transaction.</summary>
        /// <param name="doc">The document to store (the bot's StateToJson with its residue and writer stamp).</param>
        /// <param name="durable">True: commit with synchronous=FULL (a structural change: a topic made, renamed or dropped).</param>
        /// <returns>What it wrote; on failure the transaction rolled back and the row stamps are unchanged.</returns>
        /// <remarks>Never throws: a failure is logged (Rule #18) and reported in the result. A read-only connection writes
        /// nothing and reports ok with no rows.</remarks>
        StateDbWriteResult Write(const json::Value& doc, bool durable) noexcept;

        /// <summary>
        /// Replaces the store's whole document with `doc` (every topic row deleted, every row written) in one durable
        /// transaction: the migration's fill and the import of a state.json an older build wrote.
        /// </summary>
        /// <param name="doc">The document (as parsed from state.json: every member kept).</param>
        /// <returns>What it wrote.</returns>
        /// <remarks>Never throws (as Write).</remarks>
        StateDbWriteResult ReplaceAll(const json::Value& doc) noexcept;

        /// <summary>A meta value ("" when absent or unreadable).</summary>
        /// <param name="key">The meta key.</param>
        /// <returns>The value.</returns>
        /// <remarks>Never throws.</remarks>
        std::wstring Meta(const std::wstring& key) noexcept;

        /// <summary>Sets a meta value in its own durable transaction (no-op on a read-only connection).</summary>
        /// <param name="key">The meta key.</param>
        /// <param name="value">The value.</param>
        /// <returns>True when stored. Never throws.</returns>
        bool SetMeta(const std::wstring& key, const std::wstring& value) noexcept;

        /// <summary>SQLite's quick check of every page of the file.</summary>
        /// <param name="problem">Receives the check's first complaint when it fails.</param>
        /// <returns>True when the file is sound. Never throws.</returns>
        bool QuickCheck(std::wstring& problem) noexcept;

        /// <summary>Checkpoints the WAL into the database file: TRUNCATE (the WAL emptied: the migration, a close) or PASSIVE.</summary>
        /// <param name="truncate">True for TRUNCATE.</param>
        /// <returns>True when SQLite reported success. Never throws.</returns>
        bool Checkpoint(bool truncate) noexcept;

        /// <summary>Closes the connection now (the destructor does it too). Idempotent. Never throws.</summary>
        void Close() noexcept;

        /// <summary>How many topic rows the store holds as far as the row stamps know (tests). Never throws.</summary>
        /// <returns>The count.</returns>
        size_t TopicRowCount() const noexcept;

    private:
        StateDb() = default;
        // Writes the plan's rows inside an open transaction. Caller holds _mtx. Returns false with `error` on a failed statement.
        bool _writeRowsLocked(const StateDbRows& rows, const StateDbPlan& plan, std::wstring& error);

        mutable std::mutex _mtx; // guards everything below
        sqlite3* _db{ nullptr };
        void* _lock{ nullptr }; // HANDLE of state.db.lock (FILE_FLAG_DELETE_ON_CLOSE); null when read-only
        std::wstring _path;
        bool _readOnly{ false };
        std::wstring _readOnlyReason;
        bool _hasHead{ false }; // the store holds a head row (as far as Read / the writes know)
        StateDbRowStamp _headStamp; // the stamp of that head row
        std::unordered_map<std::wstring, StateDbRowStamp> _topicStamps; // key → stamp of each topic row the store holds
    };
}
