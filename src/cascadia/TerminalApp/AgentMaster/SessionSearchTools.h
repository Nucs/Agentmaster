// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — SessionSearchTools: what the model can DO in the Sessions browser's AI search
// (SESSIONS.md §9, SDK_HARNESS.md §7). The Telegram 🔎 Search topic runs the same tools in its own
// conversation (MESSAGING.md §5.4).
//
// The AI search is a hosted conversation (AgentHarness.h) with two tool servers:
//
//   sessions.search  — "which sessions match?"  Runs the Sessions page's own search (the sidecar
//                      index, the history.jsonl accelerator and, on request, the transcript text
//                      scan) over a CATALOG of sessions, with the page's filters as arguments.
//   sessions.grep    — "where exactly?"  Finds a text or a regex in the conversations' full text
//                      and returns each match in its context, with who wrote it and when
//                      (GrepTranscripts): the evidence for a candidate (SESSIONS.md §9.12).
//   sessions.read    — "is it really about that?"  Reads up to eight sessions as the compact
//                      Markdown of Copy ▸ Transcript (TranscriptTurns), a long one cut to its first
//                      and last turns, so the model confirms every session before it shows it.
//   display.show     — "present these." Hands an ordered list of session ids — each with the one
//                      line of evidence the model saw (`why`) — to the surface: the Sessions page
//                      shows exactly those rows in that order, Telegram one card per session.
//
// The model understands the request, tells the user its plan ("I'll 1. ... 2. ... 3. ..."), calls
// search (once, or a few times with other words), reads the candidates (and greps for the user's own
// words), keeps what fits, calls show, and writes a descriptive reply with the likely next step
// (the system prompt's Instructional Behaviors, SESSIONS.md §9.14). The split is the point: search,
// grep and read never change what the user sees, so the model can look around freely, and the show
// tool is the ONE place where the result changes.
//
// With the session database On (SESSIONS_DB.md §8.2; Callbacks::database), the first server is
// replaced by the database's read tools (SessionDbToolDefs.h) as the server `agentmaster`: search
// (with scopes instead of `deep`), session, messages, grep, files, who_touched, timeline, usage,
// related and sql, each call forwarded to the database service — plus this file's own `read`, so a
// candidate is confirmed the same way in both modes. No catalog is read then (no sidecar gather,
// no index keeper); `show` and its short ids work the same way, and a short id the conversation's
// own searches never printed is resolved through the service.
//
// With Callbacks::tabs set (SESSIONS.md §9.14; both search conversations in the app), a third server
// `tabs` acts on the user's WORKSPACE:
//
//   tabs.overview    — every window and its tabs as ONE Markdown page, each window's tabs grouped by
//                      the folder they work in, a table row per tab (status, age, turns, ctx, model,
//                      queue, notes): what the model reads first whenever the user mentions a window,
//                      a tab or an open session (SESSIONS.md §9.16). Its filters take one value or a list.
//   tabs.status      — what up to 32 sessions are doing now (open or closed): the registry's live facts,
//                      the last reply and recap, the draft, the queue and why its next prompt waits. One
//                      id answers one object, a list answers a list (SESSIONS.md §9.16).
//   tabs.list        — the windows and their tabs (title, session, state, folders, last turn, last
//                      activity): what the model reads to pick a window and the place for a new tab.
//   tabs.resume      — open a closed session again in a tab, in a chosen window, after a chosen tab.
//   tabs.fork        — the same for a FORK (a new conversation with the source's history).
//   tabs.deactivate  — park ONE tab (its claude stops; the tab resumes when entered).
//
// Guards in code, not only in the prompt (SDK_HARNESS.md §5.1: with bypass permissions nothing
// else refuses a tool call): with more than one window open, resume and fork REFUSE until the call
// names one (the model has to ask the user); at most kMaxTabOpensPerRequest opens and ONE
// deactivate per request; a deactivate of a tab whose turn runs needs cut_off_turn; a fork that
// would continue its source's turn by itself needs turn ("interrupted" / "uninterrupted": the
// user's answer, HOOKS.md "Interrupted turns" — the PC's and the Telegram topic's fork question).
//
// This file needs neither the SDK nor nlohmann/json (it uses AgentHarness.h only for the tool
// types), so the standalone test harness compiles it and calls the tool handlers directly.
// Plain C++ + Win32, no WinRT (the .cpp is <PrecompiledHeader>NotUsing</PrecompiledHeader>).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "AgentHarness.h" // HarnessToolServer / HarnessToolResult
#include "Json.h"
#include "SessionModels.h" // SessionInfo / SessionState — the status tool's facts are read from a registry record (SessionLiveFactsOf)
#include "SessionSearch.h" // SessionQuery / SessionHit
#include "TranscriptStore.h" // SessionIndexEntry / TranscriptRef
#include "WindowTabTools.h" // WindowCensus / WindowToolRequest / WindowToolOutcome — the tabs server's exchange with the windows

namespace Agentmaster
{
    // ===== the catalog ======================================================================

    // The sessions a search can see: one immutable snapshot, shared by pointer between the tool
    // calls that use it. Built by GatherSessionCatalog, or handed over by the Sessions page from
    // the rows it gathered anyway (so the first search of a conversation reads no file).
    struct SessionCatalog
    {
        int64_t sinceUnixMs{}; // the period it was asked for: sessions whose transcript changed at or after this instant
        // The instant from which it is COMPLETE. Equal to sinceUnixMs for a whole gather; LATER
        // when the gather stopped early (its time budget ran out, or it was cancelled): then the
        // sessions between sinceUnixMs and this instant are missing, newest ones are all there.
        int64_t coveredSinceUnixMs{};
        int64_t gatheredUnixMs{}; // when it was built (a catalog older than kSessionCatalogMaxAgeMs is rebuilt)
        std::vector<SessionIndexEntry> entries; // newest transcript first; liveTitle carries a stored / live tab title
        std::unordered_map<std::wstring, std::vector<std::wstring>> tags; // session id -> its bookmark tags
        std::unordered_set<std::wstring> favorites; // session ids with the star
        std::unordered_set<std::wstring> openIds; // session ids that have a tab open in an Agentmaster window now
        // False when the stored titles, the tags and the favorites are NOT in this catalog: the
        // session store was not read yet in this process, and the gather had a budget or a
        // cancel check. (The store's FIRST read of a process opens every record file: seconds,
        // and 16 s were measured for 2,181 files that Windows had not cached.) A session then
        // shows its transcript's own title, and a tag or favorite filter matches nothing — a
        // search result says so. The caller reads the store (WarmSessionStore) and gathers again.
        bool storeOverlay{ true };

        // True when it holds every session of the period it was asked for. A search over a
        // catalog that is not complete must say so (FormatSessionSearchResult does).
        bool Complete() const noexcept { return coveredSinceUnixMs <= sinceUnixMs; }
    };

    // A catalog is trusted this long. Short, because a search must find the session the user
    // worked in a minute ago; long enough that the few searches of one request share one gather.
    inline constexpr int64_t kSessionCatalogMaxAgeMs = 20000;

    // The period a search covers when the model names none, in days; 0 = EVERY session on this
    // computer (no lower bound). It was 90 until 2026-10-18, when the user's rule "searches must
    // never miss" met a corpus that reaches back ten months: "find proxmox related sessions" lost
    // 19 of its 104 sessions to the 90-day default, and the model did not think of a longer period
    // (SESSIONS.md §9.15). An in-memory search over every session costs milliseconds; the index of
    // every session is read once per run (SessionCatalogKeeper). The search and grep schemas, the
    // system prompt and the index read at a bot's start state it.
    inline constexpr int kSessionSearchDefaultDays = 0;

    // How many rows one search returns when the model names no limit, and the most it may ask for.
    // A request about a broad topic matches a hundred sessions or more ("proxmox": 145), and every
    // one that fits must reach the user: 50 was the old cap, 15 the old default (SESSIONS.md §9.15).
    inline constexpr int kSessionSearchDefaultLimit = 30;
    inline constexpr int kSessionSearchMaxLimit = 200;

    // How many sessions one grep returns when the model names no limit, and the most it may ask for.
    inline constexpr int kSessionGrepDefaultLimit = 20;
    inline constexpr int kSessionGrepMaxLimit = 100;

