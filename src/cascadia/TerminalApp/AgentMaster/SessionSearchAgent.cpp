// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Plain C++ engine TU — no WinRT, no precompiled header (vcxproj marks it NotUsing).
// The Sessions browser's AI search; see SessionSearchAgent.h and SESSIONS.md §9.
#include "SessionSearchAgent.h"

#include "ApiErrorRewind.h" // AssessForkContinuation — the fork tool's "would the fork continue a turn?" (HOOKS.md "Interrupted turns")
#include "ClaudeSpawn.h" // AppendStateLog, LogSwallowedException, ResolveClaudeTranscriptPath, ResolveSessionEnv
#include "Engine.h" // SharedEngine — the shared agent's registry
#include "Persistence.h" // LoadAppSettings — the shared agent's persisted thinking level
#include "ProfileBootstrap.h" // Profiles::IsDevOrDebugPackage — the conversation log's debug-only gate (SESSIONS.md §9.17)
#include "Scheduler.h" // Scheduler::GlobalPaused — Pause all, which the status and overview tools report (SESSIONS.md §9.16)
#include "SessionDbClient.h" // SESSIONS_DB.md §8.2 — the database mode's tool calls
#include "SessionDbProtocol.h" // kToolCall / kResolveIds
#include "SessionRegistry.h" // LiveTabBindings / HeadlinesOf — the open sessions
#include "SessionSearchLog.h" // the conversation log: every request, call and result written down whole (debug mode)
#include "SessionStore.h" // WarmSessionStore — the store's first read, kept off the search's path
#include "TranscriptStore.h" // LoadOrRefreshSessionIndex — a shown session's row in the database mode

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace
{
    using namespace Agentmaster;

    int64_t NowUnixMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }

    // The period a catalog is gathered for before any search asked for one: the search tool's
    // own default (since 2026-10-18 every session: kSessionSearchDefaultDays is 0), so the first
    // search of a request finds its catalog ready.
    int64_t DefaultCatalogSinceMs()
    {
        return SessionSearchSinceMs(SessionSearchParams{}, NowUnixMs());
    }

    // One step of the index keeper reads sidecar files for this long, then publishes what it
    // has. Short enough that a search which waits for "a bit more index" gets it soon; long
    // enough that a step's fixed cost (the directory listing, the copies from the step before:
    // about 0.1 s for 1,500 sessions) stays a small part of it.
    constexpr int64_t kCatalogStepBudgetMs = 2500;

    // The FIRST step of a run, when there is no index at all: much shorter, so that the first
    // search has the newest sessions whatever the rest costs. Measured on a machine with 1,506
    // sessions in 90 days: a sidecar that Windows has cached reads in 0.3 ms, the first touch
    // of one takes 10 to 20 ms (an on-access scan), so a cold index needs 15 to 30 s. In 400 ms
    // the first step has the newest 20 to 40 sessions cold, and all of them warm.
    constexpr int64_t kCatalogFirstStepBudgetMs = 400;

    // How long ONE search or grep call waits for an index that covers its period and is fresh
    // (SessionCatalogKeeper::WaitFor). Since 2026-10-18 a call never searches a part of the
    // sessions (the user's rule, "searches must never miss"): when the wait ends first, the tool
    // answers that the index is not ready and asks the model to call it again, which waits once
    // more (SessionSearchToolset::Search). It was 2 s once per request (15 s with no index at
    // all) — after a pause that searched the keeper's first step, 1 to 34 sessions (SESSIONS.md
    // §9.13). A first build of every session reads one sidecar file per session (3,671 files:
    // 11-13 s cold in a Release build) plus a parse of each transcript that has none; with the
    // shared index kept for the process, a wait this long happens once per app run at most.
    constexpr int64_t kCatalogSearchWaitMs = 90000;

    // ===== the session database mode (SESSIONS_DB.md §8.2) =====

    // How long one forwarded database call may take: the service ends a query at 10 s (`sql` at 2.5 s) and answers
    // 408, so this is only the belt for a service that stopped answering.
    constexpr uint32_t kDatabaseCallTimeoutMs = 20000;
    // How long a forwarded call waits for a service it had to start (the copy-out and the database's open).
    constexpr uint32_t kDatabaseStartWaitMs = 20000;

    // Connect a client to the profile's service, starting one when none runs. Returns false with `error` set.
    bool ConnectDatabase(SessionDb::ServiceClient& client, std::wstring& error)
    {
        return client.Connect(true, kDatabaseStartWaitMs, error);
    }

    // One database tool call through the service: its own connection (a ServiceClient makes one call at a time, and
    // the model may run several read-only calls of one step at once), `toolCall` with the tool's name and the
    // model's arguments, then the answer's text and error flag as the model reads them. Every failure becomes an
    // error result that tells the model what to do (it must not read "no session matched" into it).
    //   profile   — the profile whose service answers.
    //   tool      — a SessionDbToolDefs.h name.
    //   arguments — the model's argument object.
    // Returns the tool's result. Throws only std::bad_alloc (the harness answers the model with it).
    HarnessToolResult CallDatabaseTool(const std::wstring& profile, const std::string& tool, const json::Value& arguments)
    {
        SessionDb::ServiceClient client{ profile };
        std::wstring error;
        if (!ConnectDatabase(client, error))
        {
            AppendStateLog(L"hooks.log", L"[ai-search] the session database did not answer a " + HarnessFromUtf8(tool) + L" call: " + error + L"\n");
            return { L"The session database is not available (" + error + L"). Do not search again now and do not call show: reply that the session database is not running and that the user can ask again in a moment.", true };
        }
        json::Value params = json::Value::MkObj();
        params.Set(L"name", json::Value::MkStr(HarnessFromUtf8(tool)));
        params.Set(L"arguments", arguments.type == json::Value::Type::Obj ? arguments : json::Value::MkObj());
        std::string answer;
        if (!client.Call(SessionDbProtocol::kToolCall, HarnessToUtf8(json::Dump(params)), answer, kDatabaseCallTimeoutMs, error))
        {
            AppendStateLog(L"hooks.log", L"[ai-search] the session database's " + HarnessFromUtf8(tool) + L" call failed: " + error + L"\n");
            return { L"The session database did not answer (" + error + L"). Try the call once more; if it fails again, reply that the session database is not answering.", true };
        }
        const auto env = json::Parse(HarnessFromUtf8(answer));
        if (!env || env->type != json::Value::Type::Obj)
        {
            return { L"The session database sent an unreadable answer.", true };
        }
        if (const auto* e = env->Find(L"error"))
        {
            // 408 / 499 / 400 ...: the service's message says what happened and, for a bad argument, how to fix it.
            return { e->StrAt(L"message", L"The call failed."), true };
        }
        const auto* result = env->Find(L"result");
        if (!result || result->type != json::Value::Type::Obj)
        {
            return { L"The session database sent an empty answer.", true };
        }
        return { result->StrAt(L"text"), result->BoolAt(L"isError") };
    }

    // The whole session ids behind short ids, in order ("" for an unknown or shared one), in one `resolveIds` round
    // trip. Never throws beyond std::bad_alloc: a failure answers "" for every handle (show then reports them as
    // unknown ids, which the model can correct).
    std::vector<std::wstring> ResolveDatabaseIds(const std::wstring& profile, const std::vector<std::wstring>& handles)
    {
        std::vector<std::wstring> out(handles.size());
        if (handles.empty())
        {
            return out;
        }
        SessionDb::ServiceClient client{ profile };
        std::wstring error;
        if (!ConnectDatabase(client, error))
        {
            AppendStateLog(L"hooks.log", L"[ai-search] resolveIds: the session database did not answer: " + error + L"\n");
            return out;
        }
        json::Value list = json::Value::MkArr();
        for (size_t i = 0; i < handles.size() && i < 200; ++i)
        {
            list.Push(json::Value::MkStr(handles[i]));
        }
        json::Value params = json::Value::MkObj();
        params.Set(L"ids", std::move(list));
        std::string answer;
        if (!client.Call(SessionDbProtocol::kResolveIds, HarnessToUtf8(json::Dump(params)), answer, kDatabaseCallTimeoutMs, error))
        {
            AppendStateLog(L"hooks.log", L"[ai-search] resolveIds failed: " + error + L"\n");
            return out;
        }
        const auto env = json::Parse(HarnessFromUtf8(answer));
        const json::Value* result = env ? env->Find(L"result") : nullptr;
        const json::Value* ids = result ? result->Find(L"ids") : nullptr;
        if (!ids || ids->type != json::Value::Type::Obj)
        {
            return out;
        }
        for (size_t i = 0; i < handles.size(); ++i)
        {
            if (const auto* v = ids->Find(handles[i]); v && v->type == json::Value::Type::Str)
            {
                out[i] = v->str;
            }
        }
        return out;
    }

    // FILETIME (UTC, 100 ns since 1601) as Unix milliseconds; 0 for a time before 1970.
    int64_t FileTimeUnixMs(const FILETIME& ft) noexcept
    {
        const uint64_t t = (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
        constexpr uint64_t kEpochDiff = 116444736000000000ull; // 1601 -> 1970 in 100 ns
        return t < kEpochDiff ? 0 : static_cast<int64_t>((t - kEpochDiff) / 10000);
    }

    // The index entry of one session by its whole id, for a row the page shows outside its own window (the database
    // mode has no catalog to take it from): the transcript found where Claude keeps it, then its sidecar index
    // (LoadOrRefreshSessionIndex: one small file read, or a parse of a transcript that grew). nullopt when the
    // transcript is gone (the page then shows no row for it, like for any deleted session). Never throws beyond
    // std::bad_alloc (a failed read is logged and reads as nullopt).
    std::optional<SessionIndexEntry> IndexEntryForSession(const std::wstring& sessionId)
    {
        try
        {
            const std::wstring path = ResolveClaudeTranscriptPath(sessionId);
            WIN32_FILE_ATTRIBUTE_DATA fad{};
            if (path.empty() || !::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad))
            {
                return std::nullopt;
            }
            TranscriptRef ref;
            ref.sessionId = sessionId;
            ref.path = path;
            const size_t slash = path.find_last_of(L"\\/");
            if (slash != std::wstring::npos && slash > 0)
            {
                const size_t parent = path.find_last_of(L"\\/", slash - 1);
                ref.projectDirLeaf = path.substr(parent == std::wstring::npos ? 0 : parent + 1, slash - (parent == std::wstring::npos ? 0 : parent + 1));
            }
            ref.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            ref.mtimeMs = FileTimeUnixMs(fad.ftLastWriteTime);
            ref.birthMs = FileTimeUnixMs(fad.ftCreationTime);
            return LoadOrRefreshSessionIndex(ref);
        }
        catch (...)
        {
            LogSwallowedException(L"SessionSearchAgent: the index entry of a shown session");
            return std::nullopt;
        }
    }

    // The shown list as JSON (the "view" file, version 1): what a page needs to show the
    // conversation's last result again after a restart.
    std::wstring SerializeView(const SessionSearchSnapshot& s)
    {
        using json::Value;
        Value root = Value::MkObj();
        root.Set(L"version", Value::MkNum(1));
        root.Set(L"question", Value::MkStr(s.question));
        root.Set(L"note", Value::MkStr(s.note));
        root.Set(L"answer", Value::MkStr(s.answer));
        root.Set(L"answerIsError", Value::MkBool(s.answerIsError));
        root.Set(L"hasShown", Value::MkBool(s.hasShown));
        Value ids = Value::MkArr();
        for (const auto& id : s.shownIds)
        {
            ids.Push(Value::MkStr(id));
        }
        root.Set(L"shownIds", std::move(ids));
        // The evidence per shown session (SESSIONS.md 9.12), index-aligned with shownIds. Still version 1: an older
        // build reads the file and ignores the key; a file an older build wrote has none, and its rows show no why.
        Value reasons = Value::MkArr();
        for (size_t i = 0; i < s.shownIds.size(); ++i)
        {
            reasons.Push(Value::MkStr(i < s.shownReasons.size() ? s.shownReasons[i] : std::wstring{}));
        }
        root.Set(L"shownReasons", std::move(reasons));
        return json::Dump(root);
    }

    // Read a view file's text into `s`. Anything that is not a version-1 view leaves `s` as it is.
    void DeserializeViewInto(std::wstring_view text, SessionSearchSnapshot& s)
    {
        const auto parsed = json::Parse(text);
        if (!parsed || parsed->type != json::Value::Type::Obj || parsed->I64At(L"version") != 1)
        {
            return;
        }
        s.question = parsed->StrAt(L"question");
        s.note = parsed->StrAt(L"note");
        s.answer = parsed->StrAt(L"answer");
        s.answerIsError = parsed->BoolAt(L"answerIsError");
        s.hasShown = parsed->BoolAt(L"hasShown");
        s.shownIds.clear();
        s.shownReasons.clear();
        const auto* reasons = parsed->Find(L"shownReasons");
        const bool hasReasons = reasons && reasons->type == json::Value::Type::Arr;
        if (const auto* ids = parsed->Find(L"shownIds"); ids && ids->type == json::Value::Type::Arr)
        {
            for (size_t i = 0; i < ids->arr.size(); ++i)
            {
                const auto& id = ids->arr[i];
                if (id.type == json::Value::Type::Str && !id.str.empty())
                {
                    s.shownIds.push_back(id.str);
                    // Lined up with its id by position (SerializeView writes one entry per id; a skipped empty id
                    // skips its reason with it).
                    const bool reason = hasReasons && i < reasons->arr.size() && reasons->arr[i].type == json::Value::Type::Str;
                    s.shownReasons.push_back(reason ? reasons->arr[i].str : std::wstring{});
                }
            }
        }
    }

    // Write `text` to `path` as UTF-8, replacing the file through a temp file and a rename (a
    // crash leaves the old file or the new one).
    //   returns — true when the file now holds the text.
    bool WriteViewFile(const std::wstring& path, const std::wstring& text) noexcept
    {
        try
        {
            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path{ path }.parent_path(), ec);
            const std::string bytes = HarnessToUtf8(text);
            const std::wstring tmp = path + L".tmp." + std::to_wstring(::GetCurrentThreadId());
            const HANDLE h = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            DWORD wrote = 0;
            const BOOL ok = bytes.empty() ? TRUE : ::WriteFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &wrote, nullptr);
            ::CloseHandle(h);
            if (!ok || wrote != bytes.size() || !::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING))
            {
                ::DeleteFileW(tmp.c_str());
                return false;
            }
            return true;
        }
        catch (...)
        {
            LogSwallowedException(L"SessionSearchAgent: write the view file");
            return false;
        }
    }

    std::wstring ReadViewFile(const std::wstring& path) noexcept
    {
        try
        {
            std::ifstream f(std::filesystem::path{ path }, std::ios::binary);
            if (!f)
            {
                return {};
            }
            const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            return HarnessFromUtf8(bytes);
        }
        catch (...)
        {
            LogSwallowedException(L"SessionSearchAgent: read the view file");
            return {};
        }
    }

    void LogAgent(const std::wstring& message) noexcept
    {
        try
        {
            AppendStateLog(L"hooks.log", L"[ai-search] " + message + L"\n");
        }
        catch (...)
        {
            // ⚠ DELIBERATELY BARE (CLAUDE.md Rule #18, the logging-path exemption): this IS the
            // logging path; reporting its own failure would call AppendStateLog again.
        }
    }

    // ===== the window and tab tools over the app's windows (SESSIONS.md §9.14) =====

    // How long the tools wait for the windows' UI thread (every window runs on the Emperor's one UI thread). A census
    // is one pass over each strip; an open spawns a ConPTY and may wait behind a busy dispatcher; a park swaps a
    // terminal control. Past these the model is told that a window did not answer — better than a model that waits
    // on a wedged UI thread (a late open still lands, and the tool says so).
    constexpr uint32_t kWindowCensusTimeoutMs = 4000;
    constexpr uint32_t kWindowOpenTimeoutMs = 15000;
    constexpr uint32_t kWindowDeactivateTimeoutMs = 10000;

    /// <summary>The Triage Board's word for a state — what the model reads as a tab's `state`, and what the deactivate
    /// guard compares ("running" / "needs approval" mean a turn is in flight).</summary>
    /// <param name="state">The session's state.</param>
    /// <returns>A static, NUL-terminated word.</returns>
    /// <remarks>Since 2026-10-24 the words are read from SessionStateWord (SessionSearchTools.h), the ONE table the list,
    /// overview and status tools and the search rows share, so a tab never reads one word in list and another in status.</remarks>
    const wchar_t* TabStateWord(SessionState state) noexcept
    {
        return SessionStateWord(state);
    }

    /// <summary>
    /// Where the session index stands for the live-facts reads: the shared keeper's newest published index (never waited
    /// for — an overview or a status call must answer at once) and a lookup by session id over it.
    /// </summary>
    struct IndexLookup
    {
        std::shared_ptr<const SessionCatalog> catalog; // null: no index was published yet (the counts then read "not known")
        std::unordered_map<std::wstring, const SessionIndexEntry*> byId; // into catalog->entries

        /// <summary>The newest index of the process's shared keeper, indexed by id.</summary>
        /// <returns>The lookup; empty when no index was published.</returns>
        /// <exception cref="std::bad_alloc">If the lookup cannot be allocated.</exception>
        /// <remarks>Reads nothing from disk and waits for nothing (SessionCatalogKeeper::Current). The keeper may be the
        /// database mode's, which never builds an index: the counts are then not known.</remarks>
        static IndexLookup Current()
        {
            IndexLookup lookup;
            if (const auto keeper = SharedSessionCatalogKeeper())
            {
                lookup.catalog = keeper->Current();
            }
            if (lookup.catalog)
            {
                lookup.byId.reserve(lookup.catalog->entries.size());
                for (const auto& entry : lookup.catalog->entries)
                {
                    lookup.byId.emplace(entry.sessionId, &entry);
                }
            }
            return lookup;
        }

        /// <summary>The index entry of a session, or null.</summary>
        /// <param name="sessionId">The whole id.</param>
        /// <returns>The entry (owned by `catalog`), or null when the index does not hold it.</returns>
        const SessionIndexEntry* Find(const std::wstring& sessionId) const
        {
            const auto it = byId.find(sessionId);
            return it != byId.end() ? it->second : nullptr;
        }
    };

    /// <summary>
    /// Fill the session half of every tab of a census (WindowTabInfo) from the shared registry: one lean snapshot of
    /// the LIVE sessions (SnapshotLiveForCards: no queues, no transcript texts), and a queue-less read for a tab whose
    /// session is not in it (a tab mid-bind). Since 2026-10-24 also the overview's columns (SESSIONS.md §9.16): the
    /// queue counts from a second lean snapshot (SnapshotLiveForScan, whose queue keeps every open prompt), the turns and
    /// a missing context size from the shared session index as it stands (never waited for), Pause all from the scheduler.
    /// </summary>
    /// <param name="windows">The census the windows answered (their strip halves).</param>
    /// <exception cref="std::bad_alloc">If the snapshot cannot be allocated.</exception>
    /// <remarks>
    /// Done here, on the tool-call thread, rather than in the windows: each window then only walks its strip on its UI
    /// thread, and a census of hundreds of tabs costs the UI thread no registry copy (UI_THREAD.md §10e — the full
    /// copies of every record were the release's measured cost).
    /// </remarks>
    void EnrichWindowCensus(std::vector<WindowCensus>& windows)
    {
        const auto registry = SharedEngine().registry;
        if (!registry)
        {
            return;
        }
        std::unordered_map<std::wstring, SessionInfo> live;
        for (auto& s : registry->SnapshotLiveForCards())
        {
            std::wstring id = s.id;
            live.emplace(std::move(id), std::move(s));
        }
        // SESSIONS.md §9.16, the overview's columns. The queue counts come from the scanner's lean snapshot, whose queue
        // keeps every OPEN prompt (SnapshotLiveForCards copies no queue at all); the turns and a context size the registry
        // has not read yet from the session index (never waited for); Pause all from the scheduler.
        std::unordered_map<std::wstring, uint32_t> queuedById;
        for (const auto& s : registry->SnapshotLiveForScan())
        {
            if (const uint32_t n = SessionQueuedCount(s); n > 0)
            {
                queuedById.emplace(s.id, n);
            }
        }
        const auto scheduler = SharedEngine().scheduler;
        const bool globalPause = scheduler && scheduler->GlobalPaused();
        const IndexLookup index = IndexLookup::Current();
        for (auto& window : windows)
        {
            for (auto& tab : window.tabs)
            {
                if (tab.sessionId.empty())
                {
                    continue; // a shell tab: no session facts
                }
                std::optional<SessionInfo> fallback;
                const SessionInfo* s = nullptr;
                if (const auto it = live.find(tab.sessionId); it != live.end())
                {
                    s = &it->second;
                }
                else
                {
                    fallback = registry->GetWithoutQueue(tab.sessionId);
                    if (fallback)
                    {
                        s = &*fallback;
                    }
                }
                if (!s)
                {
                    continue; // unknown to the registry (a tab whose binding is in flight): only its strip facts
                }
                tab.codex = s->kind == AgentKind::Codex;
                tab.state = TabStateWord(s->state);
                tab.started = s->started;
                tab.external = s->external;
                tab.dir = s->workingDir;
                tab.worksIn = s->inferredWorkingDir; // stored empty when it is the launch folder
                tab.branch = s->branch;
                tab.lastTurnUnixMs = s->turnStartUnixMs;
                // The newest activity of any kind: the transcript's own (line-derived), the decay anchor, a turn's end.
                tab.lastActivityUnixMs = (std::max)({ s->convLastActivityUnixMs, s->lastActivityUnixMs, s->turnEndUnixMs });

                // The overview's columns (SESSIONS.md §9.16), by the rules the status tool uses (SessionSearchTools.h).
                tab.mostRecentUnixMs = MostRecentSortKeyMs(*s);
                tab.contextTokens = s->contextTokens;
                tab.model = !s->currentModel.empty() ? s->currentModel : s->model;
                tab.effort = s->effort;
                // A tab whose record came from GetWithoutQueue (mid-bind) has no queue copy: 0, never a guess.
                if (const auto q = queuedById.find(tab.sessionId); q != queuedById.end())
                {
                    tab.queued = q->second;
                }
                tab.runner = tab.codex ? std::wstring{} : SessionRunnerWord(*s, globalPause); // a managed Codex has no runner
                tab.unread = SessionLooksUnread(*s);
                tab.draft = !s->pendingInput.empty(); // both reads above keep pendingInput (the side panel's draft dots)
                tab.pinned = s->pinned;
                tab.compacting = s->compactingSinceUnixMs != 0;
                if (s->state == SessionState::Error)
                {
                    tab.errorMessage = s->errorMessage;
                }
                if (const SessionIndexEntry* entry = index.Find(tab.sessionId))
                {
                    tab.turns = entry->stats.userPrompts;
                    if (tab.contextTokens == 0)
                    {
                        // The registry learns it when the scanner tail-reads the transcript; a dormant tab may not be read yet.
                        tab.contextTokens = entry->stats.contextTokens;
                    }
                }
            }
        }
    }
}

