// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — TranscriptTurns: a Claude Code session rendered TURN BY TURN as Markdown, at one of
// five detail levels. It backs the session copy menus' "Copy ▸ Transcript ▸ Default / Max / Full /
// Compact / Minimal" (AgentCopyActions.h codes 9-13), which replaced the flat "Transcript" and
// "Transcript Followup" items.
//
// It is a C++ PORT of transcript_turns.py, the "turns view" of the am-agentmaster-cli skill
// (~/.claude/skills/am-agentmaster-cli/scripts/transcript_turns.py, version v11). That script is the
// reference: for every transcript the port is meant to print exactly what the script prints with
// `--preset v11 --utc` (or local time) and the matching level flag. The harness pins it byte for
// byte on the skill's own synthetic fixtures (tests/turns/, goldens written by
// tests/turns/make_goldens.py from the script itself — TestTranscriptTurns). A change to the
// script's v11 output must be regenerated there and ported here; a NEW script version is a
// deliberate move of both (the goldens pin --preset v11). v10 is v9 plus `reasons`: Compact lists
// every tool call as one line with the reason Claude gave for it. v11 is v10 plus `plainDashes`:
// every separator the view writes itself is the plain hyphen (the session's own text keeps its own).
//
// What a render shows, per turn (the levels pick how much of it):
//     ### Turn N · <start> → last reply <time>
//     **❯ User**            the message that started the turn (✉ <name> when a teammate or another
//                           session sent it), then anything typed while it ran
//     **● Claude**          what the assistant did — tool calls on one line each (how they ended),
//                           its remarks between calls, background completions, compactions, the
//                           user's answers to its questions — then the LAST text it wrote
//     **● <agent>**         one entry per subagent / teammate the turn spawned, read from that
//                           agent's own transcript
// plus, at the top, the chain of sessions this one was forked or plan-restarted from (their turns
// are rendered too, numbered as one conversation) and the slash commands run outside a turn.
//
// Divergences from the reference, all on input Claude Code never writes:
//   - A model-written tool argument with the WRONG JSON TYPE (a number where a path string is
//     expected, ...) renders as its Python str() instead of the script's "(unreadable arguments:
//     TypeError: ...)" line; the port has no per-call failure mode to report.
//   - JSON numbers are doubles here, so an integral float literal ("5.0") prints like an int ("5").
//   - A transcript string that is ENTIRELY one unbroken base64 run of 4 KiB or more (a pasted
//     image's payload, which no text field ever holds) is replaced by "<base64 N chars elided>"
//     before parsing (ScrubLargeBase64Payloads) — it keeps huge image-bearing transcripts cheap.
//   - A timestamp without a time zone (Claude Code always writes "Z") is compared as UTC and
//     printed as its own wall-clock time in both clocks (the reference converts it from local time
//     when printing UTC). Only the "YYYY-MM-DD" date form is read (Python also takes ISO week
//     dates and the compact "YYYYMMDD"), and a stamp CPython 3.12 accepts by accident — a stray
//     character just before its zone, a fraction after the hour or the minutes — reads as unknown.
//   - \d / \w in the reference's regexes match ASCII digits / iswalnum here, not every Unicode digit.
//   - The repr() of a JSON list or object (shown only where a malformed argument holds one where a
//     string belongs) escapes the ASCII control characters as Python does, but not the non-ASCII
//     characters Python's repr also escapes (U+00A0, U+200D, ...): those are printed as they are.
//   - With the chain feature OFF, the reference reads a transcript's lines split at "\n" alone (a
//     stray "\r" inside a line keeps it whole); the port splits at "\r" too, as both do with the
//     chain feature on — which every level is.
//
// Plain C++ + Win32 (file reads, file times, the CRT's local time zone), no WinRT and no PCH, so it
// links into the standalone test harness unchanged. Every entry point is NEVER-THROW.
//
// THREE entry points are NOT part of the port (the end of this header): CollectConversationUpstream, the
// summary panel's "whole conversation" view — it reuses the port's chain walk (fork + plan restart)
// and adds the links only Agentmaster can know (a /clear in the same tab, a /handover origin) — a
// default-constructed walk is exactly the reference's, so the Copy ▸ Transcript goldens are untouched;
// and RenderTranscriptDiff / RenderTranscriptDiffFile, the transcript overlay's Diff tab (the same parse,
// a document of its own: messages, Bash reasons, each turn's net file changes).
// FIVE options are not part of the port either: TurnsOptions::editDiffs and TurnsOptions::lastTurnOnly
// (📜 All Screen's File Diffs and Last Turn boxes), and TurnsOptions::userInputs / peerInputs /
// finalReplies (the transcript overlay's one-sided tabs, User Only and Assistant Only). No level and no
// preset changes them from their defaults, so every level still renders the reference's text, byte for byte.
// Nor is the TURN SELECTION (TurnsSelection, RenderTranscriptTurnsSelected / RenderTranscriptTurnsFileSelected:
// the agentmaster CLI's `show <ref> --last [N]` and `--turn K`, CLI.md §5; and TurnsSelection::currentSessionOnly, the
// transcript overlay's chain button unchecked, TRANSCRIPT_OVERLAY.md §3p): which turns a render prints, and the turn count
// and the session chain it found (TurnsRenderFacts). Its default selects every turn, the reference's document; lastTurnOnly
// is the selection "the newest one entry".

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory> // std::shared_ptr - a LoadedTranscript shared by several renders
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "Json.h"
#include "ProcessInspect.h" // ConversationSegment — what CollectConversationUpstream returns

