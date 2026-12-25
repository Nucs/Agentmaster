# Agentmaster — Sessions Browser (the "Sessions" page) + the `~/.claude` storage map

> **Status: IMPLEMENTED (engine + UI; pending deploy).** The store API (`TranscriptStore`), the
> two-phase search (`SessionSearch`), the presence→observer integration, and the page itself
> (`TerminalPage.AgentSessionsPage.cpp`, the "Sessions" toolbar button after Archived) are
> built, lib-compiled green, and engine-tested (926 harness checks). §7 records the user's
> decisions. Two things in one doc: **(1)** the feature spec for a
> global **Sessions browser** — a full-window page behind a new **"Sessions"** toolbar button,
> right after **Archived**, listing *every* Claude Code session on the machine in a selectable
> time window with full-text search; **(2)** the map it stands on — how Claude Code stores
> sessions inside the global `~/.claude` folder and **every relationship between the session
> files**, researched online (official docs + community parsers) and **verified against this
> machine's live corpus** (Claude Code **2.1.170**; 2,635 top-level `.jsonl` = **1,817 uuid
> session transcripts + 818 legacy `agent-*` files**, 169 project dirs, 4.2 GB; 499 sessions in
> the 92-day window; spot-checks re-run independently).
> Companions: [`STATE.md`](./STATE.md) (the state-bearing JSONL subset) · [`OBSERVER.md`](./OBSERVER.md) ·
> [`DESIGN.md`](./DESIGN.md) · [`HOOKS.md`](./HOOKS.md).

---

## 1. The feature (spec)

- **Toolbar:** Launch · Reopen · `⚙` · Pause Prompt Queue Runner · Archived · **Sessions** *(new — right
  after Archived)*.
- **Page shell:** duplicate the Archive page structure (`_BuildArchivePageShell` /
  `_ShowArchivePage` — full-window, mounted over `TerminalPage`'s Root content rows, ← Back to
  dismiss, **every pointer handler defers its visual-tree mutation** — the XAML-Islands hit-test
  AV class), with a **search bar at the top** replacing the Archive page's filter box.
- **Content:** all Claude Code sessions on this machine whose **last activity** falls inside the
  selected window (default **1 month**) — not just Agentmaster-managed ones: everything under
  `~/.claude/projects/`.