namespace Agentmaster
{
    // ===== the session index (SessionCatalogKeeper) =====================================================

    struct SessionCatalogKeeper::Impl
    {
        SessionCatalogSources sources;

        // `mutex` guards everything from here to `task`.
        mutable std::mutex mutex;
        std::shared_ptr<const SessionCatalog> catalog; // the newest published index, or null
        // Somebody asked for an index (Ensure / WaitFor) since it was made or last released, and the
        // earliest instant asked. The period only moves back: the task reads the widest period ever
        // asked, so a search for a shorter one never throws a longer index away. (A flag beside the
        // instant, because 0 is a real period now: every session.)
        bool wanted{ false };
        int64_t wantSince{ 0 };
        bool running{ false }; // a task is gathering (at most one at a time)
        bool shuttingDown{ false };
        std::future<void> task; // that task, kept so that Shutdown can wait for it

        // Raised when a new index was published or the task ended. Waited on with `mutex`.
        std::condition_variable changed;
        // Bumped to stop the running step (Release, Shutdown). Atomic: the gather reads it between
        // two sidecar files, without the mutex.
        std::atomic<uint64_t> epoch{ 0 };

        // The task: the ONE place that reads the session index for the AI search. It runs while
        // there is something to read, and reads in STEPS: each step takes everything the step before
        // had (no file read) and reads new sidecar files for kCatalogStepBudgetMs, newest sessions
        // first, then publishes the result. So:
        //   - a search never reads the disk itself; it takes the newest published index;
        //   - an index that needs minutes the first time (every transcript whose sidecar is missing
        //     or out of date is parsed once) is searchable after the first step, the newest sessions
        //     first, and reaches further back with every step;
        //   - a refresh of a complete index is one short step (the listing, plus the sessions that
        //     changed).
        // It ends when the index is complete for the widest period asked, when the index was
        // released and nobody asked since, when a gather failed, or at the shutdown.
        // Never throws: a task that threw would end silently with `running` left true, and no index
        // would ever be read again.
        void Run() noexcept
        {
            try
            {
                const auto started = std::chrono::steady_clock::now();
                int steps = 0;
                bool announced = false; // the "being built" line was written for this run
                bool storeWarmTried = false; // the session store's first read was tried in this run (once is enough: a failure must not loop)
                for (;;)
                {
                    std::shared_ptr<const SessionCatalog> previous;
                    int64_t since = 0;
                    uint64_t stepEpoch = 0;
                    {
                        std::lock_guard lock{ mutex };
                        if (shuttingDown || !wanted)
                        {
                            running = false;
                            break;
                        }
                        previous = catalog;
                        since = wantSince;
                        // Read under the lock, like Release bumps it: the step belongs to exactly the
                        // state it copied.
                        stepEpoch = epoch.load();
                    }
                    std::shared_ptr<const SessionCatalog> step;
                    try
                    {
                        SessionCatalogGatherOptions gather;
                        // No index yet: publish the newest sessions fast, then take normal steps.
                        gather.budgetMs = previous ? kCatalogStepBudgetMs : kCatalogFirstStepBudgetMs;
                        gather.previous = std::move(previous);
                        gather.cancelled = [this, stepEpoch] { return epoch.load() != stepEpoch; };
                        step = GatherSessionCatalog(since, sources, gather);
                        ++steps;
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"SessionCatalogKeeper: the session index gather");
                    }
                    if (step && epoch.load() == stepEpoch) // not a step that a release cut short
                    {
                        // The log lines come BEFORE the last locked section: after it this task must
                        // return at once (Ensure may replace its future, which waits for the task,
                        // while it holds the mutex).
                        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
                        if (!step->Complete() && !announced)
                        {
                            announced = true;
                            const int64_t periodDays = step->sinceUnixMs > 0 ? (step->gatheredUnixMs - step->sinceUnixMs) / 86400000LL : -1;
                            LogAgent(L"the session index is being built in the background: " + std::to_wstring(step->entries.size()) + L" session(s) so far, the last " +
                                     std::to_wstring((step->gatheredUnixMs - step->coveredSinceUnixMs) / 86400000LL) + L" of " +
                                     (periodDays >= 0 ? std::to_wstring(periodDays) + L" day(s)" : std::wstring{ L"all the days" }) + L" are searchable");
                        }
                        else if (step->Complete() && (announced || ms > 1500))
                        {
                            // Worth a line: time a search may have waited, or the end of a build.
                            LogAgent(L"the session index is complete: " + std::to_wstring(step->entries.size()) + L" session(s), " + std::to_wstring(steps) + L" step(s), " + std::to_wstring(ms) + L" ms");
                            announced = false;
                        }
                    }
                    // The step left the stored titles, tags and favorites out (the session store was
                    // not read yet in this process): it is published as it is, and the store is read
                    // AFTER the publish, here on this background thread, so the step after it has
                    // them. In the app the engine reads the store at start-up, so this runs only for
                    // a request made in the first seconds of a run.
                    const bool needStore = step && !step->storeOverlay && !storeWarmTried;
                    bool more = false;
                    {
                        std::lock_guard lock{ mutex };
                        // Released (or shut down) while the step ran: its result must not bring back
                        // the memory that Release freed.
                        const bool released = epoch.load() != stepEpoch;
                        if (step && !released)
                        {
                            catalog = step;
                        }
                        if (shuttingDown)
                        {
                            more = false;
                        }
                        else if (released)
                        {
                            more = wanted; // somebody asked again after the release: read it again
                        }
                        else if (!step)
                        {
                            more = false; // the gather failed: the next Ensure starts a new task
                        }
                        else
                        {
                            // Not everything is read yet, the store is still to be read, or a search
                            // asked for a longer period while this step ran.
                            more = !step->Complete() || needStore || wantSince < step->sinceUnixMs;
                        }
                        if (!more)
                        {
                            running = false;
                        }
                    }
                    changed.notify_all();
                    if (!more)
                    {
                        break;
                    }
                    if (needStore)
                    {
                        storeWarmTried = true;
                        try
                        {
                            const auto t0 = std::chrono::steady_clock::now();
                            const size_t records = WarmSessionStore();
                            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                            if (ms > 1500)
                            {
                                LogAgent(L"the session store was read for the index: " + std::to_wstring(records) + L" record(s), " + std::to_wstring(ms) + L" ms");
                            }
                        }
                        catch (...)
                        {
                            // The next steps then stay without the stored titles, tags and favorites;
                            // the next run of the task tries again.
                            LogSwallowedException(L"SessionCatalogKeeper: read the session store");
                        }
                    }
                }
            }
            catch (...)
            {
                LogSwallowedException(L"SessionCatalogKeeper::Run");
                try
                {
                    std::lock_guard lock{ mutex };
                    running = false;
                }
                catch (...)
                {
                    LogSwallowedException(L"SessionCatalogKeeper::Run: clear the running flag");
                }
                changed.notify_all();
            }
        }
    };

    SessionCatalogKeeper::SessionCatalogKeeper(SessionCatalogSources sources) :
        _impl{ std::make_shared<Impl>() }
    {
        _impl->sources = std::move(sources);
    }

    SessionCatalogKeeper::~SessionCatalogKeeper()
    {
        Shutdown();
    }

    void SessionCatalogKeeper::Ensure(int64_t sinceUnixMs) noexcept
    {
        try
        {
            Impl* const impl = _impl.get();
            std::lock_guard lock{ impl->mutex };
            if (impl->shuttingDown)
            {
                return;
            }
            if (!impl->wanted || sinceUnixMs < impl->wantSince)
            {
                impl->wanted = true;
                impl->wantSince = (std::max)(int64_t{ 0 }, sinceUnixMs);
            }
            if (impl->running)
            {
                return; // it reads wantSince before every step
            }
            // Half the maximum age: an index read now must still be good when the model's first request has come back
            // (about a second later).
            if (impl->catalog && impl->catalog->coveredSinceUnixMs <= impl->wantSince && NowUnixMs() - impl->catalog->gatheredUnixMs <= kSessionCatalogMaxAgeMs / 2)
            {
                return;
            }
            // Replacing `task` waits for the task before this one. That task has cleared `running` as its last act under
            // this mutex, so it is returning: the wait is a few instructions long, not a gather.
            impl->running = true;
            try
            {
                impl->task = std::async(std::launch::async, [impl] { impl->Run(); });
            }
            catch (...)
            {
                impl->running = false;
                throw;
            }
        }
        catch (...)
        {
            // No thread for the task. A search then uses the index there is, or reports that there is none; the next
            // request tries again.
            LogSwallowedException(L"SessionCatalogKeeper::Ensure");
        }
    }

    std::shared_ptr<const SessionCatalog> SessionCatalogKeeper::WaitFor(int64_t sinceUnixMs, const std::function<bool()>& cancelled, int64_t maxWaitMs) noexcept
    {
        try
        {
            Ensure(sinceUnixMs);
            Impl* const impl = _impl.get();
            const auto started = std::chrono::steady_clock::now();
            std::unique_lock lock{ impl->mutex };
            for (;;)
            {
                const auto& catalog = impl->catalog;
                // Ready = it reaches back far enough, it is fresh, and it carries the session store's titles, tags and
                // favorites - or the task is done, so no step with them is coming (the store could not be read). The
                // first step of a process publishes WITHOUT the store when it was not read yet (Run reads it after that
                // publish): a search on it matched no tab name the user gave a session, and a tag or favorite filter
                // matched nothing (seen 2026-10-18: a fresh process's rows all carried the transcripts' titles).
                const bool good = catalog && catalog->coveredSinceUnixMs <= (std::max)(int64_t{ 0 }, sinceUnixMs) && NowUnixMs() - catalog->gatheredUnixMs <= kSessionCatalogMaxAgeMs &&
                                  (catalog->storeOverlay || !impl->running);
                if (good || impl->shuttingDown || !impl->running)
                {
                    break; // it is there, or nothing better is coming
                }
                if (cancelled && cancelled())
                {
                    break;
                }
                const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
                if (waited >= maxWaitMs)
                {
                    break;
                }
                // Short slices: `cancelled` has no notification of its own.
                impl->changed.wait_for(lock, std::chrono::milliseconds{ 100 });
            }
            return impl->catalog;
        }
        catch (...)
        {
            LogSwallowedException(L"SessionCatalogKeeper::WaitFor");
            return nullptr;
        }
    }

    std::shared_ptr<const SessionCatalog> SessionCatalogKeeper::Current() const noexcept
    {
        try
        {
            std::lock_guard lock{ _impl->mutex };
            return _impl->catalog;
        }
        catch (...)
        {
            LogSwallowedException(L"SessionCatalogKeeper::Current");
            return nullptr;
        }
    }

    SessionIndexStatus SessionCatalogKeeper::Status() const noexcept
    {
        SessionIndexStatus status;
        try
        {
            std::lock_guard lock{ _impl->mutex };
            status.building = _impl->running;
            if (const auto& catalog = _impl->catalog)
            {
                status.sessions = catalog->entries.size();
                status.complete = catalog->Complete();
                status.sinceUnixMs = catalog->sinceUnixMs;
                status.coveredSinceUnixMs = catalog->coveredSinceUnixMs;
                status.gatheredUnixMs = catalog->gatheredUnixMs;
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: an all-zero status ("no index yet"); a diagnostic must not throw.
            LogSwallowedException(L"SessionCatalogKeeper::Status");
        }
        return status;
    }

    void SessionCatalogKeeper::Release() noexcept
    {
        try
        {
            std::shared_ptr<const SessionCatalog> old;
            {
                std::lock_guard lock{ _impl->mutex };
                old = std::move(_impl->catalog);
                _impl->catalog.reset();
                // Nobody wants an index now: the running step stops at its next sidecar file and publishes nothing. The
                // sidecar files it wrote stay, so the next build continues where this one stopped.
                _impl->wanted = false;
                ++_impl->epoch;
            }
            _impl->changed.notify_all();
            // `old` is released here, outside the lock: freeing a large catalog takes a moment.
        }
        catch (...)
        {
            LogSwallowedException(L"SessionCatalogKeeper::Release");
        }
    }

    void SessionCatalogKeeper::Shutdown() noexcept
    {
        try
        {
            std::future<void> pending;
            {
                std::lock_guard lock{ _impl->mutex };
                _impl->shuttingDown = true;
                ++_impl->epoch; // the running step stops at its next sidecar file
                pending = std::move(_impl->task);
            }
            _impl->changed.notify_all(); // a search that waits for an index returns
            if (pending.valid())
            {
                pending.wait(); // the task uses the Impl: it must be gone before the Impl is
            }
        }
        catch (...)
        {
            LogSwallowedException(L"SessionCatalogKeeper::Shutdown");
        }
    }

    std::shared_ptr<SessionCatalogKeeper> SharedSessionCatalogKeeper()
    {
        // Leaked on purpose (the engine's rule): a function-local static, created once, thread-safe. Both search
        // conversations of the app hold it, so the index is read once per run and never thrown away (SESSIONS.md §9.13).
        static const std::shared_ptr<SessionCatalogKeeper>* const keeper = [] {
            SessionCatalogSources sources;
            sources.openSessions = [] {
                std::vector<std::pair<std::wstring, std::wstring>> open;
                const auto registry = SharedEngine().registry;
                if (!registry)
                {
                    return open;
                }
                // The two lean registry reads: the live ids, then their titles — never a snapshot of whole records
                // (UI_THREAD.md §10a).
                std::vector<std::wstring> ids;
                for (const auto& binding : registry->LiveTabBindings())
                {
                    ids.push_back(binding.id);
                }
                for (auto& headline : registry->HeadlinesOf(ids))
                {
                    open.emplace_back(std::move(headline.id), std::move(headline.title));
                }
                return open;
            };
            return new std::shared_ptr<SessionCatalogKeeper>{ std::make_shared<SessionCatalogKeeper>(std::move(sources)) };
        }();
        return *keeper;
    }

    // ===== the agent ==============================================================================

    struct SessionSearchAgent::Impl
    {
        SessionSearchAgentOptions options;
        std::wstring viewPath; // empty when nothing is persisted

        // `mutex` guards everything from here to `keeper`.
        mutable std::mutex mutex;
        SessionSearchSnapshot snapshot;
        uint64_t latestTurn{ 0 }; // the newest request's turn id: only its end changes the answer
        struct ListenerEntry
        {
            uint64_t token{};
            Listener fn;
            // The surface behind this listener shows the conversation now (SetListenerShowing): its AI view is on and on
            // screen. Read when a request ends (AnyListenerShowingLocked): with none set, its outcome waits for the user.
            bool showing{ false };
        };
        std::vector<ListenerEntry> listeners;
        uint64_t nextListenerToken{ 1 };
        std::wstring claudeExePath;
        bool shuttingDown{ false };
        // The window the RUNNING request came from (Ask's originWindowId; "" = the Telegram topic or none) — what the
        // tabs server reports as asked_from (SESSIONS.md §9.14). Replaced by every Ask, cleared by Reset.
        std::wstring requestOrigin;
        // The newest request's text blocks that no tool call has followed YET. A tool call moves them into
        // snapshot.narration (they were written before acting: the plan); the turn's end drops them (they are the
        // answer, which TurnCompleted carries).
        std::wstring pendingAssistantText;
        // ---- the session index (SessionCatalogKeeper) ----
        // The app's shared index (SessionSearchAgentOptions::catalogKeeper), or one made for this
        // agent alone (a test); null in the database mode, which reads no index. Set once, by the
        // constructor, and never replaced: read without `mutex`.
        std::shared_ptr<SessionCatalogKeeper> keeper;
        bool privateKeeper{ false }; // made by this agent: ReleaseCatalog and Shutdown act on it
        // Bumped whenever the running request is not wanted any more (a newer request, an
        // interrupt, a reset, the shutdown). A search reads it when it starts and stops when it
        // changed (SessionSearchToolset::Callbacks::generation).
        std::atomic<uint64_t> requestGeneration{ 0 };

        // The CONVERSATION LOG (SessionSearchLog.h, SESSIONS.md §9.17): null unless SessionSearchAgentOptions::
        // conversationLogDir names a folder (the app: debug mode only). Set once, by the constructor, and read without `mutex`
        // (the log has its own, and every call to it is made OUTSIDE `mutex`, so its file writes never hold up a page's
        // Snapshot()). Declared before `conversation`, so it outlives that object's threads, which write to it.
        std::unique_ptr<SessionSearchLog> log;

        std::unique_ptr<SessionSearchToolset> toolset;
        // LAST: its threads call the toolset and this object; Shutdown stops it first.
        std::unique_ptr<HarnessConversation> conversation;

        // -------------------------------------------------------------------------------

        /// <summary>
        /// Append one text block to snapshot.narration, within kSessionSearchMaxNarrationChars: the START is what
        /// matters (the plan), so a block that would pass the cap is cut and later blocks are dropped.
        /// </summary>
        /// <param name="block">The text the model wrote before a tool call.</param>
        /// <exception cref="std::bad_alloc">If the narration cannot grow.</exception>
        /// <remarks>The caller holds `mutex`.</remarks>
        void AppendNarrationLocked(const std::wstring& block)
        {
            std::wstring& narration = snapshot.narration;
            if (block.empty() || narration.size() >= kSessionSearchMaxNarrationChars)
            {
                return;
            }
            if (!narration.empty())
            {
                narration += L"\n";
            }
            narration += block;
            if (narration.size() > kSessionSearchMaxNarrationChars)
            {
                size_t keep = kSessionSearchMaxNarrationChars - 3;
                // Never split a surrogate pair: a lone high surrogate would reach the page and the Telegram API.
                if (keep > 0 && narration[keep - 1] >= 0xD800 && narration[keep - 1] <= 0xDBFF)
                {
                    --keep;
                }
                narration.resize(keep);
                narration += L"...";
            }
        }

        /// <summary>Whether any listener's surface shows the conversation now (ListenerEntry::showing): the user would see a
        /// request's answer land, so it does not wait for them (AiSearchUnseenAtTurnEnd).</summary>
        /// <returns>True when at least one registered listener reported showing.</returns>
        /// <remarks>The caller holds `mutex`. Never throws.</remarks>
        bool AnyListenerShowingLocked() const noexcept
        {
            for (const auto& l : listeners)
            {
                if (l.showing)
                {
                    return true;
                }
            }
            return false;
        }

        // Tell every listener. Fills e.snapshot. Never throws: a listener that throws is logged.
        void Notify(SessionSearchEvent e) noexcept
        {
            try
            {
                std::vector<Listener> targets;
                {
                    std::lock_guard lock{ mutex };
                    e.snapshot = snapshot;
                    targets.reserve(listeners.size());
                    for (const auto& l : listeners)
                    {
                        targets.push_back(l.fn);
                    }
                }
                // Outside the lock: a listener may call back into the agent.
                for (const auto& fn : targets)
                {
                    try
                    {
                        fn(e);
                    }
                    catch (...)
                    {
                        LogSwallowedException(L"SessionSearchAgent listener");
                    }
                }
            }
            catch (...)
            {
                LogSwallowedException(L"SessionSearchAgent::Notify");
            }
        }

        // Write (or, for an empty conversation, delete) the view file.
        void SaveView() noexcept
        {
            if (viewPath.empty())
            {
                return;
            }
            try
            {
                SessionSearchSnapshot copy;
                {
                    std::lock_guard lock{ mutex };
                    copy = snapshot;
                }
                if (copy.question.empty() && !copy.hasShown)
                {
                    ::DeleteFileW(viewPath.c_str());
                    return;
                }
                if (!WriteViewFile(viewPath, SerializeView(copy)))
                {
                    LogAgent(L"the view file was NOT saved: " + viewPath);
                }
            }
            catch (...)
            {
                LogSwallowedException(L"SessionSearchAgent::SaveView");
            }
        }

        // The index for a search from `sinceUnixMs` on is the KEEPER's (SessionCatalogKeeper): the app's shared one, or
        // this agent's private one (a test). These two are what the toolset's catalog callback and Prewarm / Ask use.

        // Make sure an index from `sinceUnixMs` on exists or is on its way. Returns at once. Never throws.
        void EnsureCatalog(int64_t sinceUnixMs) noexcept
        {
            // The database mode searches the session database: no index is read here (SESSIONS_DB.md §8.2).
            if (keeper && options.sessionDbProfile.empty())
            {
                keeper->Ensure(sinceUnixMs);
            }
        }

        // The index for a search from `sinceUnixMs` on, waited for up to kCatalogSearchWaitMs (the search then checks
        // whether it is complete for its period, and answers "not ready, call again" when it is not). Called on the
        // tool-call thread, with the model waiting. Null when there is no index at all. Never throws.
        std::shared_ptr<const SessionCatalog> CatalogFor(int64_t sinceUnixMs, const std::function<bool()>& cancelled) noexcept
        {
            return keeper ? keeper->WaitFor(sinceUnixMs, cancelled, kCatalogSearchWaitMs) : nullptr;
        }

        // The index entries of `ids`, in order, without their touched-path lists.
        std::vector<SessionIndexEntry> EntriesFor(const std::vector<std::wstring>& ids) const
        {
            const std::shared_ptr<const SessionCatalog> current = keeper ? keeper->Current() : nullptr;
            std::vector<SessionIndexEntry> out;
            if (ids.empty())
            {
                return out;
            }
            if (!options.sessionDbProfile.empty())
            {
                // The database mode has no catalog: each listed session's row comes from its own sidecar index (the
                // page needs it only for a session outside its window; at most the 100 a show lists).
                out.reserve(ids.size());
                for (const auto& id : ids)
                {
                    if (auto entry = IndexEntryForSession(id))
                    {
                        entry->stats.pathsAccessed.clear();
                        entry->stats.pathsAccessed.shrink_to_fit();
                        out.push_back(std::move(*entry));
                    }
                }
                return out;
            }
            if (!current)
            {
                return out;
            }
            std::unordered_map<std::wstring, size_t> byId;
            byId.reserve(current->entries.size());
            for (size_t i = 0; i < current->entries.size(); ++i)
            {
                byId.emplace(current->entries[i].sessionId, i);
            }
            out.reserve(ids.size());
            for (const auto& id : ids)
            {
                if (const auto it = byId.find(id); it != byId.end())
                {
                    out.push_back(current->entries[it->second]);
                    // A row needs the title, folder, times and counts — not up to 512 paths.
                    out.back().stats.pathsAccessed.clear();
                    out.back().stats.pathsAccessed.shrink_to_fit();
                }
            }
            return out;
        }

        // ---- the toolset's callbacks (the SDK's reader thread) ----

        void OnSearching(const std::wstring& summary)
        {
            uint64_t turn = 0;
            {
                std::lock_guard lock{ mutex };
                snapshot.activity = L"Searching: " + summary;
                turn = latestTurn;
            }
            SessionSearchEvent e;
            e.kind = SessionSearchEventKind::Searching;
            e.turn = turn;
            e.text = summary;
            Notify(std::move(e));
        }

        void OnCandidates(const std::vector<std::wstring>& ids)
        {
            SessionSearchEvent e;
            e.kind = SessionSearchEventKind::Candidates;
            {
                std::lock_guard lock{ mutex };
                e.turn = latestTurn;
            }
            e.sessionIds = ids;
            e.entries = EntriesFor(ids);
            Notify(std::move(e));
        }

        void OnShow(const std::vector<std::wstring>& ids, const std::wstring& note, const std::vector<std::wstring>& whys)
        {
            SessionSearchEvent e;
            e.kind = SessionSearchEventKind::Shown;
            e.text = note;
            e.sessionIds = ids;
            e.reasons = whys;
            e.reasons.resize(ids.size()); // index-aligned whatever the toolset passed
            e.entries = EntriesFor(ids);
            size_t withWhy = 0;
            for (const auto& why : e.reasons)
            {
                withWhy += why.empty() ? 0 : 1;
            }
            uint64_t epoch = 0; // the conversation the show belongs to, for the conversation log
            {
                std::lock_guard lock{ mutex };
                snapshot.hasShown = true;
                snapshot.shownIds = ids;
                snapshot.shownReasons = e.reasons;
                snapshot.note = note;
                snapshot.activity.clear();
                e.turn = latestTurn;
                epoch = snapshot.epoch;
            }
            // How many shown sessions came with evidence: a request answered with none is one where the model did
            // not follow rules 4 and 5 (read, then a why each) — the log is where a review of that starts.
            LogAgent(L"shown " + std::to_wstring(ids.size()) + L" session(s), " + std::to_wstring(withWhy) + L" with a why" + (note.empty() ? std::wstring{} : (L": " + note)));
            // The conversation log (debug mode): the WHOLE ids the model's short ones resolved to, with their whys — the show
            // call's own line has only what the model wrote. Outside `mutex` (see Impl::log). Never throws.
            if (log)
            {
                log->Shown(epoch, e.turn, ids, e.reasons, note);
            }
            SaveView();
            Notify(std::move(e));
        }

        // ---- the conversation's events (its worker thread and the SDK's reader thread) ----

        void OnHarnessEvent(const HarnessEvent& h)
        {
            SessionSearchEvent e;
            e.turn = h.turn;
            bool notify = false;
            bool save = false;
            // The outcome the newest request's end left WAITING for the user (snapshot.unseen), for the [ai-search] line written
            // after the lock (None for every other event, and for an end some view showed).
            AiSearchUnseen unseenAtEnd = AiSearchUnseen::None;
            // A process that just came up (or answered its first turn) has reported the model's
            // effort levels: the page's thinking toggle offers only those. Read before our lock:
            // the inventory takes the conversation's own lock, and the conversation calls this
            // sink outside it.
            const bool processReported = (h.kind == HarnessEventKind::State && h.state == HarnessState::Ready) || h.kind == HarnessEventKind::Ready;
            std::vector<std::wstring> efforts;
            if (processReported && conversation)
            {
                efforts = conversation->Inventory().supportedEfforts;
            }
            {
                std::lock_guard lock{ mutex };
                if (h.epoch < snapshot.epoch)
                {
                    return; // an event of a conversation that was reset away
                }
                snapshot.state = h.state;
                snapshot.usage = h.usage;
                if (processReported)
                {
                    snapshot.supportedEfforts = std::move(efforts); // a new process's report replaces the old one
                }
                switch (h.kind)
                {
                case HarnessEventKind::State:
                    e.kind = SessionSearchEventKind::StateChanged;
                    notify = true;
                    break;
                case HarnessEventKind::Ready:
                    snapshot.model = h.model;
                    e.kind = SessionSearchEventKind::StateChanged;
                    notify = true;
                    break;
                case HarnessEventKind::Compacting:
                    snapshot.activity = L"Compacting the conversation\x2026";
                    e.kind = SessionSearchEventKind::Compacting;
                    notify = true;
                    break;
                case HarnessEventKind::Compacted:
                    ++snapshot.compactions;
                    snapshot.activity = L"Thinking\x2026";
                    e.kind = SessionSearchEventKind::StateChanged;
                    notify = true;
                    break;
                case HarnessEventKind::AssistantText:
                    // A text block of the newest request. Held until it is known whether a tool call follows it (then it
                    // was written BEFORE acting — the plan the system prompt asks for, shown as the narration) or the
                    // turn ends (then it is the answer, which TurnCompleted carries).
                    if (h.turn >= latestTurn && !h.text.empty())
                    {
                        if (!pendingAssistantText.empty())
                        {
                            pendingAssistantText += L"\n";
                        }
                        pendingAssistantText += h.text;
                    }
                    break;
                case HarnessEventKind::ToolCall:
                    // The text before this call is narration. (The toolset's callbacks report the call itself.)
                    if (h.turn >= latestTurn && !pendingAssistantText.empty())
                    {
                        e.kind = SessionSearchEventKind::Narration;
                        e.text = std::move(pendingAssistantText);
                        pendingAssistantText.clear();
                        AppendNarrationLocked(e.text);
                        notify = true;
                    }
                    break;
                case HarnessEventKind::TurnCompleted:
                    if (h.turn < latestTurn)
                    {
                        break; // an older request (interrupted or replaced): the newest one owns the answer
                    }
                    latestTurn = h.turn;
                    pendingAssistantText.clear(); // the turn's last text is its answer, not narration
                    snapshot.busy = false;
                    snapshot.activity.clear();
                    snapshot.answerIsError = h.isError;
                    snapshot.answer = !h.text.empty() ? h.text : (h.interrupted ? std::wstring{ L"Stopped." } : std::wstring{});
                    // THE AI TOGGLES' "DONE" SIGNAL (SIDE_PANEL.md §2h "The AI toggle's signals"): decided HERE, with the end
                    // itself, so the end event already carries it and no window shows a signal that another window's view
                    // takes back a moment later. A surface that shows the conversation now saw the answer land: nothing waits.
                    snapshot.unseen = AiSearchUnseenAtTurnEnd(AnyListenerShowingLocked(), h.isError, h.interrupted);
                    unseenAtEnd = snapshot.unseen;
                    e.kind = h.isError ? SessionSearchEventKind::Failed : SessionSearchEventKind::Answer;
                    e.text = snapshot.answer;
                    notify = true;
                    save = true;
                    break;
                case HarnessEventKind::Error:
                    // A start failure. A request that waited for the process gets its own
                    // TurnCompleted right after; this covers a failed Prewarm.
                    snapshot.activity.clear();
                    snapshot.answerIsError = true;
                    snapshot.answer = h.text;
                    e.kind = SessionSearchEventKind::Failed;
                    e.text = h.text;
                    notify = true;
                    break;
                case HarnessEventKind::Notice:
                    if (h.isError)
                    {
                        snapshot.answerIsError = true;
                        snapshot.answer = h.text;
                        e.kind = SessionSearchEventKind::Failed;
                        e.text = h.text;
                        notify = true;
                    }
                    break;
                case HarnessEventKind::UserMessage: // Ask already reported it
                case HarnessEventKind::AssistantDelta:
                case HarnessEventKind::ToolResult: // the toolset's callbacks report what the calls did
                default:
                    break;
                }
            }
            // One hooks.log line when an end leaves its outcome waiting: a live check reads "the toggles signal it" next to the
            // request's own lines, and "the answer was seen" (SetListenerShowing) when a view takes it back. Never throws.
            if (unseenAtEnd != AiSearchUnseen::None)
            {
                LogAgent(std::wstring{ unseenAtEnd == AiSearchUnseen::Failed ? L"the request failed" : L"the request was answered" } +
                         L" while no AI view showed the conversation: every AI toggle signals it until a view shows it");
            }
            // The conversation log (debug mode): the narration first — it was written BEFORE the call it precedes — then the
            // event itself (the log keeps only the kinds it records: calls, results, ends, process starts, compactions,
            // failures). After the lock, never inside it (see Impl::log); an event of a thrown-away epoch never gets here (the
            // early return above). A superseded request's end DOES: the agent ignores it, but its log line ends that request.
            if (log)
            {
                if (e.kind == SessionSearchEventKind::Narration)
                {
                    log->Narration(h.epoch, h.turn, e.text);
                }
                log->Harness(h);
            }
            if (save)
            {
                SaveView();
            }
            if (notify)
            {
                Notify(std::move(e));
            }
        }
    };

    SessionSearchAgent::SessionSearchAgent(SessionSearchAgentOptions options) :
        _impl{ std::make_unique<Impl>() }
    {
        Impl* const impl = _impl.get();
        impl->options = std::move(options);
        // The start level comes from outside (settings.json, the cog, a test): Off would fail every request on Claude
        // Code 2.1.310, so it runs as Low. Done first, so the command line and the snapshot below both get the level
        // that runs.
        impl->options.thinkingLevel = OfferedHarnessThinkingLevel(impl->options.thinkingLevel);
        if (!IsValidHarnessName(impl->options.name))
        {
            throw std::invalid_argument("SessionSearchAgentOptions::name must be 1 to 48 characters of a-z, 0-9 and '-'.");
        }
        // The CONVERSATION LOG (SESSIONS.md §9.17), only when the host asks for it (the app: debug mode). Made before the
        // conversation, whose threads write to it from their first event; after the name check, since the name is in its
        // file names. One hooks.log line says where it writes, so a reviewer finds the files.
        if (!impl->options.conversationLogDir.empty())
        {
            SessionSearchLog::Options logOptions;
            logOptions.dir = impl->options.conversationLogDir;
            logOptions.conversation = impl->options.name;
            impl->log = std::make_unique<SessionSearchLog>(std::move(logOptions));
            LogAgent(impl->options.name + L": the conversation log is ON (debug mode): " + impl->options.conversationLogDir + L"\\" + impl->options.name + L"-<date>.jsonl");
        }

        // The session index: the host's (the app passes SharedSessionCatalogKeeper() to both search conversations), else one
        // of this agent's own (a test) — none in the database mode, which reads no index (SESSIONS_DB.md §8.2).
        if (impl->options.sessionDbProfile.empty())
        {
            impl->keeper = impl->options.catalogKeeper;
            if (!impl->keeper)
            {
                SessionCatalogSources sources;
                sources.openSessions = impl->options.openSessions;
                impl->keeper = std::make_shared<SessionCatalogKeeper>(std::move(sources));
                impl->privateKeeper = true;
            }
        }

        SessionSearchToolset::Callbacks callbacks;
        callbacks.catalog = [impl](int64_t since, const std::function<bool()>& cancelled) { return impl->CatalogFor(since, cancelled); };
        callbacks.generation = [impl] { return impl->requestGeneration.load(); };
        callbacks.onSearching = [impl](const std::wstring& summary) { impl->OnSearching(summary); };
        callbacks.onCandidates = [impl](const std::vector<std::wstring>& ids) { impl->OnCandidates(ids); };
        callbacks.onShow = [impl](const std::vector<std::wstring>& ids, const std::wstring& note, const std::vector<std::wstring>& whys) { impl->OnShow(ids, note, whys); };
        // The window and tab tools (SESSIONS.md §9.14): the host's implementations as they are, except the request's
        // origin, which only this object knows (Ask records it per request).
        callbacks.tabs = impl->options.tabTools;
        if (callbacks.tabs.census)
        {
            callbacks.tabs.originWindowId = [impl] {
                std::lock_guard lock{ impl->mutex };
                return impl->requestOrigin;
            };
        }
        const bool database = !impl->options.sessionDbProfile.empty();
        if (database)
        {
            // SESSIONS_DB.md §8.2: the database's read tools instead of the page search (each call forwarded to the
            // profile's service), and `show` resolves the short ids those tools print.
            const std::wstring profile = impl->options.sessionDbProfile;
            callbacks.database.call = [profile](const std::string& tool, const json::Value& arguments) { return CallDatabaseTool(profile, tool, arguments); };
            callbacks.database.resolve = [profile](const std::vector<std::wstring>& handles) { return ResolveDatabaseIds(profile, handles); };
            LogAgent(L"the AI search uses the session database (profile " + profile + L")");
        }
        // The prompt eval's copy of every tool result (SessionSearchAgentOptions::toolResultTap; empty in the app).
        if (impl->options.toolResultTap)
        {
            callbacks.onToolResult = [tap = impl->options.toolResultTap](const std::wstring& tool, const json::Value& arguments, const HarnessToolResult& result) {
                tap(tool, json::Dump(arguments), result.text, result.isError);
            };
        }
        impl->toolset = std::make_unique<SessionSearchToolset>(std::move(callbacks));

        HarnessOptions h;
        h.name = impl->options.name;
        h.claudeExe = impl->options.claudeExe ? impl->options.claudeExe : std::function<std::wstring()>{ [impl] {
            std::lock_guard lock{ impl->mutex };
            return impl->claudeExePath;
        } };
        h.model = impl->options.model;
        // The start level (SetThinkingLevel changes it later, live): never Off (the constructor's
        // first step), so adaptive thinking at the level's effort. The Disabled arm stays the
        // rule's other half; no offered level reaches it.
        h.thinking = HarnessThinkingLevelThinks(impl->options.thinkingLevel) ? HarnessThinking::Adaptive : HarnessThinking::Disabled;
        h.effort = HarnessThinkingLevelEffort(impl->options.thinkingLevel);
        // The eval's prompt when it gives one (SessionSearchAgentOptions::systemPrompt), else the built-in one.
        h.systemPrompt = !impl->options.systemPrompt.empty() ? impl->options.systemPrompt : std::wstring{ database ? SessionSearchToolset::DatabaseSystemPrompt() : SessionSearchToolset::SystemPrompt() };
        h.toolServers = impl->toolset->Servers();
        h.autoCompactTokens = impl->options.autoCompactTokens;
        h.persistRecord = impl->options.persist;
        // One request = the plan and its searches (maybe a few) + read the candidates (and a grep for
        // the user's own words) + show + the reply: about five model steps since the read-before-show
        // rule of 2026-10-17 (SESSIONS.md 9.12). A request that also opens a tab adds list + resume /
        // fork (SESSIONS.md 9.14), and a refused call (no window named, a turn in flight) one more
        // step, so the cap rose from 12 to 16. A model that keeps searching is stopped here, with
        // whatever it showed so far.
        h.maxTurnsPerMessage = 16;
        h.apiMaxRetries = 2;
        h.turnSilenceTimeoutMs = 90000;
        impl->conversation = std::make_unique<HarnessConversation>(std::move(h), [impl](const HarnessEvent& e) { impl->OnHarnessEvent(e); });

        // What the last run left: the conversation's record (loaded by the conversation) and,
        // beside it, the last shown list.
        const HarnessRecord record = impl->conversation->Record();
        std::lock_guard lock{ impl->mutex };
        impl->snapshot.epoch = impl->conversation->Epoch();
        impl->snapshot.turns = record.turns;
        impl->snapshot.usage = record.usage;
        impl->snapshot.model = record.model;
        impl->snapshot.compactions = record.compactions;
        impl->snapshot.thinkingLevel = impl->options.thinkingLevel;
        impl->latestTurn = record.turns;
        if (impl->options.persist)
        {
            impl->viewPath = HarnessStateDir() + L"\\" + impl->options.name + L".view.json";
            if (!record.Empty())
            {
                // Only together with its record: a view without the conversation it belongs to
                // would show a result nobody can refer to.
                DeserializeViewInto(ReadViewFile(impl->viewPath), impl->snapshot);
            }
        }
    }

    SessionSearchAgent::~SessionSearchAgent()
    {
        Shutdown();
    }

    uint64_t SessionSearchAgent::AddListener(Listener listener)
    {
        if (!listener)
        {
            return 0;
        }
        std::lock_guard lock{ _impl->mutex };
        const uint64_t token = _impl->nextListenerToken++;
        _impl->listeners.push_back(Impl::ListenerEntry{ token, std::move(listener) });
        return token;
    }

    void SessionSearchAgent::RemoveListener(uint64_t token) noexcept
    {
        if (token == 0)
        {
            return;
        }
        try
        {
            std::lock_guard lock{ _impl->mutex };
            auto& list = _impl->listeners;
            list.erase(std::remove_if(list.begin(), list.end(), [token](const Impl::ListenerEntry& l) { return l.token == token; }), list.end());
        }
        catch (...)
        {
            LogSwallowedException(L"SessionSearchAgent::RemoveListener");
        }
    }

    void SessionSearchAgent::SetListenerShowing(uint64_t token, bool showing) noexcept
    {
        if (token == 0)
        {
            return;
        }
        try
        {
            bool seen = false; // this call read the waiting answer: tell every listener, outside the lock
            {
                std::lock_guard lock{ _impl->mutex };
                bool registered = false;
                for (auto& l : _impl->listeners)
                {
                    if (l.token == token)
                    {
                        l.showing = showing;
                        registered = true;
                        break;
                    }
                }
                // Only a REGISTERED listener stands for a view: a stale token (its window closed meanwhile) must never read
                // the answer for a user who did not see it.
                if (registered && showing && _impl->snapshot.unseen != AiSearchUnseen::None)
                {
                    _impl->snapshot.unseen = AiSearchUnseen::None;
                    seen = true;
                }
            }
            if (seen)
            {
                LogAgent(L"the waiting answer was seen (an AI view shows the conversation): the AI toggles stop signaling it");
                // StateChanged, like a thinking-level change: every surface repaints from the snapshot, which now says nothing
                // waits — so every window's toggles stop blinking in the same pass.
                SessionSearchEvent e;
                e.kind = SessionSearchEventKind::StateChanged;
                _impl->Notify(std::move(e));
            }
        }
        catch (...)
        {
            // Rule #18. Recovery: the flag keeps the value it had (the lock_guard released the mutex); the owner reports its
            // view again at its next change, and the answer keeps waiting until then.
            LogSwallowedException(L"SessionSearchAgent::SetListenerShowing");
        }
    }

    void SessionSearchAgent::SetClaudeExePath(std::wstring path)
    {
        std::lock_guard lock{ _impl->mutex };
        _impl->claudeExePath = std::move(path);
    }

    void SessionSearchAgent::Prewarm(bool readIndex)
    {
        if (readIndex)
        {
            _impl->EnsureCatalog(DefaultCatalogSinceMs());
        }
        _impl->conversation->Prewarm();
    }

    uint64_t SessionSearchAgent::Ask(std::wstring text, std::wstring originWindowId)
    {
        if (text.find_first_not_of(L" \t\r\n") == std::wstring::npos)
        {
            return 0;
        }
        {
            std::lock_guard lock{ _impl->mutex };
            if (_impl->shuttingDown)
            {
                return 0;
            }
            _impl->snapshot.busy = true;
            _impl->snapshot.question = text;
            _impl->snapshot.answer.clear();
            _impl->snapshot.answerIsError = false;
            // A new request supersedes the answer that waited to be read: the AI toggles show it running instead (SIDE_PANEL.md
            // §2h "The AI toggle's signals"), and its own end decides again whether anything waits.
            _impl->snapshot.unseen = AiSearchUnseen::None;
            _impl->snapshot.activity = L"Thinking\x2026";
            // A new request: its own plan, and the window it came from (the tabs server's asked_from).
            _impl->snapshot.narration.clear();
            _impl->pendingAssistantText.clear();
            _impl->requestOrigin = std::move(originWindowId);
        }
        // The index is read while the model reads the request: by the time it calls the search
        // tool (about a second later) the catalog is there.
        _impl->EnsureCatalog(DefaultCatalogSinceMs());
        // BEFORE the send: a search of the request that this one replaces must see the change
        // and return, or the interrupt that Send makes waits behind it.
        ++_impl->requestGeneration;
        const uint64_t turn = _impl->conversation->Send(text);
        // What the conversation log's "ask" line says about the request, taken under the lock with the turn bookkeeping.
        uint64_t epoch = 0;
        std::wstring origin;
        std::wstring model;
        HarnessThinkingLevel thinking = HarnessThinkingLevel::Low;
        HarnessUsage usage;
        {
            std::lock_guard lock{ _impl->mutex };
            _impl->latestTurn = (std::max)(_impl->latestTurn, turn);
            _impl->snapshot.turns = (std::max)(_impl->snapshot.turns, turn);
            if (_impl->log)
            {
                epoch = _impl->snapshot.epoch;
                origin = _impl->requestOrigin;
                model = _impl->snapshot.model;
                thinking = _impl->snapshot.thinkingLevel;
                usage = _impl->snapshot.usage;
            }
        }
        LogAgent(L"ask[" + std::to_wstring(turn) + L"]: " + text.substr(0, 200));
        // The conversation log (debug mode): the request WHOLE (hooks.log keeps its first 200 characters), its window, the
        // level and model it runs with, and the usage its "end" line subtracts. Outside the lock (see Impl::log); a request
        // Send ignored (turn 0) writes nothing. Never throws. The model's first call is a model round trip away, so this line
        // comes before the request's own lines.
        if (_impl->log)
        {
            _impl->log->Asked(epoch, turn, text, origin, HarnessThinkingLevelWord(thinking), model, usage);
        }
        SessionSearchEvent e;
        e.kind = SessionSearchEventKind::Asked;
        e.turn = turn;
        e.text = std::move(text);
        _impl->Notify(std::move(e));
        return turn;
    }

    void SessionSearchAgent::Interrupt()
    {
        ++_impl->requestGeneration; // first: a running search returns, so the interrupt can be delivered
        _impl->conversation->Interrupt();
    }

    void SessionSearchAgent::SetThinkingLevel(HarnessThinkingLevel level) noexcept
    {
        // Before the comparison below: Off runs as Low (it fails every request on Claude Code 2.1.310), so asking for Off
        // while the agent is at Low changes nothing and raises no event.
        level = OfferedHarnessThinkingLevel(level);
        try
        {
            {
                std::lock_guard lock{ _impl->mutex };
                if (_impl->shuttingDown || _impl->snapshot.thinkingLevel == level)
                {
                    return; // nothing changes: no event, no log line (the pages seed the level at every AI-on)
                }
                _impl->snapshot.thinkingLevel = level;
                // Under our lock, so that two windows that set levels at the same moment leave the
                // snapshot and the conversation agreeing on the last one. Safe: the conversation
                // never calls into this object while it holds its own lock (its sink runs outside
                // it), so the two locks are only ever taken in this order.
                _impl->conversation->SetThinking(HarnessThinkingLevelThinks(level) ? HarnessThinking::Adaptive : HarnessThinking::Disabled, HarnessThinkingLevelEffort(level));
            }
            LogAgent(std::wstring{ L"thinking -> " } + HarnessThinkingLevelWord(level) + L" (from the next request)");
            if (_impl->log)
            {
                _impl->log->ThinkingChanged(HarnessThinkingLevelWord(level)); // the conversation log (debug mode); never throws
            }
            SessionSearchEvent e;
            e.kind = SessionSearchEventKind::StateChanged; // every window repaints its strip from the snapshot
            _impl->Notify(std::move(e));
        }
        catch (...)
        {
            // Rule #18. Recovery: the level the snapshot holds stays in effect for the next request.
            LogSwallowedException(L"SessionSearchAgent::SetThinkingLevel");
        }
    }

    void SessionSearchAgent::Reset()
    {
        {
            std::lock_guard lock{ _impl->mutex };
            if (_impl->shuttingDown)
            {
                return;
            }
        }
        ++_impl->requestGeneration; // a running search returns at once and records nothing
        _impl->toolset->Reset();
        _impl->conversation->Reset(); // raises the epoch at once; the worker ends the process
        uint64_t newEpoch = 0; // the conversation log's "reset" line (debug mode)
        {
            std::lock_guard lock{ _impl->mutex };
            const std::wstring model = _impl->snapshot.model; // the next conversation uses the same one
            // The thinking level is the user's setting, not part of the conversation: a reset
            // keeps it (and the model's levels, which the next process reports again anyway).
            const HarnessThinkingLevel thinkingLevel = _impl->snapshot.thinkingLevel;
            std::vector<std::wstring> supportedEfforts = std::move(_impl->snapshot.supportedEfforts);
            _impl->snapshot = SessionSearchSnapshot{};
            _impl->snapshot.epoch = _impl->conversation->Epoch();
            _impl->snapshot.state = _impl->conversation->State();
            _impl->snapshot.model = model;
            _impl->snapshot.thinkingLevel = thinkingLevel;
            _impl->snapshot.supportedEfforts = std::move(supportedEfforts);
            _impl->latestTurn = 0;
            // The thrown-away conversation's half-written text and its request's window go with it.
            _impl->pendingAssistantText.clear();
            _impl->requestOrigin.clear();
            newEpoch = _impl->snapshot.epoch;
        }
        _impl->SaveView(); // an empty conversation: deletes the file
        LogAgent(L"reset");
        if (_impl->log)
        {
            // The conversation log (debug mode): a request still open ends as "reset" (its own end arrives with the old epoch,
            // which the agent drops), then the "reset" line. Outside the lock; never throws.
            _impl->log->Reset(newEpoch);
        }
        SessionSearchEvent e;
        e.kind = SessionSearchEventKind::Reset;
        _impl->Notify(std::move(e));
    }

    void SessionSearchAgent::ReleaseCatalog()
    {
        // Only an index of this agent's own (a test): the app's is shared by both search conversations and kept for the
        // process (SESSIONS.md §9.13 — a rebuild after a pause is what made searches answer from a part of the sessions).
        if (_impl->keeper && _impl->privateKeeper)
        {
            _impl->keeper->Release();
        }
    }

    void SessionSearchAgent::ParkProcessAfter(int64_t delayMs)
    {
        _impl->conversation->ParkAfter(delayMs);
    }

    void SessionSearchAgent::Shutdown() noexcept
    {
        try
        {
            {
                std::lock_guard lock{ _impl->mutex };
                _impl->shuttingDown = true;
            }
            // A running search returns at once — also one that waits for the index (its cancel check reads this).
            ++_impl->requestGeneration;
            if (_impl->conversation)
            {
                _impl->conversation->Shutdown(); // no event and no tool call after this returns
            }
            if (_impl->keeper && _impl->privateKeeper)
            {
                // An index of this agent's own ends with it; the app's shared one outlives every conversation.
                _impl->keeper->Shutdown();
            }
        }
        catch (...)
        {
            LogSwallowedException(L"SessionSearchAgent::Shutdown");
        }
    }

    SessionSearchSnapshot SessionSearchAgent::Snapshot() const
    {
        std::lock_guard lock{ _impl->mutex };
        return _impl->snapshot;
    }

    std::vector<SessionIndexEntry> SessionSearchAgent::EntriesFor(const std::vector<std::wstring>& ids) const
    {
        return _impl->EntriesFor(ids);
    }

    // The three diagnostics read the conversation object directly: it exists from the
    // constructor to the destructor (Shutdown ends its process, not the object), and each of its
    // accessors takes the conversation's own lock.
    HarnessRecord SessionSearchAgent::Record() const
    {
        return _impl->conversation->Record();
    }

    HarnessInventory SessionSearchAgent::Inventory() const
    {
        return _impl->conversation->Inventory();
    }

    std::vector<std::wstring> SessionSearchAgent::DescribeCommandLine() const
    {
        return _impl->conversation->DescribeCommandLine();
    }

    SessionIndexStatus SessionSearchAgent::IndexStatus() const noexcept
    {
        // The keeper's (Status never throws); all zero in the database mode, which has no index.
        return _impl->keeper ? _impl->keeper->Status() : SessionIndexStatus{};
    }

    namespace
    {
        // The process's one agent once SharedSessionSearchAgent() has built it — what SharedSessionSearchAgentIfCreated hands
        // out without creating it. Stored once, right after the construction returned (release), read with acquire, so a
        // reader on any thread sees a whole agent or null, never one half built. The agent is never destroyed.
        std::atomic<SessionSearchAgent*> g_sharedSessionSearchAgent{ nullptr };
    }

    SessionSearchAgent* SharedSessionSearchAgentIfCreated() noexcept
    {
        return g_sharedSessionSearchAgent.load(std::memory_order_acquire);
    }

    SessionSearchAgent& SharedSessionSearchAgent()
    {
        // Leaked on purpose (see the header). A function-local static: created once, thread-safe.
        static SessionSearchAgent* const agent = [] {
            SessionSearchAgentOptions options;
            // The persisted thinking level (the Sessions page's strip toggle): the agent STARTS with
            // it, so its first process has it on the command line. An unknown word keeps the
            // default, Low; a stored "off" (every install's default before) parses as Off, which
            // the constructor runs as Low.
            try
            {
                const AppSettings settings = LoadAppSettings();
                if (const auto level = ParseHarnessThinkingLevel(settings.sessionsAiThinkingLevel))
                {
                    options.thinkingLevel = *level;
                }
                // SESSIONS_DB.md §8.2: with the session database On, the AI search searches it (its read tools, no
                // index keeper). Read once: the agent lives for the process, so a later change applies at the next
                // start of the app (the cog's tooltip says so). Shadow keeps the page search (nothing on screen
                // changes in Shadow). A service that cannot start (no duckdb.dll beside it) keeps the page search too:
                // a conversation handed the database's tools would answer every request "the database is not running".
                options.sessionDbProfile = SearchDatabaseProfileIfUsable(settings.sessionDbMode == SessionDbMode::On, L"sessions-search");
            }
            catch (...)
            {
                // Rule #18. Recovery: the agent starts at Low with the page search; the page's toggle still sets a level.
                LogSwallowedException(L"SharedSessionSearchAgent: read the settings");
            }
            // SESSIONS.md §9.17: the conversation log, in debug mode only (SessionSearchLogDirIfDebug). Contained apart from the
            // settings above: a failure here costs only the log, never the agent.
            try
            {
                options.conversationLogDir = SessionSearchLogDirIfDebug();
            }
            catch (...)
            {
                LogSwallowedException(L"SharedSessionSearchAgent: the conversation log's folder"); // Rule #18: no log this run
            }
            // SESSIONS.md §9.14: the window and tab tools over the app's windows (list, resume, fork, deactivate).
            options.tabTools = MakeEngineTabTools();
            // SESSIONS.md §9.13: the process's ONE session index, shared with the Telegram Search topic's conversation
            // and kept for the run (never rebuilt after a pause).
            options.catalogKeeper = SharedSessionCatalogKeeper();
            options.openSessions = [] {
                std::vector<std::pair<std::wstring, std::wstring>> open;
                const auto registry = SharedEngine().registry;
                if (!registry)
                {
                    return open;
                }
                // The two lean registry reads: the live ids, then their titles — never a snapshot
                // of whole records (UI_THREAD.md §10a).
                std::vector<std::wstring> ids;
                for (const auto& binding : registry->LiveTabBindings())
                {
                    ids.push_back(binding.id);
                }
                for (auto& headline : registry->HeadlinesOf(ids))
                {
                    open.emplace_back(std::move(headline.id), std::move(headline.title));
                }
                return open;
            };
            auto* const created = new SessionSearchAgent{ std::move(options) };
            // Published only now, whole (SharedSessionSearchAgentIfCreated): the windows whose AI toggles follow the
            // conversation without ever creating it attach their listeners from here on (SIDE_PANEL.md §2h).
            g_sharedSessionSearchAgent.store(created, std::memory_order_release);
            return created;
        }();
        return *agent;
    }

    SessionSearchToolset::Callbacks::TabTools MakeEngineTabTools()
    {
        SessionSearchToolset::Callbacks::TabTools tools;
        tools.census = [] {
            // The strips from the windows (their UI thread), the session facts from the registry (here).
            std::vector<WindowCensus> windows = CollectWindowCensus(kWindowCensusTimeoutMs);
            EnrichWindowCensus(windows);
            return windows;
        };
        tools.open = [](const std::wstring& windowId, const WindowToolRequest& request) -> WindowToolOutcome {
            WindowToolRequest filled = request;
            // The folder and the title a launch needs, read HERE (the tool-call thread) so the window's UI thread does
            // no file work: the registry's record when it knows the session, else the session's own transcript index (a
            // session that was never managed, found by a search). A known session's record wins in the window anyway.
            const auto registry = SharedEngine().registry;
            const std::optional<SessionInfo> known = registry ? registry->GetWithoutQueue(filled.sessionId) : std::nullopt;
            if (known)
            {
                if (filled.dir.empty())
                {
                    filled.dir = known->workingDir;
                }
                if (filled.title.empty())
                {
                    filled.title = known->title;
                }
            }
            else if (const auto entry = IndexEntryForSession(filled.sessionId))
            {
                if (filled.dir.empty())
                {
                    filled.dir = entry->stats.cwd;
                }
                if (filled.title.empty())
                {
                    // The Sessions page's precedence; "" lets the window derive a name from the folder.
                    filled.title = !entry->liveTitle.empty() ? entry->liveTitle : PickDisplayTitle(entry->stats.customTitle, entry->stats.aiTitle, entry->stats.summary, entry->stats.firstUserPrompt);
                }
            }
            if (!known && filled.dir.empty())
            {
                WindowToolOutcome refused;
                refused.handled = true;
                refused.message = L"its folder is not known: the session's transcript was not found on this computer (it may have been deleted), so it cannot be opened.";
                return refused;
            }
            const auto outcome = RunWindowTool(windowId, filled, kWindowOpenTimeoutMs);
            LogAgent(std::wstring{ filled.kind == WindowToolRequest::Kind::Fork ? L"tool fork " : L"tool resume " } + ShortId(filled.sessionId) + L" -> window " + ShortId(windowId) +
                     (outcome ? (outcome->ok ? L": opened " + ShortId(outcome->sessionId) + L" at index " + std::to_wstring(outcome->index) : L": refused (" + outcome->message + L")") : std::wstring{ L": no answer in time" }));
            return outcome ? *outcome : WindowToolOutcome{};
        };
        tools.deactivate = [](const std::wstring& sessionId) -> WindowToolOutcome {
            WindowToolRequest request;
            request.kind = WindowToolRequest::Kind::Deactivate;
            request.sessionId = sessionId;
            const auto outcome = RunWindowToolOnHost(request, kWindowDeactivateTimeoutMs);
            LogAgent(L"tool deactivate " + ShortId(sessionId) + (outcome ? (outcome->ok ? std::wstring{ L": parked" } : L": refused (" + outcome->message + L")") : std::wstring{ L": no window hosts it, or none answered in time" }));
            return outcome ? *outcome : WindowToolOutcome{};
        };
        tools.focus = [](const std::wstring& sessionId) {
            // Every window's activate sink; the one that hosts the tab selects it and comes to the front. Fire-and-
            // forget: the tool says it asked, and the next list shows the result.
            ActivateSessionInOtherWindows(sessionId, std::wstring{});
            return true;
        };
        // HOOKS.md "Interrupted turns" (the user's request of 2026-11-06: "make sure telegram supports the choosing when
        // forking"): would a fork of this session continue its turn by itself? The ONE rule the PC's fork dialog and the
        // Telegram topic's fork buttons use (AssessForkContinuation), read HERE on the tool-call thread (a registry read, the
        // source's transcript tail and the settings files that may set CLAUDE_CODE_RESUME_INTERRUPTED_TURN — small reads).
        tools.forkTurn = [](const std::wstring& sessionId) -> ForkTurnFacts {
            ForkTurnFacts facts;
            const auto registry = SharedEngine().registry;
            const std::optional<SessionInfo> known = registry ? registry->GetWithoutQueue(sessionId) : std::nullopt;
            if (known && known->kind == AgentKind::Codex)
            {
                facts.why = L"a Codex fork (`codex fork`) has no Claude resume to stop";
                return facts;
            }
            // Where the fork runs (its project settings may set the switch): the record's folder, else the transcript index's
            // cwd for a session Agentmaster never ran — the same folder the open callback fills the request with.
            std::wstring dir = known ? known->workingDir : std::wstring{};
            if (dir.empty())
            {
                if (const auto entry = IndexEntryForSession(sessionId))
                {
                    dir = entry->stats.cwd;
                }
            }
            facts.sourceRunning = known && known->live && (known->state == SessionState::Running || known->state == SessionState::NeedsApproval);
            // Situation B (the source's turn died on an API error) is considered while Agentmaster may take API errors back
            // (AppSettings::resumeApiErrorTurns), and situation C (the user's own interrupt) always — as the PC's dialog and the
            // Telegram topic's buttons consider them.
            const AppSettings settings = LoadAppSettings();
            const ForkContinuationOutlook outlook = AssessForkContinuation(sessionId, facts.sourceRunning, dir, ResolveSessionEnv(settings, dir), settings.resumeApiErrorTurns, /*considerUserInterrupt*/ true);
            facts.wouldContinue = outlook.ask;
            facts.apiError = outlook.apiError;
            facts.errorText = outlook.apiError ? outlook.apiErrorPlan.errorText : std::wstring{};
            facts.userInterrupt = outlook.userInterrupt;
            facts.buriedTurn = outlook.buriedTurn;
            // What the fork's continuation does first: B and C read their take-back's target (a prompt is sent again), A the tail.
            facts.resendsPrompt = outlook.apiError ? outlook.apiErrorPlan.targetKind == L"prompt" :
                                                     (outlook.userInterrupt ? outlook.interruptPlan.targetKind == L"prompt" : outlook.tail.verdict == ResumeContinuation::ResendsPrompt);
            facts.rerunTool = (outlook.apiError || outlook.userInterrupt) ? std::wstring{} : outlook.tail.droppedTool;
            facts.why = outlook.why;
            LogAgent(L"tool fork " + ShortId(sessionId) +
                     (outlook.ask ? (outlook.apiError ? std::wstring{ L": the source's last turn stopped on an API error - the user's answer is needed" } :
                                                        (outlook.userInterrupt ? std::wstring{ L": the user interrupted the source's last turn - the user's answer is needed" } :
                                                                                 (L": the fork would continue a turn (" + (facts.sourceRunning ? std::wstring{ L"running" } : outlook.tail.tailKind) + (outlook.buriedTurn ? L", hidden" : L"") + L") - the user's answer is needed"))) :
                                    (L": no turn to ask about (" + outlook.why + L")")));
            return facts;
        };
        // SESSIONS.md §9.16: the status tool's facts (full) and a search row's status and age (brief). Registry reads on
        // the tool-call thread, never on a UI thread; the session index as it stands, never waited for.
        tools.facts = [](const std::vector<std::wstring>& ids, bool full) -> std::vector<SessionLiveFacts> {
            std::vector<SessionLiveFacts> out(ids.size());
            for (size_t i = 0; i < ids.size(); ++i)
            {
                out[i].sessionId = ids[i];
            }
            const auto registry = SharedEngine().registry;
            if (!full)
            {
                // A search row needs a status and an age, and only for an open session: ONE lean copy of the live set
                // (no queues, no transcript texts) answers up to 200 rows, where a Get per row would copy every queue.
                if (!registry)
                {
                    return out;
                }
                std::unordered_map<std::wstring, size_t> wanted;
                for (size_t i = 0; i < ids.size(); ++i)
                {
                    wanted.emplace(ids[i], i);
                }
                for (const auto& s : registry->SnapshotLiveForCards())
                {
                    const auto it = wanted.find(s.id);
                    if (it == wanted.end())
                    {
                        continue;
                    }
                    SessionLiveFacts& f = out[it->second];
                    f.known = true;
                    f.managed = true;
                    f.live = s.live;
                    f.started = s.started;
                    f.external = s.external;
                    f.codex = s.kind == AgentKind::Codex;
                    f.state = SessionStateWord(s.state);
                    f.mostRecentUnixMs = MostRecentSortKeyMs(s);
                }
                return out;
            }
            // The status tool: at most kStatusMaxIds sessions, so each gets its WHOLE record (Get: the queue for why its
            // next prompt waits, the last reply and the recap) — open or closed alike.
            const auto scheduler = SharedEngine().scheduler;
            const bool globalPause = scheduler && scheduler->GlobalPaused();
            const IndexLookup index = IndexLookup::Current();
            const int64_t now = NowUnixMs();
            for (size_t i = 0; i < ids.size(); ++i)
            {
                const std::wstring& id = ids[i];
                const std::optional<SessionInfo> record = registry ? registry->Get(id) : std::nullopt;
                // The transcript index's entry: the shared index's, else the session's own sidecar (a session the index
                // has not reached yet — a fork made a minute ago). ⚠ The sidecar read may parse a grown transcript; at most
                // kStatusMaxIds of them, with the model waiting.
                const SessionIndexEntry* entry = index.Find(id);
                std::optional<SessionIndexEntry> ownEntry;
                if (!entry)
                {
                    ownEntry = IndexEntryForSession(id);
                    entry = ownEntry ? &*ownEntry : nullptr;
                }
                if (!record && !entry)
                {
                    continue; // neither Agentmaster nor Claude Code knows it: known stays false
                }
                SessionLiveFacts& f = out[i];
                if (record)
                {
                    f = SessionLiveFactsOf(*record, now, registry->LastHumanInputUnixMs(id), globalPause);
                }
                else
                {
                    // Claude Code has its transcript, Agentmaster never ran it: a closed session, told by its index entry.
                    f.known = true;
                    f.title = SessionSearchTitleOf(*entry);
                    f.dir = SessionSearchDirOf(*entry);
                    f.branch = entry->stats.gitBranch;
                    f.mostRecentUnixMs = SessionSearchLastActivityMs(*entry);
                    f.createdUnixMs = SessionSearchCreatedMs(*entry);
                }
                if (entry)
                {
                    f.turns = entry->stats.userPrompts;
                    if (f.contextTokens == 0)
                    {
                        f.contextTokens = entry->stats.contextTokens;
                    }
                    if (f.forkedFrom.empty())
                    {
                        // The registry keeps a fork's source only until the fork writes its own first message; the
                        // transcript's copied lines name it for good.
                        f.forkedFrom = entry->stats.forkedFromId;
                    }
                    if (f.branch.empty())
                    {
                        f.branch = entry->stats.gitBranch;
                    }
                }
                if (index.catalog)
                {
                    if (const auto tags = index.catalog->tags.find(id); tags != index.catalog->tags.end())
                    {
                        f.tags = tags->second;
                    }
                    f.favorite = index.catalog->favorites.count(id) != 0;
                }
            }
            return out;
        };
        return tools;
    }

    std::wstring SearchDatabaseProfileIfUsable(bool databaseModeOn, std::wstring_view who)
    {
        if (!databaseModeOn)
        {
            return {};
        }
        const std::wstring profile = AgentmasterStateDir();
        if (SessionDb::SessionDbServiceInstalled(profile))
        {
            return profile;
        }
        // The mode is On but the service cannot start: the page search keeps the AI search useful, and the log says why.
        LogAgent(std::wstring{ who } + L": the session database mode is On, but its service is not installed (agentmaster-sessiondb.exe with duckdb.dll beside it, in the package or in " + profile +
                 L"\\sessiondb\\bin): this conversation reads the transcripts directly");
        return {};
    }

    std::wstring SessionSearchLogDirIfDebug()
    {
        // The ONE gate of developer-only features (ProfileBootstrap.h): the dev package, or a release with Debug Mode on. Its
        // verdict is settled before any agent exists (the EXE prelude and the engine init apply the persisted toggle), so the
        // answer stands for the process — like the toggle says, a change applies at the next start.
        if (!Profiles::IsDevOrDebugPackage())
        {
            return {};
        }
        return HarnessStateDir() + L"\\logs";
    }

    std::optional<SessionIndexEntry> LoadSessionIndexEntryById(const std::wstring& sessionId)
    {
        if (sessionId.empty())
        {
            return std::nullopt; // no id, no transcript to find (and ResolveClaudeTranscriptPath would glob for nothing)
        }
        // The file-local reader the database mode's EntriesFor already uses: the transcript where Claude keeps it, then its
        // sidecar. It logs a failed read itself and answers nullopt, so a caller only ever sees "an entry" or "no entry".
        auto entry = IndexEntryForSession(sessionId);
        if (entry)
        {
            // A row shows the title, folder, branch, times and counts — never the up to 512 touched paths. Dropped here, like
            // EntriesFor drops them, so a surface that keeps the entries for its whole list holds kilobytes, not megabytes.
            entry->stats.pathsAccessed.clear();
            entry->stats.pathsAccessed.shrink_to_fit();
        }
        return entry;
    }
}