namespace Agentmaster
{
    // How much of each turn a render shows — the reference's v8 "detail levels". Cumulative: each
    // level shows everything the one before it shows. The numeric values are stable: the copy menus
    // encode a level as CopySessionField code 9 + the value (AgentCopyActions.h).
    enum class TurnsLevel : int
    {
        Minimal = 0, // the user's messages and each turn's final reply, nothing else
        Compact = 1, // + compaction markers, the user's answers, slash-command notes, each agent's brief + report, and
                     //   every tool call as one line: the tool and the reason Claude gave for it (TurnsOptions::reasons)
        Default = 2, // + every tool call on one line (how it ended) and the remarks between calls — the
                     //   reference's "steps" level, what it prints with no level flag
        Full = 3, // + the verbatim command under each Bash call, the first line each call returned, and
                  //   how long each call took
        Max = 4, // + the full content of each Write, and a stats line per turn
    };

    // How many TurnsLevel values exist (the copy menus' item count; codes 9..9+count-1).
    inline constexpr int kTurnsLevelCount = 5;

    // Every output feature and correctness rule of the reference, one flag each (the script's
    // --<feature> / --no-<feature>). The member initializers are the reference's LATEST preset (v11)
    // at its default level — exactly what `transcript_turns.py <session>` prints. Use
    // TurnsOptionsForLevel to get a level; flip a flag afterwards to inspect one feature (the
    // harness does). Features that are on in every v11 level (times, shortPaths, opMeta, bgEvents,
    // nestedBlocks, compactedHistory, chain, peerMessages) still have both code paths, ported as
    // the script has them.
    struct TurnsOptions
    {
        // --- features ---
        bool notes = true; // a note for slash commands the user ran outside a turn (e.g. /model before the first prompt)
        bool times = true; // timestamps in turn headers, on typed-while-it-worked labels, notes and background events
        bool ops = true; // the tool-call list under ● Claude: each call with the arguments that say what it did
        bool shortPaths = true; // paths inside the session's temp folder shown relative to it (with one legend line)
        bool fullBash = false; // the full, verbatim command in a code block under each Bash call
        bool stats = false; // a stats line per turn: tool calls, duration, API calls, model, context size, output tokens
        bool opMeta = true; // per call: how it ended (ok, exit code, background id, created/updated, lines read)
        bool opDuration = false; // per call: how long it took, before how it ended — only shown while opMeta is on
        bool opOutput = false; // per call: the first line of what it returned
        bool bgEvents = true; // per background call: when its task finished and with what exit code
        bool narration = true; // the assistant's remarks between tool calls, in order
        bool compactions = true; // a line where the context was compacted: trigger, tokens before -> after, duration
        bool answers = true; // the user's answers to AskUserQuestion (or how an unanswered one ended), and their words when rejecting a call
        bool nestedBlocks = true; // a full-bash / full-write code block is a '-' sub-item under its call (off: a bare block)
        bool compactedHistory = true; // the live-branch walk crosses EVERY compaction into the history it summarized
        bool chain = true; // the sessions this one was forked or plan-restarted from, back to the first, rendered as one history
        bool agents = true; // an entry per subagent / teammate a call spawned, read from its own transcript
        bool peerMessages = true; // a message from a teammate or another session is shown as theirs (✉ <name>), not the user's
        // (v10) With the call list off (Compact), each tool call still gets ONE line: "**Bash**: <reason>", the reason being
        // the description Claude gave for the call (Bash, Agent / Task, any tool that takes one), else what the call acted on
        // ("**Read**: `app.cfg`" - a file's name, a pattern, a query; OpSubject), else the bare tool. AskUserQuestion gets no
        // line (its answer line names the question), and the user's reply to a call nests under its line. On from Compact up,
        // like every ladder feature, but only SHOWN at Compact: with ops on, each call's full line already carries its
        // description. On by default because the latest preset's steps level has it on (silently, for the same reason).
        bool reasons = true;
        // (v11) The separators the view writes ITSELF use the plain hyphen '-' - "**Bash** - why: `cmd`", "10:00 - the user
        // ran …", "session 2 · `id` - forked …", "(no text - the turn ended on a tool call)", "lines 10-14" - where v10 and
        // earlier wrote the em dash (and the en dash in a read's range). Claude's and the user's own text keep whatever they
        // hold: no session text is ever rewritten. On in every level (not a ladder feature).
        bool plainDashes = true;
        bool fullWrite = false; // the full content written by each Write call, in a code block
        // --- Agentmaster-only (NOT in the reference: off in every level, so the goldens never see it) ---
        // The change each file-changing call made (Edit, MultiEdit, Write, NotebookEdit), as a unified-diff block under its
        // line: Claude Code's own hunks from the result (toolUseResult.structuredPatch, with line numbers), a new file's content
        // as added lines, else the call's old_string / new_string. With the call list off (Minimal, Compact) the file-changing
        // calls are listed anyway, each with its diff - the option means "show the file changes, whatever else the level
        // hides". A Write's diff replaces fullWrite's content block (the same lines, said once). For 📜 All Screen's "File
        // diffs" (MESSAGING.md section 21.39); Copy > Transcript never sets it.
        bool editDiffs = false;
        // Only the conversation's NEWEST turn (the last one of the whole chain: the turn running now, or the one that ended last),
        // numbered as in the whole conversation ("Turn 31", never "Turn 1"), with its own notes, its agents and the notes after
        // it. What belongs to the whole conversation goes: the chain block, the per-session headings and the notes before the
        // first turn (kept when the newest turn IS the first). The chain is still walked and every turn still parsed - the
        // number needs them - so it costs the whole parse and saves only the rendering. For 📜 All Screen's "Last Turn"
        // (MESSAGING.md section 21.39, the user's request of 2026-10-29); Copy > Transcript never sets it.
        bool lastTurnOnly = false;
        // --- Agentmaster-only: WHICH SIDE of each turn a render keeps (NOT in the reference) ---
        // The transcript overlay's box tabs (TRANSCRIPT_OVERLAY.md section 3j: Custom, User Only, Assistant Only) build
        // their view from Minimal, the boxes the user ticked, and these three switches. Each one DROPS a part of every
        // turn that Minimal shows, whatever the ladder features add; ON in every level and preset, so every level still
        // renders the reference's text, byte for byte. A turn left with NOTHING of its own - no message, no part of
        // Claude's, no agent entry - and no note before it is skipped whole: its heading goes, and so does its session's
        // heading when no later turn of that session is shown either; the turns after it keep their numbers in the whole
        // conversation, so the gap in the numbers shows where the skipped turns were.
        //
        // The messages the USER sent that reached each turn: "**❯ User**" (and "**❯ User, typed while it worked**") with
        // its quote, and the "_This transcript opens mid-turn_" note that stands where a turn's lost prompt was. Off: the
        // Assistant Only tab. The user's ANSWERS to Claude's questions are not this: they are `answers`, printed in
        // Claude's timeline.
        bool userInputs = true;
        // The messages a TEAMMATE or ANOTHER SESSION sent that reached each turn ("**✉ <name>**" and its quote: what
        // peerMessages attributes to a sender; with peerMessages off they read as the user's and follow userInputs). Off:
        // User Only ("only what I typed") and Assistant Only. An agent's own entry lists the messages that reached THAT
        // agent in its timeline, which `agents` decides, not this.
        bool peerInputs = true;
        // Each turn's FINAL REPLY under "**● Claude**" - the quote of its last text, or its stand-in "(no text - the turn
        // ended on a tool call)" / "(no reply)". Off: User Only. Claude's part keeps whatever the features print under its
        // label (calls, remarks, compactions, the user's answers, the stats line) and disappears, label and all, only when
        // nothing is left under it. An agent's entry keeps its final report: that belongs to `agents`, not to the turn.
        bool finalReplies = true;
        // --- correctness rules (on in every preset; off only to inspect raw behavior) ---
        bool liveBranch = true; // follow only the live branch (a rewound prompt and what it produced are dropped)
        bool skipTaskNotices = true; // Claude Code's background-task notices are not user input
        bool skipSidechains = true; // skip subagent (sidechain) lines stored inline by older Claude Code versions
        bool skipSynthetic = true; // skip Claude Code's synthetic filler lines ("No response requested."); API errors are kept
        bool keepPrePromptWork = true; // show work done before the file's first prompt instead of dropping it
    };