    // A grep result counts its matching sessions per working folder (`folders`, every match, not only the rows) when
    // this many or more matched - a shorter result's rows say it at a glance - listing the kSessionGrepFoldersMax
    // folders with the most and summing the rest in one line. The model then judges "the sessions of project X" from
    // the result it has (the 2026-10-18 eval: a second, narrower grep lost a session the first had found).
    inline constexpr size_t kSessionGrepFoldersMinMatches = 10;
    inline constexpr size_t kSessionGrepFoldersMax = 8;

    // The most sessions one `show` call lists (it was 100): every session of a broad topic, in one list.
    inline constexpr size_t kSessionShowMaxIds = 300;

    // The name a session is shown by: the stored / live tab title when there is one, else the
    // transcript's own (custom title > AI title > legacy summary > first prompt), else a
    // placeholder. The same precedence the Sessions page uses for its Title column.
    //   throws — std::bad_alloc.
    std::wstring SessionSearchTitleOf(const SessionIndexEntry& entry);

    // When the session last said something: the newest message's timestamp, else the file's
    // modification time. The Sessions page's "Active" column.
    int64_t SessionSearchLastActivityMs(const SessionIndexEntry& entry) noexcept;

    // When the conversation was created: its first message, or — for a fork, whose copied lines
    // carry the parent's times — the file's creation time. The Sessions page's "Created" column.
    int64_t SessionSearchCreatedMs(const SessionIndexEntry& entry) noexcept;

    // The folder the session was launched in: the working directory its lines carry, else the
    // (lossy) name of the transcript's project folder. The Sessions page's "Directory" column.
    //   throws — std::bad_alloc.
    std::wstring SessionSearchDirOf(const SessionIndexEntry& entry);

    // What GatherSessionCatalog needs from the app, each optional.
    struct SessionCatalogSources
    {
        // The sessions that have a tab open right now, as (id, tab title). Empty function = none
        // (the test harness; a process without a registry).
        std::function<std::vector<std::pair<std::wstring, std::wstring>>()> openSessions;
        // Where the transcripts and the sidecar files are. Empty = the real ones:
        // <claude home>\projects and <profile>\sessions-index. A test gives both a scratch
        // folder, so a gather is the same on every machine.
        std::wstring projectsDir;
        std::wstring indexDir;
    };

    // How a gather may save time, or be stopped.
    struct SessionCatalogGatherOptions
    {
        // An older catalog, or null. A session whose transcript has the same path, size and
        // modification time as in `previous` is taken from it without reading its sidecar file,
        // so a refresh costs the directory listing plus the sessions that changed. (Each taken
        // entry is COPIED: a refresh of a few thousand sessions copies tens of megabytes.)
        std::shared_ptr<const SessionCatalog> previous;
        // 0 = read the whole period. Else stop reading sidecar files this many milliseconds
        // after the FIRST one was opened, and return what is there: the NEWEST sessions (the
        // listing is newest first), with coveredSinceUnixMs saying how far back it got. The
        // clock starts at the first read, not at the call, so a gather with a budget always
        // reads at least one new sidecar: a caller that gathers again and again with `previous`
        // (the way to build a large index in steps) always moves forward.
        int64_t budgetMs{ 0 };
        // Empty = never. Else asked before each sidecar read; true stops the gather like a spent
        // budget does (but with no guaranteed read).
        std::function<bool()> cancelled;
    };

    // Build a catalog from disk: every transcript changed at or after `sinceUnixMs`, each through
    // its sidecar index (LoadOrRefreshSessionIndex — a cached entry costs one small file read; a
    // new or grown transcript is parsed), plus the stored titles, tags and favorites of the
    // session store and the open sessions of `sources`.
    //   returns — the catalog; never null. Check Complete() when a budget or a cancel was given.
    //   throws  — std::bad_alloc.
    // ⚠ The FIRST gather of a long period on a machine with many sessions parses every transcript
    //   whose sidecar is missing or out of date: MINUTES for a year of work (measured: 3 minutes
    //   for 3,600 sessions). Later gathers read one small file per session, or nothing with
    //   `previous`. Never call it on a UI thread, and give a budget when a person waits for it.
    std::shared_ptr<const SessionCatalog> GatherSessionCatalog(int64_t sinceUnixMs, const SessionCatalogSources& sources, const SessionCatalogGatherOptions& options = {});

    // ===== one search =======================================================================

    // The search tool's arguments, validated and with their defaults filled in.
    struct SessionSearchParams
    {
        std::wstring query; // words (all must match), "quoted phrases", or a session id; empty = no text filter
        int days{ kSessionSearchDefaultDays }; // sessions active in the last N days; 0 = every session; ignored when afterUnixMs is set
        // A PERIOD (2026-10-18): a session is in it when its activity OVERLAPS it — it was last active at or after
        // afterUnixMs, and it started (SessionSearchCreatedMs) at or before beforeUnixMs. Before, a session had to END
        // inside the period, so a session that began on Sep 28 and went on to Oct 3 was not "between Sep 26 and Sep 30".
        int64_t afterUnixMs{}; // 0 = use `days`; else sessions last active at or after this instant
        int64_t beforeUnixMs{}; // 0 = until now; else sessions that started at or before this instant
        std::wstring dir; // part of the working directory's path ('/' and '\' are the same)
        std::wstring branch; // part of the git branch name
        std::wstring tag; // a bookmark tag (case-insensitive, the whole name)
        bool favoriteOnly{};
        bool openOnly{};
        bool deep{}; // also read the conversations' full text: slow, and broad
        std::wstring sort{ L"relevance" }; // "relevance" | "active" | "created"
        int limit{ kSessionSearchDefaultLimit }; // rows to return, 1..kSessionSearchMaxLimit
    };

    // Read the tool's arguments.
    //   arguments — the model's argument object.
    //   nowUnixMs — the current time (a parameter, so tests are deterministic).
    //   error     — receives what is wrong when the arguments cannot be used; it is written FOR
    //               THE MODEL (it becomes the tool's error result), so it says how to fix the call.
    //   returns   — the parameters, or nullopt with `error` set.
    //   throws    — std::bad_alloc.
    // Out-of-range numbers are clamped, not refused: a search that runs with limit 200 instead of
    // 500 is more useful to the model than an error. `days` 0 means every session.
    std::optional<SessionSearchParams> ParseSessionSearchParams(const json::Value& arguments, int64_t nowUnixMs, std::wstring& error);

    // The instant `params` searches from (the lower time bound): afterUnixMs, else now - days, else
    // (days 0) 0 — every session.
    int64_t SessionSearchSinceMs(const SessionSearchParams& params, int64_t nowUnixMs) noexcept;

    // Why a row matched, best reason first. The order is the relevance ranking.
    enum class SessionMatchTier
    {
        Name = 0, // every word matches the title, the branch or the id — "found it by name"
        Path = 1, // matches the working directory or a file the session touched
        Prompt = 2, // only a message the user typed matches
        Text = 3, // only the conversation's other text matches (deep search)
        Listed = 4, // no query: the row is listed because it passed the filters
    };

    // One row of a search result.
    struct SessionSearchRow
    {
        size_t entryIndex{}; // index into the catalog's `entries`
        SessionMatchTier tier{ SessionMatchTier::Listed };
        int hits{}; // matched messages (content tiers); 0 for a name / path match
        std::vector<std::wstring> snippets; // up to 2 pieces of matching text
        // A Path row's evidence (filled for the RETURNED rows only): the working folder when a query word matches it,
        // else the first touched path a query word matches — what the result's `path` says, and the auto-why of a shown
        // session the model gave no why (SessionSearchToolset::Show). Empty for the other tiers.
        std::wstring evidencePath;
        bool evidenceIsFolder{}; // evidencePath is the session's working folder (not a file it touched)
        // A Path row whose evidence is a TOUCHED path (not the working folder) and that carries no prompt or text snippet
        // (filled for the RETURNED rows only): the session's first prompt, cut around the first query word it holds,
        // else its head — what the session was FOR, which a touched path does not say. Empty when the session has no
        // first prompt. Why (the 2026-10-18 eval, q1): three forks whose first prompt was about proxmox matched only on
        // a touched K:\source\proxmox path, the history-prompt search knows no fork's copied prompts, and the model read
        // "a path in a file listing" and left all three out.
        std::wstring firstPrompt;
        // firstPrompt holds a query word: the user's own words name the subject (the procedure's "strong" evidence, and
        // the auto-why's rank 0).
        bool firstPromptHolds{};
        // A dated search's check (CheckSessionSearchPeriodActivity, run by the search tool, not by the pure
        // RunSessionSearch): how many of the session's own lines fall INSIDE the period. A row whose activity only spans
        // the period (begun before it, resumed after it, silent in it) reads 0 messages. periodChecked false = not checked.
        PeriodActivity period;
        bool periodChecked{};
    };

