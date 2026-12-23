// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TranscriptStore: the on-disk Claude-session store API (SESSIONS.md §6).
//
// Everything the Sessions browser (and any other consumer) needs to ENUMERATE, TIME, TITLE,
// COUNT, and SEARCH-INDEX the Claude Code sessions under the global `~/.claude/projects/`,
// grounded in the corpus survey (SESSIONS.md §2-§5; 1,817 uuid transcripts, versions 2.0.50 →
// 2.1.170 — the API tolerates every stratum but is tuned for the recent 1-3 months):
//
//   - A session == a TOP-LEVEL `<uuid>.jsonl` under `projects/<enc-cwd>/` (filename stem ==
//     every line's sessionId). Legacy `agent-*.jsonl`, `memory/`, and `<sid>/` subdirs are not
//     sessions and are excluded by the uuid-stem filter.
//   - File mtime is a SUPERSET signal only (mtime >= last-activity always holds, but the gap's
//     median is ~1 h and the max ~43 days — background `away_summary` forks, exit-time flushes
//     of untimestamped state lines, and bulk metadata passes all touch the file without a
//     turn). So: `(size, mtime)` is the cache-invalidation key; the DISPLAYED created /
//     last-activity come from the LINES' own `timestamp` fields (ReadTranscriptQuickFacts).
//   - The literal last line is almost never a timestamped message (system/permission-mode/
//     last-prompt tails dominate), and single lines reach >1 MiB — the tail scan reads a
//     growing window and walks backwards.
//   - A FORK (`/branch`, `/rewind` restore, `--fork-session`, in-session /resume-to-a-message)
//     duplicates the parent's subtree VERBATIM (same uuids + timestamps) with
//     `forkedFrom:{sessionId, messageUuid}` stamped on every copied line — so a fork's
//     line-timestamps lie about its creation (use file birth) and search hits dedupe by uuid.
//   - Title precedence: customTitle (last `custom-title` line) > aiTitle (last `ai-title`) >
//     legacy `summary` (v2.0.75-2.1.25 stratum only) > the first REAL human prompt.
//   - "REAL human prompt" excludes the control/noise markers that masquerade as user lines:
//     `<command-name>`/`<command-message>`/`<local-command`/`<bash-*>`/`<task-notification>`/
//     `<system-reminder`/`<teammate-message`/`Caveat:`/`[Request interrupted` (IsNoiseUserPrompt)
//     plus isMeta / isCompactSummary / isSidechain lines.
//
// Plain C++ + Win32, no WinRT (the .cpp is <PrecompiledHeader>NotUsing and links into the
// standalone test harness). The line-level primitives are PURE (string -> values) so the
// harness exercises them with canned lines; only Enumerate*/Scan*/Read* touch the filesystem.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Agentmaster::json
{
    struct Value; // Json.h — BranchGraph::FeedLine takes a parsed line; the header stays free of the parser
}

namespace Agentmaster
{
    // ===== enumeration =======================================================================

    // One enumerated on-disk Claude session (a top-level `<uuid>.jsonl`).
    struct TranscriptRef
    {
        std::wstring sessionId; // the filename stem (== every line's sessionId)
        std::wstring path; // full path to the .jsonl
        std::wstring projectDirLeaf; // the encoded project-dir leaf (e.g. "K--source-Agentmaster") — LOSSY; the real cwd comes from the lines
        int64_t sizeBytes{};
        int64_t mtimeMs{}; // last write — the SUPERSET window filter + half the (size,mtime) invalidation key
        int64_t birthMs{}; // file creation time (a FORK's true creation; line timestamps lie for forks)
    };

    // True iff `stem` is a 36-char hyphenated UUID — the session-transcript filename shape.
    // (Excludes legacy `agent-<7hex>` files and anything else.) Pure.
    bool IsSessionIdStem(std::wstring_view stem);

    // Enumerate every session transcript across ALL project dirs under `projectsDir` whose
    // mtime >= sinceUnixMs (0 == everything). mtime >= last-activity always holds, so this never
    // misses a session active inside the window (it can only over-include; refine with
    // ReadTranscriptQuickFacts). Newest-mtime first. Tolerates the sweep deleting files mid-walk
    // (a vanished file is simply skipped). ~0.15 s for ~2,600 files across ~170 dirs.
    std::vector<TranscriptRef> EnumerateTranscriptsIn(std::wstring_view projectsDir, int64_t sinceUnixMs);
    // Against the live Claude projects root (ClaudeProjectsDir()).
    std::vector<TranscriptRef> EnumerateTranscripts(int64_t sinceUnixMs);

    // ===== pure line-level primitives ========================================================

    // A transcript line's `timestamp` ("2026-06-10T12:34:56.789Z" — every recent line is ISO-Z;
    // the oldest strata carried epoch numbers) -> Unix ms. Accepts ISO-8601 with optional
    // fractional seconds + optional trailing 'Z', or a pure-digit epoch (>= 12 digits == ms,
    // 9-11 digits == seconds). 0 on anything else. Pure.
    int64_t ParseTranscriptTimestamp(std::wstring_view ts);

    // True iff a user-line prompt body is a control/noise marker, not a human message: command
    // echoes (`<command-name>` / `<command-message>` / `<local-command`), bash-tool echoes
    // (`<bash-input>` / `<bash-stdout>` / `<bash-stderr>`), background-task notifications
    // (`<task-notification>`), injected reminders (`<system-reminder`, `Caveat:`), teammate
    // traffic (`<teammate-message`), and interrupt markers (`[Request interrupted`). The
    // noise-suppression rule set proven by the user's own exit hook + corpus survey
    // (SESSIONS.md §6a). Leading whitespace is ignored. Pure.
    bool IsNoiseUserPrompt(std::wstring_view prompt);