    // The options a detail level stands for, on top of the latest preset (v11). A level sets the
    // reference's twelve LADDER features absolutely (notes, ops, fullBash, stats, opDuration, opOutput,
    // narration, compactions, answers, agents, fullWrite, reasons) and leaves every other feature at the
    // preset's value, exactly like `transcript_turns.py --minimal|--compact|(none)|--full|--max`.
    //   level — the level; an out-of-range value is treated as Default.
    // Returns the options. Never throws.
    TurnsOptions TurnsOptionsForLevel(TurnsLevel level) noexcept;

    // A level's lowercase name — "minimal", "compact", "default", "full", "max" — for log lines and
    // test names (an out-of-range value reads "default"). Never null, never throws.
    const wchar_t* TurnsLevelName(TurnsLevel level) noexcept;

    // When a transcript FILE was created, in seconds since the Unix epoch. Creation time is what
    // orders a fork after its parent (both start from the same copied lines, so content can't). The
    // chain walk asks through this so the harness can pin times a checkout scrambles.
    //   Return nullopt when the file can't be stat'ed (the walk then treats it as unreadable).
    using TurnsBirthFn = std::function<std::optional<double>(const std::filesystem::path&)>;

    // The default TurnsBirthFn: the file's NTFS creation time (GetFileAttributesExW).
    //   path — the transcript.
    // Returns the creation time in epoch seconds, or nullopt when the file can't be stat'ed. Never throws.
    std::optional<double> TranscriptFileBirth(const std::filesystem::path& path) noexcept;