    // A search's answer.
    struct SessionSearchOutcome
    {
        size_t searched{}; // sessions inside the time window and the filters
        size_t matched{}; // of those, how many match the query
        std::vector<SessionSearchRow> rows; // the best `limit` of the matches, in result order
    };

    // The content search a query may need beyond the index: the user's typed prompts, and the
    // transcripts' text. Injected so the search core is pure in tests; the app uses
    // DefaultSessionContentSearch.
    struct SessionContentSearch
    {
        // sid -> hit over the typed prompts (history.jsonl). May be empty (no prompt search).
        std::function<std::unordered_map<std::wstring, SessionHit>(const SessionQuery&)> prompts;
        // Hits over the transcripts of `refs`. `cancelled` is asked between files; true ends the
        // scan with the hits so far. May be empty (deep search finds nothing).
        std::function<std::vector<SessionHit>(const std::vector<TranscriptRef>&, const SessionQuery&, const std::function<bool()>& cancelled)> transcripts;
    };

    // The real content search: SearchHistoryPrompts over <claude home>\history.jsonl and
    // SearchTranscriptsSlow (ripgrep-prefiltered) over the given transcripts.
    //   throws — std::bad_alloc.
    SessionContentSearch DefaultSessionContentSearch();

    // Run one search over a catalog. The semantics are the Sessions page's own: every word of the
    // query must match (each may match a different field); the index answers title / folder /
    // touched-path / id matches at once; the typed prompts are always searched too; the
    // transcripts' text only with params.deep.
    //   catalog   — what to search.
    //   params    — the validated arguments.
    //   nowUnixMs — the current time.
    //   content   — the prompt / transcript search (see SessionContentSearch).
    //   cancelled — empty = never; else handed to the transcript scan, which stops when it
    //               answers true (the outcome then holds what was found so far).
    //   returns   — the outcome; rows are ranked by tier, then by params.sort inside a tier
    //               (with sort "active" or "created" the tier is ignored).
    //   throws    — std::bad_alloc; whatever `content` throws.
    SessionSearchOutcome RunSessionSearch(const SessionCatalog& catalog, const SessionSearchParams& params, int64_t nowUnixMs, const SessionContentSearch& content, const std::function<bool()>& cancelled = {});

    // The most rows a dated search checks for activity inside its period (CheckSessionSearchPeriodActivity): a
    // period's own listing is rarely longer, and each check reads one transcript.
    inline constexpr size_t kSessionPeriodCheckMaxRows = 300;

    // For a search with an explicit period (after and/or before), count each returned row's own lines inside the
    // period (ReadPeriodActivity over the rows' transcripts, several at once) and set the rows' `period` /
    // `periodChecked`. Does nothing for a search without a period, or with more than kSessionPeriodCheckMaxRows rows.
    //   catalog   — the catalog the outcome's rows index.
    //   params    — the search's parameters (the period).
    //   nowUnixMs — the current time (the period's end when `before` is not given).
    //   outcome   — the search's outcome; its rows get the counts.
    //   cancelled — empty = never; else asked between files.
    //   throws    — std::bad_alloc.
    void CheckSessionSearchPeriodActivity(const SessionCatalog& catalog, const SessionSearchParams& params, int64_t nowUnixMs, SessionSearchOutcome& outcome, const std::function<bool()>& cancelled = {});

    // The SHORT id the model sees for a session: the first 8 characters of its id. Short on
    // purpose — the model must write every id it wants shown, and output tokens are what a
    // search waits for (a full id costs about five times as many).
    std::wstring SessionSearchHandleOf(const std::wstring& sessionId);

    // A search result as the JSON text the model reads: the window it covered, the counts, and
    // one compact object per row (short id, title, folder, branch, status, age, times, sizes, why it
    // matched).
    //   handleOf — the short id to print for a session id; empty = SessionSearchHandleOf. (The
    //              toolset passes its own, which lengthens a short id that two sessions share.)
    //   live     — the BRIEF live facts of the rows' sessions that are open in a tab, by whole id
    //              (Callbacks::TabTools::facts with full false), or null. A row whose session is in it
    //              gets that tab's status (SessionStatusPhrase: "running", "idle (dormant)", ...) and
    //              its age since its newest turn started or ended (the MOST RECENT order, SESSIONS.md
    //              §9.16). Every other row reads "closed" — or "open" when the catalog says a tab has it
    //              but no facts say its state (a host without the facts callback, a tab opened after
    //              the facts were read) — with its age since its newest message.
    //   throws   — std::bad_alloc; whatever `handleOf` throws.
    std::wstring FormatSessionSearchResult(const SessionCatalog& catalog, const SessionSearchParams& params, const SessionSearchOutcome& outcome, int64_t nowUnixMs, const std::function<std::wstring(const std::wstring&)>& handleOf = {}, const std::unordered_map<std::wstring, SessionLiveFacts>* live = nullptr);

    // A one-line description of a search for the user ("tab drag crash" · last 30 days · full text).
    //   throws — std::bad_alloc.
    std::wstring DescribeSessionSearch(const SessionSearchParams& params);

    // ===== grep and read: confirming a candidate (SESSIONS.md §9.12) ========================

    // How long one grep call may read before it answers with what it has. The model waits for
    // it, and while a tool runs the SDK's reader thread can deliver nothing else — not even the
    // interrupt of a request the user replaced (SessionSearchToolset's cancel check covers that).
    inline constexpr int64_t kSessionGrepBudgetMs = 20000;

    // The grep tool's arguments, validated and with their defaults filled in.
    struct SessionGrepParams
    {
        std::wstring pattern; // the text to find (required); a regex when `regex`
        bool regex{};
        std::vector<std::wstring> ids; // the ids as the model wrote them (short or whole); empty = every session of the period
        int days{ kSessionSearchDefaultDays }; // the period when no ids are given (like search; 0 = every session)
        int64_t afterUnixMs{}; // 0 = use `days`
        int64_t beforeUnixMs{}; // 0 = until now
        std::wstring dir; // part of the working folder's path ('/' and '\' are the same)
        bool user{ true }; // read the user's typed prompts ("in": "all" or "user")
        bool agent{ true }; // read Claude's side ("in": "all" or "claude")
        // "in": "edits" — match only the paths of the files Claude edited or wrote (GrepOptions::editsOnly): "which
        // sessions changed TabDragMath.h". `user` / `agent` do not apply then.
        bool editsOnly{};
        int context{ 120 }; // characters on each side of a match, 40..400
        int limit{ kSessionGrepDefaultLimit }; // sessions to return, 1..kSessionGrepMaxLimit
    };

    // Read the grep tool's arguments.
    //   arguments — the model's argument object.
    //   error     — receives what is wrong, written for the model (it becomes the error result).
    //   returns   — the parameters, or nullopt with `error` set.
    //   throws    — std::bad_alloc.
    // Numbers out of range are clamped; more than 20 ids are cut to the first 20.
    std::optional<SessionGrepParams> ParseSessionGrepParams(const json::Value& arguments, std::wstring& error);

    // What `read` renders: the Copy ▸ Transcript levels a confirming read needs.
    enum class SessionReadLevel
    {
        Minimal = 0, // each turn's user message and Claude's final reply
        Compact = 1, // + compactions, the user's answers, slash commands (the default)
        Default = 2, // + every tool call on one line and the remarks between them
    };