    // The display-title precedence in ONE place (SESSIONS.md §6.3): customTitle > aiTitle >
    // legacy summary > the first REAL prompt (already collapsed to a display line by the
    // extractors). Returns the first non-empty, else empty. Pure.
    std::wstring PickDisplayTitle(std::wstring_view customTitle, std::wstring_view aiTitle, std::wstring_view summary, std::wstring_view firstPrompt);

    enum class TranscriptLineKind
    {
        Other, // unrecognized / state lines (mode, permission-mode, last-prompt, progress, pr-link, ...)
        UserPrompt, // a human-prompt-SHAPED user line (string / pure-text content); REAL iff !meta && !sidechain
        UserToolResult, // a user line carrying tool_result blocks (a tool turn, not a human message)
        Assistant, // an assistant line (text / thinking / tool_use blocks)
        System, // system lines (away_summary, api_error, compact_boundary, turn_duration, ...)
        Attachment, // injected context (task_reminder, file snippets, ...) — never indexed as conversation text
        CustomTitle, // {"type":"custom-title","customTitle":...} — the user-set conversation name
        AiTitle, // {"type":"ai-title","aiTitle":...} — the async picker title
        Summary, // {"type":"summary","summary":...} — LEGACY (v2.0.75-2.1.25); kept for old strata
        QueueOperation, // prompt-queue ops (a queue-op FIRST line marks a task file, §6a noise rule)
        FileHistorySnapshot, // checkpoint index lines
    };

    // Everything one classified transcript line contributes to browse/search/stats. The text
    // fields are CAPPED by the caller-supplied budgets (a single line can exceed 1 MiB):
    //   maxUserTextChars — cap for `userText` (the human prompt body; 0 = don't extract)
    //   maxAgentTextChars — cap for `agentText` (assistant text + thinking + tool_use name/input,
    //                       tool_result bodies, toolUseResult stdout/stderr/content, system
    //                       content; 0 = don't extract). Attachment payloads are deliberately
    //                       NOT extracted (injected context, not conversation — §6.4).
    struct TranscriptLineFacts
    {
        TranscriptLineKind kind{ TranscriptLineKind::Other };
        std::wstring uuid; // the line's own `uuid` (its conversation-tree node id); empty for state/marker lines
        // Agentmaster (revert-aware): the per-message "IsActiveLeaf" flag — true when this message is on
        // the ACTIVE conversation branch (the chain from the current leaf to root), false when a double-ESC
        // rewind abandoned its branch. ClassifyTranscriptLine alone leaves it true (a single line has no
        // tree context); ClassifyTranscriptLines stamps it from the whole-file leaf chain. DISPLAY keeps
        // only true; SEARCH ignores it (every line stays indexed/findable).
        bool onActiveBranch{ true };
        int64_t timestampMs{}; // 0 when the line carries no timestamp (state/tail lines)
        bool sidechain{}; // isSidechain:true (inline subagent lines, old strata) — never main-chain state/stats
        bool meta{}; // isMeta / isCompactSummary / a noise prompt — not a human message
        int toolUses{}; // # of assistant tool_use blocks on this line
        int64_t contextTokens{}; // Assistant: message.usage sum (input + cache_creation + cache_read + output) ≈ this turn's context size; a system/compact_boundary line: its compactMetadata.postTokens (the context the compaction left — HOOKS.md "Compaction"); 0 otherwise / when absent
        std::wstring userText; // UserPrompt only (REAL prompts only), capped
        std::wstring agentText; // Assistant / UserToolResult / System searchable text, capped
        std::wstring title; // CustomTitle / AiTitle / Summary payload (collapsed to one line)
        std::wstring forkedFromId; // forkedFrom.sessionId when stamped (=> the file is a fork copy)
        std::wstring cwd; // the line's cwd field, when present
        std::wstring gitBranch; // the line's gitBranch field, when present
        // Filesystem paths this line's tool calls touched (assistant tool_use inputs: file_path /
        // notebook_path / path — Read/Edit/Write/Grep/Glob/... — PLUS absolute paths MINED from a
        // shell tool's `command` string via ExtractPathsFromText: quoted paths free-form, unquoted
        // with one interior space allowed inside a folder name). Feeds the Sessions page's 📁/📄
        // scope (filter by directories/files ACCESSED) and the inferred-workdir vote
        // (InferWorkingDirectory). Capped (8/line); always extracted (cheap).
        std::vector<std::wstring> toolPaths;
    };

    // Classify + extract ONE transcript line (any stratum; tolerant of unknown types). Pure.
    TranscriptLineFacts ClassifyTranscriptLine(std::wstring_view line, size_t maxUserTextChars = 0, size_t maxAgentTextChars = 0);