    // Reads a transcript timestamp ("2026-09-26T19:34:04.478Z", any ISO-8601 offset) the way the
    // reference reads it for comparisons (aware_ts): a stamp without a zone counts as UTC.
    //   ts — the timestamp text.
    // Returns microseconds since the Unix epoch (UTC), or nullopt when empty or malformed. Never throws.
    std::optional<int64_t> TranscriptTimestampToUnixMicros(std::wstring_view ts) noexcept;

    // Parses JSONL bytes the way the reference does (parse_jsonl): one JSON value per line (split on
    // \n, \r\n and \r), keeping only the lines that parse to a JSON OBJECT. A line that is not
    // UTF-8, not JSON, carries anything after its value, or is not an object (a live file's torn
    // last line, a run of NULs from a torn write) is skipped, never fatal. A leading UTF-8 BOM on a
    // line is ignored. Pasted-image base64 payloads are elided first (see the file comment).
    //   bytes — the file's bytes.
    // Returns the objects in file order. Throws std::bad_alloc only (the caller decides; the render
    // entry points below contain it).
    std::vector<json::Value> ParseTranscriptJsonl(std::string bytes);

    // Renders one transcript's already-parsed lines — the reference's render(): no file is known,
    // so there is no chain to follow and no agent transcript to find (those features find nothing).
    //   lines — every line of the transcript, in file order (ParseTranscriptJsonl).
    //   opts  — the features and rules (TurnsOptionsForLevel).
    //   utc   — print times in UTC (the goldens) instead of this machine's local time.
    // Returns the Markdown document — at least "\n" for a transcript with no turns. An EMPTY string
    // means the render failed (out of memory); the failure is logged to hooks.log (Rule #18).
    // Never throws.
    std::wstring RenderTranscriptTurns(const std::vector<json::Value>& lines, const TurnsOptions& opts, bool utc) noexcept;

    // Reads and renders a transcript FILE — the reference's load_history + render_history. With
    // opts.chain it walks back through the sessions this one was forked (same project folder, the
    // copied uuids) or plan-restarted ("read the full transcript at: <parent>.jsonl") from, and with
    // opts.agents it reads each spawned agent's transcript from `<session>\subagents\` (or beside
    // the session's own, Claude Code 2.0.x). Reads only; never writes anything.
    // COST: the chain walk reads every older .jsonl in the transcript's project folder whose
    // creation time precedes it (a cheap byte search rejects non-relatives before parsing) — call
    // it OFF the UI thread.
    //   transcript — the session's .jsonl (e.g. ResolveClaudeTranscriptPath).
    //   opts       — the features and rules (TurnsOptionsForLevel).
    //   utc        — print times in UTC instead of local time.
    //   born       — file creation times; empty = TranscriptFileBirth. The harness pins them.
    // Returns the Markdown document, or nullopt when the transcript can't be read (gone, locked, its
    // creation time unreadable) or the render failed — a failure other than an unreadable file is
    // logged to hooks.log (Rule #18). Never throws.
    std::optional<std::wstring> RenderTranscriptTurnsFile(const std::filesystem::path& transcript,
                                                          const TurnsOptions& opts,
                                                          bool utc,
                                                          const TurnsBirthFn& born = {}) noexcept;