    // At most this many sessions per read call: one model step reads the usual handful of
    // candidates at once, and a call stays well under the context a request may use.
    inline constexpr size_t kSessionReadMaxIds = 8;
    // A session's share of a read result, in characters, when the model names none: the whole of a
    // median compact transcript (6,277 characters measured over 26 sessions, SESSIONS_AGENT.md
    // §4.2), the first and last turns of a longer one. The model may ask for 1,000 to 40,000.
    inline constexpr size_t kSessionReadDefaultChars = 6000;
    // How long one read call waits for its renders (they run in parallel, one thread each).
    inline constexpr int64_t kSessionReadBudgetMs = 20000;

    // The read tool's arguments.
    struct SessionReadParams
    {
        std::vector<std::wstring> ids; // as the model wrote them, each once; 1..kSessionReadMaxIds
        size_t extraIds{}; // ids past kSessionReadMaxIds: not read (the result tells the model to read them in another call)
        SessionReadLevel level{ SessionReadLevel::Compact };
        size_t chars{ kSessionReadDefaultChars }; // per session
    };

    // Read the read tool's arguments.
    //   arguments — the model's argument object.
    //   error     — receives what is wrong, written for the model.
    //   returns   — the parameters, or nullopt with `error` set (no ids, or ids not an array).
    //   throws    — std::bad_alloc.
    // More than kSessionReadMaxIds ids are cut to the first ones; `chars` is clamped.
    std::optional<SessionReadParams> ParseSessionReadParams(const json::Value& arguments, std::wstring& error);

    // A shown session's `why` is cut to this many characters (the prompt asks for under 120): a
    // surface shows it as one line under the title, or as a quote on a phone card.
    inline constexpr size_t kSessionWhyMaxChars = 300;

    // A rendered transcript cut to a budget, and what was left out.
    struct SessionReadCut
    {
        std::wstring text; // what the model reads
        size_t turns{}; // the transcript's turns (each "### " heading starts one)
        size_t omittedTurns{}; // turns left out in the middle (a "[... N turns left out ...]" line stands for them)
        bool cutInside{}; // a kept turn was itself cut short ("[... cut ...]")
    };

    // Cut a TranscriptTurns Markdown document to about `budgetChars`: everything when it fits;
    // else what comes before the first turn, the FIRST turns (about two fifths of the budget —
    // what the session was about) and the LAST turns (the rest — how it ended), with one line
    // naming how many turns were left out between them. A turn longer than its share is cut at
    // its end. Pure.
    //   markdown    — RenderTranscriptTurnsFile's output (turn headings start with "### ").
    //   budgetChars — the target size; at least 1,000 is used.
    //   throws      — std::bad_alloc.
    SessionReadCut CutRenderedTranscript(std::wstring_view markdown, size_t budgetChars);

    // ===== windows and tabs (SESSIONS.md §9.14) =============================================

    /// <summary>At most this many tabs a request may open (resume + fork together).</summary>
    /// <remarks>
    /// A guard in code because the harness runs with bypass permissions (SDK_HARNESS.md §5.1): a model that misread a
    /// request ("resume all my sessions from last month") must not start dozens of claude.exe processes. The user who
    /// wants more asks again; the tool's refusal tells the model to say so.
    /// </remarks>
    inline constexpr size_t kMaxTabOpensPerRequest = 5;

    /// <summary>
    /// How many tabs a `list` shows per window when the model names no `limit`: the most recently active ones, plus the
    /// selected tab, in strip order. The release fleet holds windows of 400+ tabs: listing them all would cost tens of
    /// thousands of tokens per call.
    /// </summary>
    inline constexpr size_t kTabListDefaultLimit = 40;
    /// <summary>The most tabs a `list` shows per window, whatever `limit` asks.</summary>
    inline constexpr size_t kTabListMaxLimit = 200;

    /// <summary>The short id the model sees for a window: the first 8 characters of its record id, braces dropped,
    /// lower case ("{8A2B1C3D-...}" → "8a2b1c3d"). Short on purpose, like a session's short id.</summary>
    /// <param name="windowId">The window's record id.</param>
    /// <returns>The short id; the whole folded id when it is shorter than 8 characters.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    std::wstring WindowHandleOf(const std::wstring& windowId);

    /// <summary>
    /// One line per window, the way the model describes the windows to the user when it must ask which one:
    /// "window 1 (id 8a2b1c3d): 24 tabs, "Agentmaster" selected; you used it last; this request came from it". A window the
    /// user NAMED (WindowCensus::name, AGENT_MANAGER.md "The window name") reads "window 1 named "Research" (id …)": the
    /// name is what the user calls it, and what the model should ask with.
    /// </summary>
    /// <param name="windows">The census, in its order (the numbers are 1-based positions in it).</param>
    /// <param name="originWindowId">The window the request came from ("" = none: a phone).</param>
    /// <returns>The lines, each ending in a newline.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    std::wstring DescribeWindowsForModel(const std::vector<WindowCensus>& windows, const std::wstring& originWindowId);

    /// <summary>
    /// Which window a tool's `window` argument names — the rule behind "with more than one window, the model must ask".
    /// </summary>
    /// <param name="windows">The census, in its order.</param>
    /// <param name="argument">What the model passed: "" (none), a 1-based number, the NAME the user gave a window (whole,
    /// trimmed, any case; "window Research" too), or a window id (short or whole, any case, braces optional).</param>
    /// <param name="originWindowId">The window the request came from ("" = none); only named in an error.</param>
    /// <param name="error">Receives, when the result is nullopt, the error written FOR THE MODEL: with no window
    /// named and more than one open, the instruction to ask the user plus every window's description line.</param>
    /// <returns>The index into `windows`; nullopt with `error` set when nothing is open, the argument names no
    /// window, a name two windows share, or none was named while more than one is open.</returns>
    /// <exception cref="std::bad_alloc">If the error text cannot be allocated.</exception>
    /// <remarks>Pure; with exactly one window an empty argument means that window (there is nothing to ask). The order:
    /// a number in range, then a name (so window 2 is never hidden by a window named "2", and a short name is never read
    /// as an id prefix), then a number out of range is refused, then an id.</remarks>
    std::optional<size_t> ResolveWindowArgument(const std::vector<WindowCensus>& windows, std::wstring_view argument, const std::wstring& originWindowId, std::wstring& error);

    // ===== live facts: the status and overview tools (SESSIONS.md §9.16) ====================

    /// <summary>At most this many sessions one `status` call reports (the user's number of 2026-10-24: "32 sessions
    /// and not 8"); the ids past it are named in the result as not reported.</summary>
    /// <remarks>32 full status objects stay under ~32,000 characters (the texts in them are cut), well inside the
    /// ~25,000-token cap Claude Code puts on a tool's result.</remarks>
    inline constexpr size_t kStatusMaxIds = 32;

    /// <summary>
    /// The longest `overview` page, in characters (about 16,000 tokens). A workspace whose full page is longer folds its
    /// quiet tabs (idle or done, nothing queued, nothing unread) into one line per folder, step by step, and past the
    /// last step names how many tabs it left out (RenderWorkspaceOverview).
    /// </summary>
    inline constexpr size_t kOverviewMaxChars = 48000;

    /// <summary>The Triage Board's word for a state: "running", "waiting for you", "needs approval", "error", "idle" or
    /// "done" — what the model reads as a tab's state everywhere (list, overview, status, a search row).</summary>
    /// <param name="state">The session's state.</param>
    /// <returns>A static, NUL-terminated word; never null.</returns>
    const wchar_t* SessionStateWord(SessionState state) noexcept;

    /// <summary>
    /// The one-phrase status a search row, an overview row and a status object carry: the state word for a session that
    /// runs in a tab, the state word plus " (dormant)" for a tab whose agent is not started (it starts when the tab is
    /// entered), "closed" for a session with no tab.
    /// </summary>
    /// <param name="stateWord">SessionStateWord of its state ("" = not known: "open" is said for a live tab).</param>
    /// <param name="live">It has a tab open.</param>
    /// <param name="started">Its agent process runs.</param>
    /// <param name="external">Adopted (a claude the user started by hand: it runs whatever `started` says).</param>
    /// <returns>The phrase.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    std::wstring SessionStatusPhrase(const std::wstring& stateWord, bool live, bool started, bool external);