- **Search bar:** `[ search for sessions ] (👤) (🤖) (📁) (📄) (F) [1 month] (↻)`
  - **`↻` Refresh** (`_sessRefreshBtn`, rightmost) re-runs the gather pass — re-enumerate the
    window's transcripts + load-or-refresh every sidecar index — so a session created (or grown)
    since the page opened shows up and its new content folds into the search index. Same pass as
    opening the page; the `_sessionsIndexing` flag dedupes an in-flight gather, so a double-click
    is safe.
  - All five toggles are **toggle buttons** (click = select/deselect, visible selected state):
    - `👤` selected ⇒ the search also scans **user messages** (typed prompts).
    - `🤖` selected ⇒ the search also scans **agent + tools** (everything *but* user messages:
      assistant text/thinking, tool inputs/results, system content).
    - `📁` ⇒ match **directories accessed** (tool-call paths' directory parts + the cwd).
    - `📄` ⇒ match **files accessed** (tool-call paths' leaves).
    - **Directory matching is slash-INSENSITIVE** — for the cwd + `📁` dir-parts, `/` and `\` are
      equivalent (`MatchesPathQuery` folds both sides to `/`), so a `src/foo` query finds a Windows
      `src\foo` cwd and vice versa. A separator-free term is unaffected (defers to `MatchesQueryText`,
      allocation-free); `📄` leaves never hold a separator so stay a plain match.
    - `(F)` ⇒ **fuzzy** (query characters in order, gaps allowed — identical semantics in rg
      and the in-process matcher).
  - **Defaults:** `📁` + `📄` start **ON** — they ride the FAST phase only (in-memory match
    over the sidecar index's `pathsAccessed`; no rg, no transcript IO — effectively free), so
    path queries work out of the box. `👤` also starts **ON** — it enables the SLOW
    rg-prefiltered transcript content scan for your own typed prompts, so a search reads the
    conversations by default (slower than the path scopes; results arrive as found). `🤖` starts
    **OFF** — the heaviest scope: agent/tool text raw-matches almost any query, so the file
    prefilter passes most of the window. `(F)`
    starts **OFF** (a semantics toggle — subsequence matches are noisy as a default and its
    `.*?` patterns inflate the slow phase's candidate set).
  - **Query grammar** (`ParseSessionQuery`, `SessionSearch.h`): the text splits into
    whitespace-separated terms that **AND-match** — every term must hit, each may hit a
    *different* field (the Archive page's token semantics). `"quoted phrase"` = ONE **exact**
    contiguous term (spaces kept; `(F)` never applies inside quotes; an unterminated quote runs
    to the end; empty `""` is dropped). A bare **whole session-id GUID** token (8-4-4-4-12 hex,
    `{braces}` tolerated) also matches the session's **identity** — its id *and* its
    fork-parent id — so an id pasted from `hooks.log` / the detail pane finds that session plus
    its forks; it still matches as literal text too (additive), quoting it makes it pure text,
    and it is never fuzzied (a 36-char hex subsequence would match almost anything). In the
    content phases a guid term **scopes** hits to that session (satisfied by the line's/file's
    own session id); a guid-only query is answered by the fast phase's identity match alone.
  - `[1 month]` — the window selector: **hover** opens a From/To **range popup** (text boxes
    with placeholder dates — answer Q4); **click** cycles
    `1 day → 3 days → 7 days → 14 days → 1 month → 3 months → (wrap)`.
- **Caching:** per-session search/index cache; **invalidated when the session's last-active
  changes** (mechanically: the `(size, mtime)` pair — see §6.2).
- **Opened sessions get more:** a session that is currently OPEN in this app (live in the
  registry) renders enriched — its **per-working-dir tab color** chip, the live **state glyph**,
  and Jump-to-tab; see §6.6 for the full row-affordance matrix.
- **The detail pane's summary box** (`_LoadSessionsSummary`, the engine's `RenderSessionSummaryBox` with `full = true`)
  lists the session's messages **newest first** since 2026-11-28 (NOT BUILT yet; the owner's "everywhere"): the latest
  message is the first numbered line, the numbers count down to 1 and each keeps its time-order number — the order of
  every summary (`kSummaryListOrder`, TAB_OVERLAY.md §13e *Newest first*). The box lists the part after the last
  `/compact`, as before.
- **Edit title (rename in place):** a row's **right-click → "Edit Title"** OR a **"slow double-click"**
  (re-clicking the already-selected row — the Windows-Explorer rename gesture, disambiguated from a fast
  double-click by an OS-`GetDoubleClickTime` timer that a `DoubleTapped`=resume disarms) swaps the row's
  Title cell for an in-place `TextBox` (`_BeginSessionsRename` — a `ContentDialog` text box gets no
  keypresses under XAML Islands, so editing is inline, the Manager's Explorer-tree rename idiom). Commit
  on **Enter** / focus-loss, cancel on **Escape** (both deferred so the re-render can't tear the box out
  mid-keystroke; a blank edit keeps the old title — a title never goes empty, Rule #11). The new title is
  **persisted durably** (`_PersistEditedSessionTitle`): a session **known to the registry** (open OR
  archived) routes through the live rename (`_RenameClaudeSession` → registry + the WT tab if open + the
  Engine observer mirrors it to the **SessionStore** `title` key AND `sessions.json` — Rule #11, the title
  is ONE value); a **pure on-disk** session (never managed) writes the SessionStore directly
  (`SetStoredSessionTitle`) — exactly the overlay the browser reads for closed/historical rows
  (`LoadAllStoredSessionTitles`). Either way the edit reflects instantly into the in-memory rows + search
  index (no re-gather) and survives across windows/runs.
- **Rename Automatically** (2026-12-24, NOT BUILT; AI_TITLES.md §13): right below Edit Title in the row's menu — the AI writes the
  session's title from its conversation, for every row, a session Agentmaster never opened included
  (`_RenameSessionAutomatically` with the row's title and folders, `AiRetitleOnDisk`; its new title goes to the SessionStore like an
  edited one). The row's title pulses meanwhile (`_SessionsNoteRetitle`; the title's Border carries the mark `am-title`, and a
  render that lists the session starts the pulse again), then the table is redrawn as after an edit; a page hidden behind a tab is
  redrawn when it returns (`_sessionsTitlesDirty`). The line is gray while one is on its way.
- **Hide from list:** a row's **right-click → "Hide from list"** drops that session from the
  browser (`_HideSessionFromList`), persisted in `AppSettings.hiddenSessionIds` via a freshest-disk
  read-modify-write (the splitter/`treeSort` pattern), so it survives restarts. The render filters
  the set out at its single chokepoint (`_RenderSessionsTable` — covers both the empty-query and
  search paths) and the count shows `· N hidden`. It is a pure **browse-list preference** — the
  transcript on disk is never touched and nothing else (registry / Triage Board / Archive) reads the
  list. **Resettable** from the Settings cog's **"Reset hidden sessions"** button (`_ResetHiddenSessions`
  via `SetResetHiddenSessionsHandler`), which clears the set and re-shows every hidden session. The
  cog FORM never edits the list, so the cog's Save preserves it from freshest disk (no regression).
- **Filter ▸ (row right-click):** a **`Filter`** submenu on every row narrows the list to sessions
  **like the clicked ("anchor") row** in one dimension — **By Same Directory** (filesystem-aware,
  `NormDirKey` — Rule #8), **By Same Branch** (exact, shown only when the row has a branch), **By Same
  Day / Week / Month** (the row's **created** time bucketed in **local** time — DST-safe `[start, end)`
  via `SessLocalBucket`; week is Monday-start), and **By Fork Family** (the anchor's connected
  fork-graph component — its forks + fork-parent — shown only when the row has lineage). Each is a
  `_SessionsRowFilterKind` facet of `_sessionsRowFilter`; facets **stack across dimensions as AND**
  (dir AND branch AND time AND family), the time dimension holds **one granularity at a time** (picking
  Week replaces Day), and a facet the anchor row already matches reads **✓** and toggles **OFF** on
  re-click (`_SessionsRowFilterMatchesAnchor` drives both the ✓ and the toggle direction). It is
  applied at the SAME render chokepoint as Hide/Open/search (`_SessionsRowPassesRowFilter` in
  `_RenderSessionsTable`), so it composes (**AND**) with the search text **and** the scope/Open/Hidden
  toggles. A **`✕ filter: …`** chip beside the search box shows the active facets and clears them all
  on click (the submenu also carries **Clear filters**); the count line notes `· filtered`. Like the
  hidden set it is a pure **browse-list preference** — nothing is persisted and the transcript on disk
  is never touched (it resets on app restart, unlike `hiddenSessionIds`).
- **`📂 Folders ▾` (the folder filter, §10):** a dropdown in the filters row listing the folders the
  listed sessions worked in — each session's launch folder **and** its inferred folder — split
  **50% / 50%** into **RECENT** over **MOST USED**, with a find box. The picked folders combine with
  **OR**; the folder filter as a whole ANDs with everything above and reads in the `✕ filter` chip.

### 1a. Resolved behaviors (proposals — confirm before build)

- **Both toggles OFF** ⇒ the search matches **title + working directory only** (cheap, no
  content scan). Both ON ⇒ union of the two scopes.
- The **date window filters by last-activity**, not creation.
- **Forks are grouped under their root** conversation (`forkedFrom` lineage — exactly what
  claude's own `/resume` picker does), so a `(Branch)` copy doesn't read as a distinct session.
- Search results **filter rows** (per-session hit), with the hit count as a row adornment;
  per-message hit navigation is a later increment (§7-Q3).

---

## 2. The `~/.claude` directory map (verified)

`~/.claude` == `%USERPROFILE%\.claude`; `CLAUDE_CONFIG_DIR` relocates everything. "Swept" =
deleted by the startup sweep when older than **`cleanupPeriodDays`** (default **30**, min 1;
this machine: 2555 ≈ 7 years ⇒ nothing pruned). User-added entries (skills, commands, hooks, …) omitted.

| Entry | Purpose | Keyed by | Swept |
| --- | --- | --- | --- |
| `projects/<enc-cwd>/<sid>.jsonl` | **The session transcript** (append-only JSONL) | encoded start-cwd + session UUID | yes |
| `projects/<enc-cwd>/<sid>/subagents/agent-<aid>.jsonl` + `.meta.json` | Task-tool **subagent** transcripts + metadata (`{agentType, description, name, toolUseId}`) | parent sid + agentId | with parent |
| `projects/<enc-cwd>/<sid>/tool-results/<toolu_id\|rand>.txt` | **Large tool outputs** spilled out of the transcript | tool_use id | yes |
| `projects/<enc-cwd>/memory/` | Auto-memory notes — **not a session** | project | no |
| `projects/<enc-cwd>/agent-<7hex>.jsonl` | **Legacy** (≤ ~2.0.x) subagent files at top level (818 here); lines carry the parent sid | short agentId | yes |
| `history.jsonl` | **Every typed prompt**, globally: `{display, pastedContents, project, sessionId, timestamp}` — up-arrow recall | — (append) | **no** |
| `sessions/<pid>.json` | **Live-session presence**: `{pid, sessionId, cwd, startedAt, procStart, version, kind, entrypoint, status: busy\|idle\|waiting\|shell, waitingFor, updatedAt, statusUpdatedAt, messagingSocketPath, name, …}` — rewritten on every status transition; `sessionId` FOLLOWS `/clear`/`/resume` (a `/compact` keeps it), while `startedAt` + `procStart` (the process FILETIME, a decimal string — the exact PID-reuse guard, OBSERVER.md §8b) are written once at registration; stale after crashes | OS pid | undocumented |
| `file-history/<sid>/<hash>@v<N>` | Pre-edit checkpoint snapshots (`/rewind`) | sid | yes |
| `tasks/<sid>/<n>.json` | TaskCreate/TaskUpdate task lists | sid | yes |
| `session-env/<sid>/` | Per-session env / session-scoped hook scripts | sid | yes |
| `shell-snapshots/snapshot-bash-<epochms>-<rand>.sh` | Captured shell env for the Bash tool | epoch (NOT sid) | yes |
| `debug/<sid>.txt`, `debug/latest` | Per-session debug logs (docs say `--debug`-only; locally written for ~every session — drift) | sid | yes |
| `paste-cache/<contentHash16>.txt` | Large pasted text; referenced from `history.jsonl` `pastedContents.<n>.contentHash` (linkage verified) | content hash | yes |
| `state/title-<sid>.txt`, `state/skills-pid-<pid>.txt` | Saved terminal title; runtime pid state | sid / pid | undocumented |
| `summary-cache/<sid8>_<hash16>.txt` | Cached generated summaries (legacy-era) | sid prefix | undocumented |
| `todos/<sid>-agent-<aid>.json` | **LEGACY** task lists (aid==sid for the main thread); not written since ~Mar | sid+agentId | as legacy |
| `plans/`, `image-cache/`, `backups/`, `feedback-bundles/` | Plan-mode files; pasted images; `~/.claude.json` migration backups; `/feedback` bundles | — | yes |
| `stats-cache.json`, `settings.json`, `.credentials.json`, `.last-cleanup`, `mcp-needs-auth-cache.json` | `/usage` totals; user settings (`cleanupPeriodDays`); OAuth; last-sweep stamp; MCP re-auth | — | no |
| `daemon/`, `teams/`, `jobs/<sid8>/`, `ipc/`, `recovery/`, `statsig/`(legacy), `logs/`(legacy), `ide/`, `plugins/`, `cache/` | Agent-teams/background-jobs infra; IPC; crash recovery; legacy flags/logs; IDE locks; plugins; changelog cache | varies | varies |
| **`~/.claude.json`** *(sibling file, not inside)* | App state + **`projects.<fwd-slash-path>`** per-project: `allowedTools, mcpServers, hasTrustDialogAccepted, lastSessionId, lastCost, lastDuration, lastTotalInput/OutputTokens, …` | project path (fwd slashes) | no |

**No SQLite anywhere** (no `__store.db`) — everything is JSON/JSONL. **Path encoding is lossy**:
every non-`[A-Za-z0-9]` char → `-` (`K:\source\Agentmaster` → `K--source-Agentmaster`), so
`K--source-TraderLab-options` is ambiguous (`TraderLab-options` vs `TraderLab\options`) — ground
truth is the `cwd` **field inside the lines** (matches our `EncodeCwdToProjectDir` + its
documented drift-fallback `ExtractCwdFromTranscriptHead`).

---

## 3. Transcript JSONL schema (what the page reads)

One JSON object per line, **append-only**. Local census (Agentmaster project dir, 19,219 lines):
`assistant 10198 · user 4688 · mode 1425 · permission-mode 1409 · last-prompt 1381 · attachment
937 · file-history-snapshot 534 · system 448 · queue-operation 97 · custom-title 1 ·
agent-name 1`; rare/elsewhere: `summary` (legacy), `ai-title`, `worktree-state`, `agent-setting`,
`progress` (legacy), `fork-context-ref` (subagent files only). The **state-bearing subset** is
already documented in [`STATE.md`](./STATE.md) §2/§9 — this section covers the browse/search
fields.

- **Envelope** (user/assistant/system/attachment): `uuid`, `parentUuid` (tree edge), `sessionId`
  (== filename — verified), `timestamp` (ISO-8601 Z), `cwd`, `gitBranch`, `version`,
  `isSidechain`, `userType`, optional `isMeta`, `slug`, and on forked lines
  **`forkedFrom:{sessionId, messageUuid}`**.
- **`user`** — `message.content` is a **string** (a typed prompt; 337/4,688 in the sample) or an
  array (mostly `tool_result` blocks `{tool_use_id, content, is_error}`; rarely `text` blocks).
  `isMeta:true` = injected context; `isCompactSummary:true` = the post-compaction summary
  message. **`toolUseResult`** mirrors each tool's structured result (Bash `{stdout, stderr…}`,
  Edit `{filePath, structuredPatch…}`, …).
- **`assistant`** — `message` is the API shape `{id, model, role, content[], stop_reason, usage}`;
  block types `tool_use {id, name, input}` / `thinking {thinking}` / `text`. `usage` carries full
  token accounting. `tool_use.id` ↔ a later user line's `tool_result.tool_use_id` (oversized
  results spill to `<sid>/tool-results/<id>.txt`).
- **`system`** — `subtype` ∈ `turn_duration · away_summary · local_command · api_error ·
  compact_boundary · stop_hook_summary`.
- **`attachment`** — context injections (`task_reminder`, `edited_text_file`,
  `compact_file_reference`, `skill_listing`, `date_change`, …) — **not** user text. **One
  exception: `queued_command`.** A message the user types WHILE claude works never becomes a `user`
  line. Enter queues it (`queue-operation` enqueue); the running turn absorbs it at its next
  tool-result boundary (`queue-operation` remove, `reason:"absorbed_mid_turn"`), and claude writes
  `attachment {type:"queued_command", commandMode:"prompt", prompt, origin:{kind:"human"},
  humanTurn:true}` on the live chain, stamped with the Enter time (builds up to 2.1.179 omit
  `origin`; `prompt` is a string, or a content array when an image is pasted). The same type also
  carries machine traffic: `commandMode:"task-notification"` (a background task finished) and
  `origin.kind` `peer` (an agent or cross-session message, `isMeta`) or `task-notification`. Survey
  2026-10-03: 2,192 `queued_command` lines in 478 transcripts — 1,983 task notices, 204 human
  messages, 5 peer / task messages. The summary analyzer lists the human ones like typed prompts
  (`ProcessInspect.Content.cpp` `SeQueuedHumanPromptRawText`); this page's index
  (`ClassifyTranscriptLine`) still files every attachment as context, so the 👤 scope, the msgs
  count and the External rows' read-only plan do not see them yet.
- **Untimestamped session-state tail lines** (no uuid): `mode`, `permission-mode`,
  `last-prompt {lastPrompt, leafUuid}`, **`custom-title {customTitle}`** (from `/rename`, `-n`,
  the picker, plan-accept), **`ai-title {aiTitle}`** (async picker title),
  `agent-name`, `agent-setting`, `worktree-state`, `queue-operation {enqueue|dequeue|remove|popAll}`.
- **`summary {summary, leafUuid}`** — **legacy** (every local instance is v2.0.75–2.1.25,
  Jan–Feb 2026; zero in current files — reconciles our earlier 0/1,842 survey with community
  claims). `leafUuid` can point into **another (or a deleted) file** — cross-file and fallible.
- **Compaction never truncates**: `/compact` appends `system/compact_boundary`
  (`parentUuid: null`, `logicalParentUuid` = pre-compact tail — occasionally a message never written
  to disk — `compactMetadata {trigger, preTokens, postTokens, durationMs, preservedSegment,
  preservedMessages, messagesSummarized, userContext}`) + a `user isCompactSummary:true` line; the file
  keeps growing, same id. The boundary's null parent is why every live-branch walk must CROSS it (logical
  parent / preserved messages / the pre-boundary leaf) or it hides the whole pre-compaction
  conversation — HOOKS.md *Compaction*. A partial compaction writes its preserved tail after the summary
  (auto) or keeps the early messages and summarizes the middle ("summarize from here"); a legacy resume
  (≤ 2.1.147) re-appended the whole history (duplicate uuids — display readers keep the first).

---

## 4. The relationship graph (sessionId-centric)

```
                      ~/.claude.json ─ projects."K:/source/X".lastSessionId ──┐
history.jsonl ── {sessionId, project, display, ts, pastedContents.contentHash ┼─→ paste-cache/<hash>.txt
                                                                              ▼
projects/K--source-X/  ◄── enc(cwd)                                 ┌── <sid>.jsonl ──┐
│   lines: uuid ◄─ parentUuid (tree; branches = edits/retries)      │ (sessionId == filename)
│   assistant.tool_use.id ───────────► user.tool_result.tool_use_id │
│     │            │ (Task tool)      └ big outputs ─► <sid>/tool-results/<id>.txt
│     │            ▼
│     │   <sid>/subagents/agent-<aid>.meta.json {toolUseId == tool_use.id}
│     │   <sid>/subagents/agent-<aid>.jsonl  (lines: sessionId = PARENT sid, agentId=aid,
│     │       isSidechain:true; may open with fork-context-ref {parentSessionId,
│     │       parentLastUuid} = "my context is the parent's, by reference")
│     ├ file-history-snapshot.trackedFileBackups ─► ~/.claude/file-history/<sid>/<hash>@vN
│     ├ compact_boundary.logicalParentUuid / preservedMessages ─► in-file uuids
│     ├ last-prompt.leafUuid ─► in-file leaf uuid
│     └ (legacy) summary.leafUuid ─► uuid possibly in ANOTHER (or deleted) file
├── FORK (/branch, /rewind restore, --fork-session, in-session /resume-to-a-message):
│     <newSid>.jsonl = VERBATIM COPY of the parent's live subtree (same uuids, same
│     timestamps) + forkedFrom:{sessionId, messageUuid} on every copied line;
│     custom-title "<parent> (Branch)". Verified: 517/517 fork uuids exist in the parent.
├── side state: tasks/<sid>/ · session-env/<sid>/ · debug/<sid>.txt · state/title-<sid>.txt
│               · jobs/<sid8>/ · (legacy) todos/<sid>-agent-<aid>.json · summary-cache/<sid8>_*
└── live: ~/.claude/sessions/<pid>.json {pid ↔ sessionId ↔ cwd, status, updatedAt}
```

- **Resume** (`--resume <id>`, `--continue`, picker) **appends to the same file, same id** — two
  terminals resuming one session interleave into one transcript [docs]. No copy-on-resume in current
  builds; Claude Code ≤ 2.1.147 re-appended the loaded history verbatim on resume (6 transcripts here
  carry up to 8,240 duplicate uuids — the display readers keep each message's first occurrence).
- **Fork** = new file, full duplicate of the parent subtree from the current context root (the
  latest compact boundary); can contain **zero novel messages**.
- **`/clear`** ends the session (`SessionEnd` reason `"clear"`, then `SessionStart` source `"clear"`)
  and mints a new id in the SAME process; the old file stays resumable. The presence file follows the new
  id; the cmdline `--session-id` does not.
- **`/compact`** is **in-place**: same id, same file (`PreCompact` → `PostCompact` →
  `SessionStart` source `"compact"`) — HOOKS.md *Compaction*.
- **`/cd`** (v2.1.169+) **relocates** the transcript to the new dir's project folder — project-dir
  membership is not immutable.

---

## 5. Identity, timestamps, retention

- **Identity = the session UUID** (filename == every line's `sessionId`). Survives resume; a fork
  is a NEW id with `forkedFrom` lineage.
- **File birth time** matches the first prompt for normal sessions — but a **fork's** birth is the
  fork moment while its line timestamps are *copied* (older). So: created = first line
  `timestamp`, EXCEPT forks (detect `forkedFrom` in the head) → file birth time.
- **mtime lies, three ways** (all measured locally): (1) `away_summary` appends ~3 min after the
  turn; (2) **exit-time flush** of untimestamped tail-state lines (observed +43 min); (3) **bulk
  metadata passes** re-touching files 8–9 *days* after their last turn. Distribution over the 300
  most recent transcripts (mtime − last-message-timestamp): **median ~63 min, p90 ~43 h, max
  ~43 days**. `mtime ≥ last-activity` always holds ⇒ mtime is a safe **superset filter** and a
  correct **change detector**, never the displayed last-activity. (Same caveat STATE.md §2 hit.)
- **Retention:** the startup sweep deletes per-session artifacts older than `cleanupPeriodDays`
  (default **30 days**) — transcripts, subagents, tool-results, file-history, debug, paste-cache,
  session-env, tasks, … **`history.jsonl` and `stats-cache.json` are never swept** (they
  reference sessions that no longer exist). `claude project purge` (2.1.124+) wipes one project.

---

## 6. Implementation plan (page mechanics)

> **Status: the store API layer is IMPLEMENTED + tested** — `AgentMaster/TranscriptStore.{h,cpp}`
> (plain C++, standalone-harness covered; survey-grounded against the live 92-day corpus of 499
> transcripts, versions 2.1.76→2.1.170, with old-strata tolerance back to 2.0.x):
> **`EnumerateTranscripts(In)(sinceUnixMs)`** (uuid-stem filter — legacy `agent-*` / `memory/` /
> `<sid>/` subdirs excluded; mtime superset window; newest first) · **`ScanTranscript`** (the
> byte-offset-resumable line stream — the incremental indexer; >1 MiB lines + corrupt-run guard)
> · **`AccumulateTranscriptStats`** (the resume-cursor stats fold: REAL-prompt / assistant / tool
> counts, title set, first/last **message** timestamps, fork lineage, line-`cwd`, shrink ⇒
> auto-rebuild) · **`ReadTranscriptQuickFacts`** (head + growing-tail windows: fork-aware
> `created`, state-line/`away_summary`-proof `lastActivity`) · **`ClassifyTranscriptLine`** (the
> pure per-line kind/text extractor behind the 👤/🤖 search scopes, caps enforced) ·
> **`IsNoiseUserPrompt`** + **`PickDisplayTitle`** (the §6a rules, shared engine-wide — also now
> applied inside `ReadTranscriptInfo`, which gained `aiTitle`/legacy `summary` +
> `TranscriptDisplayTitle`). Remaining for the page: the cache files themselves (Q2) + the UI.

1. **Enumeration.** Glob `projects/*/<36-char-uuid>.jsonl` (the UUID-name filter automatically
   excludes legacy `agent-*.jsonl`, `memory/`, and the `<sid>/` subdirs). Full stat of all 2,635
   files: **0.143 s** — enumerate-everything-then-filter is fine even on this extreme corpus
   (default machines hold ≤30 days). Window filter: `mtime ≥ cutoff` first (superset), then
   refine by real last-activity from the cache/tail.
2. **Last-activity + cache invalidation.** Two keys, deliberately different:
   - *Invalidation key* = **`(size, mtime)`** — append-only means change ⇒ growth. The cache
     stores the **byte offset indexed so far** and incrementally indexes only the appended
     suffix (the `SessionScanner` tail-cursor pattern); `size` shrank ⇒ replaced ⇒ full rebuild.
   - *Displayed last-activity* = the last `user`/`assistant` line's `timestamp` (skip
     `away_summary`): read a 64 KB tail window (~70 ms on a 10 MB file), scan backwards, grow
     ×4 on miss (a giant trailing tool_result can exceed 64 KB).
   - Cache lives in `%USERPROFILE%\.agentmaster\sessions-index\<sid>.json` (sid-keyed, NOT
     path-keyed — `/cd` can relocate the transcript).
3. **Title precedence:** `customTitle` > `aiTitle` > legacy `summary.summary` > first non-meta
   user prompt (skip `<command-name>`/caveat-prefixed lines), `last-prompt.lastPrompt` as a
   secondary. Title lines are rare (6 files each corpus-wide) and **untimestamped** — take the
   LAST occurrence; a raw substring scan (`"type":"custom-title"`) is the robust fallback.
   Extend `ReadTranscriptInfo` (it already does custom-title > first prompt) with `ai-title`.
4. **The two search scopes:**
   - **👤 user** = `type=="user" && !isMeta && !isCompactSummary && content is string/text-blocks`
     (`promptSource:"typed"` corroborates). **Accelerator:** `history.jsonl` is a prebuilt global
     user-scope index (`{display, sessionId, project, timestamp}` per typed prompt) — near-free
     first pass; caveats: ~166 ancient lines lack `sessionId`, it's never pruned (references
     swept sessions), paste bodies live in `paste-cache/<contentHash>.txt`.
   - **🤖 agent+tools** = assistant `text`+`thinking` blocks, `tool_use.input`,
     `tool_result.content`, `toolUseResult.{stdout,stderr,content,…}`, `system.content`,
     attachment payloads — plus `<sid>/tool-results/*.txt` and `<sid>/subagents/agent-*.jsonl`
     (attributed to the parent via their `sessionId` field). ~99 % of the bytes — cap indexed
     text per line, index incrementally, never parse whole files on the UI thread.
5. **Window selector `[1 month]`:** the click-cycle is the `_CycleTreeSort` toggle precedent; the
   hover calendar is the path-picker `Primitives::Popup` precedent (root-parented offsets;
   deferred dismissal — the XAML-Islands focus/hover traps apply). Persist the chosen window in
   `AppSettings` via the existing settings sink (like `treeSort`).
6. **Row affordances by relationship to the app** (correlate each listed sid against the
   registry):
   - **OPEN** (live, `SessionRegistry::Get(sid)->live`) — a **per-dir tab color** chip
     (`dir-colors.json` palette via the existing dir-color system; *as shipped*, solid when OPEN
     vs dim for an on-disk row, with a brighter **presence ring** + tooltip when claude's
     heartbeat reports busy/idle/waiting — §7-Q5) + the timing adornment + **Jump** (Activate,
     Rule #2: focus only, never inject).
   - **ARCHIVED** (in `sessions.json`, `!live`) — **Restore here** (the existing
     transcript-gated `claude --resume` seam).
   - **On-disk only** (not in the registry at all) — **Open / Adopt**: resume it into a managed
     tab (`_AdoptExternalClaude`-style, transcript-gated) + **Open New Session Here**.
   - A session live in a FOREIGN host (its sid in `sessions/<pid>.json` but not ours) — mark
     "live elsewhere"; adopting it means two writers on one transcript (the known adopt caveat).
   - *As shipped*, every row's right-click menu carries the relationship-appropriate primary
     action (**Jump to tab** when OPEN, else **Resume here**) PLUS **Fork here…** on EVERY row —
     including a live one, since a fork writes its OWN transcript so the two-writers hazard
     doesn't apply (`_ForkSessionFromDisk`) — **Edit Title** (rename in place → the durable
     SessionStore title; also the **slow-double-click** gesture — see "Edit title" in §1), **Rename
     Automatically** under it (§1),
     **Open New Session Here…**, a **Filter ▸** submenu
     (By Same Directory / Branch / Day / Week / Month / Fork Family — the AND-stacking browse facets,
     §1), and **Hide from list**
     (§1). Resume / Fork / Open-New open in a BACKGROUND tab so the list stays up for bulk-open.
     Since 2026-12-25 (NOT BUILT) the two lines with a "…" open their DIALOG first (AI_TITLES.md §14: an optional first
     message, the title, the model, the preset), over the page, which stays up; before, they were submenus of models. The
     detail pane's **Fork here…** and **Open New Session Here…** (split buttons until then) do the same and open their tab in
     front. A row's session given a first message starts in its background tab at once.
     **Resume / Fork open EXACTLY the picked id — no continuation-tail redirect.** The former
     `ResolveContinuationTailOnDisk` "hop forward to the newest same-cwd link" was **removed**: it was
     pure-timing (no solid signal — `/compact` is in-place, `/clear` leaves no successor link, a
     plan-restart references its parent backward), so it chained the *next independent session* in a busy
     dir onto the prior one (proven on the real corpus: 21/198 redirects, 5 targets each "continuing" 2–4
     unrelated predecessors). Picking a row now resumes/forks THAT conversation. (The SOLID links — a
     plan-restart's explicit `"read the full transcript at: <parent>.jsonl"` reference, a fork's copied
     lines, and the `/clear` + `/handover` links Agentmaster records — are followed only BACKWARD, by the
     summary panel's whole-conversation view: TAB_OVERLAY.md §13e.)
     **Double-click** an OPEN row jumps to its tab (`_ActivateClaudeSession`); on any other row it
     resumes (`_ResumeSessionFromDisk`).
7. **Fork grouping:** dedupe search hits by line `uuid` (forks duplicate content verbatim);
   group rows by root via `forkedFrom.sessionId` chains.
8. **Reuse, don't re-build:** `ClaudeProjectsDir`, `EncodeCwdToProjectDir`,
   `ExtractCwdFromTranscriptHead`, `TranscriptTimes(In)`, `ReadTranscriptInfo(In)`,
   `ParseTranscriptDelta` (per-line parse rules), `PathEq`/`NormPath` (group by the line `cwd`
   field, NEVER the lossy folder name), `FormatSessionTiming`, the Archive page shell + its
   deferred-pointer-handler discipline, and the settings sink.
9. **Pitfalls checklist:** huge files (10 MB+ seen) ⇒ incremental only; ENOENT mid-listing (the
   sweep runs at any `claude` startup) ⇒ tolerate-and-drop; >1-month windows on default machines
   are mostly empty (`cleanupPeriodDays` 30) ⇒ consider a hint when the window exceeds the
   user's `cleanupPeriodDays`; the `sessions/<pid>.json` presence files go stale after crashes ⇒
   pair with pid+start-time liveness (the observer already does exactly this).

---

## 6a. Prior art — the user's own session tooling (dug from `~/.claude`)

The user already built a CLI version of this page, an extraction engine, and a SessionEnd exit
hook — outdated in places, but they encode **proven-useful display fields** (what he actually
looks at, post-session). Key files: `hooks/session-end.js` (the live exit hook; `.sh`
predecessor kept), `bash-ext/sessioninfo.sh` (`si` — the extraction engine, `--json` API),
`bash-ext/clone.sh` (`cr`/`cf`/`rs` — resume / manual fork / **the CLI Sessions browser**),
`scripts/session-end-autocommit.ps1`, `scripts/restart-discover.ps1` (UIA tab↔session
correlation — superseded in-process by the Fleet Observer), `conversationlog.md` (the
append-only cross-session log the hook maintains), `state/title-<sid>.txt` (his per-session
saved titles), `summary-cache/` (AI summaries, file-size-keyed invalidation).

**What the exit hook prints on claude exit** (SessionEnd → stderr + exit 2, so it rides the
"hook failed:" display path) — the proven summary set:

```
 Session:  <sid> [🚪 exit | 🚀 plan-start | 📋 plan-end | 🧹 clear]
 Parent:   <parent sid>                (plan-start: parsed from the first message's
 Plan:     <plan file written/read>     "read the full transcript at: …jsonl" ref)
 Dir / Folder / Resume:  <cwd> · <enc folder> · claude --resume <sid>
 Duration: 25m 42s (15:32 -> 15:57)    Branch: <gitBranch>    Tasks: 3 completed / 1 pending
 Messages: 1..N   (filtered, deduped, truncated user prompts)
 Files Read: …    Files Edited: …      (basenames; the rs browser renders dir-grouped trees)
```

The `si --json` schema adds what the JS rewrite dropped: **`commits[{hash,message}]`** (a plain
`git log --after=<start> --before=<end>` in the session's cwd — zero transcript parsing),
`tool_count`, `size_kb`, `msg_count`.

**Distilled for this page** (column ▸ detail-pane candidates, in his order of proven value):
1. **Title, layered** — saved user title > AI summary (cached) > first prompt; the detail pane's
   core artifact is the **numbered, filtered user-prompt list** (every tool of his shows it).
2. **Session type + lineage** — exit / clear / plan-start / plan-end / *unexpected-exit* (= a
   transcript with no clean end — our registry knows clean archives, so
   transcript-without-archive ⇒ crashed/external), with **plan-mode parent→child chains**.
3. **Timing** — duration + `(HH:MM → HH:MM)`, **date-suffixed when multi-day** (his `rs` fix
   that the hook lacks; a left-open tab otherwise reads `94h 39m`).
4. **Weight row** — `N msgs, M tools, K kb` (his standard one-liner; his `-m`/`--min-tools`
   filters prove counts are how he separates real work from noise).
5. **Files** — read vs edited; basenames in rows, **directory-grouped trees** in the detail.
6. **Tasks** — last-TodoWrite completed/pending = a "did it finish" indicator.
7. **Git** — branch + **commits made during the session window** (his autocommit stamps
   `{session:short}` into commit messages, so commits→session reverse lookup exists too).
8. **Resume everywhere** — every view prints `claude --resume <sid>`; pickers bind Enter=resume,
   Ctrl-Y=copy-id ⇒ rows need one-click Restore/Adopt + copy-id.
9. **His `rs` filter set == our search bar** — time window (6h/2d/1w…), dir glob, full-text over
   prompts, min-msgs/min-tools, multi-select bulk open (`rs 1 3 5` / `all`).

**Noise-suppression rules (adopt verbatim, §6.3/§6.4):** hide `agent-*` transcripts, 0-message
sessions, `/clear`-only sessions, `queue-operation`-first task files; filter prompts matching
`<command-message>`/`<command-name>`/`<local-command-`/`<bash-input|stdout|stderr>`/`^Caveat:`/
`[Request interrupted` — **plus `<task-notification>`, `<system-reminder`, `<teammate-message`**
(post-hook schema additions his filter misses — the shipped `IsNoiseUserPrompt` catches all three;
today's log shows raw task-notification blobs as messages); dedupe repeated prompts;
suppress `Branch: HEAD` (detached); harvest `file-history-snapshot.trackedFileBackups` as an
extra edited-files source (his `si` does, the JS hook doesn't).

**Gaps his tooling never solved that this page owns for free:** model/effort (Fleet Observer
facts), **token usage / cost** (`message.usage` is in every assistant line, never tapped), live
state (his is all post-mortem; we have the registry + observer), per-tab titles without the
UIA/`Console.Title`-timer fights (`Tab::SetTabText` pinning, Rule #11), and principled
tab↔session correlation (`WT_SESSION` roster vs his creation-time-adjacency heuristics).

---

## 7. Open questions — ANSWERED (user decisions; all implemented)

1. **Both toggles OFF** ⇒ title+dir-only search — **confirmed**; plus three more toggles: `📁`
   (directories accessed — any tool call to a path), `📄` (files accessed), `(F)` (fuzzy).
2. **Cache store** ⇒ sidecars (`sessions-index/<sid>.json`) AND a **two-phase search**: the fast
   phase first (index + `history.jsonl`), then a separate slower content pass — built on
   **ripgrep** (PATH-resolved, in-process fallback). Case-insensitive by default; fuzzy via the
   rg regex (`a.*?b.*?c`).
3. **Hit granularity** ⇒ (delegated) rows + per-row hit counts, with the selected row's detail
   pane showing the matched-message **snippets** (scope-tagged) and the numbered prompt list;
   a full read-only conversation click-through stays a later increment.
4. **Calendar popup** ⇒ a **real From/To range picker** — plain text boxes with placeholder
   dates (no islands-fragile calendar control); the click-cycle presets remain the shortcuts.
5. **Presence** ⇒ **proper integration with separation**: the `TranscriptStore` owns the raw
   `sessions/<pid>.json` read (claude-session domain logic, reusable); everything live/changing
   is published **via the observer** — a pid-validated `Presence()` table each full survey, plus
   the per-session `presenceStatus` enrichment through `ObserveClaude` (a display FACT, never
   `SessionState` — Rule #13; STATE.md owns any future promotion).
6. **`history.jsonl` accelerator** ⇒ yes, via **ripgrep** (rg filters the global prompt log;
   every candidate line is re-verified by the in-process matcher; full in-process scan when rg
   is absent).

---

## 8. Sources

- [Explore the .claude directory](https://code.claude.com/docs/en/claude-directory) [docs] — the
  application-data layout, cleanup, purge.
- [Manage sessions](https://code.claude.com/docs/en/sessions) [docs] — resume/continue/fork,
  picker, naming, the two-terminals-interleave warning.
- [Checkpointing](https://code.claude.com/docs/en/checkpointing) [docs] — rewind/restore,
  file-history.
- [Settings](https://code.claude.com/docs/en/settings) [docs] — `cleanupPeriodDays`,
  `~/.claude.json`.
- [Hooks](https://code.claude.com/docs/en/hooks) [docs] — `session_id`/`transcript_path`,
  SessionStart sources, SessionEnd reasons.
- [samkeen — claude-code-data-structures gist](https://gist.github.com/samkeen/dc6a9771a78d1ecee7eb9ec1307f1b52)
  [community] — the ≤2.0.x legacy strata (top-level `agent-*.jsonl`, `todos/`).
- [claude-code-log](https://github.com/daaain/claude-code-log) · [claude-dev.tools JSONL notes](https://claude-dev.tools/docs/jsonl-format)
  [community] — envelope; cross-file summary matching.
- [ccusage](https://github.com/ryoppippi/ccusage) [community] — also scans `~/.config/claude/projects/`;
  dedupes by message id + request id.
- [anthropics/claude-code#52411](https://github.com/anthropics/claude-code/issues/52411)
  [community] — `ai-title` in the picker.
- Everything else: **[local-verified]** against `C:\Users\ELI\.claude` (CC 2.1.170, 2,635
  transcripts), read-only. Key verifications: fork-copy uuid identity (517/517), Task
  `toolUseId` ↔ `meta.json`, `paste-cache` contentHash linkage, `compact_boundary` metadata,
  the three mtime-drift modes, the sweep config, **no SQLite**, the `summary`-line version
  stratum (2.0.75–2.1.25 only), `sessions/<pid>.json` shape, `history.jsonl` shape.

## 9. The AI search

> Status: written 2026-10-10. Built on 2026-10-11 and **published in the v0.7.9 pre-release** (the
> tag is at `b842fcf5a`). What 2026-10-12 changed (bypass permissions, two tools instead of five in
> the model's list, the "(now)" text) is in production 0.6.8.19 (since 2026-10-12) and dev 0.0.1.6
> (since 2026-10-13), checked with a string probe of both installed `TerminalApp.dll` files; the
> v0.7.9 pre-release does not have it. The user ran the page in production on 2026-10-12 (its first
> real requests: `SESSIONS_AGENT.md` §1.2); no session looked at its details on screen. The system
> prompt's first-step rule of 2026-10-13 (9.3) is in no build yet. The engine is tested live
> against the real `claude.exe`. The engine under it is the agent harness:
> [`SDK_HARNESS.md`](./SDK_HARNESS.md).
>
> **2026-10-17 (the user's choices; in dev since 0.0.1.20 and production since 0.6.8.21): confirming every match** (9.12).
> The model READS every session before it shows it (a new `read` tool: the compact transcript), can
> GREP the conversations' full text (a new `grep` tool: each match in context, who wrote it, when),
> gives every shown session a `why` (one line of evidence), and answers with a VERDICT sentence that
> never names a screen. The table shows each `why` as a quote line under the row's title; the
> Telegram Search topic shows one card per session with it (`MESSAGING.md` §21.10).
>
> **2026-10-17, later (the user's request; in dev since 0.0.1.28, not in production): windows and tabs, and a new prompt**
> (9.14). A third tool server, `tabs`: `list` (the windows and their tabs), `resume` and `fork` (a
> session as a tab, after a chosen tab; refused with several windows open until the user names one)
> and `deactivate` (one tab, on the user's request). The system prompt now has `# Instructional
> Behaviors`, `## Tools` and `## Workflow Guidelines`: the model tells its plan ("I'll 1. ... 2. ...
> 3."), which the page and the Telegram topic show, and answers descriptively instead of in one
> sentence. Both conversations take the session database's tools when it is On and its service can
> start.
>
> **2026-10-31 (the user's request; NOT BUILT): the box keeps its text** (9.1). Turning the AI
> toggle on or off no longer empties the search box (until then it did, both ways): on, the text
> waits as the request and only Enter sends it; off, it filters the list at once. The ⊘ reset never
> wrote the box; its tooltip now says that the text stays. The nav lines carry the box's length
> (`box=N`, 9.10).
>
> **2026-10-31, later (the user's request; NOT BUILT): a second view, in the side panel, and a configurable park.** The
> side panel's filter box has an **AI** toggle at its right end: on, the box is the request line and the card area shows
> the model's answer and its list as side panel cards with their `why` ([`SIDE_PANEL.md`](SIDE_PANEL.md) §2h; the box keeps
> its text by the rule above). It is a view of the SAME conversation (`SharedSessionSearchAgent`), with its own process
> rule — the process starts only at a click into its box or a request — and the park is now a setting for both surfaces:
> `AppSettings::sessionsAiParkMinutes` (Settings ▸ Sessions ▸ AI SEARCH; 120 minutes by default, 1–1440; a fixed 10 minutes
> before) — 9.6.
>
> **2026-11-01 (the user's request; NOT BUILT): no "thinking off" any more.** With thinking off the AI search answered
> nothing: on Claude Code 2.1.310 every request at off fails with `API Error: 400 clear_thinking_20251015 strategy requires
> thinking to be enabled or adaptive` (dev's hooks.log; Claude Code sends its clear_thinking context strategy next to the
> API's `between_tools`; 2.1.291 ran it). The toggle now rotates **low → medium → high → xhigh → max → low** on the page and
> in the side panel, the default is low, a stored "off" runs as low (`OfferedHarnessThinkingLevel`), and the cog's Search
> topic level lists no off (9.1; `SDK_HARNESS.md` 5.3).
>
> **2026-11-05 (the user's requests; NOT BUILT): the strip's motion, and a conversation log.** "We need a loading animation
> while the agent is still running": from five animated options the user picked a light sweeping along the strip's bottom
> edge, plus a breathing dot — on the page and in the side panel (9.1; SIDE_PANEL.md §2h). "Do we have logs of the sessions
> of AI so we can review and analyze? say only enabled in debug mode": there were none that keep a request whole, so in debug
> mode every request is now written down — the plan, every tool call with its whole result, the shown sessions, the reply,
> the time and the cost (9.17).
>
> **2026-11-19 (the user's request; NOT BUILT): the AI toggle signals with its view off.** "When you deselect the 'AI' button
> and you now see the regular cards; while the AI session is running, I want the AI to have two sets of animations. one
> while running and one when its done": from live mock-ups the user picked a light ORBITING the toggle while a request runs,
> and its outline BLINKING WITH THE UNREAD RINGS (green answered, red failed) once it ended unseen — on every AI toggle, this
> page's too, until any AI view shows the conversation (9.1; SIDE_PANEL.md §2h *The AI toggle's signals*).

### 9.1 What the user sees

- An **AI** toggle **inside the search box**, at its right end, like the regex toggle of an
  editor's find box: flat while it is off, accent-filled while it is on. With it on, the box is a
  **request line**: write what you remember ("the session where I fixed the tab drag crash") and
  press **Enter**.
- A **strip** under the header shows the request, what happens now ("Searching: …"), then the
  model's one-sentence answer. Its right end reads **"thinking low  ctx 15k / 200k"**: the
  thinking toggle, then the size of the conversation (of the most it can hold before Claude Code
  compacts it: the model's own window or 500K, whichever is smaller).
- **While a request runs, the strip moves** (2026-11-05, the user's pick from five animated options, the side panel's strip
  too): its blue state dot **breathes** (Opacity 1 → 0.25 → 1 every 1.2 s) and a soft light 30% of the strip's width
  **sweeps** along its bottom edge, left to right every 1.4 s, on the straight part of the edge (5 DIP clear of each end,
  inside the border). Both stop on the answer, a failure, Esc, AI off, and whenever the page leaves the screen (closed, or
  behind a tab: `_sessionsAiInUse`); a page that comes back while the request runs starts them again.
  `AgentWorkingIndicator` (`AgentAmbientAnimation.{h,cpp}`) holds the two: the breath is an `AgentOpacityLoop` on the dot,
  the light an `AgentSweepBar` — composition visuals of its own on a 2 DIP host over the strip's bottom edge, whose travel
  follows the strip's width live (the host's `SizeChanged` → a property-set scalar its offset expression reads). Both are
  Composition animations: no XAML storyboard, no per-frame UI-thread work (UI_THREAD.md §10c). The strip's padding became
  its lines' margin, so the text sits where it did and the host can lie on the inside of the border.
- **With the AI search OFF, the toggle itself signals the conversation** (2026-11-19, the user's picks; NOT BUILT; the side
  panel's toggle the same way — SIDE_PANEL.md §2h *The AI toggle's signals* has the whole design): while a request runs (asked
  here earlier, in the side panel or in another window) its letters turn blue and a light orbits its outline; when the request
  ends while no AI view shows the conversation, its outline blinks green (answered) or red (failed) in step with the unread
  tabs' flash rings, until any AI view — this page's, a side panel's, any window's — shows it, a new request starts or ⊘
  resets. An answer that lands while an AI view is on screen leaves nothing to signal. The page's toggle signals only while
  the page is on screen, and the page counts as showing the conversation while its AI search is on and it is on screen (the
  in-use tally). Its ItemStatus says "request running", "answer waiting" or "failure waiting".
- **The thinking toggle** (the user's request of 2026-10-14; in dev and production) sets how much the
  model thinks before it searches. A click moves to the next level: **low → medium → high → xhigh →
  max → low** (off → low → … → max → off until 2026-11-01).
  - Every level runs Claude Code's **adaptive thinking** (the model decides when and how much to
    think), at that **effort** level: on Sonnet 5.5 the effort is what defines the thinking level.
    **Low** (the default) is the fastest; deeper is slower.
  - **There is no off** (2026-11-01, the user's request: with it, the AI search answered nothing).
    On Sonnet 5.5, off was the API's own off, `{"thinking": {"type": "between_tools"}}`, which the
    harness sends itself (Claude Code leaves the `thinking` field out for this model, and the API
    then thinks by default: the AI search's "thinking off" of 2026-10-10 to 10-14 still thought,
    `SDK_HARNESS.md` 5.3). On Claude Code 2.1.310 every request at off fails: `API Error: 400
    clear_thinking_20251015 strategy requires thinking to be enabled or adaptive`. The rotation
    skips it (`NextHarnessThinkingLevel`), and a stored "off" — every install's default until then —
    runs as low (`OfferedHarnessThinkingLevel`, in the agent) until the next click writes a level.
  - A level the model does not support is skipped, once its process reported the model's levels
    (Sonnet 5.5 has all five); a model that reports none of the five words gets low.
  - It applies from the **next request**, to the running process (the conversation keeps its
    whole context; 9.2), in **every window**, and it is kept after a restart
    (`AppSettings::sessionsAiThinkingLevel`, written by the toggle itself).
  - Every level reads brighter than the context size (only off read dim).
- The **table shows exactly the sessions that the model picked**, best match first. The first
  row is selected, so its detail pane is there without a click.
- **Each row carries the model's evidence** (9.12, 2026-10-17; in dev and production): a thin-barred
  quote line under its title — the user's own words the model found in the session ("You asked:
  …"), or Claude's, or what the session shows — and the detail pane shows that line in full under
  the title. The strip's answer is a verdict: how many sessions were found and what they are
  about ("Two sessions are about releasing Agentmaster.").
- A **follow-up refines the list** ("only the open ones", "older than that"): the conversation
  keeps its context.
- The **crossed circle** (⊘) right of the box throws the conversation away. The model forgets
  everything, and the normal list comes back. It shows only while the AI search is on. **The box
  keeps its text**: a request typed before the click waits there, and Enter sends it to the new
  conversation.
- **Escape** in the box stops a request that runs. A new request also stops the one before it
  (the newest wins).
- Typing filters nothing in AI mode. Turning the toggle off brings back the filter box and the
  normal list; the conversation is kept.
- **The box keeps its text through the toggle, both ways** (2026-10-31, the user's request): only
  its placeholder changes. Turned on, what was typed (a filter, say) stays as the request: it
  filters nothing, and nothing is sent until Enter. Turned off, what is left in the box filters the
  list at once, as if just typed. The page empties the box only when Enter sends a request (the
  strip then shows it).

### 9.2 One conversation for the whole process

There is **one** search conversation, in every window (`SharedSessionSearchAgent`,
`AgentMaster/SessionSearchAgent.{h,cpp}`). Each window's Sessions page is a view of it: a request
from one window shows its list in every page that has the AI search on. This is the engine's rule
(one fleet, many lenses), and it is what "one conversation at a time" means here.

The model and its settings are fixed: **Sonnet 5.6** (`kAssistantModel`, the one model of Agentmaster's
own assistants; every measurement and eval in this document ran on 5.5), no built-in tools, nothing written under
`~/.claude` (`--no-session-persistence`, so the search conversation is never one of the sessions
it searches), auto-compaction at 500,000 tokens, and **bypass permissions** (the harness's rule
for every conversation; auto mode when Claude Code does not allow bypass — `SDK_HARNESS.md` 5.1).
The model has exactly two tools (9.3), so bypass refuses nothing that it could otherwise do: the
tool list is the limit.

The one setting the user picks is the **thinking level** (9.1; until 2026-10-14 it was fixed:
thinking "off", effort low — an off that did not hold on Sonnet 5.5, 9.1). The agent hands it to
the harness (`SessionSearchAgent::SetThinkingLevel` → `HarnessConversation::SetThinking`), which
changes the RUNNING process before the next request with Claude Code's control requests — the
thinking, the request body (`between_tools` for off) and the effort —, so the conversation keeps
its process and its whole context (`SDK_HARNESS.md` 5.3). The process's one agent reads the
persisted level once, when it is created; the toggle persists every change and gives it to the
agent, whose event repaints every window's strip.

### 9.3 Two tool servers, and the system prompt

The model can do four things (`AgentMaster/SessionSearchTools.{h,cpp}`; until 2026-10-17 only the
first and the last):

| Tool | What it does |
|---|---|
| `mcp__sessions__search` | Runs the page's own search over the session index: every word must match a title, a folder, a branch, a touched file or a typed prompt. Filters: `days` (default 90), `after`, `before`, `dir`, `branch`, `tag`, `favorite`, `open`; `deep` also reads the conversations' text; `sort`, `limit`. It changes nothing the user sees. |
| `mcp__sessions__grep` | (9.12) Finds a text, or an ECMAScript regex, in the conversations' full text and returns, per session, how many messages match and the first three matches in context, each with who wrote it (`user` / `claude`) and when. `ids` to look inside candidates, else the period (`days`, `after`, `before`) and `dir`; `in`: all / user / claude; `context` 40–400; `limit` 1–20. Bounded at 20 s; the result says when it stopped early. |
| `mcp__sessions__read` | (9.12) Reads up to 8 sessions as the Copy ▸ Transcript Markdown — `minimal`, `compact` (the default) or `default` — without the fork chain and the subagents, and at `compact` without the calls' reason lines that transcript_turns v10 added (`opts.reasons = false`: the eval-scored prompt describes the v9 compact view; TRANSCRIPT_OVERLAY.md §3g); a session past `chars` (default 6,000, 1,000–40,000) is cut to its first and last turns with a line for the ones left out. |
| `mcp__display__show` | Shows sessions to the user, in the model's order: `ids` from any result, or `top: N` for the first N rows of the latest search, and (9.12) a `why` per id. An empty list means "nothing fits". |

The split is the point. Search, grep and read never change what the user sees, so the model can
look around freely. The show tool is the one place where the result changes.

- **Short ids.** The model reads and writes the first 8 characters of a session id. It must write
  every id that it wants shown, and output tokens are what a search waits for. A second session
  with the same first 8 characters gets a longer prefix.
- **The result text** is compact JSON: the window, the counts, and one object per row (id, title,
  folder, branch, times, sizes, why it matched). Flags and lists appear only when they say
  something.
- **The system prompt** — ⚠ replaced later on 2026-10-17 by the three-part prompt of 9.14 (in no
  build yet); what follows is the prompt it replaced. It had nine rules since 2026-10-17 (eight
  before; rules 4 to 6 are 9.12's: read every candidate, a `why` each, a verdict sentence). The first
  is from 2026-10-13 (production 0.6.8.19 has the seven rules without it):
  - The model's first step, for every request, starts with a mention, in one or two short lines,
    of which kinds of tool calls it can use for the request, out of everything its two tools can do
    (search by words; by folder, branch, tag, favorite or open; by a period; the full text; sort and
    limit; show by ids or `top`), and how it will use them in different ways (the words it will
    try, the filters, a longer period, `deep` last).
  - It is written in the same message as the step's first calls, so it costs output tokens, never
    a model request (measured in 9.9).
  - **The page does not show it.** The strip shows the turn's final sentence: Claude Code's
    `result` line carries only the last message's text (checked live). The mention stays in the
    conversation record (`harness\sessions-search.json`) and in the live test's trace.

  The other eight: act at once and never ask (then read the candidates, show once, reply); one
  search is usually enough (1 to 3 distinctive words, no `days` unless the user names a period;
  grep for words the user remembers); **4** read every session it intends to show, and leave out
  the ones that are not about the request; **5** show only what fits (usually 1 to 8), each with a
  `why` of under 120 characters — the user's own words when it has them; **6** exactly one verdict
  sentence under 20 words in the user's language, with an example of one, never naming a screen
  or a list, and the mention is not the reply; a follow-up refers to the shown list; times are
  local; a result with an `indexing` field lacks older sessions.
  Before 2026-10-17 the sentence was "what is on the screen and the title of the best match" (under
  25 words), and the model showed what a search returned on its titles and snippets alone.
- **The redesign** (2026-10-13, DESIGN ONLY): [`SESSIONS_AGENT.md`](SESSIONS_AGENT.md) — eleven tools
  (`search` with phrasings, scopes and folder exclusion, `grep`, `peek`, `read` at the transcript
  levels, `files`, `related`, `timeline`, `usage`, `sql`, `show` with reasons, `reveal`), a context
  line and an instant pass on every request, secret redaction, and a new system prompt; worked out on
  the first real request that failed (52.6 s, a session from the excluded project).

### 9.4 The session index, and why a search never waits for it

> ⚠ **Superseded 2026-10-18 (§9.15, NOT BUILT yet):** a search now WAITS — up to 90 s — for an index that holds
> every session, is fresh and carries the session store, and over an index still being read it searches NOTHING
> and tells the model to call again; the index is one per process and never freed. The never-wait design below,
> its 2 s wait and its `indexing` answers are what made the "still being indexed" answers of §9.13.

A search runs over a **catalog**: one immutable snapshot of the sessions' index entries (the same
sidecar files the page itself reads, section 6), with the stored titles, tags, favorites and the
open sessions.

Reading it can be slow. Measured on this machine (1,506 sessions in 90 days, an optimized build):

| Case | Time |
|---|---|
| A sidecar that Windows has cached | 0.3 ms per session; 90 days in 0.5 s |
| The first touch of a sidecar file (an on-access scan) | 10 to 20 ms; 90 days in 15 to 30 s |
| A transcript that has no sidecar yet (parsed whole) | seconds for a large one; a new profile needs minutes |
| A refresh of a complete catalog | 0.1 s |

So the search tool never reads the disk. The agent has an **index keeper**: a background task that
reads in **steps**. Each step takes everything the step before had (no file read), reads new
sidecar files for 2.5 s (400 ms in the first step), newest sessions first, and publishes the
result. A search takes the newest published catalog.

- A catalog that stopped early says how far back it reaches (`coveredSinceUnixMs`). When that is
  not as far as the search asked, the result has an **`indexing`** field, and the model tells the
  user that older sessions are still being indexed.
- A search waits at most 2 s for a catalog that covers its period, and only the first search of a
  request waits. ⚠ After the index was freed (9.6), this is what makes a request answer "nothing
  found, still being indexed" from the first step's few sessions (9.13, NOT FIXED).
- **The session store is not waited for either.** The stored titles, the tags and the favorites
  come from `session-store\`, whose first read of a process opens every record file (16 s were
  measured for 2,181 files that Windows had not cached; this read, not the sidecar files, once
  made a first search wait 15 s). A step that finds the store unread publishes without it
  (`storeOverlay` false), the keeper reads the store after that publish, and the next step has
  it. A search that filters by tag or favorite over such a catalog says so in `indexing`. In the
  app the engine reads the store at start-up, so this matters only in the first seconds of a run.
- **A search can be cancelled.** A tool handler runs on the SDK's reader thread; while it runs,
  that thread cannot deliver the interrupt of its own request. So the handler asks, before each
  slow step, whether its request is still the newest one (a generation number). A cancelled search
  returns at once and leaves no trace.

### 9.5 The page

`TerminalPage.AgentSessionsAi.cpp` is the view of one window. It hooks the page at five places:
the header build, the open and close seams, the gather's end, and the render.

- **The list replaces the view.** `_RenderSessionsTable` is the page's one render chokepoint.
  While an AI list is active, `_SessionsAiApplyView` replaces the rows that the filters chose with
  the listed sessions, in the model's order. The Open / Favorite / Hidden / row filters do not
  apply to it: the model chose these sessions for the request.
- **A column click sorts the list.** The list keeps the model's order while the sort is the one
  that was set when the list arrived.
- **A preview.** A search's rows are shown at once, before the model picked from them (the count
  line says "choosing…"). The model's pick replaces them about a second later. An empty search
  result is not previewed.
- **Rows outside the page's window.** The page lists one month by default; a search covers three.
  A listed session that the page did not gather gets a real row (`aiExtra`), appended to
  `_sessionsRows` and `_sessionsEntries`, so the detail pane, resume, fork, rename, favorite and
  tags work on it. The normal list skips such rows, and they are put back after every gather.
- **Events** come on the agent's threads. The listener only posts them to the window's dispatcher;
  it takes no strong reference to the page there.
- **The toggle is inside the box, but it is not a part of the `TextBox`.** It is a sibling in the
  same grid cell, appended after the box, so it is drawn over the box's right end and takes the
  pointer there. The box keeps its own chrome (border, hover, the focus underline) around both.
  `_SessionsAiFitToggleIntoBox` makes the room, each step once: the box's right padding grows by
  36 DIP (the 30 DIP toggle, its 4 DIP inset and a 2 DIP gap), and the box's own clear button
  (the template part `DeleteButton`) is shifted left by the same amount with a render transform,
  so it reads text | ✕ | AI. The toggle's flat look is two local values (a transparent fill, no
  border): only the rest state uses them, so the stock hover fill and the accent fill of the
  checked state still show.
  - ⚠ What this rests on: the WinUI 2.8.4 package's `Generic.xaml` holds the text box template of
    NumberBox as text (a copy of the default one with spin buttons). There the clear button is the
    part `DeleteButton`, in the last column, collapsed until the box has focus and text, and not
    deferred. The DEFAULT text box template is compiled into the package and was not read, and
    nothing of this was seen on screen. When a template has no such part, the ✕ shows under the
    toggle (a cosmetic fault; the toggle takes the click), and the code tries again at every focus
    and text change.

### 9.6 Memory, and when the process ends

The idle `claude.exe` holds about 400 MB, and the catalog tens of megabytes. A process-wide tally
counts the pages that show the AI search (the mode is on and the page is on screen). When the last
one leaves (the toggle goes off, the page closes or is covered by a tab, the window closes), the
agent **frees its catalog** at once and **parks its process** after the configured delay —
`AppSettings::sessionsAiParkMinutes`, the cog's Sessions tab, "AI SEARCH": 120 minutes by default,
1–1440, a blank or 0 reads 120 (`ClampSessionsAiParkMinutes`); a fixed 10 minutes until 2026-10-31,
when the user asked for it to be configurable with a 2-hour default. A page that comes back sooner
finds the same process. After a park, the conversation continues from a digest of its record.

**The side panel's view** ([`SIDE_PANEL.md`](SIDE_PANEL.md) §2h) is not counted in that tally: a side panel
in AI mode may stay on screen all day, so it starts the process only at a click into its box or a
request, and arms the same park after its own request ends, when its box loses focus with nothing
running, when its AI view closes, after ⊘ and when its window closes — never while a page of the
tally shows the search (`TerminalPage::_SessionsAiPagesShowingCount`; the page's rule holds the
process then) and never while a request runs.

The hidden process is not a session: the Fleet Observer and the CLI skip it
(`SDK_HARNESS.md` section 5).

### 9.7 What is kept across a restart

In `<profile>\harness\`: `sessions-search.json` (the conversation's record) and
`sessions-search.view.json` (the request, the answer, and the ids of the shown list). A reset
deletes both. The toggle's state is not kept: the AI search is off when a window opens.

### 9.8 Tests

`tests\tests_harness.cpp` (m5, no model): the arguments (defaults, clamps, the errors written for
the model), one search over a hand-built catalog with an injected content search (the scope, the
four match tiers, the sorts, the limit, deep search only on request, a cancelled search), the
result text (row fields, the `indexing` note), the two tool handlers (short ids and collisions,
show by ids / top / nothing, unknown ids, a cancelled request, no index at all), the catalog
gather on scratch folders (a gather that stops early says how far it got; steps always move
forward; a refresh reads only what changed), and the system prompt (ASCII, the two tool names,
rule 1 with every kind of call in it, eight rules).

Since 2026-10-17 (9.12) the same suite also pins: the four tools (three read-only), every schema
JSON and no description naming a screen; nine rules, rule 1 with grep and read, rules 4 to 6 (read
every candidate, a `why` each, a verdict that never names a screen), and the database prompt's
nine rules with its own read (`tests_sessiondb.cpp`); show's `why` (any case of an id, one line,
the first wins, the cap); `GrepRequiredLiteral` (plain text, JSON escapes, groups, `|`, optional
and repeated characters, POSIX and empty classes, lookahead, `{n,m}`), `MakeGrepExcerpt` (cuts,
collapse, the quoted-match cap, surrogate pairs), `CutRenderedTranscript` (whole, first and last
turns with the left-out line, a too-long turn, no turns, the minimum budget), and both parsers;
and on scratch transcripts the real `grep` (who wrote each match and when, `in`, case, regexes with
a literal, a word boundary and no useful literal, an invalid regex, one that matches empty text, a
blank pattern, nothing found, ids with a pasted whole id and an unknown one, a cancel) and `read`
(compact vs default, two sessions, a gone transcript, unknown ids, Reset). ripgrep was on PATH on
the machine that ran it, so both paths ran (a literal of 3 or more characters through ripgrep, a
shorter one and a regex with no literal through the in-process reader).

### 9.9 Measured, end to end

`harness_live.exe --agent "<request>"`, on this machine's real sessions (1,506 in 90 days), Claude
Code 2.1.291, 2026-10-10, two runs with different requests, each from a new process with no
prewarm and with the index files in the Windows file cache:

| | Time from the request |
|---|---|
| Process start (no prewarm) | 0.7 to 0.9 s |
| Two searches, run in one model step | at 2.0 s; 0.1 s each |
| The list on the screen | 3.2 to 3.3 s |
| The sentence | 4.4 to 4.9 s |
| A follow-up ("only the three newest of those"): the list | 2.1 to 2.5 s |

With a prewarmed process, the first request saves the process start. On a new profile (no sidecar
file at all) the first search answered after 2 s of waiting, with the sessions indexed so far, and
the model said that older sessions were still being indexed.

A model that finds nothing at once tries again (other words, then a longer period, then the full
text). One such request took 43 s with five searches: 15 s of it were the session-store read that
is now out of a search's path (9.4), and 15 s were one full-text scan of 365 days. The list is
shown at the end of such a request; the strip shows each search while it runs, and a search that
found rows previews them.

**Two runs of 2026-10-12** (bypass permissions, two tools instead of five in the model's list;
1,447 sessions in 90 days), each about this document's own work:

| Request | The model's searches | The list | The sentence |
|---|---|---|---|
| "find the session where we built the agent harness on the claude-agent-sdk-cpp submodule and the AI search for the Sessions page" | `claude-agent-sdk-cpp` (2 rows), `harness` (72 matches, 15 rows) | 2 sessions at 4.0 s, the right one first | at 5.5 s |
| "where did I ask for the harness to always run in bypass permissions or auto mode" | `bypass permissions` (2 rows: a match on the typed prompt), `auto mode` (49 matches) | 1 session at 3.2 s, the right one | at 4.2 s |

`harness_live.exe --agent "<request>"` prints such a run step by step (`SDK_HARNESS.md` section 8).
Since 2026-10-13 it also checks rule 1 (a mention before the show call, and a page answer without
it) and prints when the first tool call came and how many sentences and words the answer has.

**Rule 1, measured (2026-10-13)**: seven runs from a new process each (1,464 sessions in 90 days),
each a request and the follow-up "only the three newest of those". The requests: "find the session
where we built the agent harness on the claude-agent-sdk-cpp submodule" (three runs), "what did we
change about the tab strip last week" (two), "the session about the taskbar unread badge", and "the
session where I recovered lost code with git, in a project other than NumSharp" (the request that
failed on 2026-10-12, `SESSIONS_AGENT.md` §1.2). The column "before" is the two runs of 2026-10-12
above.

| | Before | With rule 1 |
|---|---|---|
| Requests that started with the mention | — | 14 of 14 |
| The first tool call of a first request (from the request reaching the process) | 1.3 and 1.5 s | 1.6 to 2.1 s (median 1.85 s) |
| The list on the screen, first request (process start included) | 3.2 and 4.0 s | 3.9 to 4.8 s; one at 8.3 s |
| The follow-up made a new search | 2 of 2 (and widened the list, 9.11) | 0 of 6 that had a list on the screen: show by ids from the earlier results |
| The follow-up's list (from the request reaching the process) | 3.6 and 4.3 s | 2.4 to 3.4 s |
| Answers of one sentence | 4 of 4 | 0 of 2 with the old reply rule; 2 of 5 with "exactly ONE … not your reply"; 5 of 6 with the example |

- The mention: "I'll search by words (the "claude-agent-sdk-cpp" name and "harness"), and fall back
  to a longer period or deep:true if needed."; for a follow-up: "I can reuse the earlier results,
  with no new search: I'll show the three by ids, newest first."
- **It costs about 0.4–0.5 s** on a first request (the mention's output tokens). A follow-up that
  only narrows the list came sooner than on 2026-10-12, because the model did not search again; the
  follow-ups of 2026-10-10 took 2.1 to 2.5 s (the table above).
- **The answers grew.** With rule 1 and the old reply rule both answers had two or three sentences.
  The reply rule now says "exactly ONE short sentence", "The mention of rule 1 is not your reply: no
  second sentence", and shows one answer as an example. The one answer of two sentences left
  answered a question about content ("I only saw the session titles and snippets, so I can't say
  what changed in the code."); one answer of one sentence had 26 words.
- **The mention does not bind the model.** In one run it named a folder search that the model then
  did not make.
- **The request of 2026-10-12 still fails.** Three quick searches found one unrelated session; the
  model's second step searched `recover` with `deep: true` and `days: 365`, which ran past the live
  test's 120 s limit. The shipped search cannot exclude a project; the redesign answers this
  request (`SESSIONS_AGENT.md` §9.1). The superseded search then held up the follow-up (9.11).
- Seven runs is a small set: the evaluation of the redesign (`SESSIONS_AGENT.md` §11) measures
  such effects with a set of requests.

### 9.10 Logs

- `[nav] sessions ai on box=N | off box=N | ai-ask turn=N chars=M | ai-stop | ai-reset box=N`
  (hooks.log): what the user did. `box=N` (2026-10-31) is how many characters the box kept through
  the switch or the reset, untrimmed (`ai-ask`'s `chars=` counts the request after trimming). The
  request's words are in the agent's line, not in the nav trail.
- `[ai-search] ask[N]: … | shown N session(s) | reset | the session index is being built … | the
  session index is complete: …` (hooks.log).
- `[harness] sessions-search: process up … | permission mode bypassPermissions (at start) | init: …
  permissionMode=… tools=2 […] servers: … commands=0 skills=0 agents=5 plugins=2 … | turn N done: …
  | parked … | reset …`. A process that could not get bypass says why in its `permission mode`
  line (`SDK_HARNESS.md` 5.1).
- `[observer] skipping harness claude (sessions-search, not a session) pid=…`, once per process.
- In DEBUG MODE (2026-11-05): `[ai-search] sessions-search: the conversation log is ON (debug mode): <folder>\sessions-search-<date>.jsonl`
  once per process (and the Telegram Search topic's `telegram-search` twin), and the log itself — every request whole,
  with each tool call's whole result (9.17). `[ai-search] …: the conversation log could not be written to …` (once) and
  `… deleted N file(s) dated before …` say what the log did to its folder.

### 9.11 Limits and follow-ups

- **The page was not run by its authors.** The engine is tested live; the XAML code compiles and
  links (the v0.7.9 pre-release holds it), but nobody looked at it on screen before that release.
  The user ran it in production on 2026-10-12; the details of 9.5 were not looked at by a session.
- **The toggle is not remembered** across windows or restarts.
- **A cold index is slow** (9.4). Three ways to make it faster, none built:
  - a saved snapshot of the catalog, so the first read of a run is one file instead of one per
    session;
  - reading the sidecar files on a few threads (a transcript parse is CPU work per file; whether
    the first-touch scan runs in parallel was not measured);
  - serving a STALE sidecar entry at once and refreshing it in a later step. The newest sessions
    are the live ones, so their sidecar files are stale by construction, and the first step reads
    exactly those. A stale entry has the right title, folder and paths; only its last-activity
    time is old.
- **After a restart, a restored list can lack rows**: the rows outside the page's window need the
  agent's catalog, which is read again only at the next request.
- **The header shows the column sort's arrow** even while the model's order applies.
- **Sessions that the user hid are shown** when the model lists them.
- **A follow-up can widen the list instead of narrowing it** (seen twice, 2026-10-12). After a
  list of one or two sessions, "only the three newest of those" made the model search again
  (`sort: active, limit: 3`) and show three sessions, with sessions that were not on the screen
  before. It said so in its sentence. Rule 7 of the system prompt (rule 6 from 2026-10-13, rule 5
  before: "a follow-up refers to what you showed before") does not forbid it. Not changed: the wording of the
  rules is for the review. With the first-step rule, six runs of six that had a list on the screen
  answered the same follow-up from the earlier results, with no new search (9.9); one of them added
  a session of the earlier search to a list of two.
- **A superseded request's queued search runs in full** (seen 2026-10-13, NOT FIXED). The search
  handler takes the request generation when it starts (`SessionSearchTools.cpp`, `startGeneration`).
  A call that the SDK queued behind a slow call of the same step starts only after the next request
  raised the number, reads the new one, and is never cancelled. Measured: a full-text scan of 365
  days ran 29 s after the follow-up was sent, and the follow-up reached the process only after it.
  The fix and the reason are in `SESSIONS_AGENT.md` §7.6. The `grep` and `read` tools of 9.12 take
  the generation the same way, so the same gap applies to them.
- **One live compaction of the search conversation was not run** (`SDK_HARNESS.md` section 11).

### 9.12 Confirming a match: read, grep and the evidence (2026-10-17)

> Status: written 2026-10-17 (session cb14b056). Built into dev 0.0.1.20 (2026-10-17 01:09) and production 0.6.8.21
> (2026-10-17 12:01) — a string probe of both installed DLLs, 2026-10-18; the dev bot's 🔎 Search topic answered live
> requests with this agent on 2026-10-18 (`MESSAGING.md` §21.10). The m5 suite covers the
> tools, the cut, the literal reader and both surfaces' text (9.8 lists the tests).

**What the user asked.** "Does the search agent read the compact transcript of every session it
matches against? this really gives a confirming perspective if the search matches user's request."
It did not: the model had `search` and `show` only, and a search row carries facts and at most two
160-character snippets (and those only for content matches), so the model showed what matched by
title or path without knowing what the session was about. The user's choices of that day:

- **"Read every candidate but also be able to full-text/grep the transcripts"**: the `read` and
  `grep` tools, and rule 4 (read every session before it is shown).
- **The answer format "C · Evidence cards", variant "C1 · One quote per card"**: the model's one
  verdict sentence, then per session its title, a facts line and ONE quote — the evidence the model
  saw. Rule 5 asks for it (`why`, keyed by id, on `show`); rule 6 makes the sentence a verdict that
  never names a screen.
- **Scope "Telegram and Sessions page"**: both surfaces show the evidence (Telegram:
  `MESSAGING.md` §21.10; the page: below).

**`read`** (`SessionSearchToolset::Read`). Up to 8 ids (`kSessionReadMaxIds`; more are reported,
not read). Each id resolves through the conversation's short ids — or, for a whole session id the
user pasted, as itself — to its transcript: the path a search or grep row recorded
(`KnownSession`), else `Callbacks::transcriptPath`, else `ResolveClaudeTranscriptPath`. Each is
rendered by `RenderTranscriptTurnsFile` at the asked level with `chain` and `agents` OFF (the fork
chain walk reads every older transcript of the folder; subagent transcripts can outweigh the
session's own), on its own detached thread, under a 20 s budget (`kSessionReadBudgetMs`; renders
measured 0.1 to 1.5 s for the copy menu, up to 7 s for the largest). `CutRenderedTranscript` keeps
a transcript that fits `chars` (default 6,000: a median compact transcript is 6,277 characters,
`SESSIONS_AGENT.md` §4.2) whole; a longer one keeps what comes before the first turn (at most a
quarter of the budget), the first turns (two fifths of the rest: what the session was about) and
the last turns (the remainder: how it ended), with `[... N turns left out here ...]` between, and a
turn longer than its share cut with `[... cut ...]`. Each session is one `## Session <id> · <title>
· active <when> · N turns` part.

**`grep`** (`SessionSearchToolset::Grep` → `GrepTranscripts`, `SessionSearch.{h,cpp}`). It reads
what the content search reads (`ClassifyTranscriptLine`): the user's REAL typed prompts, and
Claude's side — text, thinking, each tool call's name and input JSON, each tool result, system
lines — each message cut to 16,384 characters (`kGrepTextBudgetChars`). Case-insensitive; a literal
is one contiguous piece of text, a regex is ECMAScript (`.` does not cross a line break). A regex
that can match empty text is refused (it would match every message); `regex_error` on a message
(MSVC's complexity limit) counts as no match and is reported as `too_complex`. Results: sessions
where the USER typed the text first, then by matching messages, then newest; each row has `hits`,
`user_hits` and up to three `matches` (`by`, `at`, `text`: the match with `context` characters on
each side). Its rows get short ids like a search's (show and read take them); it is not a "latest
search" (`top:N`) and previews nothing on the page.

How it stays fast:

- **The required literal** (`GrepRequiredLiteral`): the longest piece of text EVERY match contains
  that a transcript's raw JSON line holds verbatim (no quote, backslash, control character or lone
  surrogate — what JSON escapes; `Json.h` writes tool inputs with the same escapes, so the
  in-process text and the raw line agree). For a regex, only top-level plain characters count: a
  group, a class, `.`, an anchor or a class escape ends a run; a quantifier that allows zero ends
  it before its character; a top-level `|` gives none; any construct the reader does not follow
  gives none (it never guesses).
- **ripgrep** (`rg -il` on the literal, when it has 3 or more non-space characters) filters the
  files batch by batch (64 files or 256 MB), NEWEST first, and each batch's files are read before
  the next batch is filtered — a grep that runs out of time has read the newest sessions. A batch
  rg cannot do (spawn failure, timeout, exit 2 with no output) is read in full, and rg is not asked
  again. The exit-2 rule is now `RgFilesWithMatches`' too, so the page's content search no longer
  reads a pattern rg refused as "no file matched".
- **The line reader** parses (JSON) only the lines whose raw bytes hold the literal's longest
  printable-ASCII run (ASCII case folding, Boyer-Moore-Horspool): the parse is what a grep spends
  its time on.
- **The budget** (`kSessionGrepBudgetMs`, 20 s) and the request's cancel are checked between
  files, every megabyte, and before every parsed line: MSVC's regex gives up on a catastrophic
  pattern only after ~4 s per message in a debug build (measured, `(x+x+)+y` on 26 x's; 3.3 s on
  20 x's without giving up), so a per-megabyte check could overrun by minutes. A stopped grep says
  so (`stopped`: how many sessions were not read) and keeps what it found.

Not read by `grep` (and not by the page's content search either): a message the user typed while
Claude worked (a `queued_command` attachment), and the subagents' transcripts.

**`show`'s `why`.** An object keyed by the ids as the model writes them (any case, short or whole),
each resolved like an id; one line, cut to 300 characters (`kSessionWhyMaxChars`; the prompt asks
for under 120); the first why written for a session wins; a why for an id that is not shown is
dropped. `onShow(ids, note, whys)` passes them index-aligned; the agent stores them in the snapshot
(`shownReasons`) and in the view file (`shownReasons`, still version 1: an older build ignores the
key), and every Shown event carries them (`SessionSearchEvent::reasons`). hooks.log's `[ai-search]
shown N session(s), M with a why` says whether the model followed rules 4 and 5.

**The page.** A row of the AI list the model showed (never a search's preview: the model has read
none of those) draws its why under the title as a quote: a 2 px gray bar on the left, 11 px text at
72% opacity, one line ending in "…" (`SessAiReasonQuote`, `TerminalPage.AgentSessionsPage.cpp`).
The detail pane shows the whole line under the title, wrapped. `_sessionsAiReasons` holds them
(`_SessionsAiTakeReasons` on a Shown event and on adopting a snapshot; cleared with the list and on
a preview); `_SessionsAiReasonFor` is the one reader.

**The database mode** (`SESSIONS_DB.md` §8.2) gets the same `read` (as `mcp__agentmaster__read`,
after the database's own tools) and the same rules 4 to 6; its own `grep` is the database's.

**Cost.** One more model step per request (the read) and its input: up to 8 × 6,000 characters
(~12,000 tokens) once per request, then cached; more output for the whys (~30 tokens a session).
Not measured live yet.

**Not done.** No live run (the m5 suite and `/Zs` only). `harness_live.cpp` prints each shown
session's why and checks the four tools; the timing of a request with a read is unmeasured. The
Sessions page's rows were not looked at on screen.

### 9.13 Empty "still being indexed" answers (seen 2026-10-17, FIXED 2026-10-18 in §9.15, NOT BUILT yet)

> Status: found 2026-10-17 in the dev bot's 🔎 Search topic (session d1d47b98). **Fixed 2026-10-18** (§9.15):
> fix 1 and fix 2 below were built as proposed (one `SessionCatalogKeeper` per process, never freed; a 90 s wait;
> an error instead of a partial list), the default period became every session, and rule 9 became behavior 10
> ("call the same tool again at once"). Fix 3 (a one-file cold start) is still open. Not in any build yet.

**What the user sees.** A request made after a pause comes back with no session and a sentence like
"I found no sessions ending in an API error, but indexing is still running, so try again shortly."
Asked why it does not wait, the model answered that it cannot: every search returns at once with
what is indexed, and its instructions tell it not to search again.

**The evidence** (dev's `harness\telegram-search.json` and hooks.log; 7 requests, 2026-10-16/17):

| Request | What its calls searched | Shown | The index was complete |
|---|---|---|---|
| 2 · "find session of numsharp benchmarking" (05:50) | 34 sessions, then a 365-day search reached 3,652 | 8 | 53 s after the request |
| 3 · "same but perf in agentmaster" (11:05) | 1 and 5 sessions; the grep 1 | 0 | 25 s after |
| 7 · "session ending in an api error" (19:07) | 4 sessions; the grep read 0 of its 3 in its 20 s | 0 | 102 s after |

Production 0.6.8.21 holds the same code; its Search topic had not been used yet.

**Four causes that add up:**

1. **The index is thrown away when idle.** The bot parks its agent after 10 idle minutes
   (`Messaging.cpp`, `kSearchParkMs`), and `Park` calls `ReleaseCatalog()` before it ends the
   process (`MessagingSearchBridge.cpp`). The page frees the index the moment the last page stops
   showing the AI search (9.6). So nearly every request after a pause starts with no index, and the
   page's agent and the bot's agent each build their own.
2. **A rebuild from nothing is slow.** It reads one sidecar file per session (3,671 files, 10 MB,
   on this machine). hooks.log's `the session index is complete` lines: production (Release) 90
   days in 11.5 to 13.2 s cold and 1.0 s warm; dev (Debug) 90 days in 5 to 102 s, 365 days in 20
   to 200 s.
3. **A search waits about 2.4 s, then searches a sliver.** `CatalogFor` waits up to 15 s
   (`kCatalogFirstWaitMs`) only while NO catalog exists. The keeper's first step publishes after
   the listing of every transcript plus 400 ms of reads (`kCatalogFirstStepBudgetMs`; 5 s after the
   request in request 7), holding the newest 1 to 34 sessions; from then on the limit is
   `kCatalogSearchWaitMs` (2 s), counted from the search's start. Once one search ran out of its
   wait, the request's later calls do not wait at all (`waitedGeneration`). `grep` takes its list
   of transcripts from the same catalog, so it is just as blind.
4. **Rule 9 makes the model give up.** "A result with an `indexing` field does not have the older
   sessions yet. Do not search again for them: show what fits, and say in your sentence that older
   sessions are still being indexed." Over a catalog of 1 to 5 sessions, what fits is nothing.

9.4 made the never-wait choice on purpose, for a page where the user watches the list arrive; the
Telegram topic took it over unchanged.

Not explained: why request 7's grep (a regex with no common literal, so no ripgrep prefilter) read
none of its 3 sessions in its 20 s.

**The fix proposed** (none built):

1. **One index for the process, always loaded.** Move the index keeper out of `SessionSearchAgent`
   into one keeper that both agents read; build it in the background when the app starts, for
   every session rather than 90 days; never free it on a park or a page hide (a park keeps ending
   only the idle `claude.exe`, the ~400 MB part). The 3,671 sidecar files hold 8.3 million
   characters of text: about 25 MB in memory (an estimate, not measured in the app). A refresh of a
   loaded index costs the listing plus the changed sessions (0.1 s in 9.4).
2. **A search waits for the index it needs.** `CatalogFor` waits until the catalog covers the
   period asked (a cap of about 60 s) while the topic and the page show the progress, and every
   call of the request may wait. At the cap the tool returns an error ("the index is not ready yet;
   call again"), never a partial list, and rule 9 says that an unready index is never "no match".
   With 1, this matters only in the first seconds after a start.
3. **Later: a cold start of about a second.** The first item of 9.11's "a cold index is slow": the
   catalog saved as one file and checked against each transcript's size and modification time, as
   a refresh does, so that a start reads one file instead of 3,671.

### 9.14 Windows and tabs, and a prompt that explains itself (2026-10-17; in DEV since 0.0.1.28, 2026-10-18 00:06; "What ## Tools teaches" of 2026-10-18 in DEV since 0.0.1.29, 02:27; not in production)

> **State, checked 2026-10-18 00:20:** another session built dev from `570f5f9c3` (this section's commit) and
> swapped it in as 0.0.1.28 (`Q:\agentmaster-layouts\Debug`, 00:06:49; commit `2f255c532`). A UTF-16LE probe of
> that layout's `TerminalApp.dll` finds `# Instructional Behaviors` and `mcp__tabs__list`, and `duckdb.dll` now
> lies beside `agentmaster-sessiondb.exe` (the `CopyAgentmasterDuckDbToLayout` fix works). Dev's profile still has
> `sessionDbMode` Off, and dev's hooks.log has no AI-search request since the swap: nothing below has run against
> the live model yet. Production (0.6.8.21) has none of it.
>
> **Checked again 2026-10-18 07:05:** another session built `d683a3270` (MESSAGING.md §21.17; it descends from
> `e1702382b`, this section's "What ## Tools teaches") into `Q:\agentmaster-layouts\Debug-B` and swapped dev to
> 0.0.1.29 at 02:27 (commit `5e8a3db24`). Its `TerminalApp.dll` holds `Patterns for grep` and `The git branch is not
> among them` as well as `mcp__tabs__list` (UTF-16LE probe), and `duckdb.dll` is in that layout too. Dev's GUI has run
> from `Debug-B` since 02:27:33 and responds; the restore re-homed 57 tabs, none skipped; no Application error. Still
> no AI-search request on dev since either swap: the teaching, the tabs tools and the three-part prompt have not met
> the live model yet.

> **The user's request of 2026-10-17:** enable the session database's tools in both conversations
> (the Sessions page's and the Telegram Search topic's); add tools that resume or fork a session by
> id — refusing, while more than one window is open, until the user names a window — and place the
> new tab next to a tab chosen from a list of the windows and their tabs (titles, inferred folder,
> newest turn start, newest activity), the same as the tab menu's Fork session; add a tool that
> deactivates ONE tab at a time and only on the user's request; and give the system prompt three
> parts — `# Instructional Behaviors`, `## Tools`, `## Workflow Guidelines` (numbered, covering every
> kind of conversation about sessions and search) — with a model that is descriptive ("I'll 1., 2.,
> 3.") and helpful instead of hasty. Written and tested in the m5 suite and with `cl /Zs`; no build,
> no live model run yet.

**The tabs server** (`AgentMaster/SessionSearchTools.{h,cpp}`; in both modes, last in the model's
list so the search tools keep their places; §9.16 put `mcp__tabs__overview` and `mcp__tabs__status` in front of the
four below on 2026-10-24):

| Tool | What it does |
|---|---|
| `mcp__tabs__list` | Every window — its number (1..N, creation order), `name` (only when the user named the window: AGENT_MANAGER.md *The window name*), short id, tab count, `last_used`, `asked_from`, `agent_manager_page` — and its tabs: `pos`, `title`, `kind` (claude / codex / shell), the session's short id (the same ids every other tool takes), `state` in the Triage Board's words, `dormant`, `adopted`, `dir`, `works_in` (the inferred folder, when it differs), `branch`, `last_turn` (the newest turn's start), `active` (the newest activity), `selected`. Filters: `window`, `dir` (the folder or works_in), `title`; `limit` per window (default 40, at most 200: the selected tab and the most recently active ones, listed in strip order, with a note when tabs were left out). Read-only. |
| `mcp__tabs__resume` | Opens a closed session again as a tab: `id`; `window` (required while more than one is open); `after` (a pos or a session id of THAT window; without it, the end of the strip); `focus` (default false: a background tab, nothing changes on the user's view). An open session is never opened a second time: the result says where its tab is, and `focus:true` brings it to the front. |
| `mcp__tabs__fork` | Opens a FORK (a new conversation that starts with the source's history; the source is untouched) as a tab: the same arguments plus `model` and `turn` (`interrupted` / `uninterrupted`: the user's answer when the fork would continue the source's turn by itself — required then, see the guards below). Without `after` the fork goes right after its source's tab when the source is in that window (the tab menu's Fork session placement), else at the end. |
| `mcp__tabs__deactivate` | Parks ONE tab (the tab menu's Deactivate ▸ Deactivate Tab): `id`, `cut_off_turn`. |

**Guards in code**, not only in the prompt — with bypass permissions nothing else refuses a tool
call (`SDK_HARNESS.md` §5.1):

- With more than one window open and no `window`, resume and fork REFUSE. The refusal tells the
  model not to choose and describes every window ("window 1 (id 8a2b1c3d): 24 tabs, "Agentmaster"
  selected; this request came from it"); a fork's refusal also names the tab of its source. With
  one window there is nothing to ask. `ResolveWindowArgument` takes a number, `#2`, `window 2`, a
  short or whole window id (4 characters at least), and refuses an ambiguous prefix.
- **A window the user named** (AGENT_MANAGER.md *The window name*; `WindowCensus::name`, never "_quake") is described
  by it (`window 1 named "Research" (id 8a2b1c3d): ...`, and `## Window 1 named "Research" (id ...)` in `overview`),
  and `ResolveWindowArgument` takes the name too: whole, trimmed, any case, also after `window` ("window Research"). The
  order: a number in range, then a name (window 2 is never hidden by a window named "2"; a short name is never read as an id
  prefix), then a number out of range is refused, then an id. A name two windows share is refused with the list. The tools'
  schema says so ("its number, its name (when the user named it) or its id"); the prompt's wording is unchanged
  (MESSAGING.md §21.25.8: the Telegram Search topic and the new-thread wizard).
- At most 5 opens (`kMaxTabOpensPerRequest`) and ONE deactivate per request; the request
  generation restarts the counts. A window that refused an open gives its slot back; one that did
  not answer in time keeps it spent (the tab may still open), and the model is told to list the tabs
  before it tries again.
- Deactivate takes one id (a list is refused); a session with no tab, or an adopted tab (a claude
  started by hand in a shell), is refused; a dormant tab answers "nothing to do"; a running or
  needs-approval tab only with `cut_off_turn:true`, after the user confirmed — a park cuts the turn
  off (`HOOKS.md` "Cut-off turns").
- Fork asks about the source's turn (2026-11-06, NOT BUILT; HOOKS.md "Interrupted turns" — the user's
  request "make sure telegram supports the choosing when forking", since the Telegram Search topic's
  assistant forks through this tool): a fork that would continue the source's turn by itself
  (`Callbacks::tabs.forkTurn`, the app's `AssessForkContinuation`: the source Running / Needs approval,
  or its tail continues, with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN` on where the fork runs) is refused
  until `turn` carries the user's answer — `interrupted` (the window arms the fork stop watch: the fork's
  tab locked, ONE Esc the moment it runs) or `uninterrupted` (it runs the turn, beside the original).
  The refusal names the tab, the tool call the fork would run again, both answers, and how to call
  again; a missing window and the turn come in ONE refusal; no tab-action slot is spent on it. An
  explicit `turn` is never second-guessed; any other word is refused. The answer rides
  `WindowToolRequest::forkTurn` to both fork seams. Without the callback (a test) the tool never asks.
  Situation B (2026-11-06, NOT BUILT): a source whose last turn stopped on an API error
  (`ForkTurnFacts::apiError`, with `resumeApiErrorTurns` on) is refused the same way, with the error
  quoted and the take-back explained; the facts are read for an explicit `turn` too, because the answer
  means another action there. Both answers take the error back (the user's rule of the same day:
  "interrupted keeps but replaces error with regular interrupt") — `uninterrupted` =
  `ForkTurnChoice::TakeBackAndContinue` (the window takes the error back in the source's transcript,
  launches the fork with `CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1` and starts it at once), `interrupted` =
  `TakeBackAndInterrupt` (the same, plus the fork stop watch: ONE Esc leaves a regular interrupt where the
  error was).
  Situation C (2026-11-06, NOT BUILT): a source whose last turn the USER interrupted
  (`ForkTurnFacts::userInterrupt`) is refused too, the prompt that would be sent again named —
  `uninterrupted` = `TakeBackAndContinue` (the window takes the interrupt back in the source's file and
  starts the fork), `interrupted` = a plain fork that waits at the interrupt. The window carries out every
  decided answer through `ForkTurnChoiceForLaunch` (a stray `Ask` forks as before).
  Situation D (2026-12-24, NOT BUILT): a source whose cut-off turn lies hidden under rows a resume waits at
  (`ForkTurnFacts::buriedTurn`, HOOKS.md *Interrupted turns*) is refused in the plain words of a turn the fork
  would continue, and its two answers are situation B's actions (`TakeBackAndContinue`, `TakeBackAndInterrupt`):
  the window first takes back what hides the turn in the source's file.

**How a call reaches a window** (`AgentMaster/WindowTabTools.h`; `Engine.h`
`RegisterWindowAgentToolHandler` / `CollectWindowCensus` / `RunWindowTool` / `RunWindowToolOnHost`;
`TerminalPage.AgentSessionsAi.cpp` `_RunAgentWindowTool`):

- Every window registers an agent-tool sink at engine init (detached in `~TerminalPage`). Unlike
  the Telegram bot's fire-and-forget sinks, every request is ANSWERED from the window's UI thread,
  and the engine waits for the answers on the SDK's reader thread: a census 4 s, an open 15 s, a
  park 10 s. A window that does not answer is left out of a census; a sink that throws counts as
  answered at once; a second answer is ignored.
- A window reports only its strip (position, title, session, selected tab): one pass over its tab
  map, never a lookup per tab. The agent fills each tab's session facts (state, folders, branch,
  times) from ONE `SnapshotLiveForCards`, off the UI thread (`EnrichWindowCensus`).
- Resume runs `_ResumeSessionFromDisk`; fork runs the tab menu's `_ForkManagedSessionById` for a
  session the registry knows (Codex-aware, the unsent draft carried) and `_ForkSessionFromDisk`
  otherwise — each now with an explicit strip slot (after the asked tab; a fork after its source;
  else the end — never Terminal's newTabPosition, so the model's report of the place stays true) and
  returning the opened id. The tab opens in the background unless the request asks for focus. The
  folder and title of a session the registry does not know come from its sidecar index, read on the
  tool-call thread. Deactivate runs `_DeactivateTabsFromMenu` with the this-tab scope (its
  focused-tab rule and strip keeper), after the window's own checks (adopted, dormant, a delivery
  holding the input box).
- The page's request carries its window (`SessionSearchAgent::Ask(text, _windowId)`): the list marks
  it `asked_from`, so the model can offer it when it asks — it never takes it alone. A request from
  Telegram has no origin.

**The system prompt** (`kSystemPrompt` / `kDatabaseSystemPrompt`, composed at compile time from
shared pieces so the two modes cannot drift; about 14,000 characters each as built in 0.0.1.28, about
17,500 (page) and 19,100 (database) with the Tools teaching of 2026-10-18 below):

- An introduction, then **`# Instructional Behaviors`** (10, numbered): (1) open every request with
  a plan — "I'll 1. ..., 2. ..., 3. ..." — before the first tool call and in the same message (no
  extra model request), chosen from everything the tools can do; (2) the user sees only the messages
  and the shown sessions, so every finding and action is in words; (3) end with a reply — what was
  found or done, then what the user can do next — plain text, numbered lines, about 1,200 characters
  at most, the shown sessions referred to by number (they follow the reply as cards on a phone, as
  rows on the PC); (4) offer the likely next step as a one-word question; (5) act at once, ask only
  for the user's decisions (which window, which of several sessions, cutting a turn off) as a
  numbered choice; (6) read before showing, never invent an id, a window, a tab or a quote; (7) the
  workspace is the user's: resume and fork only what was asked, deactivate only on an explicit
  request and one tab per request; (8) follow-ups build on earlier results; (9) the user's language,
  local times; (10) the `indexing` note.
- **`## Tools`**: every tool, by group (finding and reading — they change nothing; showing; windows
  and tabs — list reads, the other three change the workspace), with when and how to use it.
- **`## Workflow Guidelines`** (19, numbered): a described session; exact words or an error; a file or
  folder (`who_touched` in the database mode); a period (`timeline` in the database mode); a mark or
  state; a question about what a session did or decided; a follow-up; nothing found; several equal
  matches; resume; fork; the window choice; the place in the window (after the tab it belongs with:
  a fork's source, else the most recently active tab working in the same folder, else a related one,
  else the end); deactivate; questions about the workspace; token use and relatives (`usage` /
  `related`, or "no tool for it" in the page mode); a pasted id; an out-of-scope request; a tool
  error.
- What it replaced: the nine rules of 9.3 / 9.12, whose reply was "exactly ONE short sentence, under
  20 words" — the part the user called hasty. Carried over: the plan before the first call in the
  same message (rule 1 of 2026-10-13, now meant for the user), read before show, a `why` each with the
  user's words first, never "the screen", the `indexing` note. `show`'s result now asks for the reply
  ("what you found or did ..., then the likely next step"), and the step cap rose from 12 to 16
  (list + resume / fork, and one refused call, on top of a search request).

**What `## Tools` teaches** (the user's review of 2026-10-18: "Review if we are using/specifying how to use
each ## Tools smartly. For example, grep various forms of what we are looking for. Look into the rest";
in DEV 0.0.1.29 since 2026-10-18 02:27, not in production). The section first said only WHAT each tool does; it now opens with how the finders match,
because that decides what a call can find and what it costs, and every tool's bullet carries its traps. Every
rule below was read off the code, and the m5 suite checks the code against the prompt's own examples:

- **How the finders match** (a shared head, `AM_PROMPT_TOOLS_HEAD`): case never matters and a word also
  matches INSIDE longer words — `MatchesQueryText` and the database's `Dictionary::TermsContaining` are
  substring matches — so one stem covers a word's forms (`compil` finds compile, compiler, compiling;
  `scanner` finds SessionScanner). The words of one query are an AND, so Claude's own terms, a synonym and the
  user's other language are SEPARATE searches of one step. A rare word beats a common one.
- **All words of a query match in ONE kind of place:** the names and places (title, first prompt, folder, touched
  paths — each word may hit a different one; `SearchIndexFast`), or ONE typed prompt (`SearchHistoryPrompts`), or
  with `deep` ONE message (`SearchTranscriptsSlow`); the database's blocks behave the same. So a folder belongs in
  `dir`, never in `query`: "agentmaster tooltip" misses a session whose later prompts say tooltip, while
  `dir:agentmaster` + `query:tooltip` finds it. On the PAGE the git branch is not a query target at all
  (`SearchIndexFast` never reads `gitBranch`; the old text said it was): it is only the `branch` filter.
- **Patterns for grep** (shared): plain text matches as written (any case, spaces included, nothing to escape);
  one regex catches every form of one thing — endings `drag(ged|ging|s)?`, spellings `colou?r`, separators
  `tab[ _-]?drag` (tab drag / tab-drag / tab_drag / TabDrag), nearness `drag.{0,40}crash`, either slash
  `source.agentmaster`. ⚠ It must keep a plain piece of 3+ letters or digits OUTSIDE every group and alternative:
  that piece is the only thing the grep can narrow by (`GrepRequiredLiteral` / `RegexLiteralRuns` on the page, the
  service's `LongestRegexLiteral`). `(dragged|dragging)` or a top-level `a|b` has none: the page then reads every
  session of the period in full and can stop at its 20 s budget (`stopped`), the database refuses the call unless
  it names `ids`. Words with nothing in common are separate greps of one step; escaping (`0\.6\.8`); an error
  message's most telling fragment, never all of it.
- **Per tool:** search — the default sort's tiers, `deep` for words only Claude wrote or words that must meet in
  one message (tens of seconds over 90 days: narrow it first, grep before it); grep — `in:user` as the best
  evidence, `ids` for candidates, `stopped` / `too_complex`, `limit` / `context`; read — all candidates in one
  call, level `default` for decisions, the middle of a long session through a grep with its id and a read with more
  chars, never the subagents' work; the database's grep (RE2: no lookarounds or backreferences; `roles`,
  `case_sensitive`, `cursor`), search (`scopes`, `fuzzy`, 1-2 character words, `cursor`), who_touched (`op`, 365
  days), timeline (`group`, defaults), session (cheaper than a read), messages (`around` a ref, `order:desc`,
  `roles`, `full`), files, related (`kinds`), usage (never estimate a cost), sql (aggregate in the query); show (ids
  from ANY result, after the reads); list (narrow with `title` / `dir` rather than `limit`; list the target window
  before an open); resume / fork (every tab after a new one moves one `pos` right: several opens in one window pass
  `after` as a session id); deactivate (its id and state from list).
- **Workflows 1, 2 and 8** use it: a described session is searched with other words for it in the same step;
  exact words are grepped as one regex for all their forms; "nothing fits" tries a shorter stem, other words and
  the other language before a longer period, grep and `deep` (or, in the database, `fuzzy` and more scopes).
- **The page tools' schemas** repeat the rules where the model reads them at call time: `query` (one kind of place,
  inside longer words, folder and branch in their filters), `deep` (every word in one message, narrow it first),
  `pattern` (as written), `regex` (a group next to a plain piece, the cost without one), and the search / grep
  descriptions. The database's tool texts (`SessionDbToolDefs.h`) are unchanged: their grep already states the
  literal rule, and a change there needs `kToolRegistryVersion` bumped.
- **Tests:** `TestToolsTeaching` (`tests_tabtools.cpp`) — the teachings in both prompts; the page's
  `MatchesQueryText` (inside longer words, case folded, a phrase only as written) and `SearchIndexFast` (the branch
  never matched; words on different fields match; "agentmaster tooltip" misses); `GrepRequiredLiteral` of every
  good example (`drag`, `compil`, `colo`, `drag`, `crash`, `agentmaster`, `0.6.8`) and of the bad ones (none); the
  schemas. A rule of `## Tools` that stops being true of the code fails there.

**What the user sees of the plan:** the agent turns every text block the model writes before a tool
call into the request's narration (`SessionSearchEventKind::Narration`,
`SessionSearchSnapshot::narration`, at most 2,000 characters, the start kept). The page's strip shows
it above the activity while the request runs, then the reply; the strip's text now wraps every line,
scrolls past 180 DIP and can be selected. The Telegram bridge puts the narration above the answer,
because the service posts nothing while a request runs.

**The session database's tools:** both conversations take them when `sessionDbMode` is On at the
app's start AND the service can start — `SearchDatabaseProfileIfUsable` asks
`SessionDbServiceInstalled` whether `agentmaster-sessiondb.exe` has `duckdb.dll` beside it; if not,
the conversation keeps the page search and hooks.log says why. Every loose layout until 2026-10-17
lacked `duckdb.dll` (the wapproj's Content item never reached a registered build folder), so the
database could not start on any install of this machine; `CascadiaPackage.wapproj`'s
`CopyAgentmasterDuckDbToLayout` copies it now, and `tools\Swap-AgentmasterLayout.ps1` warns about a
layout without it (a warning, so a rollback to an older slot stays possible). The default stays Off:
the first run builds the database (37 minutes on this machine, `SESSIONS_DB.md` §16.4). Switching this
machine's two profiles On belongs to the deploy of a build with the fix (not done yet).

**Tests:** `tests_tabtools.cpp` (`TestTabTools`, 133 checks): the window rules; the four tools on fake
windows (ids, flags, filters, the limit, the refusals, `after` by pos and by id, the default fork
placement, the caps, an unanswered vs a refused open, every deactivate refusal); the engine's
answered fan-out on a local Engine (order, the sink's own id, last-active, a silent window, a throwing
sink, a double reply, one window, the host); both prompts' headings, plan rule, counts, tool names, no
`deep` in the database prompt, ASCII. `tests_harness.cpp` and `tests_sessiondb.cpp` pin what carried
over. Not run yet: the page's XAML, the windows' half (`_RunAgentWindowTool`), a live model.

**Logs** (hooks.log): `[ai-search] tool resume|fork|deactivate <sid8> -> ...` (the agent, with the
outcome), `[nav] ai-tool resume|fork <sid8> slot=N/M [bg|focus]` and `[nav] ai-tool deactivate <sid8>`
(the window), `[ai-search] <conversation>: the session database mode is On, but its service is not
installed ...`.

### 9.15 Searches that never miss: the prompt eval, the engine fixes, the Search Procedure (2026-10-18, NOT BUILT yet)

> **The user's request of 2026-10-18** (after "find proxmox related sess" in the Telegram Search topic answered one
> session "so far", indexing incomplete, and "are you sure?" then found ~140): "Search is not stable, it does not yield
> full results. You are to fix [it]. ... Produce an eval of 5 searches, distinctly different, running on Sonnet 5.5
> medium. Optimize the system prompt to search the best way. Each eval round read the [tool calls], ask yourself
> could the agent have done that better. Optimize a steps guideline. ... Searches must never miss. Use prompt
> engineering techniques to word the system prompt." Written and run against the real model; the m5 suite and the
> live harness are built; the app is NOT built, so neither dev nor production has any of it.

**The eval.** Five queries of five kinds, and four held-out ones the prompt was never tuned on:

| | Query | Kind | Sessions that must be shown |
|---|---|---|---|
| q1 | find proxmox related sessions | a subject that is also a folder | 104 |
| q2 | find the session where I said the home icon used to turn into a return icon | words the user remembers | 1 |
| q3 | which sessions investigated a heap corruption crash (0xC0000374) of Agentmaster? | an error code, one project | 5 |
| q4 | which sessions edited TabDragMath.h? | a file CHANGED | 3 |
| q5 | what did I work on in TraderLab-options between September 26 and September 30? | a period and a folder | 17 |
| h1 | which sessions changed SessionScanner.cpp? | (held out) a file changed | 39 |
| h2 | what did I do on October 12? | (held out) a day | 26 |
| h3 | find sessions where a build failed with LNK2019 | (held out) an error | 20 |
| h4 | the session where I asked to remove netdata | (held out) the user's words | 3 |

- **The answer keys** were built from the transcripts on disk, not from any tool's answer (an "optional" list beside
  each "must" list holds the borderline sessions: showing one is no error, missing one is no miss). They name real
  sessions, so they live outside the repository, with the scorer.
- **A round** = `harness_live.exe --eval <queries.json> --eval-out <results.json> --agent-thinking medium
  [--agent-prompt-file <prompt.txt>]`: every query in a FRESH conversation (`Reset`), Sonnet 5.5 at thinking medium,
  the shared session index warm, every tool call recorded with its whole result. The scorer reports recall over the
  must list, precision over must + optional, and for every miss whether a tool had NAMED the session (the model saw it
  and dropped it) or not (the tools never found it).
- **Each round**, every tool call was read and asked "could the agent have done better?"; a miss the tools caused was
  fixed in the engine, a miss the model caused in the prompt.

**Results** (mean recall over the five; held-out over the four):

| Round | What changed | Main | Held-out |
|---|---|---|---|
| r0 | the app as it was (9.14's prompt, 90 days, a partial index allowed) | 55.3% | |
| r1 | the engine fixes 1-4 below, the old prompt | 72.6% | |
| r2-r5 | the Search Procedure, four rewrites | 96% -> 100% | 100% |
| r6-r7 | the prompt composed from the shared pieces | 95.4% (twice) | 100% |
| r8 | a touched-path row's first prompt; grep rows' folder | 100% / 96% | 100% |
| r9 | "repeat the SAME call to narrow"; `folders`; the read budget | 100% / 100% | 91.7% |
| r10 | the user's words in any form; the deep search, 11x faster; the store wait | 100% / 100% | 100% |
| r11 | the BUILT-IN prompt, no prompt file (the app's own path, 26,869 characters) | 100% | 100% |
| r12 | q6 added (the six below), fixes 7-8 below, the built-in prompt | 100% (q1-q6) | 100% |

Precision was 100% in every query of r10 and r11 but one run of q2 and one of q3, where the model added a session it
labeled "weaker match". A request took 8 to 56 s and cost $0.02 to $0.25. The 56 s were r11's q1: its grep was the first
after a rebuild, with the file cache cold, and it read all 346 candidates in 38 s (before the read-budget fix, the same
call answered "stopped" having read none); warm it takes about 3 s.

**The kit** for the next change is in the repository: [`tools/ai-search-eval/`](../../tools/ai-search-eval/README.md)
— the queries, the scorer, `pieces.txt` (the prompt's SOURCE: the `AM_PROMPT_*` macros are generated from it),
`gen_prompt.py` and `splice_prompt.py`, and the loop (edit the pieces, render a candidate, run main twice and held-out
once, splice the winner, run once with the built-in prompt). The answer keys name this machine's sessions and stay out
of the repository.

**What the engine got wrong, and the fixes** (`SessionSearchAgent`, `SessionSearchTools`, `SessionSearch`):

1. **The index** (9.13): ONE `SessionCatalogKeeper` per process (`SharedSessionCatalogKeeper`), read by both
   conversations, built for every session at the bot's start, never freed by a park or a page hide. A tool call waits
   up to 90 s (`kCatalogSearchWaitMs`) for an index that reaches back as far as it asks, is fresh, and carries the
   session store's titles, tags and favorites (the first step of a process is published before the store was read: a
   search on it matched no tab name the user gave a session). Over an index still being read the tool searches
   NOTHING and answers an error that tells the model to call again (that call waits again) - never a part.
2. **The period.** The default is every session (`kSessionSearchDefaultDays` 0, search and grep): 19 of q1's 104
   sessions were older than the old 90 days, and the model never thought of a longer period. A period now OVERLAPS a
   session's activity (last active at or after its start, begun at or before its end): a session begun before the
   period and resumed after it is in. Each row of a dated search says `in_period` - its own messages and prompts
   inside the period, or "none: it only spans the period" (`ReadPeriodActivity`, a byte scan; a fork's copied lines
   are skipped).
3. **The limits.** search 30 rows by default, 200 at most, and `more` when the limit cut them; grep 20 / 100, the rest
   in `also` (up to 150 one-line rows: id, title, folder, how many messages match), and `folders` - the matches per
   folder - when 10 or more matched; show takes 300 ids. The Telegram answer lists the rows past its cards as plain
   lines, packed into messages of 3,500 characters (MESSAGING.md §21.20).
4. **grep.** Every alternative of an alternation keeps its own prefilter key (`GrepRequiredLiterals`:
   `0xC0000374|heap.?corrupt` reads only the lines holding "0xC0000374" or "corrupt"; `qm (create|start)` gives "qm
   create" and "qm start"); plain text with a regex escape (`TabDragMath\.h`) also matches unescaped; ONE ripgrep over
   the whole projects folder (0.7 s warm for 12 GB) instead of one per 64 files; several reader threads; a line whose
   only copy of the word is its `cwd` field is never parsed (every line of a session launched in `K:\source\proxmox`
   holds "proxmox"); `in:edits` matches only the paths of the files Claude edited or wrote (q4: "edited", not
   "touched"). The 20 s read budget starts AFTER that ripgrep: cold, it took the whole budget, and a grep for
   "proxmox" answered `stopped` having read 0 of its 346 candidates (3 s warm).
5. **The evidence the model needs.** A shown session the model gave no `why` gets the evidence its results showed
   (`KnownSession::evidence`, ranked: the user's own words, an edit of the file, the folder with the first prompt, a
   touched path, Claude's words, the title, a listing's first prompt). Grep rows carry their folder (`dir`): to judge
   "of Agentmaster", the model twice re-grepped inside `dir:agentmaster` with a shorter pattern and lost a session.
   A search row that matched only a TOUCHED path carries the session's `first_prompt`, cut around the word: three
   forks of a proxmox conversation matched on a path alone (the history-prompt search knows no fork's copied prompts),
   and the model filed them as "a path in a listing".
6. **The deep search** (`deep:true`, and the Sessions page's slow content phase, `SearchTranscriptsSlow`): a line is
   parsed only when its raw bytes hold every plain term (the grep's prefilter), the files are read by several
   threads (the hits still in the refs' order), and each term's ripgrep round runs once over the projects folder.
   "home icon return" over every session: 79 s -> 7 s, the same 127 matches.

**The Search Procedure** (`## The Search Procedure`, seven steps, between the behaviors and `## Tools`; the
introduction now states the duties: completeness first, evidence second, speed third). Its rules, and the eval
failure each one answers:

1. **Read the facets** - subject, remembered words, error, file, folder, period, mark. A word that names a project or
   folder (proxmox) is both a subject and a folder.
2. **Cast a wide net in the FIRST step**, every call at once: the subject's stem over every session, the folder's own
   listing, other words for it, a grep for remembered words (`in:user`) or an error, `in:edits` for a changed file,
   a dated listing for a period. (r0: one search of 15 rows for "proxmox".)
3. **Make every list complete before judging it:** raise a cut search's limit, read `also`, rerun a `stopped` grep
   narrower, call an unready index again. A long list is no reason to narrow - its rows say their folders. To narrow a
   cut list, REPEAT THE SAME CALL with dir, a period or ids added: "grep 0xC0000374|heap.?corrupt again with
   dir:agentmaster, never 0xC0000374 alone" (r6-r8: the model narrowed to the bare code twice and lost a session that
   said "heap-corruption fail-fast"). The candidates are the union of every list.
4. **Sort by evidence:** strong (the asked folder, a title or first prompt naming it, a prompt the user typed, an edit
   of the file, activity in the period) is kept; "to check" (only Claude's text, a tool's output or a touched path) is
   checked - grep the subject in those ids, or read them; never left out on a guess.
5. **Check before showing:** an unasked period, a list still cut, other words not searched, every strong candidate
   kept (small ones too), every fork and continuation kept, nothing shown that is a passing mention.
6. **Show every one, in ONE call, best first** - never a sample or one representative of similar sessions (r6: three
   forks dropped as "representatives"); for one particular thing (the words said, the file edited, the error hit)
   only exact evidence, near misses named in the reply; the user's words count in any form - a line of a pasted
   table is their words (h9: "Remove entirely Netdata" inside a pasted table was filed as "you did not ask for it").
7. **Reply** with how many fit, how they group, what was left out and why, and the next step.

Behavior 10 replaces 9.3's rule 9: a result that says the index is still being read searched nothing - call again,
never answer from it. Workflow 4 (a period) reads the sessions before summarizing them (level minimal, 2,500
characters, up to 24 sessions in three parallel calls) and leaves out the ones whose `in_period` is none.

**How the prompt is made:** it is composed at compile time from the shared pieces (`AM_PROMPT_*`), the page and the
database modes from one text; the eval ran the page mode's prompt from a file (`--agent-prompt-file`), and the pieces
are generated from the winning file, so the built-in prompt is byte for byte the one that scored. The database mode
shares the procedure's steps 1 and 4-7 and has its own step 2-3 (its tools); it was not run against the eval.

**Tools for the next round:** `harness_live.exe --eval` (above); `harness_live.exe --tool <search|grep|read>
'<arguments JSON>' [--tool-out <file>]`, one tool call over this machine's sessions with no model, timed (a grep is
then timed per candidate file too); `--index` with no days now times every session.

**Tests** (m5): the every-session default and the clamps; the tier order with an old session; a period's overlap and
`in_period` (a span, a session inside it, an unchecked row says nothing); a touched-path row's `first_prompt` and its
auto-why; a search or grep over a partial index searches nothing; the auto-why of `show`; grep's `in:edits`, the
cwd-only word, `folders`, the `also` folders, a row's `dir`; `GrepRequiredLiterals` (the optional spellings of fix 8:
`tab[ _-]?drag`, `colou?r`, the 16 of `better[ _-]?clip[ _-]?board`, a case-only class, a range, a repeated class) and
`GrepUnescapePlainPattern`; a grep of optional spellings over scratch transcripts (two spellings found; a copy in the
cwd field and the words apart not);
the deep search over 70 transcripts (order, case, a Hebrew term, two terms, a cancel); the prompt's procedure and the
schemas (`tests_tabtools.cpp`).

**q6, the dev bot's empty first answer** (2026-10-18, after the commit of the work above; NOT BUILT yet either).

> **The user's report** (the dev bot's Search topic, 12:36): "find betterclipboard session" answered that nothing
> was found and that older sessions were still being indexed; "Check again, case insensitive" then found many
> BetterClipboard sessions, showed 8 "though there are more", and said 5 of its reads timed out. "Kindly eval this
> as-well, we failed on first try to get any result."

What the dev bot ran (DEV 0.0.1.29, which predates all of 9.15; its record `harness\telegram-search.json`): the first
request's three searches (`betterclipboard`, `better clipboard`, `dir:betterclipboard`, 365 days) each ran over an
index of ONE session (`"searched":1`, the keeper's first step after a rebuild) and found nothing: fix 1 above. The
second request searched an index that reached back to 2026-08-21 (40 matched), its grep `better[ _-]?clip[ _-]?board`
read 4 of 1,166 sessions in its 20 s, and its read of 8 sessions at level minimal left 5 "Not read: rendering it took
longer than 20 s".

**q6 in the eval** (`tools/ai-search-eval/queries.json`): the 35 sessions launched in `K:\source\BetterClipboard` must
be shown; the 328 others whose text names it in any spelling (a request to add it to another project, tool output
listing the folder, an injected catalog listing) are optional. 100% recall in 7 of 7 runs - 3 on the engine above, 3
after fix 7, and r12 after fixes 7-8 - with precision 100%, 13-22 s ($0.08-0.13) a run but one of 44 s (the run whose
grep fix 7 answers): three searches (the name, the name with a space, `dir`) and one show of all 35, plus 4 to 6
sessions elsewhere that worked on the project.

7. **A cold file cache killed the folder-wide ripgrep** (q6's third run): it ran into its 30 s timeout
   (`kRgTimeoutMs`), was killed, and the grep answered `stopped` having read 0 of 3,696 sessions. Measured with the
   new log line: 37.5 s and 51.7 s with the transcripts out of the cache, 0.4 s warm (8.9 GB of transcripts here,
   about 7 GB of RAM free; a build evicts them). The run has its own bound now, 120 s (`kRgTreeTimeoutMs`); the read
   budget restarts when it ends, whether it filtered or failed (a failed run leaves the batches the whole budget); a
   run of 5 s or more, or a failed one, writes `[grep] ripgrep over the projects folder: N file(s) in M ms (slow: the
   transcripts were not in the file cache)` to hooks.log. A first grep after the cache was emptied now takes about a
   minute and reads every candidate.
8. **Optional spellings are keys.** `better[ _-]?clip[ _-]?board` was keyed on "better", which 1,889 of the 3,696
   transcripts hold. `GrepRequiredLiterals` now multiplies a segment by an optional character (`colou?r`: color,
   colour), by a class of up to 8 plain characters taken once or optionally (`[ _-]?`), and by an optional group of
   plain alternatives, up to 32 spellings; a key that holds another key is dropped (`drag(ged|ging)?` is keyed on
   drag alone, `TabDragMath\.h` on TabDragMath); and the line reader searches each line once for the text all the
   keys share (`GrepRun::anchor`, here "better"), then checks the spellings at each hit. The grep now has 363
   candidates instead of 1,881 and finds the same 138 matching sessions; warm it takes the same 4.5 s (the time goes
   to the few huge transcripts that hold the name either way), and cold it reads 1,518 files fewer.

**The read time-outs, and the dev bot's grep, are the Debug build.** The dev install is a Debug build; production and
the eval's harness are optimized. Measured with a Debug build of the harness (`/Od /Ob1 /MDd /RTC1`, the Debug
configuration's flags): the dev bot's read of 8 sessions takes 20 s and leaves 2 unread (0.57 s optimized, all 8 read;
alone, the 43 MB session renders in 6.4 s and the 35 MB one in 9.5 s); a grep in one 10 MB transcript takes 1.3-1.5 s
(0.1 s optimized); the whole BetterClipboard grep read 1 of its 363 candidates in its 20 s, and took 1,188 s with no
budget (4.5 s optimized). Per file Debug is about 14 times slower, and its reader and render threads gain nothing
from running in parallel: the debug heap serializes their allocations. Nothing was changed for it: a search's
quality measured on the dev bot is lower than production's.

**Still open:** a near miss is still shown now and then with an honest "weaker match"; the deep search remains the
slowest finder (7 s warm over every session); a cold start still reads one sidecar file per session (9.13's fix 3);
a first grep after the transcripts left the file cache waits about a minute for the folder-wide ripgrep (it reads all
of them; the session database of SESSIONS_DB.md is the way past it); the Debug build's grep and read rarely finish
over large sessions; the database mode's procedure was never evaluated; nothing here has met the app's XAML or a
Telegram chat.

### 9.16 Overview and status: what the open sessions are doing now (2026-10-24; in dev since 0.0.1.36, not in production)

> **The user's request of 2026-10-24**, after a study of what the agent can reach (8 tools, no shell, no CLI) and of
> the `agentmaster` CLI: "Add the following tools but have them accept either scalar or vector of values and respond
> accordingly structured. 1. status - make sure search provides status of the agent, age since last active (same as
> MOST RECENT filter) 1.a. also update across to 32 sessions and not 8 2. overview - shows all windows and in a list all
> the tab titles grouped per workdir with full infograph like status, turns, ctx and more necessary info composed as an
> md response that present the data to the agent. The overview should be accessed when user mentions, window, tab, or
> open session." Written and tested in the m5 suite and with `cl /Zs`; no build, no live model run, no eval round.

**Two new tools on the tabs server** (`AgentMaster/SessionSearchTools.{h,cpp}`; both read-only, both in the page mode
and the database mode; the server's order is now overview, status, list, resume, fork, deactivate):

| Tool | What it does |
|---|---|
| `mcp__tabs__overview` | Every window and its tabs as ONE Markdown page (`RenderWorkspaceOverview`): a head (the time, the windows and tabs in all, the filter, the listed sessions counted by status plus dormant / unread / queued, what the columns mean); per window a `## Window N (id x)` section (tab count, "M listed" under a filter, the selected tab, the Agent Manager page, used last, asked from); in it one `### <folder>` group per working folder (`works_in`, else `dir`), the groups with the most recent work first (the newest MOST RECENT key among their tabs), each a table in strip order: `pos`, `title`, `id`, `status`, `age`, `turns`, `ctx`, `model` (without `claude-`, with the effort), `queue` (the count and the runner), `notes` (selected, unread, draft, pinned, compacting, adopted, codex, an error's text); the shell tabs of a window last, on one line. Filters: `window`, `dir`, `state`, each ONE value or a LIST (OR inside one, AND across them). |
| `mcp__tabs__status` | What up to 32 sessions are doing now (`kStatusMaxIds`), open or closed: `status`, `since` (when the status last changed this run), `age` + `last_active` (the MOST RECENT key), `tab` (window, pos, selected, dormant, adopted), `kind`, `dir`, `works_in`, `branch`, `turns`, `ctx`, `model`, `effort`, `heartbeat` (Claude's own, with what it waits for), `compacting`, `unread`, `pinned`, `fav`, `tags`, `asked_question`, `error` (with the HTTP status), `last_reply` and `recap` (cut to 240), `draft` (160) with `draft_seen`, `queue` (`waiting`, `next` — the first line —, `runner`, `next_goes`: why it has not gone out), `runner` when nothing is queued, `forked_from`, `continues` (`id`, `via` clear / handover), `created`, and a `note` for a session Agentmaster never ran. `ids` as ONE id answers that session's object (with `now` in it); a LIST (an array, a JSON list in a string, or ids separated by commas or spaces) answers `{now, count, sessions, unknown, not_reported}` in the order asked. `id` is read like `ids`. |

**Search rows say it too** (the user's "make sure search provides status of the agent, age since last active"):
every row of `mcp__sessions__search` now carries `status` and `age` (`FormatSessionSearchResult`'s new `live` map,
filled by one BRIEF facts read for the rows). A session open in a tab says its tab's status and its age since its
newest turn started or ended, or it last asked for an approval or was answered (the MOST RECENT key); any other row
says `closed` and its age since its newest message
(its `active` time); a session the catalog lists as open but no facts describe says `open`. In the database mode the
service's rows get the same two fields, put in before their `active` (`AddLiveFactsToDatabaseRows`; a closed row
gets only `status`, the database's own `active` being its time).

**One value or a list** (the user's "accept either scalar or vector of values and respond accordingly structured"):
the schemas say it with `anyOf` (Claude Code checks no call against a schema; `ReadOneOrMany` reads both forms, a
whole number as one value, a string holding a JSON list as the list, and for `ids` also several ids in one string).
`status` answers one object for one id and a list for a list (a one-element ARRAY still answers a list); `overview`
answers one Markdown page whose window sections follow a `window` list in the order asked.

**The words, one rule each** (pure, in `SessionSearchTools.h`, shared by the overview's columns, the status objects
and the search rows):

- `SessionStateWord`: the Triage Board's words — running, waiting for you, needs approval, error, idle, done (the
  agent's `TabStateWord`, the list tool's `state`, now reads this one table).
- `SessionStatusPhrase`: the state word; `" (dormant)"` added for a tab whose agent is not started (it starts when the
  tab is entered; an adopted tab is never dormant); `closed` for a session with no tab; `open` for a tab whose state
  is not known.
- `age` = `MostRecentSortKeyMs` (SessionModels.h): the newest of the last turn start, the last turn end and the last
  needs-approval edge (the session started asking for an approval, or was answered: SIDE_PANEL.md §2 *Needs approval
  counts as activity*, 2026-11-21), else the decay anchor — the order the Manager's tree and board and the side panel
  show under MOST RECENT. A running turn's age is therefore the time since it STARTED, or since it last asked or was
  answered, while the list tool's `active` moves with every tool call. ⚠ The prompt still words the overview's `age`
  as "since its newest turn started or ended" (`tools/ai-search-eval/pieces.txt`): rewording it needs the eval's run
  (a scored prompt file), so it was left as it is.
- `SessionLooksUnread`: Mark Unread, or a state that needs the user (waiting for you, needs approval, error) reached by
  activity newer than the user's last visit of its tab (`readUnixMs < lastActivityUnixMs`, the Waiting-for-you decay's
  test). `readUnixMs` is transient: after a restart every waiting session reads unread until its tab is visited. It is
  the registry's read stamp, not a window's flash ring.
- `SessionRunnerWord`: `auto`, `paused`, `held` (a pause that ends by itself: an interrupt's hold, Auto again on the user's
  next message, or an error's, Auto again once the session works — DELIVERY.md §14, §22), each
  with ` (Pause all on)` while the global pause holds; none for a managed Codex (it has no runner).
- `DescribeQueueWait`: why the next queued prompt has not gone out, from the scheduler's own `DecideAdvance` (the same
  pure function the runner acts on) in plain words — Pause all, the runner paused for this session, an interrupt's
  hold, an error's hold, the pause after an undelivered prompt, no open tab, a dormant tab, "after the running turn ends", "after the user answers what the session asks", an
  error, claude ended, the user typing, the send budget, a delivery in flight, a menu open, the box not visible, the
  last prompt not picked up yet, the Send-now-only gate, a question waiting for the answer, the 40-second status or
  queue settle, the send spacing — or "it goes out now". A reason it does not know reads `the runner holds it: <the
  runner's words>`, so a new gate is never hidden.
- `SessionLiveFactsOf`: the status object's facts from one registry record (the texts cut: the last reply and the
  recap to 240 characters, the draft to 160, the next prompt's first line to 120).

**The overview's budget** (`kOverviewMaxChars`, 48,000 characters, about 16,000 tokens; a tool result over Claude
Code's ~25,000 tokens would be cut): a page over it is made again with its QUIET tabs folded into one line per folder
— idle or done, not selected, unread, pinned, compacting, queued, without a draft or an error — first the ones quiet
for over a day (`Quiet for over a day (N): pos title [id] age; ...`), then every quiet one (`Quiet, idle or done
(N): ...`), then without their ages; still too long, it stops at the budget and says how many tabs (and windows) it
left out and how to narrow the call. A tab's words for the `state` filter: its state word, `dormant`, `unread`,
`queued`, `draft`, `pinned`, `compacting`, `shell` for a tab with no session; a value matches a word it equals or,
with 3 characters or more, is part of (`waiting` matches waiting for you; a 2-character value must be a whole word).
A folder filter leaves the shells out; a window with nothing listed is left out unless the call named it.

**Where the facts come from in the app** (`SessionSearchAgent.cpp`, on the tool-call thread, never a UI thread):

- The census's session half (`EnrichWindowCensus`) also fills the overview's columns (`WindowTabInfo` gained
  `mostRecentUnixMs`, `turns`, `contextTokens`, `model`, `effort`, `queued`, `runner`, `unread`, `draft`, `pinned`,
  `compacting`, `errorMessage`): the queue counts from a second lean registry copy (`SnapshotLiveForScan`, whose queue
  keeps every open prompt; the cards' copy has no queue), Pause all from the scheduler, the turns — and a context size
  the registry has not read yet (a dormant tab) — from the shared session index as it stands (`IndexLookup`, over
  `SharedSessionCatalogKeeper()->Current()`: never waited for; in the database mode, which builds no index, the turns
  read `-`).
- `Callbacks::TabTools::facts(ids, full)` (`MakeEngineTabTools`): BRIEF (search rows: one `SnapshotLiveForCards` for up
  to 200 rows, only the live sessions answered) or FULL (status: `Get` per id — the whole record, for the queue, the
  reply and the recap — plus `LastHumanInputUnixMs`, Pause all, the index's entry for the turns, a missing context size,
  the fork source, the tags and the star; a session the index does not hold yet gets its own sidecar,
  `IndexEntryForSession`, which may parse a grown transcript; a session only Claude Code knows is reported from its
  index entry, `managed` false). The status tool asks the census (a hop to the windows' UI thread) only when one of
  its sessions is open.
- The cost added to every census (list, resume, fork, deactivate too): one more lean live copy and an id lookup over
  the index (~3,600 entries): a few milliseconds per call.

**The prompt** (`tools/ai-search-eval/pieces.txt`, generated into the `AM_PROMPT_*` macros by `gen_prompt.py` and
`splice_prompt.py`): `SHOW_AND_TABS` opens with "overview, status and list only read" and gains the two tools' bullets
— overview "Call it FIRST whenever the user mentions a window, a tab or an open session", status "up to 32 sessions
... ids takes one id (one object back) or a list (a list back)"; workflow 5 sends "what runs in the tabs right now"
to overview; workflow 15 is now "A request that mentions a window, a tab or an open session, or asks about the
workspace": overview narrowed by window, dir or state ("what needs me" = `["waiting for you","needs approval",
"error"]`), then status for the sessions the answer is about; `TOOLS_PAGE` and `TOOLS_DATABASE` name the rows' status
and age. The page prompt grew from 26,869 to 28,098 characters (MSVC's literal limit is the m5 suite's 30,000), the
database prompt from 26,195 to 27,399; still nineteen workflows and ten behaviors. The tools' full contracts live in
their descriptions and schemas, which do not count against that limit. ⚠ No eval round was run (its queries are search
requests, which the change touches only by two more row fields); run one before relying on the prompt (the README's
"A round").

**Tests:** `tests_tabtools.cpp` — `TestLiveFactsRules` (the words, the phrase, unread, the runner, the queue count, the
queue wait over DecideAdvance's gates, the facts of a record with its model / error / draft / reply / fork source /
Codex) and `TestOverviewAndStatus` (the server's tools and schemas; the page's head, sections, folder groups in MOST
RECENT order, rows and shells; every filter as one value and as a list, the string-held list, the 2-character rule, the
errors; the three fold levels and the size limit; status as one id and as a list, its tab, queue, lineage, unknown
ids, the 32-id cap, the census asked only for an open session; the database mode's rows); `TestPrompts` pins the new
rules; `tests_harness.cpp` pins the rows' status and age with and without facts. Run isolated on 2026-10-24: 9,914
checks, the 3 known TestTaskbarBadge failures and nothing else. `cl /Zs` with the last Debug build's recorded lines
(`/W3 /WX` and the warnings-as-errors list) passed for SessionSearchTools.cpp, SessionSearchAgent.cpp, Engine.cpp,
MessagingSearchBridge.cpp and three TerminalPage units (with the PCH); a planted unused local in
`RenderWorkspaceOverview` failed there with C4189.

⚠ **The next build should purge**: `WindowTabTools.h`'s `WindowTabInfo` gained members, and the struct crosses from
the windows' code (TerminalPage, whose header includes it) to the engine (Engine.cpp, SessionSearchAgent.cpp).

**Open:** nothing here has met the live model or a build; `turns` is not known in the database mode and for a Codex
session (its rollout is not in the Claude index); the Telegram Search topic shows the model's reply only, so the
overview's tables reach the user through the model's words.

### 9.17 The conversation log: every request written down whole (debug mode; 2026-11-05, NOT BUILT yet)

> **The user's question of 2026-11-05:** "Do we have logs of the sessions of AI so we can review and analyze? say only
> enabled in debug mode."

**What there was.** No record that keeps a request whole: the conversation's record (`<profile>\harness\<name>.json`,
`HarnessRecord`, the digest's source) keeps 400 items and only a 2,000-character preview of each tool result, and a reset
deletes it; hooks.log has one `[ai-search] ask[N]` line (the request's first 200 characters), the `shown N session(s)` line
and the harness's `turn N done` line; the eval's `--eval-out` (9.15) records whole calls, but only for its own queries in a
scratch run. Nothing showed why a REAL request missed a session or took 50 s.

**What it is** (`AgentMaster/SessionSearchLog.{h,cpp}`): every request of a conversation as JSON lines —
`<profile>\harness\logs\<conversation>-<yyyy-MM-dd>.jsonl`, one file per conversation per local day, appended
(`FILE_APPEND_DATA`, readable and deletable while it is written; a crash costs at most the line being written, and a
request that never ended still shows every step it took).

- **When: debug mode only.** `SessionSearchLogDirIfDebug()` asks `Profiles::IsDevOrDebugPackage()`, the one gate of
  developer-only features — the dev install always; a release with Settings ▸ About ▸ "Enable Debug Mode", `--debug` or
  `AGENTMASTER_DEBUG`, from its next start. Off otherwise (no log object exists): the lines hold the user's own words and
  whole transcript excerpts. Both conversations: `SharedSessionSearchAgent()` (the Sessions page and the side panel,
  `sessions-search`) and the Telegram Search topic's (`telegram-search`, `MessagingSearchBridge.cpp`). It is the gate's first
  consumer since the Prompt Queue Runner left it on 2026-10-09 (`ProfileBootstrap.h`, SETTINGS.md `debugMode`).
- **Kept 30 days** (`kSessionSearchLogKeepDays`): at a log's first line of a process, its conversation's files dated before
  today less 30 days are deleted — only names of the exact shape `<conversation>-yyyy-MM-dd.jsonl`, never another
  conversation's or anything else in the folder.
- **The lines** — every one has `v` (the format, 1), `kind`, `at` (local time), `t` (unix ms), `conv`, `epoch` and `turn`:

| kind | When | Its fields |
|---|---|---|
| `start` | the log's first line in this process | `build` ("0.0.1.42 dev"), `pid`, `keep_days` |
| `ask` | a request was sent | `text` (whole), `origin` (the asking window; "" from Telegram), `thinking`, `model` |
| `narration` | the model wrote text before a tool call (its plan) | `text`, `at_ms` |
| `call` | a tool call starts | `seq`, `tool`, `arguments` (as the model sent them), `at_ms` |
| `result` | its answer | `seq` (its call's), `tool`, `at_ms`, `ms` (the call's own duration), `error`, `chars`, `result` (WHOLE) |
| `show` | the model showed sessions | `ids` (whole), `whys` (index-aligned), `note`, `at_ms` |
| `end` | the request ended | `status` (answered, failed, interrupted, reset), `answer`, `elapsed_ms`, `turn_ms`, `thinking_blocks`, `thinking_tokens`, `usage` (`input`, `output`, `cache_read`, `cache_write`, `cost_usd`: this request's share; `context`, `window`) |
| `process` | a claude.exe came up | `model`, `cli`, `permission` |
| `compacted` | Claude Code compacted the conversation | `pre`, `post`, `ms` |
| `failure` | a start, protocol or turn failure | `text` |
| `reset` | ⊘ threw the conversation away (`epoch` = the new one) | — (each request still open ended first, `reset`) |
| `thinking` | the thinking level changed | `level` |

- **How it is fed** (`SessionSearchAgent.cpp`): `Ask` (after `Send` gave the turn; the conversation's usage then is the base
  of the request's share), `OnHarnessEvent` (the harness's own ToolCall / ToolResult events — ToolResult carries the WHOLE
  text, where the record keeps 2,000 characters — and TurnCompleted, Ready, Compacted, Error and error notices; the
  narration before its call), `OnShow` (the whole ids the model's short ones resolved to), `Reset` and `SetThinkingLevel`.
  Every call is made OUTSIDE the agent's mutex, so the file writes (under the log's own lock) never hold up a page's
  `Snapshot()`. A superseded request's end, which the agent ignores, still ends that request in the log.
- **Pairing**: a call's `seq` pairs it with its result — the oldest open call of the same tool gets it (the SDK's reader
  thread runs a tool's calls in order); a result whose call the log never saw has `seq` 0 and no `ms`.
- **What it costs**: one file append per line (10 to 30 a request); a request with reads and greps writes 50 to 300 KB (the
  whole results). Off, nothing.
- **Reading it**: `tools/ai-search-eval/review_log.py [<file or folder> …]` — a review per request (the request, the plan,
  every call with its own duration, its result's size and counts, the shown sessions with their whys, the reply, tokens and
  cost); `--full` (every result whole); `--summary` (one line per request, then how requests ended, median and p90 time, the
  calls per tool with their median durations, the why coverage, the cost); `--eval-json OUT.json` (harness_live's
  `--eval` results format: `score.py` then scores REAL requests against an answer key — the eval kit's README, "Live
  requests"); `--conv`, `--since`, `--last`. With no path it reads the dev profile's folder, then the release one's.
- **Tests**: `TestSessionSearchLog` (`tests_harness.cpp`) on a scratch folder with a test clock — one request's whole story
  in order (start, ask, narration, two calls of one tool, two results paired by seq with their own durations, a 5,000-
  character result kept whole, show with index-aligned whys, end with the request's own usage share), a line break kept
  inside one line, a superseded request ended as interrupted, a result no call opened, a reset ending the open request, a
  file per local day with no second start line, the prune (only this conversation's dated files past 30 days), `keepDays` 0,
  a folder created at the first line. `review_log.py` ran on a hand-written sample (every mode, a bad line, an open request).
- **Not done**: no build; no line from a real request yet. After the dev build, a request should leave the `[ai-search]
  sessions-search: the conversation log is ON (debug mode)` line in hooks.log and `<profile>\harness\logs\
  sessions-search-<date>.jsonl` with a start line and the request's lines through its end.

---

## 10. The folder filter

> Written 2026-10-12; built into dev 0.0.1.6 (2026-10-13) and production 0.6.8.20 (2026-10-17), and in both installs
> today — a string probe of both DLLs, 2026-10-18 (before that it was checked with `cl /Zs` against the last Debug build and
> the m5 harness); no on-screen check is recorded. The user's request: "add a folder filter dropdown which pops up a
> dropdown menu in the sessions search as a filter with OR between each path. The paths are a list
> split to two 50%/50%, first is the recent sessions workdir/inferred workdir and second is the most
> commonly used from all sessions. We need the user to be able to add a folder/s that sessions were
> working in (workdir/inferred workdir)."

### 10.1 What the user sees

- **`📂 Folders ▾`** in the filters row, after **Favorite** and before the window button. It wears the
  checked accent while a folder is picked; its label then names the one picked folder (a long name
  ends in `…`) or says `N folders`.
- A click opens a **dropdown** under it (`_OpenSessionsFoldersPopup`):
  - a **find box**: every word must appear in a folder's path (case- and slash-insensitive). **Enter**
    (or **+**) adds the top match of the RECENT half; a typed **absolute path** (`K:\x`,
    `\\server\share\x`) adds that folder itself, in the sessions' own spelling when one of them uses it;
  - the **list, split 50% / 50%**: **RECENT** on top (the folder whose newest session was active last
    comes first; the row shows that age) and **MOST USED** below (the folder more sessions worked in
    comes first; the row shows the count). Two equal Star rows make the split exactly half and half;
    each half scrolls on its own. Both halves hold the same folders in two orders;
  - one **hint** line (what Enter adds, why a list is empty, "still finding where some sessions
    worked…"), the **picked folders as chips** (`name ✕` removes one — also a picked folder that no
    list shows), **Include subfolders**, and **Clear**.
- A click on a folder row picks it or removes it; the dropdown stays open for the next pick, and the
  rows are re-marked in place (a keyboard user keeps the focused row). **The picked folders combine
  with OR** — a session in ANY of them is listed — and the folder filter as a whole **ANDs** with the
  search, the toggles and the other facets (`_SessionsRowPassesRowFilter`).
- The `✕ filter` chip reads `folder A or B` (plus `(+ subfolders)`), and the count line notes
  `· filtered`. The chip's click and the row menu's "Clear filters" drop the folders with every other
  facet; **Include subfolders** keeps its setting (a preference, not a pick).
- A row's tooltip and the detail pane say **`Works in → <folder> (inferred from its tool calls)`** when a
  session's inferred folder differs from its launch folder.
- Keys: Escape closes (the focus returns to the search box), Tab cycles inside the card, the arrow keys
  move between its controls (XY focus). The page's Up/Down row navigation stands down while the
  dropdown is open.
- Closed by a press outside the card (one `handledEventsToo` hook on the page host — the Tags panel's
  recipe), Escape, the toggle, the page's Back and a tab switch (the overlay's dismiss hook). Nothing is
  persisted: like every facet it resets at restart.
- Tooltips inside the card render in the page's description panel (the card is a LocalTooltip scope of
  the page); in the cramped fallback the floating tips wait 3 s, the Tags panel's value.

### 10.2 Which folders, and how they are counted

- A session **worked in** its **launch folder** (the transcript's `cwd`) and in its **inferred folder**
  (10.3). It counts once per folder, so a session whose inferred folder is its launch folder counts once.
- The universe is **every session the page gathered for its time window** — the request's "all
  sessions", against the RECENT half's "recent sessions" — except the AI search's extra rows and,
  unless **Hidden** reveals them, hidden sessions. Every listed folder therefore has at least one
  listed session; older folders come with a wider window.
  - Measured on the release profile (2026-10-12, its sidecar index): one month = 653 sessions in 40
    launch folders; three months = 1,458 in 62; all time = 3,624 in 215.
- A launch "folder" that is not an absolute path (the encoded project-folder name the page shows when
  no line carried a `cwd`) is no folder; such a session can still count through its inferred folder.
- Matching is `NormDirKey` (Rule #8). **Exact** by default — the counts in the lists are exact — or,
  with **Include subfolders**, the folder and everything below it, at a segment boundary (`K:\src`
  covers `K:\src\app`, never `K:\srcfoo`; a picked drive root covers the drive). The lists themselves
  always count exactly: a parent folder would otherwise top MOST USED with everyone else's sessions.

### 10.3 The inferred folder of every listed session

- The tab colors' rule (`_ScanInferredTabColors`): the sidecar's `pathsAccessed`, the machine temp
  roots excluded (`ExcludePathsUnderRoots`), `InferWorkingDirectory` with the git arm per
  `AppSettings::inferGitRoot`. An answer equal to the launch folder is stored empty.
- Computed by a **follow-up pass** (`_InferSessionsRowDirs`) after each gather, off the UI thread, so the
  table never waits for it. The cost that decided this: a Python model of the git walk over one month
  of sessions (4,571 distinct parent folders) made 6,442 `.git` probes, **6.6 s** with a cold disk cache
  and 0.3 s warm. `GitRootMemo` is that walk with every probed ancestor memoized.
- A per-window **cache** (`_sessionsInferredDirCache`), keyed by session id + the transcript's (size,
  mtime) + the git setting: the gather's background loop takes cache hits itself and hands only the
  misses to the pass, so only a window's first gather pays. A session that touched no path has nothing
  to infer and never becomes a job. Results reach the rows only for the gather that asked
  (`_sessionsGatherGen`); the cache takes them either way.
- When a pass lands: the table re-renders (with the page hidden, when it returns — the overlay's
  restore hook), the selected row's detail pane is redrawn, and an open dropdown re-lists.

### 10.4 Code

- `AgentMaster/SessionFolderFilter.h` — pure and header-only: `CollectSessionFolders`,
  `SortFoldersByRecency` / `SortFoldersByUse`, `SplitFolderFindTerms` / `FolderMatchesFindTerms`,
  `IsAbsoluteFolderPath` / `TrimFolderPath`, `FolderKeyCovers` / `SessionInPickedFolders`, `GitRootMemo`.
- `TerminalPage.AgentSessionsPageActions.cpp` — the toggle, the dropdown and its handlers
  (`_BuildSessionsFolderFilter` through `_InferSessionsRowDirs`); the predicate rides
  `_SessionsRowPassesRowFilter`, the chip text `_UpdateSessionsFilterChip`.
- `TerminalPage.AgentSessionsPage.cpp` — the gather's cache lookup and jobs, the dismiss / hide / restore
  hooks, the Up/Down guard, the card's LocalTooltip scope, the `Works in` lines.
- `TerminalPage.h` — `_SessionsRow::inferredDir`, `_SessionsRowFilterState::folders`,
  `_SessionsFolderFilterUi`, the cache and the inference job.

### 10.5 Tests, logs, limits

- `TestSessionFolderFilter` (tests_transcript.cpp): the universe and its counts (spelling variants,
  launch vs inferred, the encoded fallback), both orders and their tie-breaks, the find box, typed paths,
  the predicate (exact, subfolders, segment boundary, drive root, UNC, OR), `GitRootMemo` against a
  counting probe (one probe per new ancestor) and against the real `FindGitRootForDir` on a scratch tree
  (a `.git` directory and a worktree's `.git` file), and the inference through it.
- hooks.log: `[sessions-folders] inferred N session folder(s) in X ms (P .git probe(s), git arm on|off)`,
  one line per pass. Picks are not logged (a view filter, like every facet).
- Limits: not run on screen yet; not persisted across restarts; MOST USED counts the window's sessions,
  not all time (a folder the window does not reach would list nothing to pick).