    // =============================================================================================
    // Agentmaster — WHICH turns a render prints: the agentmaster CLI's `show <ref> --last [N]` and `--turn K` (CLI.md §5,
    // the user's request of 2026-11-27). NOT part of the port: the reference has no such option, so the harness pins it
    // against the reference's goldens by cutting them (TestTranscriptTurnsSelection).
    // =============================================================================================

    // Which turns a render prints. Kept OUT of TurnsOptions on purpose: TurnsOptions says what each turn SHOWS (the reference's
    // features and rules plus Agentmaster's switches, every one a bool — the harness compares them member by member and checks
    // the struct's size, SameTurnsOptions), this says which turns are printed at all. The default selects nothing, which prints
    // every turn: the reference's document, byte for byte.
    //
    // A SELECTED render (any member set) prints only the picked turns, each with its own number in the WHOLE conversation
    // ("Turn 31", never renumbered "Turn 1") and with what belongs to it (its "_Before this turn_" note, its agents). What
    // describes the whole conversation goes: the "Session chain" block, the per-session headings ("## Session 2 of 3 · …",
    // which point at sessions the render does not show; currentSessionOnly alone keeps the current session's own, see there),
    // the notes before the first turn unless the first entry is printed, and the notes after the last turn unless the last
    // entry is printed. The path legend stays (it describes the paths the printed turns show). TurnsOptions::lastTurnOnly is
    // exactly the selection { lastTurns = 1 }.
    // COST: a selected render still walks the chain and parses EVERY turn (the numbers need them); it saves only the rendering.
    struct TurnsSelection
    {
        // Only the conversation's newest N ENTRIES (N >= 1): the turn running now or the one that ended last, and the N - 1
        // before it. "Work before the first prompt" (a transcript that opens mid-turn) is an entry too, reached only when N
        // covers the whole conversation. An N larger than the conversation prints every entry (still without the chain block
        // and the session headings). 0 (or negative) = no count.
        int lastTurns = 0;
        // Only "Turn K" (K >= 1, numbered as in the whole conversation); a K the conversation does not have prints no turn —
        // TurnsRenderFacts::turnCount says how many there are. 0 (or negative) = none. Wins over lastTurns when both are set (the
        // CLI refuses that combination as a usage error before it renders).
        int turnNumber = 0;
        // Only the CURRENT session's entries (the transcript overlay's chain button unchecked, TRANSCRIPT_OVERLAY.md §3p, the
        // user's ask of 2026-12-07): the session whose transcript the render read - the LAST link of the chain it continues (a
        // fork, a plan restart). Its entries are the turns that BEGAN in it, plus a turn it CONTINUED: a fork made mid-turn whose
        // claude went on with the turn its parent had started (an assistant line of that turn is the fork's own). Each keeps its
        // number in the whole conversation ("Turn 5", never "Turn 1"). With no count and no turn number, the current session's
        // OWN heading stays - "## Session 3 of 3 · `id8` · forked from session 2 on ... · this session", once, above its first
        // printed entry (the user's pick "This session's heading") - while the "Session chain" block, the earlier sessions'
        // headings and the notes before the first turn (they belong to the conversation's first entry) go; the notes after the
        // last turn stay while the last entry is printed. With a count or a turn number too, the two pick together (an entry
        // must pass both) and the heading goes as it does for those selections. A transcript that continues nothing - and a
        // lone session whose plan parent's transcript is gone - is ONE session: every entry is its own, so the text is the
        // unselected render's, byte for byte, but for that lone session's chain block.
        // ⚠ Who began a turn is read from the merged chain's line origins (the uuid's FIRST file), so a turn a fork continued
        // counts for the fork only through an ASSISTANT line it wrote (Turn::lastWorkOrigin in the .cpp); a fork that did not go
        // on writes none into its parent's last turn (its first prompt opens a turn of its own).
        bool currentSessionOnly = false;
    };

    // What a render FOUND, whatever it printed: the CLI's `show --turn K` exits by it (does turn K exist?), and its `--json`
    // reports it. Filled by the *Selected entry points below; reset by them before the render, so a failed render leaves zeros.
    struct TurnsRenderFacts
    {
        // The conversation's real turns ("Turn 1" .. "Turn N", numbered across the whole chain); 0 for none. "Work before the
        // first prompt" is not one.
        int turnCount = 0;
        // True when the conversation opens with work before its first prompt ("### Work before the first prompt").
        bool prePromptWork = false;
        // The entries the render printed, in order, by their number ("Turn 31" -> 31); 0 = the work before the first prompt.
        // An entry the selection picked but that had nothing to print (a one-sided render: TurnsOptions::userInputs ...) is not
        // listed.
        std::vector<int> shownTurns;
        // The sessions of the conversation's CHAIN the render walked (the transcript and the sessions it was forked or
        // plan-restarted from, TurnsOptions::chain), whatever was printed: 1 for a transcript that continues nothing (its own
        // link) and for a lone session whose plan parent's transcript is gone, 2 or more for a fork or plan-restart chain, 0 when
        // no chain was walked (a render of lines alone, or with the chain feature off). The transcript overlay's status counts
        // the sessions its unchecked chain button hides by it (chainSessions - 1).
        int chainSessions = 0;
        // The conversation HAS a chain to describe: the "**Session chain**" block an unselected render prints (chainSessions >= 2,
        // or a gone plan parent). The overlay's chain button is dimmed, with nothing to hide, when this is false (the user's pick
        // "Dimmed").
        bool chained = false;
    };