    /// <summary>
    /// Whether a session has something the user has not looked at: the context menu's Mark Unread, or a state that needs
    /// the user (waiting for you, needs approval, error) reached by activity newer than the user's last visit of its tab
    /// (SessionInfo::readUnixMs &lt; lastActivityUnixMs, the Waiting-for-you decay's own test).
    /// </summary>
    /// <param name="s">The session.</param>
    /// <returns>True when it is unread.</returns>
    /// <remarks>readUnixMs is transient: after a restart every waiting session reads unread until its tab is visited,
    /// which is what "nobody looked at it since" means.</remarks>
    bool SessionLooksUnread(const SessionInfo& s) noexcept;

    /// <summary>
    /// A session's Prompt Queue Runner in one word: "auto" (it sends the next queued prompt by itself), "paused", or
    /// "held" (paused for now, and back to Auto by itself: the user interrupted a turn, until their next message; or the
    /// session stopped on an error, until it works again), each followed by " (Pause all on)" while the global pause
    /// holds every session. DescribeQueueWait names the reason.
    /// </summary>
    /// <param name="s">The session.</param>
    /// <param name="globalPause">The scheduler's Pause all.</param>
    /// <returns>The word.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    std::wstring SessionRunnerWord(const SessionInfo& s, bool globalPause);

    /// <summary>How many prompts wait in a session's queue: Pending, and the legacy Held.</summary>
    /// <param name="s">The session (a SnapshotLiveForScan record keeps every open prompt, so its count is exact).</param>
    /// <returns>The count.</returns>
    uint32_t SessionQueuedCount(const SessionInfo& s) noexcept;

    /// <summary>
    /// Why the next queued prompt of a session has not gone out, in plain words: the runner's own decision
    /// (Scheduler.h DecideAdvance, the same pure function the scheduler runs) translated for the model — the runner is
    /// paused, the tab is dormant, the turn is still running, a question waits for the user, the 40-second status
    /// settle, ... — or that it goes out now.
    /// </summary>
    /// <param name="s">The session WITH its queue (Get, or a SnapshotLiveForScan record).</param>
    /// <param name="nowUnixMs">The current time.</param>
    /// <param name="lastHumanInputUnixMs">SessionRegistry::LastHumanInputUnixMs (0 = never).</param>
    /// <param name="globalPause">The scheduler's Pause all.</param>
    /// <returns>The sentence; "" when nothing is queued.</returns>
    /// <exception cref="std::bad_alloc">If the string cannot be allocated.</exception>
    /// <remarks>DecideAdvance's reasons are fixed literals; one this function does not know is passed on as it is, so a
    /// new gate is never hidden (it only reads less well).</remarks>
    std::wstring DescribeQueueWait(const SessionInfo& s, int64_t nowUnixMs, int64_t lastHumanInputUnixMs, bool globalPause);

    /// <summary>
    /// The live facts of one registry record, as the status tool reports them: state and since when, the MOST RECENT
    /// key, the tab's start, the folders, the model and context, the heartbeat, the flags, the error, the texts (cut:
    /// the last reply and the recap to 240 characters, the draft to 160, the next prompt's first line to 120), the
    /// queue with the runner's mode and DescribeQueueWait, the lineage.
    /// </summary>
    /// <param name="s">The record: Get (everything), or a lean snapshot record (its emptied parts come back empty).</param>
    /// <param name="nowUnixMs">The current time.</param>
    /// <param name="lastHumanInputUnixMs">SessionRegistry::LastHumanInputUnixMs (0 = never).</param>
    /// <param name="globalPause">The scheduler's Pause all.</param>
    /// <returns>The facts, known and managed set; turns -1, tags and favorite empty (the transcript index's part, which
    /// the caller adds).</returns>
    /// <exception cref="std::bad_alloc">If the facts cannot be allocated.</exception>
    SessionLiveFacts SessionLiveFactsOf(const SessionInfo& s, int64_t nowUnixMs, int64_t lastHumanInputUnixMs, bool globalPause);

    /// <summary>What an `overview` call lists: its arguments, parsed. An empty list is no filter; the three combine with
    /// AND, the values of one with OR.</summary>
    struct OverviewFilter
    {
        std::vector<size_t> windows; // indices into the census, each once, in the order asked
        std::vector<std::wstring> dirs; // folded pieces of a folder path (lower case, '/' as '\'): a tab matches when its dir or works_in contains any
        std::vector<std::wstring> states; // folded words: a tab matches when any is one of its words (see RenderWorkspaceOverview)
    };

    /// <summary>
    /// Read an `overview` call's arguments: `window`, `dir` and `state`, each one value or a list of values (a window as a
    /// number or an id, ResolveWindowArgument's forms).
    /// </summary>
    /// <param name="arguments">The model's argument object.</param>
    /// <param name="windows">The census (the windows a `window` value may name).</param>
    /// <param name="originWindowId">The window the request came from (only described in an error).</param>
    /// <param name="error">Receives, when the result is nullopt, what is wrong, written for the model (a window that
    /// names no open window, with every window described; a value of a wrong type).</param>
    /// <returns>The filter, or nullopt with `error` set.</returns>
    /// <exception cref="std::bad_alloc">If the filter cannot be allocated.</exception>
    std::optional<OverviewFilter> ParseOverviewFilter(const json::Value& arguments, const std::vector<WindowCensus>& windows, const std::wstring& originWindowId, std::wstring& error);

    /// <summary>
    /// The `overview` page: a Markdown document for the model. A header (the time, the counts by status, the filter, what
    /// the columns mean); per window a section (its number, short id, tab count, selected tab, used last / asked from);
    /// in it one group per working folder (works_in, else dir), the groups with the most recent work first, each a table
    /// in strip order: pos, title, id, status, age, turns, ctx, model, queue, notes; the shell tabs last, on one line.
    /// </summary>
    /// <param name="windows">The census (WindowTabInfo's overview columns filled).</param>
    /// <param name="filter">ParseOverviewFilter's result (an empty filter lists everything).</param>
    /// <param name="originWindowId">The window the request came from ("" = none: a phone).</param>
    /// <param name="nowUnixMs">The current time.</param>
    /// <param name="handleOf">The short id to print for a session id (the toolset's own, so every other tool takes it).</param>
    /// <param name="maxChars">The page's budget (kOverviewMaxChars; a test passes a small one).</param>
    /// <returns>The Markdown text.</returns>
    /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
    /// <exception cref="std::exception">Whatever `handleOf` throws.</exception>
    /// <remarks>
    /// A page over the budget is made again with its QUIET tabs (idle or done; not selected, unread, pinned, queued, with
    /// no draft and no error) folded into one line per folder ("Quiet: pos title [id] age; ..."): first the ones quiet
    /// for over a day, then every quiet tab, then without their ages; still too long, it stops at the budget and names
    /// how many tabs it left out and how to narrow the call. A tab's words for the `state` filter: its state word,
    /// "dormant", "unread", "queued", "draft", "pinned", "compacting", and "shell" for a tab with no session; a filter
    /// value matches a word it equals or, with 3 characters or more, is part of ("waiting" matches "waiting for you").
    /// </remarks>
    std::wstring RenderWorkspaceOverview(const std::vector<WindowCensus>& windows, const OverviewFilter& filter, const std::wstring& originWindowId, int64_t nowUnixMs, const std::function<std::wstring(const std::wstring&)>& handleOf, size_t maxChars = kOverviewMaxChars);

    // ===== the tool servers =================================================================