    // ===== active-branch (revert-aware) reconstruction =======================================
    // A Claude conversation is an append-only TREE: every message line carries `uuid` +
    // `parentUuid` (a root's parentUuid is null/absent). A double-ESC REWIND (or `/rewind`)
    // repoints the conversation's LEAF to an earlier node — it does NOT delete the abandoned
    // branch's lines, which stay in the .jsonl INTERLEAVED with the live ones (in-flight tool
    // results from the dead branch keep landing AFTER the new branch starts, so the discarded set
    // is NOT a contiguous prefix). Claude records the current leaf in the trailing `leafUuid` of
    // its `last-prompt` markers (the LAST one in file order is authoritative).
    //
    // DISPLAY surfaces (the summary panel, a session's prompt list/title) must show ONLY the live
    // branch — the chain from the current leaf back to the root. SEARCH/index surfaces deliberately
    // DO NOT use this (the sidecar index + content scan keep indexing EVERY line, so a reverted
    // message stays findable — we just never DISPLAY it).
    //
    // COMPACTION IS CROSSED, NOT A ROOT (HOOKS.md "Compaction"). A /compact (manual or auto) is
    // IN-PLACE: its `system/compact_boundary` line is written with a NULL parentUuid (the
    // post-compaction chain starts there). A parentUuid-only walk therefore stopped at every boundary and
    // orphaned the conversation before it (99.2% of the pre-compaction typed prompts over the 193
    // compacted transcripts on this machine): every compacted session's summary panel, prompt list/title,
    // copied Transcript and Followup lost everything before its last compaction. The walk is an UPWARD
    // search over a multi-edge graph instead: every occurrence's parentUuid (a legacy resume re-appended
    // whole histories; a partial compaction re-links preserved messages), plus, at a compaction root,
    // edges to every preserved message it names (compactMetadata.preservedMessages / preservedSegment),
    // to its logicalParentUuid, and to the leaf written just before it (the marker, or the node that
    // followed the marker) — the last reaches the middle a "summarize from here" compaction folded away.
    // A double-ESC rewind is still honored across all of it: an abandoned branch is an ancestor of none
    // of these, so it stays excluded (the remaining 11.0% off-branch were measured to be 97% genuine
    // rewinds; nothing the old walk kept is dropped). Consumers that want only the CURRENT compaction
    // segment (the summary panel's Messages list) cut at the boundary themselves, in file order.
    //
    // Given a transcript's COMPLETE text, return the set of message `uuid`s on the active branch.
    // Returns EMPTY when the text carries no `leafUuid` marker (a pre-leaf-marker stratum, or a
    // truncated HEAD read whose tail markers are absent) OR when the leaf names a node that isn't
    // present — callers MUST treat an empty set as "no revert info => keep every line" (the legacy,
    // all-messages behavior), and MUST NOT call this on a truncated/head read (an early in-window
    // `last-prompt` marker would name a STALE leaf). Pure; no file IO; cycle-safe.
    std::unordered_set<std::wstring> ActiveBranchUuids(std::wstring_view transcriptText);

    /// <summary>
    /// ActiveBranchUuids' graph, FED LINE BY LINE (UI_THREAD.md §20i, item 6: the incremental summary analysis): every
    /// uuid-bearing line's upward edges, the compaction roots' crossing edges, the last leaf marker and the physical tail.
    /// A growing transcript keeps one, feeds it only its NEW lines, and asks <see cref="ActiveUuids"/> again — the same
    /// answer ActiveBranchUuids gives for the whole text, without reading the file again. ActiveBranchUuids itself is a
    /// fresh graph fed every line of its text, so the two can never disagree.
    /// </summary>
    /// <remarks>
    /// Not thread-safe: one owner at a time (the analysis cache hands a graph to one thread). Every uuid it meets — a node,
    /// an edge's target, a leaf marker — is NUMBERED once (an id, dense from 0); edges and walks use the numbers, so a walk
    /// over a 150,000-node transcript costs integers, not string copies and hashes (the 463 MB transcript's update fell
    /// from ~210 ms). Memory grows with the distinct uuids (~200 bytes each); <see cref="EstimatedBytes"/> reports it for
    /// the cache's budget. Each node remembers the ordinal of the line that first carried its uuid (<see cref="FirstLineOf"/>),
    /// which is how the incremental analysis tells a first occurrence from a re-written copy, and an old line from a new one.
    /// </remarks>
    class BranchGraph
    {
    public:
        /// <summary>The id no uuid has (<see cref="IdOf"/> of a uuid never met).</summary>
        static constexpr uint32_t kNoId = UINT32_MAX;

        /// <summary>Feeds one parsed transcript line (ActiveBranchUuids' pass 1, unchanged): registers its uuid as a node,
        /// adds its parent edge, a compaction root's crossing edges and pre-boundary leaf candidates, and advances the leaf
        /// marker and the tails.</summary>
        /// <param name="obj">The parsed line (a JSON object; anything else is ignored).</param>
        /// <param name="lineOrdinal">The line's ordinal in the file (every non-empty line counts, parsed or not, from 0);
        /// recorded as the uuid's first line at its first sighting.</param>
        /// <exception cref="std::bad_alloc">When a node or an edge cannot be stored.</exception>
        void FeedLine(const json::Value& obj, uint64_t lineOrdinal);

        /// <summary>
        /// The set of message uuids on the active branch of everything fed so far — exactly ActiveBranchUuids over the same
        /// lines: empty when no leaf marker was fed or the leaf names no node (callers then keep every line).
        /// </summary>
        /// <returns>The live branch's uuids (an edge to a uuid that is no node of the file is kept in the set, as before).</returns>
        /// <exception cref="std::bad_alloc">When the set cannot be built.</exception>
        /// <remarks>The compaction roots' pre-boundary edges are resolved here at every call, never stored: whether a
        /// candidate is a KNOWN node depends on everything fed so far, so a later line can change which edge applies.</remarks>
        std::unordered_set<std::wstring> ActiveUuids() const;

        /// <summary>
        /// The same live branch as one mark per uuid id (ActiveUuids' walk without the strings): the incremental analysis
        /// judges each line by <c>marks[IdOf(uuid)]</c> and compares two updates' marks over the earlier nodes. Empty exactly
        /// when ActiveUuids is empty (keep every line); otherwise sized <see cref="IdCount"/>.
        /// </summary>
        /// <returns>The marks, indexed by uuid id.</returns>
        /// <exception cref="std::bad_alloc">When the marks cannot be built.</exception>
        std::vector<bool> ActiveMarks() const;