    // RenderTranscriptTurns, printing only the turns `select` picks (TurnsSelection) and reporting what it found.
    //   lines  — every line of the transcript, in file order (ParseTranscriptJsonl).
    //   opts   — the features and rules (TurnsOptionsForLevel).
    //   select — which turns to print; a default TurnsSelection prints every turn (then the text equals RenderTranscriptTurns').
    //   utc    — print times in UTC (the tests) instead of this machine's local time.
    //   facts  — receives the turn count and the printed entries; null = not wanted.
    // Returns the Markdown — at least "\n" when nothing was printed; EMPTY when the render failed (out of memory; logged to
    // hooks.log, Rule #18, and `facts` left zeroed). Never throws.
    std::wstring RenderTranscriptTurnsSelected(const std::vector<json::Value>& lines,
                                               const TurnsOptions& opts,
                                               const TurnsSelection& select,
                                               bool utc,
                                               TurnsRenderFacts* facts) noexcept;

    // RenderTranscriptTurnsFile, printing only the turns `select` picks and reporting what it found — the agentmaster CLI's
    // `show --last [N]` / `--turn K` and its `--wait` probe. The same reads and COST as RenderTranscriptTurnsFile (the chain
    // walk included: the turn numbers are the whole conversation's) — call it OFF a UI thread.
    //   transcript — the session's .jsonl (ResolveClaudeTranscriptPath).
    //   opts       — the features and rules (TurnsOptionsForLevel).
    //   select     — which turns to print (TurnsSelection); a default one prints every turn.
    //   utc        — print times in UTC instead of local time.
    //   facts      — receives the turn count and the printed entries; null = not wanted.
    //   born       — file creation times; empty = TranscriptFileBirth. The harness pins them.
    // Returns the Markdown, or nullopt when the transcript can't be read (gone, locked, its creation time unreadable) or the
    // render failed — a failure other than an unreadable file is logged to hooks.log (Rule #18); `facts` is then left zeroed.
    // Never throws.
    std::optional<std::wstring> RenderTranscriptTurnsFileSelected(const std::filesystem::path& transcript,
                                                                  const TurnsOptions& opts,
                                                                  const TurnsSelection& select,
                                                                  bool utc,
                                                                  TurnsRenderFacts* facts,
                                                                  const TurnsBirthFn& born = {}) noexcept;

    // =============================================================================================
    // Agentmaster — the transcript overlay's DIFF tab (TRANSCRIPT_OVERLAY.md §3l). NOT part of the port.
    // =============================================================================================

    // Renders a transcript's already-parsed lines as the Diff tab's Markdown (no file is known, so no chain and no agent is
    // found) — the harness's way in; the overlay uses RenderTranscriptDiffFile.
    //   lines — every line of the transcript, in file order (ParseTranscriptJsonl).
    //   utc   — print times in UTC (the tests) instead of this machine's local time.
    // Returns the Markdown — at least "\n" for a transcript with no turns; EMPTY when the render failed (logged to hooks.log,
    // Rule #18). Never throws.
    std::wstring RenderTranscriptDiff(const std::vector<json::Value>& lines, bool utc) noexcept;