    // The tool servers of the Sessions AI search (sessions or agentmaster, display, and with
    // Callbacks::tabs the tabs server), and the state they share between calls of one conversation:
    // which short id means which session, the rows of the latest search (so `show` can take "the
    // first N of that"), where each session's transcript is (so `read` and `grep` with ids open the
    // file a result named), and how many tabs the running request opened or parked.
    //
    // Thread-safe: the handlers run on the SDK's reader thread, and read-only search calls of one
    // model turn may run at the same time.
    class SessionSearchToolset
    {
    public:
        struct Callbacks
        {
            // The catalog for a search from `sinceUnixMs` on. Required. Called on the tool-call
            // thread, with the model waiting: it should answer within a few seconds, with a
            // catalog that is not Complete() when it has to (the result then says so).
            // `cancelled` answers true when the search is not wanted any more.
            std::function<std::shared_ptr<const SessionCatalog>(int64_t sinceUnixMs, const std::function<bool()>& cancelled)> catalog;
            // A number that changes whenever the running request is not wanted any more (a newer
            // request, an interrupt, a reset). A search reads it when it starts and stops when it
            // changed. Optional: without it a search always runs to its end.
            std::function<uint64_t()> generation;
            // A search is starting: `summary` is DescribeSessionSearch's line. Optional.
            std::function<void(const std::wstring& summary)> onSearching;
            // A search returned these sessions (full ids, result order). Optional.
            std::function<void(const std::vector<std::wstring>& sessionIds)> onCandidates;
            // The model asked to show these sessions (full ids, the model's order) with this
            // caption, and with `whys` index-aligned to the ids: the one line of evidence the
            // model gave each session ("" where it gave none). Required: it is what changes what
            // the user sees.
            std::function<void(const std::vector<std::wstring>& sessionIds, const std::wstring& note, const std::vector<std::wstring>& whys)> onShow;
            SessionContentSearch content; // empty members = DefaultSessionContentSearch()
            std::function<int64_t()> now; // empty = the system clock
            // Every tool call's outcome, after its handler returned: the tool's full name
            // ("mcp__sessions__search"), the model's arguments and the WHOLE result (the conversation's
            // record keeps only a preview). Optional: the prompt eval's evidence of which sessions the
            // tools named (SessionSearchAgentOptions::toolResultTap, SESSIONS.md §9.15). Called on the
            // tool-call thread, maybe by two read-only calls at once; a throw is logged and swallowed.
            std::function<void(const std::wstring& tool, const json::Value& arguments, const HarnessToolResult& result)> onToolResult;
            // Where a session's transcript is, by its whole id, for a `read` or a `grep` with ids
            // of a session no search of this conversation returned (in the database mode, every
            // session). "" = not found. Called on the tool-call thread. Optional: empty =
            // ResolveClaudeTranscriptPath (<claude home>\projects\*\<id>.jsonl); a test points it
            // at its scratch folder.
            std::function<std::wstring(const std::wstring& sessionId)> transcriptPath;

            // The session database (SESSIONS_DB.md §8.2), optional. When `call` is set, the toolset
            // serves the DATABASE's tools (SessionDbToolDefs.h: search, session, messages, grep,
            // files, who_touched, timeline, usage, related, sql) as the in-process server
            // "agentmaster" INSTEAD of its own search, and `catalog` is never asked (it may be
            // empty). `show` stays the one tool that changes the screen. The app sets it when
            // AppSettings::sessionDbMode is On (SharedSessionSearchAgent).
            struct DatabaseTools
            {
                // Run one database tool with the model's arguments and return its result text
                // and error flag (the app forwards it to the service's `toolCall`). Called on the
                // tool-call thread with the model waiting; must be thread-safe (read-only calls of
                // one model step may run at the same time). May throw (the harness answers the
                // model with the message).
                std::function<HarnessToolResult(const std::string& tool, const json::Value& arguments)> call;
                // The whole session ids behind short ids, in order ("" where a handle is unknown
                // or shared by two sessions), in one round trip (the service's `resolveIds`).
                // Same thread rules. Optional: without it `show` knows only the ids of searches.
                std::function<std::vector<std::wstring>(const std::vector<std::wstring>& handles)> resolve;
            } database;

            // The window and tab tools (SESSIONS.md §9.14), optional. When `census` is set, the toolset also serves the
            // server "tabs" (list, resume, fork, deactivate): the tools that change the user's WORKSPACE, beside `show`,
            // which changes only what the user sees. Every member is called on the tool-call thread with the model
            // waiting; the app's implementations hop to the windows' UI thread and wait a few seconds at most
            // (SessionSearchAgent's engine tab tools over Engine.h CollectWindowCensus / RunWindowTool). A test gives
            // fakes, so the tools' rules (the window choice, the placement, the caps) are pinned without a window.
            struct TabTools
            {
                // Every window and its tabs, in the windows' creation order, the session facts filled (WindowTabInfo's
                // registry half). Required for the server. An empty answer = no window answered (the tools say so).
                std::function<std::vector<WindowCensus>()> census;
                // Run a Resume or Fork request in the window `windowId` and return its outcome (a timeout = an outcome
                // with handled == false). Required for resume and fork; the implementation fills the request's
                // dir / title for a session the window's registry may not know.
                std::function<WindowToolOutcome(const std::wstring& windowId, const WindowToolRequest& request)> open;
                // Park the tab of `sessionId` in whichever window hosts it and return the host's outcome (no host / a
                // timeout = handled == false). Required for deactivate.
                std::function<WindowToolOutcome(const std::wstring& sessionId)> deactivate;
                // Bring the tab of an already-open session to the front (its window foregrounded, the tab selected).
                // Optional: without it, resume of an open session only says where the tab is.
                std::function<bool(const std::wstring& sessionId)> focus;
                // The window the RUNNING request came from — the Sessions page that asked — or "" (the Telegram topic,
                // a test). Optional. Only described to the model ("this request came from it"): it never chooses the
                // window by itself, because the user's rule is that with several windows the user names one.
                std::function<std::wstring()> originWindowId;
                // The live facts of these sessions (whole ids), index-aligned with the ids asked (SESSIONS.md §9.16).
                // full = true: everything the `status` tool reports (the app: SessionLiveFactsOf over each registry
                // record, open or closed, plus the transcript index's counts; else the index alone for a session
                // Agentmaster never ran; known false for an id that names no session). full = false: the BRIEF facts a
                // search row carries — and only for the sessions open in a tab; any other id comes back with live false
                // and nothing else, and the row's catalog answers for it. Optional: without it the status tool is not
                // served and search rows take their status from the catalog alone. Called on the tool-call thread with
                // the model waiting, maybe by two read-only calls at once: thread-safe, and quick (registry reads; for
                // full, at most kStatusMaxIds records). A throw reaches the harness, which answers the model with it.
                std::function<std::vector<SessionLiveFacts>(const std::vector<std::wstring>& sessionIds, bool full)> facts;
                // HOOKS.md "Interrupted turns": would a fork of this session (a whole id) continue the source's turn by itself?
                // The fork tool asks it before it forks without the model's `turn` argument, and refuses — telling the model to
                // ask the user "interrupted or uninterrupted?" — when it would (the app: AssessForkContinuation over the
                // source's transcript tail, its live state and CLAUDE_CODE_RESUME_INTERRUPTED_TURN where the fork runs; small
                // file reads). Optional: without it the fork tool never asks (a test, a host with no transcripts). Called on the
                // tool-call thread with the model waiting; a throw reaches the harness, which answers the model with it.
                std::function<ForkTurnFacts(const std::wstring& sessionId)> forkTurn;
            } tabs;
        };

        //   throws — std::invalid_argument when a required callback is missing (catalog — unless
        //            database.call is set — and onShow); std::bad_alloc.
        explicit SessionSearchToolset(Callbacks callbacks);

        // The servers to put into HarnessOptions::toolServers: "sessions" (search, grep, read)
        // and "display" (show); with Callbacks::database.call set, "agentmaster" (the database's
        // tools, then this toolset's own read) and "display" instead. With Callbacks::tabs.census
        // set, a last server "tabs" (overview, status — with tabs.facts —, list, resume, fork,
        // deactivate) in either mode. The handlers refer to this object: it must outlive the
        // conversation's process.
        //   throws — std::bad_alloc.
        std::vector<HarnessToolServer> Servers();

        /// <summary>True when the toolset serves the window and tab tools (Callbacks::tabs.census is set).</summary>
        bool UsesTabs() const noexcept
        {
            return static_cast<bool>(_callbacks.tabs.census);
        }

        // True when the toolset serves the session database's tools (Callbacks::database.call).
        bool UsesDatabase() const noexcept
        {
            return static_cast<bool>(_callbacks.database.call);
        }

        // Forget the short ids, the latest search and the transcripts the results named (a
        // conversation reset).
        void Reset();

        // The full session id a short id of this conversation stands for, or empty.
        //   throws — std::bad_alloc.
        std::wstring ResolveHandle(const std::wstring& handle) const;