        /// <summary>The id of <paramref name="uuid"/>.</summary>
        /// <param name="uuid">A uuid.</param>
        /// <returns>Its id, or <see cref="kNoId"/> when the graph never met it.</returns>
        uint32_t IdOf(const std::wstring& uuid) const noexcept;

        /// <summary>The ordinal of the line that first carried <paramref name="uuid"/>.</summary>
        /// <param name="uuid">A message uuid.</param>
        /// <returns>The first line's ordinal, or UINT64_MAX when no fed line carried it.</returns>
        uint64_t FirstLineOf(const std::wstring& uuid) const noexcept;

        /// <summary>The ordinal of the line that first carried the uuid of <paramref name="id"/>.</summary>
        /// <param name="id">A uuid id.</param>
        /// <returns>The first line's ordinal, or UINT64_MAX when no fed line carried it (an edge target or a marker's leaf
        /// that is no node, or an id out of range).</returns>
        uint64_t FirstLineOfId(uint32_t id) const noexcept;

        /// <summary>How many uuids were numbered (nodes, edge targets and leaf markers): the size of the marks.</summary>
        /// <returns>The id count.</returns>
        size_t IdCount() const noexcept { return _entries.size(); }

        /// <summary>How many distinct uuids were fed as nodes (carried by a line).</summary>
        /// <returns>The node count.</returns>
        size_t NodeCount() const noexcept { return _nodeCount; }

        /// <summary>An estimate of the graph's heap use, for the analysis cache's memory budget.</summary>
        /// <returns>Approximate bytes (strings, edges and hash nodes); O(1).</returns>
        size_t EstimatedBytes() const noexcept;

    private:
        /// <summary>One uuid: its upward edges (the union over every occurrence, as ids), the line that first carried it,
        /// and whether a line carried it at all (a node) — an edge target or a marker's leaf may never be.</summary>
        struct Entry
        {
            std::vector<uint32_t> up;
            uint64_t firstLine = UINT64_MAX; // set by FeedLine at the first sighting; UINT64_MAX = carried by no fed line
            bool isNode = false;
        };
        /// <summary>A compaction root's pre-boundary leaf candidates, captured at the root's FIRST occurrence (its
        /// authentic position) and resolved by ActiveUuids against the nodes known then.</summary>
        struct PreBoundaryLeaf
        {
            uint32_t markerLeaf = kNoId; // the leafUuid in force when the boundary was written
            uint32_t tailBefore = kNoId; // the last NON-sidechain node before it (an inlined subagent chain is not the conversation)
            bool nodeAfterMarker{ false }; // a node followed that marker => the tail continues the marker's branch
        };
        /// <summary>The id of a non-empty uuid, numbering it at its first meeting.</summary>
        /// <exception cref="std::bad_alloc">When the uuid cannot be stored.</exception>
        uint32_t _Intern(const std::wstring& uuid);
        /// <summary>Adds an upward edge from a node to a uuid (none for an empty target or a self-reference; a repeated edge
        /// is kept once).</summary>
        /// <exception cref="std::bad_alloc">When the edge cannot be stored.</exception>
        void _AddEdge(uint32_t node, const std::wstring& target);
        /// <summary>The walk behind ActiveUuids and ActiveMarks: marks every id reachable upward from the anchor (the leaf,
        /// or the physical tail when it descends from the leaf). Empty when the leaf is missing or names no node.</summary>
        /// <exception cref="std::bad_alloc">When the marks cannot be built.</exception>
        std::vector<bool> _Walk() const;

        std::unordered_map<std::wstring, uint32_t> _ids; // every uuid met -> its id
        std::vector<const std::wstring*> _uuidOf; // id -> its uuid (the key in _ids: stable, the map never erases)
        std::vector<Entry> _entries; // id -> its edges and first line
        std::vector<std::pair<uint32_t, PreBoundaryLeaf>> _preBoundaryOf; // compaction roots, in the order first seen
        uint32_t _leaf = kNoId; // the last leafUuid marker (file order => the authoritative current leaf)
        uint32_t _tail = kNoId; // the last uuid-bearing line (the physical tip)
        uint32_t _mainTail = kNoId; // the last NON-sidechain uuid-bearing line (the pre-boundary tail candidate)
        bool _nodeAfterMarker{ false }; // a uuid line appeared AFTER the last leafUuid marker
        size_t _nodeCount{ 0 }; // entries carried by a line
        size_t _edgeCount{ 0 }; // edges stored (EstimatedBytes)
        size_t _uuidChars{ 0 }; // characters held in the uuid keys (EstimatedBytes)
    };

    // Classify EVERY line of a transcript's COMPLETE text into per-message facts, AND stamp each
    // message's `onActiveBranch` ("IsActiveLeaf") from the current leaf chain (ActiveBranchUuids). The
    // reusable per-message view carrying the active/reverted status: DISPLAY consumers keep only
    // onActiveBranch==true; SEARCH keeps all. uuid-less state/marker lines stay onActiveBranch==true.
    // Pass `markActiveBranch=false` when `transcriptText` is a PARTIAL / HEAD read (the tail leaf marker
    // is absent and any in-window marker would name a STALE leaf) — then NOTHING is marked inactive
    // (keep-all). maxUserTextChars / maxAgentTextChars cap the extracted bodies (0 == don't extract that
    // body), per ClassifyTranscriptLine. Pure; no file IO.
    std::vector<TranscriptLineFacts> ClassifyTranscriptLines(std::wstring_view transcriptText, size_t maxUserTextChars = 0, size_t maxAgentTextChars = 0, bool markActiveBranch = true);