    // Reads a transcript FILE and renders the Diff tab's Markdown: every turn as Minimal draws it — its heading (plus "· N
    // files · +a -d" when it changed files), the messages that reached it and its final reply — with, between them, one
    // "- `$` <reason> ×N" row per DIFFERENT reason its Bash calls gave (else a command's first 80 characters), and one fenced
    // ```diff block per file it changed: the turn's NET change to that file (TranscriptDiff.h TurnFileComposer, the edits of
    // the agents it spawned included), with "--- / +++" paths (the old side "/dev/null" for a file the turn created), or —
    // when the edits do not compose — one block per edit. Each fence's info string after "diff" names the file as shown
    // (relative to the session's folder when inside it) and what the block is: " · new file", " · N edits", " · by <agent>",
    // " · edit k of N". A file the turn changed and changed back gets a one-line note instead of a block. The chain walk is
    // RenderTranscriptTurnsFile's (the sessions this one was forked or restarted from, numbered as one conversation).
    // COST: the same as RenderTranscriptTurnsFile at Minimal with agents on — call it OFF the UI thread.
    //   transcript — the session's .jsonl; utc — print times in UTC; born — file creation times (empty = TranscriptFileBirth).
    //   select     — which turns to print, by Document's rules (TurnsSelection: a count, a turn number, the current session
    //                only - the overlay's chain button unchecked); a default one prints every turn, the text as before.
    //   facts      — receives the turn count, the printed entries and the chain (TurnsRenderFacts); null = not wanted. Reset
    //                first; left zeroed when the render fails.
    // Returns the Markdown, or nullopt when the transcript can't be read or the render failed (a failure other than an
    // unreadable file is logged, Rule #18). Never throws.
    std::optional<std::wstring> RenderTranscriptDiffFile(const std::filesystem::path& transcript,
                                                         bool utc,
                                                         const TurnsBirthFn& born = {},
                                                         const TurnsSelection& select = {},
                                                         TurnsRenderFacts* facts = nullptr) noexcept;

    // ---- one parse, several renders (Agentmaster, TRANSCRIPT_PERF.md P5; NOT part of the port) ----
    // A transcript LOADED for rendering: what RenderTranscriptTurnsFile and RenderTranscriptDiffFile read and parse before
    // they render (the chain it continues followed, every line parsed into JSON). The transcript overlay keeps ONE per open, so
    // its tabs - every level, box tab and the Diff tab - parse a big transcript once instead of once each (10-13 s each for
    // the measured 500 MB session, TRANSCRIPT_PERF.md). Immutable once made: renders only read it, from any number of threads
    // at once (the JSON lookups' observer is thread-local). Opaque: defined in TranscriptTurns.cpp.
    // ⚠ It is a SNAPSHOT: lines written after the load are not in it - a caller that must show the file as it is now loads
    // again (the overlay compares the file's size and write time). ⚠ Holding one holds the WHOLE parsed chain (~4× the
    // file's bytes, ~2 GB for 500 MB): drop it when the reader is done, and never on a thread that must stay responsive - its
    // release frees millions of small blocks.
    struct LoadedTranscript;

    // Load `transcript` for rendering, the chain it continues followed (TurnsOptions::chain, on for every level, box tab and
    // the Diff tab). COST: the whole read and parse - call it OFF the UI thread.
    //   transcript — the head transcript (.jsonl); born — file creation times (empty = TranscriptFileBirth).
    // Returns the loaded transcript, or null when it can't be read (gone, locked, never written) or the load failed (logged,
    // Rule #18). Never throws.
    std::shared_ptr<const LoadedTranscript> LoadTranscriptForRender(const std::filesystem::path& transcript, const TurnsBirthFn& born = {}) noexcept;

    // RenderTranscriptTurnsFile over a LOADED transcript: byte for byte the text RenderTranscriptTurnsFile makes of the same file
    // with the same options (TestTranscriptTurnsLoaded holds them equal on every fixture, level and box tab), and - with a
    // selection - the text RenderTranscriptTurnsFileSelected makes (TestTranscriptTurnsCurrentSession). COST: the render alone -
    // the parse, the agents (read from disk at Compact and up) and the Markdown; still OFF the UI thread. Options without the
    // chain read the head transcript alone again (the load followed the chain).
    //   loaded — LoadTranscriptForRender's result; opts — the view's options; utc — print times in UTC.
    //   select — which turns to print (TurnsSelection; the overlay passes currentSessionOnly while its chain button is
    //            unchecked); a default one prints every turn, the text as before the parameter existed.
    //   facts  — receives the turn count, the printed entries and the chain (TurnsRenderFacts: the chain button's state and the
    //            status words); null = not wanted. Reset first; left zeroed when the render fails.
    // Returns the Markdown, or nullopt when the render failed (logged) or, chain off, the file can't be read. Never throws.
    std::optional<std::wstring> RenderTranscriptTurnsLoaded(const LoadedTranscript& loaded,
                                                            const TurnsOptions& opts,
                                                            bool utc,
                                                            const TurnsSelection& select = {},
                                                            TurnsRenderFacts* facts = nullptr) noexcept;

    // RenderTranscriptDiffFile over a LOADED transcript: byte for byte the same text as RenderTranscriptDiffFile of the file
    // with the same selection. COST: the render alone (its agents included); OFF the UI thread.
    //   loaded — LoadTranscriptForRender's result; utc — print times in UTC.
    //   select — which turns to print (TurnsSelection, Document's rules; the overlay's chain button); a default one prints every
    //            turn, the text as before the parameter existed.
    //   facts  — receives the turn count, the printed entries and the chain; null = not wanted. Reset first; zeroed on a failure.
    // Returns the Markdown, or nullopt when the render failed (logged). Never throws.
    std::optional<std::wstring> RenderTranscriptDiffLoaded(const LoadedTranscript& loaded,
                                                           bool utc,
                                                           const TurnsSelection& select = {},
                                                           TurnsRenderFacts* facts = nullptr) noexcept;