        /// <summary>
        /// The system prompt of the AI search on the PAGE SEARCH (the sessions / display / tabs servers), in the
        /// structure of the user's request of 2026-10-17 (SESSIONS.md §9.14): an introduction, then
        /// "# Instructional Behaviors" (numbered: be descriptive — open every request with an "I'll 1. ... 2. ... 3."
        /// plan before the first tool call, end it with a reply that says what was found or done and offers the next
        /// step; evidence first; the workspace is the user's), "## Tools" (how the finders match words — any case, a
        /// word inside longer words, all words in ONE kind of place, so a folder goes in `dir` — and how to write a grep
        /// pattern that covers every form of a word yet keeps a plain piece outside its groups; then every tool, by
        /// group, with when and how to use it and what it costs), and "## Workflow Guidelines" (numbered, one for every
        /// kind of conversation about sessions and
        /// search: describe, exact words, file / folder, period, marks, content questions, follow-ups, nothing found,
        /// several matches, resume, fork, the window choice, the placement, deactivate, workspace questions, ids,
        /// out-of-scope requests, tool errors).
        /// </summary>
        /// <returns>A static, NUL-terminated ASCII string (it travels through a file and the API unchanged); never null.</returns>
        /// <remarks>
        /// It replaced the nine terse rules of 2026-10-13 / 2026-10-17, whose "exactly ONE short sentence" reply the
        /// user called hasty. The plan is written in the same message as the first calls: no extra model request, and
        /// the page shows it while the request runs (SessionSearchSnapshot::narration). ⚠ Part of every request's
        /// prompt and of the prompt cache's key: a change costs one new cache entry; the m5 suite pins the three
        /// headings, the plan rule, the matching rules and the grep patterns, every tool name, and that the text is
        /// ASCII. The matching rules are the code's (MatchesQueryText, SearchIndexFast, GrepRequiredLiteral): change
        /// the text with them (SESSIONS.md §9.14 "What ## Tools teaches").
        /// </remarks>
        static const wchar_t* SystemPrompt() noexcept;

        /// <summary>
        /// The system prompt of the AI search on the SESSION DATABASE (Callbacks::database.call): the same introduction,
        /// behaviors and structure as SystemPrompt(), with the database's tools in "## Tools" (mcp__agentmaster__search
        /// with `scopes`, grep, who_touched, timeline, session, messages, files, related, usage, sql, this toolset's own
        /// read) and the workflows that use them (who_touched for a file, timeline for a period, usage, related).
        /// </summary>
        /// <returns>A static, NUL-terminated ASCII string; never null.</returns>
        /// <remarks>⚠ Like SystemPrompt(); the m5 suite also pins that it names every database tool and never contains
        /// the word `deep` (the database's search has scopes, not a deep switch).</remarks>
        static const wchar_t* DatabaseSystemPrompt() noexcept;

        // A one-line description of a database tool call for the user (the page's "Searching: ..."
        // line): `"tab drag crash" · last 365 days` for search, `grep "foo"`, `reading 1e0f7ab2`, ...
        //   tool      — a SessionDbToolDefs.h name.
        //   arguments — the model's argument object.
        //   throws    — std::bad_alloc.
        static std::wstring DescribeDatabaseCall(const std::string& tool, const json::Value& arguments);

        // The servers' and tools' names (the model calls mcp__sessions__search, mcp__sessions__grep,
        // mcp__sessions__read and mcp__display__show).
        static constexpr wchar_t kSearchServer[] = L"sessions";
        static constexpr wchar_t kSearchTool[] = L"search";
        static constexpr wchar_t kGrepTool[] = L"grep";
        static constexpr wchar_t kReadTool[] = L"read";
        static constexpr wchar_t kDisplayServer[] = L"display";
        static constexpr wchar_t kDisplayTool[] = L"show";
        // The database's server (the model calls mcp__agentmaster__<tool>): the same name as the
        // stdio MCP server `agentmaster-sessiondb.exe mcp`, so a tool reads the same everywhere.
        static constexpr wchar_t kDatabaseServer[] = L"agentmaster";
        // The window and tab tools' server (the model calls mcp__tabs__overview, mcp__tabs__status,
        // mcp__tabs__list, mcp__tabs__resume, mcp__tabs__fork and mcp__tabs__deactivate).
        static constexpr wchar_t kTabsServer[] = L"tabs";
        static constexpr wchar_t kTabsOverviewTool[] = L"overview";
        static constexpr wchar_t kTabsStatusTool[] = L"status";
        static constexpr wchar_t kTabsListTool[] = L"list";
        static constexpr wchar_t kTabsResumeTool[] = L"resume";
        static constexpr wchar_t kTabsForkTool[] = L"fork";
        static constexpr wchar_t kTabsDeactivateTool[] = L"deactivate";

    private:
        // What the conversation's own results told it about a session: enough for `read` and a
        // `grep` with ids to open its transcript and name it without asking the catalog again.
        struct KnownSession
        {
            std::wstring path; // the transcript
            std::wstring title; // SessionSearchTitleOf, cut for a header line
            int64_t activeMs{}; // SessionSearchLastActivityMs
            int64_t sizeBytes{}; // the transcript's size when it was listed (a grep batch's weight)
            // SessionSearchDirOf: the working folder, printed on a grep row so the model can judge "the sessions of
            // project X" from the rows it has instead of grepping again inside `dir` with other words (the 2026-10-18
            // eval, q3: a re-grep narrowed to dir:agentmaster with a shorter pattern lost a session that the first grep
            // had found). Empty when no result of this conversation listed the session.
            std::wstring dir;
            // The best evidence a result of this conversation showed for the session, as one why line ("You wrote:
            // "..."", "Launched in K:\source\proxmox; you asked: "..."", "Claude: "...""), and how strong it is (lower =
            // stronger: 0 the user's own words, 1 an edit of a file, 2 its folder, 3 a touched path, 4 Claude's words,
            // 5 its title, 6 the first prompt of a session a filter-only listing named).
            // Show gives it to a shown session the model wrote no why for, so a list of a hundred sessions still
            // carries one line of evidence each (SESSIONS.md §9.15). A weaker line never replaces a stronger one.
            std::wstring evidence;
            int evidenceRank{ 99 };
        };

        // Record `line` as the evidence of `sessionId` when it is stronger than what is there (KnownSession::evidence).
        // The caller holds _mutex. Never throws beyond std::bad_alloc.
        void NoteEvidenceLocked(const std::wstring& sessionId, std::wstring line, int rank);

        HarnessToolResult Search(const json::Value& arguments);
        // The grep tool: GrepTranscripts over the sessions the ids name, or over the catalog of
        // the period (with `dir`), newest first, within kSessionGrepBudgetMs. Its rows get short
        // ids like a search's (show and read take them); it is not a "latest search" (top:N) and
        // previews nothing on the page.
        //   returns — the result JSON (FormatGrep...), or an error result written for the model.
        //   throws  — std::bad_alloc; what the catalog callback throws.
        HarnessToolResult Grep(const json::Value& arguments);
        // Grep's second half: the outcome as the JSON the model reads (the ordered, cut rows with their
        // excerpts; why it stopped early; the indexing note; unknown ids), the rows' short ids assigned
        // and their transcripts recorded. A cancelled call answers "cancelled" and records nothing.
        //   searched     — how many sessions the grep was given (the ids' or the period's).
        //   window       — what the period / id list was, in words.
        //   partial      — the catalog does not reach back to the period's start (coveredSince).
        //   unknown      — ids that named no session.
        //   facts        — title / activity / transcript of the sessions that matched.
        //   throws       — std::bad_alloc.
        HarnessToolResult FinishGrep(const SessionGrepParams& params, GrepOutcome outcome, size_t searched, const std::wstring& window, bool partial, int64_t coveredSince, const std::vector<std::wstring>& unknown, const std::unordered_map<std::wstring, KnownSession>& facts, int64_t now, const std::function<bool()>& cancelled);
        // The read tool: each id's transcript rendered at the asked level (chain and subagents
        // left out), in parallel, cut to the asked size (CutRenderedTranscript).
        //   returns — one text with a "## Session <id> ..." part per session, or an error result.
        //   throws  — std::bad_alloc.
        HarnessToolResult Read(const json::Value& arguments);
        // The read tool's description, schema and handler (both modes' servers carry it).
        //   throws — std::bad_alloc.
        HarnessTool MakeReadTool();
        HarnessToolResult Show(const json::Value& arguments);
        // The short id for `id`: its first 8 characters, or a longer prefix while another session
        // of this conversation already holds the shorter one, or the whole id. Recorded in _handles.
        // The caller holds _mutex.
        //   throws — std::bad_alloc.
        std::wstring AssignHandleLocked(const std::wstring& id);
        // Resolve what the model wrote to whole ids, asking the database (Callbacks::database.
        // resolve) for the ones no result of this conversation printed.
        //   written — the ids as the model wrote them.
        //   unknown — receives the ones that name no session (cut for a message), at most 5.
        //   returns — the whole ids, each once, in the model's order.
        //   throws  — std::bad_alloc; what database.resolve throws.
        std::vector<std::wstring> ResolveWrittenIds(const std::vector<std::wstring>& written, std::vector<std::wstring>& unknown);
        // The transcript of a whole id: what a result of this conversation recorded, else
        // Callbacks::transcriptPath, else ResolveClaudeTranscriptPath. "" = not found.
        //   throws — std::bad_alloc; what transcriptPath throws.
        std::wstring TranscriptPathOf(const std::wstring& sessionId) const;
        // One database tool call (Callbacks::database.call), with the page's reports: onSearching
        // before it; for `search`, the rows' short ids are resolved and recorded (show's ids, top:N,
        // onCandidates). A call whose request was replaced meanwhile answers "cancelled".
        //   tool      — a SessionDbToolDefs.h name.
        //   arguments — the model's argument object.
        //   returns   — the database's result (text + error flag), or the cancelled error.
        //   throws    — what database.call / database.resolve throw; std::bad_alloc.
        HarnessToolResult DatabaseCall(const std::string& tool, const json::Value& arguments);
        // Record handle -> full id pairs, index-aligned (an empty full id is skipped). Takes _mutex.
        //   throws — std::bad_alloc.
        void RememberHandles(const std::vector<std::wstring>& handles, const std::vector<std::wstring>& fullIds);
        int64_t Now() const;