    // ===== streaming scan + stats (the incremental-index primitives) =========================

    // Stream the file's COMPLETE lines from byte offset `fromOffset`, invoking `sink` per line's
    // facts, bounded memory (chunked reads; a partial trailing line is left for the next call —
    // the SessionScanner tail-cursor pattern, which is exactly what makes the page's per-session
    // index INCREMENTAL: re-call from the cached offset after an append). Returns the new offset
    // (>= fromOffset; == file size when fully consumed), or -1 when the file can't be opened.
    // Shares read/write/delete so a live claude is never blocked.
    using TranscriptLineSink = std::function<void(const TranscriptLineFacts&)>;
    int64_t ScanTranscript(const std::wstring& path, int64_t fromOffset, size_t maxUserTextChars, size_t maxAgentTextChars, const TranscriptLineSink& sink);

    // Accumulated per-session stats — ONE struct that doubles as the resume cursor: feed the
    // same instance back after an append and only the suffix past `parsedBytes` is read. A size
    // SHRINK means the file was replaced — the accumulate resets the struct and rebuilds from 0
    // automatically. All time/activity fields derive from the LINES, never file mtime.
    struct TranscriptStats
    {
        bool found{}; // the file existed and was readable on the last accumulate
        int64_t parsedBytes{}; // resume cursor: bytes of COMPLETE lines consumed so far
        int64_t firstTimestampMs{}; // first timestamped line (created — but a FORK's is copied; prefer birth, see quick facts)
        int64_t lastTimestampMs{}; // last non-sidechain user/assistant timestamp == the REAL last activity
        int userPrompts{}; // REAL human prompts (noise/meta/sidechain filtered)
        int assistantLines{}; // assistant lines (NOT turns — one turn can span several lines)
        int toolUses{}; // total assistant tool_use blocks
        int64_t contextTokens{}; // context occupancy: the NEWEST assistant line's message.usage sum (≈ tokens in the session right now); 0 until an assistant turn carries a usage block — the same value the Triage-Board card shows as "ctx N"
        std::wstring customTitle; // last custom-title (newer retitles win)
        std::wstring aiTitle; // last ai-title
        std::wstring summary; // last legacy summary
        std::wstring firstUserPrompt; // the title fallback (first REAL prompt, display-collapsed)
        std::wstring forkedFromId; // non-empty => this file is a fork copy of that session
        std::wstring cwd; // first cwd seen on a line (the REAL dir; the folder name is lossy)
        std::wstring gitBranch; // first gitBranch seen
        // Deduped union of every tool-touched path (TranscriptLineFacts::toolPaths), capped at
        // kMaxPathsAccessed — the 📁/📄 search scopes' haystack (dirs derive from these + cwd).
        std::vector<std::wstring> pathsAccessed;
    };

    inline constexpr size_t kMaxPathsAccessed = 512;

    // Agentmaster (HOOKS.md "Compaction"): the SEMANTICS version of a sidecar's `ctxTokens`, stored as
    // the sidecar's `ctxv` key. 1 (or absent) == the value predates compact-boundary awareness: a session
    // compacted AFTER its last assistant line still carries the PRE-compaction size (the stale "Ctx"
    // column). 2 == the fold also applies a compact_boundary's postTokens. A sidecar below this version
    // (with assistant lines, i.e. a real value to correct) is rebuilt ONCE from offset 0 — the same
    // one-time, in-window-only cost the original ctxTokens backfill paid — and rewritten at this version,
    // so it never re-triggers. Bump it whenever the ctxTokens derivation changes again.
    inline constexpr int64_t kSidecarCtxVersion = 2;

    // One incremental accumulate: scan [stats.parsedBytes, EOF) and fold into `stats`. Returns
    // false (stats.found=false) when the file is gone — the sweep deletes mid-listing; callers
    // drop the row. The display title is PickDisplayTitle(customTitle, aiTitle, summary,
    // firstUserPrompt).
    bool AccumulateTranscriptStats(const std::wstring& path, TranscriptStats& stats);

    // ===== absolute-path mining from free text (tool commands) ===============================
    // Find absolute Windows paths INSIDE a text (a Bash tool's `command` string): a drive form
    // ("K:\x\y", forward slashes tolerated) or a UNC form ("\\server\share\x"), each requiring at
    // least one child segment below its root (a bare "K:\" / share root carries no signal). The
    // canonical tool fields (file_path/notebook_path/path) never carry the paths a shell command
    // touches — `cd`, `cat`, compiler/git arguments — so this is what lets those feed
    // TranscriptLineFacts::toolPaths (the 📁/📄 search scopes + the inferred-workdir vote).
    // Whitespace rule ("1 whitespace support in folder names"): a QUOTED path ("..." / '...')
    // consumes freely to its closing quote — spaces anywhere, leaf included. An UNQUOTED path may
    // contain a SINGLE interior space per segment, and only in a NON-LEAF segment — the space is
    // accepted only when a later path separator confirms it ("C:\Program Files (x86)\App\x.exe")
    // — so prose after a path ("cat K:\a\x.txt and then ...") is never swallowed into the match
    // (an unquoted leaf-with-space truncates at the space; its PARENT — what the inference votes
    // with — is still exact). Two consecutive spaces always terminate. Prose punctuation
    // terminates (`, ; : = & < > | * ?` + quotes; `:` only past the drive colon — so "K:\a\f.cs:12"
    // line refs stop clean); trailing sentence punctuation and unbalanced `)`/`]` are trimmed
    // (parenthesized folder names like "(x86)" survive). Matches are deduped case-insensitively,
    // each ≤512 chars, at most `maxPaths` returned, drive/UNC starts only at a non-alphanumeric
    // boundary (never mid-word). POSIX-style absolute paths ("/k/source/x") are deliberately NOT
    // mined — no drive/share marker to anchor on. Pure.
    std::vector<std::wstring> ExtractPathsFromText(std::wstring_view text, size_t maxPaths);