    // =============================================================================================
    // Agentmaster — the summary panel's conversation chain. NOT part of the transcript_turns.py port.
    // =============================================================================================

    // A predecessor Agentmaster RECORDED for a session when it saw that session continue another one
    // in a way no transcript records (SessionInfo::continuedFromId / continuedVia):
    //   * "clear"    — a /clear in the same terminal: SessionRegistry pairs the SessionStart whose
    //                  source is "clear" with the session that held the same tab;
    //   * "handover" — a /handover, /handover-here or /handover-standby successor's origin, recorded
    //                  when the successor is spawned.
    // The chain follows it like a plan-restart parent: the predecessor's lines written before the
    // successor's first line.
    struct RecordedPredecessor
    {
        std::wstring sessionId; // the session the asked-about one continues
        std::wstring via; // how: "clear" | "handover" (another token is carried through as-is)
    };

    // Answers the predecessor Agentmaster recorded for `sessionId`, or nullopt when none was. Called
    // OFF the UI thread, once per link of the walk (the overlay passes a lookup over the thread-safe
    // SessionRegistry). Must not throw; a throw is contained and logged, and reads as "none".
    using RecordedPredecessorFn = std::function<std::optional<RecordedPredecessor>(const std::wstring& sessionId)>;

    // Everything EARLIER in a session's conversation: what the summary panel lists ABOVE the session's
    // own prompts, numbered as one conversation with a session-id separator between sessions.
    struct ConversationUpstream
    {
        // The earlier sessions' prompts, OLDEST session first. Each session contributes its prompts
        // split at its own /compact boundaries (ConversationSegment::label), every segment tagged with
        // the session's sessionId + sessionTitle, and the session's LAST segment carries continuedBy
        // (how the next session continued from it). A session whose part holds no prompt still
        // contributes one empty segment, so its separator is still drawn. Only the part of a session
        // BEFORE its successor began is listed — a fork: up to the last line the fork copied; a plan
        // restart or a recorded link: the lines written before the successor's first line — and only
        // the conversation's live branch (a prompt rewound away is not listed). Empty when the session
        // continues nothing.
        std::vector<ConversationSegment> segments;
        // Every transcript-line uuid an EARLIER session owns. A fork copies its parent's lines with the
        // SAME uuids; the summary drops the current session's prompts whose uuid is in here, so each
        // prompt is listed once — under the session that typed it first.
        std::unordered_set<std::wstring> uuids;
    };

    // Collects everything EARLIER in the conversation `transcript` belongs to — the summary panel's
    // whole-conversation view. It follows the chain back, one link at a time:
    //   * a FORK parent, found the way Copy ▸ Transcript finds it (an older transcript of the same
    //     project folder holding the copied uuids) — but only when this transcript OPENS with a copied
    //     line (one stamped well before the file was created: a fork keeps the copied lines' times),
    //     so an ordinary session never pays the project-folder scan;
    //   * a PLAN-RESTART parent: "read the full transcript at: <parent>.jsonl" in the first prompt;
    //   * a RECORDED predecessor: `recorded` (a /clear in the same tab, a /handover origin).
    // It never looks DOWNSTREAM: a session that forked from, was handed over from, or /clear-ed out of
    // this one is never listed — that belongs to that session's own summary.
    // COST: one read of the transcript's head, and — only when one of those links can exist — the
    // chain's transcripts (the fork search reads the older transcripts of the folder written within a
    // day of the copied line). The result is cached per (transcript, its creation time, its recorded
    // link) — all immutable — and concurrent calls for one key share ONE walk, so the summary's
    // per-growth reloads stay cheap. Only a FINAL answer is cached: a transcript without its first
    // prompt yet, or one created less than 10 s ago (its opening lines may still be mid-write), is
    // answered fresh on every call until it settles. Call it OFF the UI thread.
    //   transcript — the session's .jsonl (ResolveClaudeTranscriptPath).
    //   recorded   — the recorded-predecessor lookup; empty = follow on-disk links only.
    //   born       — file creation times; empty = TranscriptFileBirth. The harness pins them.
    // Returns the upstream; EMPTY when there is none, the transcript can't be read, or the walk failed
    // (a failure other than an unreadable file is logged to hooks.log, Rule #18). Never throws.
    ConversationUpstream CollectConversationUpstream(const std::filesystem::path& transcript,
                                                     const RecordedPredecessorFn& recorded,
                                                     const TurnsBirthFn& born = {}) noexcept;
}