        /// <summary>The tabs server's tools (descriptions, schemas, handlers), in the order the model reads them.</summary>
        /// <returns>overview, status (only with Callbacks::tabs.facts), list, resume, fork, deactivate.</returns>
        /// <exception cref="std::bad_alloc">If the tools cannot be allocated.</exception>
        std::vector<HarnessTool> MakeTabTools();

        /// <summary>
        /// The `overview` tool: the census, the filters parsed (ParseOverviewFilter), the page rendered
        /// (RenderWorkspaceOverview) with this conversation's short ids — every listed session gets one, so status, read,
        /// show, resume, fork and deactivate take the ids the page prints.
        /// </summary>
        /// <param name="arguments">The model's argument object.</param>
        /// <returns>The Markdown page, or an error result written for the model (no window answered, a bad filter).</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the census callback throws (the harness answers the model with it).</exception>
        HarnessToolResult Overview(const json::Value& arguments);

        /// <summary>
        /// The `status` tool: `ids` as one id (the answer is one session's object) or a list (the answer lists them, in
        /// the order asked, at most kStatusMaxIds), each resolved like every other tool's ids; the facts from
        /// Callbacks::tabs.facts (full), the tab's place from the census (asked only when one of them is open); unknown ids
        /// named, never guessed.
        /// </summary>
        /// <param name="arguments">The model's argument object.</param>
        /// <returns>The JSON result, or an error result written for the model (no ids, a single unknown id).</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the facts / census callbacks throw.</exception>
        HarnessToolResult StatusOf(const json::Value& arguments);

        /// <summary>
        /// Add `status` and `age` to every row of a database search result (the database mode's twin of
        /// FormatSessionSearchResult's live facts): the brief facts of the rows' sessions that are open in a tab, "closed"
        /// for the others. The text is returned unchanged when it is not a JSON object with a `rows` array, or when the
        /// facts callback is missing.
        /// </summary>
        /// <param name="resultText">The database's search result.</param>
        /// <param name="handles">The rows' ids as printed, in order.</param>
        /// <param name="fullIds">The whole ids behind them, index-aligned ("" = not resolved: that row gets nothing).</param>
        /// <returns>The result text, with the two fields added.</returns>
        /// <exception cref="std::bad_alloc">If the text cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the facts callback throws.</exception>
        std::wstring AddLiveFactsToDatabaseRows(const std::wstring& resultText, const std::vector<std::wstring>& handles, const std::vector<std::wstring>& fullIds);

        /// <summary>
        /// The `list` tool: the census, filtered by window / dir / title, each window's tabs cut to `limit` (the
        /// selected tab and the most recently active ones, shown in strip order), as the JSON the model reads. Every
        /// listed session gets its short id (so read, show, resume, fork and deactivate take it).
        /// </summary>
        /// <param name="arguments">The model's argument object.</param>
        /// <returns>The JSON result, or an error result written for the model (no window answered, an unknown window).</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        HarnessToolResult ListTabs(const json::Value& arguments);

        /// <summary>
        /// The `resume` and `fork` tools: resolve the id, refuse past the per-request cap, report an already-open
        /// session instead of opening it twice (resume), resolve the window (refusing, with every window described, when
        /// several are open and none is named), resolve `after` to a tab of that window, then run the request there.
        /// A fork also needs the user's choice when it would continue the source's turn by itself (HOOKS.md "Interrupted
        /// turns"): without a `turn` argument ("interrupted" / "uninterrupted") it asks Callbacks::tabs.forkTurn, and when
        /// the fork would continue it REFUSES with what to ask the user (added to a window refusal, so one question to the
        /// user covers both); with `turn` it forks with that answer (WindowToolRequest::forkTurn).
        /// </summary>
        /// <param name="arguments">The model's argument object.</param>
        /// <param name="kind">WindowToolRequest::Kind::Resume or ::Fork.</param>
        /// <returns>A one-paragraph result for the model (where the tab opened, a fork's new id), or an error result.</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the census / open / forkTurn callbacks throw (the harness answers the model with it).</exception>
        HarnessToolResult OpenTab(const json::Value& arguments, WindowToolRequest::Kind kind);

        /// <summary>
        /// The `deactivate` tool: ONE session's tab, never a shell's or an adopted one; a tab that is already dormant is
        /// reported, not parked again; a tab whose turn runs (or waits for approval) only with cut_off_turn:true; at most
        /// one park per request.
        /// </summary>
        /// <param name="arguments">The model's argument object.</param>
        /// <returns>A result for the model saying what happened, or an error result saying why not and what to do.</returns>
        /// <exception cref="std::bad_alloc">If the result cannot be allocated.</exception>
        /// <exception cref="std::exception">Whatever the census / deactivate callbacks throw.</exception>
        HarnessToolResult DeactivateTab(const json::Value& arguments);

        /// <summary>
        /// Count one tab action against the RUNNING request's caps (kMaxTabOpensPerRequest opens, one deactivate). The
        /// counters restart whenever Callbacks::generation moves (a new request, an interrupt, a reset).
        /// </summary>
        /// <param name="deactivate">True for a deactivate, false for a resume / fork.</param>
        /// <param name="error">Receives the refusal, written for the model, when the cap is reached.</param>
        /// <returns>True when the action may run (and was counted); false with `error` set.</returns>
        /// <exception cref="std::bad_alloc">If the error text cannot be allocated.</exception>
        bool TakeTabActionSlot(bool deactivate, std::wstring& error);

        /// <summary>Give back the slot TakeTabActionSlot counted, for an action that turned out to do nothing.</summary>
        /// <param name="deactivate">The kind the slot was taken for.</param>
        void ReturnTabActionSlot(bool deactivate) noexcept;

        Callbacks _callbacks;
        mutable std::mutex _mutex; // guards the members below
        std::unordered_map<std::wstring, std::wstring> _handles; // short id (lower case) -> full session id
        std::vector<std::wstring> _lastSearchIds; // the latest search's rows, full ids, result order
        std::unordered_map<std::wstring, KnownSession> _known; // full id -> what a search / grep row said about it (Reset clears it)
        // The tab actions of the running request (TakeTabActionSlot): the request generation they belong to, and how
        // many opens / deactivates it made. ~0 = none counted yet.
        uint64_t _tabActionGeneration{ ~uint64_t{ 0 } };
        size_t _tabOpensThisRequest{ 0 };
        size_t _tabDeactivatesThisRequest{ 0 };
    };
}