    // ===== inferred working directory (tab color modes) ======================================
    // Infer the directory a session ACTUALLY works in from its tool-touched paths — the files it
    // read / edited / created, the dirs it searched, AND the absolute paths its shell commands
    // named (ExtractPathsFromText above): TranscriptStats::pathsAccessed, already a deduped
    // per-file set (so one file edited 50 times votes once).
    //
    // THE RANKING ("ranked and picked by the most reoccurring occurrence"). Every path votes for
    // its whole ancestor DIRECTORY chain (its leaf excluded — tool paths are mostly files), and
    // belongs to exactly one WORK CLUSTER: its enclosing git ROOT (when `gitRootOf` is provided)
    // or, outside any repo, its TOP-LEVEL directory below the drive/UNC-share root. Clusters are
    // disjoint (each path counts in exactly one), so ranking them by occurrence count is
    // well-defined — the monotone ancestor counts that make raw per-directory ranking degenerate
    // (a base always holds >= its child, so "most occurrences" alone would always answer the
    // shallowest dir) don't apply across clusters. The pick:
    //   1. The STRICT top-ranked cluster wins — plurality, no majority needed (40/35/25 across
    //      three repos picks the 40). A tie for the top has no single "most common" answer =>
    //      `fallbackDir` (the launch cwd).
    //   2. A GIT cluster answers its repo root AS-IS (never deeper — the repo is ONE working
    //      area, so an in-repo session infers the repo == normally its launch cwd, keeping the
    //      Inferred mode's colors in step with shared-per-directory).
    //   3. A NON-git cluster answers by LOCAL-MAJORITY DESCENT — from the cluster's top dir,
    //      step into a child only while that child holds the STRICT majority (>50%) of ITS
    //      PARENT's paths, and answer where the descent stops. This is the base-vs-path
    //      prioritization by occurrence: the BASE keeps the pick unless one child genuinely
    //      concentrates it (a 60/40 sibling split stays on the shared base; a stray one-off read
    //      can never drag the pick toward the drive root the way a longest-common-prefix would;
    //      sibling counts are disjoint, so a majority child is the unique max — tied children
    //      never descend).
    // Drive/UNC roots never vote or win; relative / rootless paths are ignored; paths are
    // separator-normalized and compared by NormDirKey (case-insensitive on Windows, Rule #8);
    // returned spellings are first-seen originals. No usable paths or a tied top => fallbackDir.
    // (The old strict-majority-of-total rule is SUBSUMED: a global-majority dir's cluster is
    // necessarily the strict top, and the descent reproduces the deep pick exactly when the
    // concentration is real.) Pure.
    //
    // `gitRootOf` — the "Use .git folder to infer" arm (AppSettings::inferGitRoot, default ON):
    // maps a DIRECTORY to its enclosing git ROOT (the nearest ancestor holding a `.git` entry —
    // dir or worktree/submodule FILE; empty = not in a repo). Each voting path's PARENT dir
    // resolves through it; nested repos (a worktree under the main checkout) land on the NEAREST
    // root, so worktree work keys the worktree, not the outer repo. A resolver result that is a
    // bare drive/share root is ignored (that path clusters by its top-level dir instead). The
    // resolver is injected so this stays PURE (the real caller wraps FindGitRootForDir,
    // memoized); {} == cluster every path by its top-level dir.
    std::wstring InferWorkingDirectory(const std::vector<std::wstring>& paths,
                                       const std::wstring& fallbackDir,
                                       const std::function<std::wstring(const std::wstring&)>& gitRootOf = {});

    // The REAL git-root resolver behind InferWorkingDirectory's `gitRootOf` (filesystem-touching —
    // inject it, don't call it from pure code): walk UP from `dir` to the nearest ancestor
    // containing a `.git` entry — a directory (a normal checkout) OR a file (a worktree /
    // submodule, e.g. this repo's `.claude\worktrees\<x>\.git`) — and return that ancestor.
    // Stops ABOVE the drive/UNC-share root (a root-level repo could never win the vote anyway, so
    // it is never probed/returned); relative / rootless input => empty. One GetFileAttributesW
    // per ancestor level — callers batch-memoize per NormDirKey (the inferred-color scan does).
    std::wstring FindGitRootForDir(const std::wstring& dir);

    // Drop every path that lives under any of `roots` (filesystem-aware: case-insensitive,
    // separator-normalized, SEGMENT-boundary matched — "C:\Temp" never swallows
    // "C:\Temperature\x"; a path equal to a root is dropped too). In-place; empty roots = no-op.
    // The inference-vote NOISE filter: a Claude session scratches under the machine temp
    // constantly (scripts, outputs, its per-session scratchpad dir), and those writes are
    // tool-touched paths like any other — a proven live failure had a session whose ONLY
    // captured path was one scratchpad `pr-body.md`, a 1/1 "majority" that inferred the
    // scratchpad dir (no git root above temp, so the git snap couldn't save it) and recolored
    // the tab off its repo. Temp is scratch BY DEFINITION, never a working directory, so the
    // inferred-color scan excludes it from the vote — the corpus that remains (possibly empty →
    // the honest cwd fallback) is what the session actually works ON. Applied ONLY at inference
    // time: the sidecar keeps the full set, so the Sessions 📁/📄 search scopes still match temp
    // paths. Pure.
    void ExcludePathsUnderRoots(std::vector<std::wstring>& paths, const std::vector<std::wstring>& roots);

    // The machine's transient scratch roots for ExcludePathsUnderRoots (Win32, not pure): the
    // effective user temp dir (GetTempPathW — resolves TMP > TEMP > USERPROFILE; long-formed via
    // GetLongPathNameW so an 8.3 "RUNNER~1" spelling still prefix-matches the long paths
    // transcripts carry) plus the system "<windir>\Temp". Best-effort — a lookup that fails just
    // contributes nothing.
    std::vector<std::wstring> CollectMachineTempRoots();

    // ===== cheap row facts: head + growing-tail windows, never a full read ===================

    // The browse-row essentials, extracted without reading the body: `created` from the FIRST
    // timestamped line (head window, grown when a giant first line — e.g. a file-history-snapshot
    // — overflows it), EXCEPT a fork (forkedFrom in the head), whose copied timestamps lie —
    // there `fileBirthMs` (the enumerated TranscriptRef::birthMs) is the truth; `lastActivity`
    // from the LAST non-sidechain user/assistant timestamped line (tail window, grown ×4 past
    // >1 MiB single lines, capped — 0 when the transcript has no timestamped message at all,
    // e.g. a never-prompted prefix-only file; callers fall back to birth/mtime).
    struct TranscriptQuickFacts
    {
        bool found{};
        int64_t createdMs{}; // first line timestamp; forks: fileBirthMs; 0 when nothing timestamped
        int64_t lastActivityMs{}; // last user/assistant timestamp; 0 when none
        bool fork{}; // forkedFrom seen in the head
        std::wstring forkedFromId; // the fork's parent session id (group rows under the root)
        std::wstring cwd; // from the head window (the REAL dir for grouping; PathEq it)
    };
    TranscriptQuickFacts ReadTranscriptQuickFacts(const std::wstring& path, int64_t fileBirthMs);

    // ===== live-session presence (`~/.claude/sessions/<pid>.json`) ===========================
    // Claude Code's own heartbeat presence files: pid ↔ sessionId ↔ cwd plus a self-reported
    // `status` (busy | idle | waiting | shell) and `updatedAt`. RAW reads — stale files linger
    // after crashes, so the OBSERVER validates each row against its process snapshot (pid alive
    // AND still a claude.exe) before publishing. Separation contract (SESSIONS.md §7-Q5): the
    // STORE owns every claude-session domain read; everything live/changing is surfaced to the
    // app through the Fleet Observer's published tables, never read ad-hoc by the UI.
    struct SessionPresenceRow
    {
        uint32_t pid{};
        std::wstring sessionId;
        std::wstring cwd;
        std::wstring status; // busy | idle | waiting | shell (claude's own heartbeat state)
        std::wstring version; // claude version that wrote the file
        int64_t startedAtMs{};
        int64_t updatedAtMs{};
        // Agentmaster: the BLOCKED-ON-USER detail + the exact transition instant. claude rewrites
        // this file ON EVERY STATUS CHANGE (measured: mtime == statusUpdatedAt to the millisecond),
        // so the pair is effectively a status-transition log, not a sampled heartbeat.
        //   waitingFor      — present only while status=="waiting"; e.g. "input needed" for a pending
        //                     AskUserQuestion. claude's OWN first-class "I am blocked on the user"
        //                     declaration — earlier AND more reliable than either the Notification
        //                     hook (measured 6.4s later, and droppable — forwarder-errors.log) or the
        //                     transcript (measured: a pending AskUserQuestion tool_use line can go
        //                     10+ minutes unflushed, so recon-block never sees it).
        //   statusUpdatedAt — ms epoch of the last status transition (0 when absent).
        std::wstring waitingFor;
        int64_t statusUpdatedAtMs{};
        // Agentmaster: the claude PROCESS's creation time (Unix ms), decoded from the file's `procStart`
        // — claude >= 2.1.2xx writes the raw Windows FILETIME of its own process as a DECIMAL STRING
        // (e.g. "134347853746656012"), which is EXACTLY the creation time GetProcessTimes reports
        // (measured over every live row: identical to the tick). Decoded with the SAME truncating
        // conversion ProcessStartUnixMs uses, so the same instant compares EQUAL. It is the exact
        // PID-reuse guard (PresenceRowMatchesProcess): unlike startedAt — stamped 0.65-1.5 s AFTER
        // creation, so it can only be matched within a window — it identifies THE process. 0 when absent
        // (an older claude, POSIX) or unparseable, which falls back to the startedAt window.
        int64_t procStartUnixMs{};
        // Agentmaster (OBSERVER.md §21 — Claude Code BACKGROUND SESSIONS, written by claude >= 2.1.3xx; "" / false on an older
        // claude, which every reader treats as "an ordinary interactive session"):
        //   kind        — "interactive" (a terminal's own claude), "bg" (a session Claude Code's daemon hosts, with no terminal
        //                 of the user's around it: kPresenceKindBackground), "daemon" / "daemon-worker" (run no conversation).
        //   jobId       — a "bg" row's short job id (`claude attach <jobId>` opens it; the first 8 hex digits of its session id).
        //   parkedJobId — an interactive row's job that the window MOVED its conversation into (`/fork` with the fleet on,
        //                 `/bg`): Claude Code's "session X, moved to the background from this window". While it is set, the
        //                 window shows that job and its own sessionId is the conversation it left (it runs no more turns).
        //   name        — Claude Code's name for the session (a background session's card title; an interactive row's is
        //                 usually a derived "<folder>-<n>" that Agentmaster ignores).
        //   spare       — a pre-started "bg" process waiting for a job ("bornSpare"): no conversation yet, and its sessionId is a
        //                 placeholder that never gets a transcript. Claude Code clears it once the process starts working.
        std::wstring kind;
        std::wstring jobId;
        std::wstring parkedJobId;
        std::wstring name;
        bool spare{};
    };

    // PID-reuse tolerances for trusting a presence row as THIS process's (PresenceRowMatchesProcess).
    // procStart is the same FILETIME truncated the same way, so the tolerance only absorbs a rounding
    // edge; the startedAt window is the legacy rule (claude writes startedAt after its own init — 0.65-
    // 1.5 s measured — so a small early skew for clock granularity and a generous late bound for a slow
    // start under load).
    inline constexpr int64_t kPresenceProcStartToleranceMs = 1;
    inline constexpr int64_t kPresenceStartedAtEarlySkewMs = 5000;
    inline constexpr int64_t kPresenceStartedAtLateSkewMs = 60000;

    // Decode a presence `procStart` (a Windows FILETIME — 100 ns ticks since 1601 — as a decimal string)
    // to Unix ms, truncating exactly like FileTimeToUnixMs. 0 for an empty / non-digit / overflowing /
    // pre-1970 value — never a guess, since a wrong value would REJECT a correct row. Pure + total.
    int64_t PresenceProcStartToUnixMs(std::wstring_view procStart) noexcept;

    // Is presence row `r` the heartbeat of the live process created at `procStartUnixMs`? Every consumer
    // must ask this before trusting a row: a crashed claude's `<pid>.json` lingers, and Windows recycles
    // PIDs, so "pid alive and a claude.exe" alone can pair a NEW claude with a DEAD one's conversation
    // (mis-binding a tab, or painting the dead session with the stale file's status). Exact when both
    // sides know the creation time (|r.procStartUnixMs - procStartUnixMs| <= kPresenceProcStartToleranceMs);
    // else the legacy startedAt window [start - 5 s, start + 60 s] (a row with no startedAt fails it,
    // as it always did). An UNKNOWN process start (0 — the PEB/handle query was denied) accepts: nothing
    // to compare, and the caller already proved the pid is a live claude.exe. Pure.
    bool PresenceRowMatchesProcess(const SessionPresenceRow& r, int64_t procStartUnixMs) noexcept;

    std::vector<SessionPresenceRow> ReadSessionPresenceIn(std::wstring_view sessionsDir);
    // Against the live `<claude home>/sessions` (the sibling of ClaudeProjectsDir()).
    std::vector<SessionPresenceRow> ReadSessionPresence();

    // ONE heartbeat by its pid — `<sessionsDir>\<pid>.json`, parsed exactly as ReadSessionPresenceIn parses each
    // file. For a caller that already KNOWS the claude's pid and must poll it fast: the fork stop watch
    // (HOOKS.md "Interrupted turns") reads its fork's heartbeat every 100 ms for a few seconds, where a whole-
    // directory read would open every live session's file each time. The row is RAW like every presence row:
    // the caller still checks PresenceRowMatchesProcess against the process it got the pid from.
    //   sessionsDir — the presence directory.
    //   pid         — the claude process id.
    //   out         — receives the row when the file exists and parses (its pid and sessionId non-empty).
    // Returns true when `out` was filled. Throws std::bad_alloc only.
    bool ReadSessionPresenceForPidIn(std::wstring_view sessionsDir, uint32_t pid, SessionPresenceRow& out);
    // Against the live `<claude home>/sessions`.
    bool ReadSessionPresenceForPid(uint32_t pid, SessionPresenceRow& out);

    // ===== the per-session sidecar index (`~/.agentmaster/sessions-index/<sid>.json`) ========
    // The Sessions page's cache (SESSIONS.md §6.2): one sidecar per session holding the
    // accumulated TranscriptStats + the (sizeBytes, mtimeMs) invalidation key. Load-or-refresh:
    // key matches => parse the small sidecar only (no transcript IO); size grew => RESUME the
    // accumulate from the stored parsedBytes (only the appended suffix is read) and rewrite;
    // shrink => stats auto-rebuild. The fast search phase greps these sidecars + history.jsonl;
    // only the slow phase touches transcripts.
    struct SessionIndexEntry
    {
        bool valid{}; // the transcript existed and the entry is current
        std::wstring sessionId;
        std::wstring path; // transcript path at index time (key the CACHE by sid — /cd relocates files)
        int64_t sizeBytes{};
        int64_t mtimeMs{};
        int64_t birthMs{};
        TranscriptStats stats;
        // Runtime overlay — NOT persisted to the sidecar (the load/store above is explicit
        // field-by-field, so this stays empty across them). The Sessions page sets it, after a
        // gather, to the REAL tab title of a session OPEN in an Agentmaster window (the registry
        // title — Rule #11). SearchIndexFast folds it into the title haystack under
        // SessionQuery::scopeTitle, so a renamed open session is findable by the name shown. Empty
        // for on-disk / archived sessions (their title precedence already lives in `stats`).
        std::wstring liveTitle;
    };
    SessionIndexEntry LoadOrRefreshSessionIndexIn(const std::wstring& indexDir, const TranscriptRef& ref);
    // Against the live index dir (<AgentmasterStateDir>\sessions-index, created on demand).
    SessionIndexEntry LoadOrRefreshSessionIndex(const TranscriptRef& ref);

}
