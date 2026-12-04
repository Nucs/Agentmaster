// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster M5 engine test harness (7 partial files)
// Standalone engine test harness (NOT in the msbuild) -- run-m5-tests.bat compiles every TU
// unity-style without the WinRT PCH and links the engine .cpp. The 38 tests + 2 benches were
// split out of the former 6006-line m5_tests.cpp into themed TUs that share m5_tests.h.
//
// Partial files in this group (★ marks THIS file):
//   m5_tests.cpp              - the RUNNER: wmain (calls every entry point, in order) + the g_checks/g_failures defs
//   m5_tests.h                - shared header: the CHECK macro, the extern counters, the fixtures (MakeSession/Msg/UPS/NowMsTest), and all 40 test entry-point declarations
//   tests_state.cpp           - state machine / ordered-state / wire / registry / fanout / fork-echo / typed-capture / ObserveClaude / supersede
//   tests_spawn_sched.cpp     - spawn builders / profile bootstrap / bridge round-trip / scheduler / enter-retry / build-prompt / scheduler integration
//   tests_persistence.cpp     - persistence / manager layout / window record / app settings / tab naming + color
// ★ tests_transcript.cpp      - transcript scan + reconcilers / ProcessInspect tree+parse / transcript resolve / Codex / store / lineage / search / live / bring-to-front
//   tests_summary_anchor.cpp  - summary table-trim + user-msg noise / PromptAnchor (+ edge/corpus/benches) / pending-input
// ======================================================================================
//
// Agentmaster - M5 standalone test harness: transcript tests. Shared CHECK/fixtures/decls
// live in m5_tests.h; the runner (m5_tests.cpp) calls each entry point. See run-m5-tests.bat.
#include "m5_tests.h"
#include "../SessionFolderFilter.h" // the Sessions page's folder filter, pure (SESSIONS.md section 10) - TestSessionFolderFilter

#include <algorithm> // std::replace - TestTranscriptIndexAudit's folder spellings
#include <cwctype> // std::towupper - TestTranscriptIndexAudit's folder spellings

void TestTranscriptScan()
{
    std::wprintf(L"Transcript reconciler (interval scan):\n");

    // assistant line: content array with a text block + stop_reason -> one Assistant event
    {
        const std::wstring line = LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"All done."}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1, "assistant line -> 1 event");
        CHECK(!r.events.empty() && r.events[0].kind == TranscriptEvent::Kind::Assistant, "assistant kind");
        CHECK(!r.events.empty() && r.events[0].text == L"All done.", "assistant text collected");
        CHECK(!r.events.empty() && r.events[0].stopReason == L"end_turn", "assistant stop_reason captured");
        CHECK(r.consumed == line.size(), "consumed the full complete line");
        CHECK(!r.events.empty() && !r.events[0].apiError, "normal assistant line is NOT an apiError");
    }
    // Agentmaster: the synthetic API-error turn-ender — top-level isApiErrorMessage:true, model
    // "<synthetic>", a terminal stop_reason. The parser flags ev.apiError so the scanner can produce
    // SessionState::Error instead of reading the terminal stop as a clean turn-complete. (Mirrors the
    // real c66ec7c8 "Server is temporarily limiting requests" rate-limit shape.)
    {
        const std::wstring line = LR"j({"type":"assistant","isApiErrorMessage":true,"apiErrorStatus":429,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"API Error: Server is temporarily limiting requests (not your usage limit) · Rate limited"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::Assistant, "apiError line -> 1 assistant event");
        CHECK(!r.events.empty() && r.events[0].apiError, "isApiErrorMessage:true -> ev.apiError");
        CHECK(!r.events.empty() && r.events[0].apiErrorStatus == 429, "apiErrorStatus captured (the HTTP code)");
        CHECK(!r.events.empty() && r.events[0].text.find(L"Rate limited") != std::wstring::npos, "apiError text captured (the reason)");
    }
    // A client-side error (no HTTP status, e.g. "Prompt is too long") -> apiError true, status 0.
    {
        const std::wstring line = LR"j({"type":"assistant","isApiErrorMessage":true,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"Prompt is too long"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(!r.events.empty() && r.events[0].apiError && r.events[0].apiErrorStatus == 0, "client-side apiError -> status 0 (no HTTP code)");
    }
    // Agentmaster (active-leaf tracking): a {"type":"last-prompt","leafUuid":…} marker -> a LeafMarker
    // event carrying the leafUuid (the active branch head). NOT a turn event — it never affects the
    // missed-Stop / run-repair logic; it lets the scanner tell that an API error rewound off the leaf.
    {
        const std::wstring line = LR"j({"type":"last-prompt","lastPrompt":"audit the diff","leafUuid":"cdb0b74e-d0ae-47b6-a060-fa389e4675e7"})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::LeafMarker, "last-prompt -> 1 LeafMarker event");
        CHECK(!r.events.empty() && r.events[0].text == L"cdb0b74e-d0ae-47b6-a060-fa389e4675e7", "LeafMarker carries the leafUuid in text");
    }
    // A last-prompt with NO leafUuid (the trust-dialog prompt) carries no leaf -> emit nothing (so it
    // never clobbers the tracked active leaf to empty).
    {
        const std::wstring line = LR"j({"type":"last-prompt","lastPrompt":"Accessing workspace: trust?","sessionId":"x"})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "last-prompt without leafUuid -> no LeafMarker event (never clobbers the leaf)");
    }
    // Agentmaster (API-error descendant lineage — the reported "not detected in error state" bug): a REAL
    // post-error sequence from the corpus — the synthetic error (uuid E) is followed by its bookkeeping
    // CHILD (a system/turn_duration line, parent E) and a last-prompt marker naming that CHILD. The parser
    // must surface the error's OWN uuid (frontier seed), a Node carrying the child's lineage (uuid+parent),
    // and the LeafMarker — so the scanner can fold the forward leaf advance into the error's descendant
    // frontier instead of misreading it as a double-ESC rewind (which suppressed Error entirely).
    {
        const std::wstring seq =
            LR"j({"type":"assistant","uuid":"E","isApiErrorMessage":true,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"API Error: Overloaded"}]}})j" L"\n"
            LR"j({"type":"system","subtype":"turn_duration","uuid":"C","parentUuid":"E"})j" L"\n"
            LR"j({"type":"last-prompt","leafUuid":"C"})j" L"\n";
        const auto r = ParseTranscriptDelta(seq);
        CHECK(r.events.size() == 3, "post-error sequence -> 3 events (apiError assistant + Node child + LeafMarker)");
        CHECK(r.events.size() == 3 && r.events[0].kind == TranscriptEvent::Kind::Assistant && r.events[0].apiError && r.events[0].uuid == L"E",
              "ev0: apiError assistant carries its OWN uuid (frontier seed)");
        CHECK(r.events.size() == 3 && r.events[1].kind == TranscriptEvent::Kind::Node && r.events[1].uuid == L"C" && r.events[1].parentUuid == L"E",
              "ev1: the turn_duration child -> a Node carrying uuid + parentUuid (the descendant chain link)");
        CHECK(r.events.size() == 3 && r.events[2].kind == TranscriptEvent::Kind::LeafMarker && r.events[2].text == L"C",
              "ev2: the last-prompt marker names the CHILD C (the forward advance, not a rewind)");
    }
    // A mode/permission-mode config line carries NO uuid/parentUuid -> no Node (never pollutes the chain).
    {
        const auto r = ParseTranscriptDelta(LR"j({"type":"mode","mode":"default"})j" L"\n");
        CHECK(r.events.empty(), "a config line without uuid/parentUuid -> no Node event");
    }
    // assistant tool_use turn: stop_reason tool_use, no text (turn NOT complete -> no synth Stop)
    {
        const std::wstring line = LR"j({"type":"assistant","message":{"stop_reason":"tool_use","content":[{"type":"tool_use","name":"Bash"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].stopReason == L"tool_use", "tool_use stop_reason");
        CHECK(r.events.size() == 1 && r.events[0].text.empty(), "tool_use line has no text");
    }
    // user line: plain string content -> a UserPrompt
    {
        const std::wstring line = LR"j({"type":"user","message":{"role":"user","content":"hello there"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::UserPrompt, "user string -> prompt");
        CHECK(r.events.size() == 1 && r.events[0].text == L"hello there", "user prompt text");
    }
    // user line: tool_result array -> NOT a human prompt (no false positive); it is a ToolResult
    // marker (a tool completed -> answers a pending interactive tool_use), never a UserPrompt.
    {
        const std::wstring line = LR"j({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"x","content":"ok"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::ToolResult, "tool_result user line -> ToolResult marker, not a prompt");
    }
    // user line: isMeta -> skipped
    {
        const std::wstring line = LR"j({"type":"user","isMeta":true,"message":{"content":"<command-reminder>"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "meta user line -> skipped");
    }
    // Agentmaster (the /model false-Running fix): a LOCAL slash command writes NON-meta user lines —
    // the "<command-name>…" echo + its "<local-command-stdout>…" result (the exact live de4fcb12
    // shape below) — and starts NO API turn. They must NOT come back as UserPrompt turn events:
    // emitting them made recon-run light an Idle/Waiting session Running off a mere `/model`, and
    // their tail-fact wipes also released NeedsApproval / Error. Skipped like isMeta lines.
    {
        const std::wstring line = LR"j({"type":"user","message":{"role":"user","content":"<command-name>/model</command-name>\n            <command-message>model</command-message>\n            <command-args></command-args>"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        // COMMANDS.md refinement: the echo now surfaces as a Kind::Command event (the CommandWatch's
        // feed), but the /model false-Running invariant is unchanged — it must never come back as a
        // TURN event (UserPrompt/Assistant/ToolResult), and _readDelta's Command branch touches no
        // tail facts. (This line carries no timestamp, so its lineTsMs is 0 — the watch's freshness
        // gate would never arm it either.)
        bool anyTurnEvent = false;
        for (const auto& ev : r.events)
        {
            anyTurnEvent = anyTurnEvent || ev.kind == TranscriptEvent::Kind::UserPrompt || ev.kind == TranscriptEvent::Kind::Assistant || ev.kind == TranscriptEvent::Kind::ToolResult;
        }
        CHECK(!anyTurnEvent, "a /model <command-name> echo (non-meta user line) -> NO turn event");
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::Command && r.events[0].commandName == L"model",
              "a /model echo surfaces as a (non-turn) Command event for the CommandWatch");
    }
    {
        const std::wstring line = LR"j({"type":"user","message":{"role":"user","content":"<local-command-stdout>Set model to Opus 4.8 and saved as your default</local-command-stdout>"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "a /model <local-command-stdout> result line -> NO turn event");
    }
    // ...the whole IsNoiseUserPrompt set rides the same skip — a teammate WAKE wrapper included
    // (its turn is REAL, but state rides the real UserPromptSubmit hook / the wake turn's own
    // assistant lines, never the wrapper echo)...
    {
        const std::wstring line = LR"j({"type":"user","message":{"content":"Another Claude session sent a message:\n<teammate-message teammate_id=\"P3-docs\">\n{\"type\":\"idle_notification\"}\n</teammate-message>"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "a teammate-wake wrapper user line -> NO turn event (push owns the wake)");
    }
    // ...EXCEPT the interrupt marker: it is in the noise list too, but it is a real turn-ENDER the
    // reconciler must keep seeing (recon-stop keys on it), so it still flows as a UserPrompt event.
    {
        const std::wstring line = LR"j({"type":"user","message":{"content":"[Request interrupted by user]"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::UserPrompt && IsUserInterruptMarker(r.events[0].text),
              "the interrupt marker is noise-listed but STILL emitted (a real turn-ender)");
    }
    // ...and a REAL prompt merely MENTIONING a marker mid-text is untouched (prefix-anchored filter).
    {
        const std::wstring line = LR"j({"type":"user","message":{"content":"explain <command-name> semantics to me"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].kind == TranscriptEvent::Kind::UserPrompt,
              "a real prompt mentioning a marker mid-text is still a UserPrompt");
    }
    // The isCompactSummary bridge ("This session is being continued…" — a /compact's synthetic,
    // NON-meta user line): skipped like isMeta, mirroring every other transcript reader. Emitting
    // it read as a turn START and back-filled the WHOLE summary into the Typed record (91 rows ≈
    // 1.36 MB of machine text found persisted in the prod registry, 2026-07-16 sweep).
    {
        const std::wstring line = LR"j({"type":"user","isCompactSummary":true,"message":{"content":"This session is being continued from a previous conversation that ran out of context. The summary…"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "the isCompactSummary /compact bridge -> NO turn event (skipped like isMeta)");
    }
    // The background-BASH completion wake (<bash-notification> — the shell twin of
    // <task-notification>; a NON-meta string user line, 14 corpus-wide): noise-listed now, so the
    // parser drops it like the other wake wrappers (its real wake turn lights via hook/assistant).
    {
        const std::wstring line = LR"j({"type":"user","message":{"content":"<bash-notification>\n<shell-id>b92b2f3</shell-id>\n<output-file>C:\\tmp\\out.txt</output-file>\n</bash-notification>"}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "a <bash-notification> background-shell wake -> NO turn event");
    }
    // partial trailing line: only the complete line is parsed; consumed stops at the last newline
    {
        const std::wstring chunk = LR"j({"type":"user","message":{"content":"first"}})j" L"\n" LR"j({"type":"user","message":{"content":"par)j";
        const auto r = ParseTranscriptDelta(chunk);
        CHECK(r.events.size() == 1 && r.events[0].text == L"first", "partial tail: only the complete line parsed");
        CHECK(r.consumed == chunk.find(L'\n') + 1, "partial tail: consumed stops at the last newline");
    }
    // CRLF + leading blank line tolerated
    {
        const std::wstring chunk = std::wstring{ L"\r\n" } + LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"ok?"}]}})j" + L"\r\n";
        const auto r = ParseTranscriptDelta(chunk);
        CHECK(r.events.size() == 1 && r.events[0].text == L"ok?", "CRLF + blank line tolerated");
    }
    // garbage / non-JSON lines are skipped, not fatal
    {
        const auto r = ParseTranscriptDelta(L"not json at all\n{bad\n");
        CHECK(r.events.empty(), "garbage transcript lines -> no events (no throw)");
    }
    // ORDER contract: events come back in transcript order. The scanner's missed-Stop fix relies
    // on processing an assistant(end_turn) THEN a following user(prompt) in order, so the new
    // human turn clears the stale end_turn before it could trigger a premature synthesized Stop.
    {
        const std::wstring chunk =
            std::wstring{ LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"done"}]}})j" } + L"\n" +
            LR"j({"type":"user","message":{"content":"next please"}})j" + L"\n";
        const auto r = ParseTranscriptDelta(chunk);
        CHECK(r.events.size() == 2, "mixed delta -> 2 events");
        CHECK(r.events.size() == 2 && r.events[0].kind == TranscriptEvent::Kind::Assistant && r.events[0].stopReason == L"end_turn", "order: assistant end_turn first");
        CHECK(r.events.size() == 2 && r.events[1].kind == TranscriptEvent::Kind::UserPrompt && r.events[1].text == L"next please", "order: user prompt second (clears stale end_turn)");
    }

    // away_summary (Claude Code's idle RECAP): a system line is captured into .recap (normalized —
    // the "(disable recaps in /config)" hint stripped), is NOT a turn event, and never strands the
    // state machine. The LAST recap in a chunk wins; a recap-less chunk leaves .recap empty so the
    // scanner can never clear a good recap with a blank.
    {
        const std::wstring line = LR"j({"type":"system","subtype":"away_summary","content":"We fixed the build. Next: deploy. (disable recaps in /config)"})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.empty(), "recap: away_summary is NOT a turn event");
        CHECK(r.recap == L"We fixed the build. Next: deploy.", "recap: away_summary captured + disable hint stripped");
    }
    {
        const std::wstring chunk =
            std::wstring{ LR"j({"type":"system","subtype":"away_summary","content":"first recap"})j" } + L"\n" +
            LR"j({"type":"system","subtype":"turn_duration","content":"ignored"})j" + L"\n" +
            LR"j({"type":"system","subtype":"away_summary","content":"second recap"})j" + L"\n";
        const auto r = ParseTranscriptDelta(chunk);
        CHECK(r.recap == L"second recap", "recap: the LAST away_summary in a chunk wins; a non-away system subtype is ignored");
    }
    {
        const std::wstring line = LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"hi"}]}})j" L"\n";
        CHECK(ParseTranscriptDelta(line).recap.empty(), "recap: a recap-less chunk yields an empty .recap (never clears a stored recap)");
    }

    // NoteExternalPrompt: dedups against an existing Sent (the hook already recorded the message),
    // but records a genuinely missed one, tagged Typed/Sent.
    {
        SessionRegistry reg;
        reg.Upsert(MakeSession(L"s1"));
        reg.OnHookEvent(UPS(L"s1", L"typed by human")); // hook path records a Typed (Sent) entry
        const auto before = reg.Get(L"s1");
        const size_t n0 = before ? before->queue.size() : 0;
        reg.NoteExternalPrompt(L"s1", L"typed by human"); // reconciler sees the same line -> skip
        const auto after = reg.Get(L"s1");
        CHECK(after && after->queue.size() == n0, "NoteExternalPrompt dedups vs an existing Sent");
        reg.NoteExternalPrompt(L"s1", L"a dropped-hook message"); // genuinely new -> recorded
        const auto after2 = reg.Get(L"s1");
        CHECK(after2 && after2->queue.size() == n0 + 1, "NoteExternalPrompt records a missed message");
        bool taggedTyped = false;
        if (after2)
        {
            for (const auto& p : after2->queue)
            {
                if (p.text == L"a dropped-hook message")
                {
                    taggedTyped = (p.origin == PromptOrigin::Typed && p.status == PromptStatus::Sent);
                }
            }
        }
        CHECK(taggedTyped, "reconciled prompt tagged Typed/Sent");
        reg.NoteExternalPrompt(L"s1", L""); // empty -> no-op
        const auto after3 = reg.Get(L"s1");
        CHECK(after3 && after3->queue.size() == n0 + 1, "NoteExternalPrompt ignores empty text");
    }

    // Missed/folded-UserPromptSubmit repair — the PURE gate (ShouldSynthesizeRunning), the Running
    // mirror of the missed-Stop synthesis: fires only off a freshly-appended turn event consumed by
    // an already-PRIMED cursor (the initial history replay never counts) whose tail says a turn is
    // in progress, and only out of the two states a missed prompt strands a session in.
    {
        CHECK(ShouldSynthesizeRunning(SessionState::WaitingForInput, true, true, L"", 500), "run-repair: fresh user line + Waiting -> synthesize");
        CHECK(ShouldSynthesizeRunning(SessionState::Idle, true, true, L"tool_use", 500), "run-repair: assistant mid-turn line + Idle -> synthesize");
        CHECK(ShouldSynthesizeRunning(SessionState::Idle, true, true, L"", -200), "run-repair: future mtime (clock skew) counts as fresh");
        CHECK(!ShouldSynthesizeRunning(SessionState::Running, true, true, L"", 500), "run-repair: already Running -> no-op");
        CHECK(!ShouldSynthesizeRunning(SessionState::NeedsApproval, true, true, L"", 500), "run-repair: NeedsApproval never cleared by a transcript line");
        // Agentmaster (API-error recovery — the PULL half of "come out of Error on first change"): a
        // fresh in-progress turn event after an API error IS the user retrying, so Error recovers to
        // Running. But a TERMINAL tail (the error line's own stop_sequence) must NOT self-recover, an
        // unprimed history replay must not, and a quiet pass (no new event) must keep it Error.
        CHECK(ShouldSynthesizeRunning(SessionState::Error, true, true, L"", 500), "run-repair: Error + fresh in-progress turn event -> recovers to Running");
        CHECK(!ShouldSynthesizeRunning(SessionState::Error, true, true, L"end_turn", 500), "run-repair: Error + terminal tail -> NOT Running (the error's own stop_reason must not self-recover)");
        CHECK(!ShouldSynthesizeRunning(SessionState::Error, false, true, L"", 500), "run-repair: Error + no new event this pass -> stays Error");
        CHECK(!ShouldSynthesizeRunning(SessionState::Error, true, false, L"", 500), "run-repair: Error + unprimed (history replay) -> no spurious recovery");
        CHECK(!ShouldSynthesizeRunning(SessionState::Done, true, true, L"", 500), "run-repair: Done never revived");
        CHECK(!ShouldSynthesizeRunning(SessionState::WaitingForInput, true, true, L"end_turn", 500), "run-repair: end_turn tail is missed-Stop territory, not Running");
        CHECK(!ShouldSynthesizeRunning(SessionState::WaitingForInput, false, true, L"", 500), "run-repair: no new turn event this pass -> no synthesis");
        CHECK(!ShouldSynthesizeRunning(SessionState::Idle, true, true, L"", kScanRunRepairFreshMs + 1), "run-repair: stale write (late scan) -> no synthesis");
        // THE window-restore bug: a session closed MID-TURN and resumed leaves a transcript whose
        // history ends "turn in progress" with a FRESH mtime; the first scanner pass replays it
        // from offset 0 (cursor not yet primed) — that replay must NOT light the idle, just-resumed
        // claude Running (it then STUCK blue: recon-stop needs a terminal-stop tail to clear it).
        CHECK(!ShouldSynthesizeRunning(SessionState::Idle, true, false, L"", 500), "run-repair: unprimed cursor (history replay) -> no synthesis even when FRESH");
        CHECK(!ShouldSynthesizeRunning(SessionState::Idle, true, false, L"tool_use", 500), "run-repair: unprimed replay of a mid-turn tail (killed mid-turn) -> no synthesis");
        CHECK(!ShouldSynthesizeRunning(SessionState::WaitingForInput, true, false, L"", -200), "run-repair: unprimed beats even a future mtime");
        // #3 (recon gates were end_turn-ONLY): every TERMINAL stop_reason ends the turn, not just
        // end_turn — a stop_sequence/max_tokens/refusal-ended turn previously read as "in
        // progress" here (wrongly re-lighting Running off its own tail) and never qualified for
        // the missed-Stop synthesis (stuck Running forever). An UNKNOWN reason stays in-flight —
        // the pre-existing default (everything != end_turn), e.g. pause_turn genuinely continues.
        CHECK(IsTerminalStopReason(L"end_turn") && IsTerminalStopReason(L"stop_sequence") && IsTerminalStopReason(L"max_tokens") && IsTerminalStopReason(L"refusal"), "stop-reason: all four terminal reasons recognized");
        CHECK(!IsTerminalStopReason(L"tool_use") && !IsTerminalStopReason(L"") && !IsTerminalStopReason(L"pause_turn"), "stop-reason: mid-turn / empty / unknown read as in-flight");
        CHECK(!ShouldSynthesizeRunning(SessionState::WaitingForInput, true, true, L"stop_sequence", 500), "run-repair: stop_sequence tail ended the turn -> not Running");
        CHECK(!ShouldSynthesizeRunning(SessionState::Idle, true, true, L"max_tokens", 500), "run-repair: max_tokens tail ended the turn -> not Running");
        CHECK(!ShouldSynthesizeRunning(SessionState::Idle, true, true, L"refusal", 500), "run-repair: refusal tail ended the turn -> not Running");
        CHECK(ShouldSynthesizeRunning(SessionState::Idle, true, true, L"pause_turn", 500), "run-repair: an unknown stop_reason stays in-flight (old default)");
    }
    // Agentmaster (API-error reconciliation — ShouldSynthesizeError): the tail is an unrecovered API
    // error (lastWasApiError) and the transcript has settled -> Error. Idempotent (never re-fires from
    // Error), never without the error tail, and gated on the same quiescence as the missed-Stop (a fast
    // retry clears the tail first). Fires defensively from Waiting/Idle too (the real Stop hook for the
    // errored turn, or an earlier pass, may already have moved it there) — AND from Done, which is the
    // model-404 regression below.
    {
        CHECK(ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs), "api-error: Running + error tail + quiet -> Error");
        CHECK(ShouldSynthesizeError(SessionState::WaitingForInput, true, kScanStopQuiescenceMs), "api-error: Waiting (push Stop landed) + error tail -> Error");
        CHECK(ShouldSynthesizeError(SessionState::Idle, true, kScanStopQuiescenceMs), "api-error: Idle + error tail -> Error (defensive)");
        CHECK(ShouldSynthesizeError(SessionState::NeedsApproval, true, kScanStopQuiescenceMs), "api-error: NeedsApproval + error tail -> Error");
        CHECK(!ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs - 1), "api-error: not quiet long enough -> wait (a fast retry clears the tail first)");
        CHECK(!ShouldSynthesizeError(SessionState::Running, false, kScanStopQuiescenceMs), "api-error: not the active leaf -> no Error");
        CHECK(!ShouldSynthesizeError(SessionState::Error, true, kScanStopQuiescenceMs), "api-error: already Error -> idempotent (never re-fires)");
    }
    // Agentmaster (REGRESSION — the prompt-supersession guard; session 2b34b07f, 2026-08-07 "still
    // error although it is running"). A user RETRY after an API error races the scanner pass: the real
    // UserPromptSubmit flipped Error -> Running at 14:59:51.152 (state read fresh — the idempotence arm
    // passes) while the pass's parsed tail still ended at the 14:58 error line (the retry's user line
    // not yet flushed), and recon-error re-asserted Error 38ms after the prompt — a red card standing
    // for the whole 35-min retry turn. A REAL prompt stamp (TurnAccounting::lastPromptUnixMs) STRICTLY
    // newer than the transcript's last-write time at the pass's read proves the parsed tail is
    // superseded -> hold the synth. Hookless (stamp 0) and unknown-tail (0, legacy 3-arg callers)
    // self-disable the guard — never suppress blind.
    {
        CHECK(!ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs, 2'000, 1'000),
              "api-error: prompt stamp NEWER than the parsed tail -> superseded (retry in flight), no re-assert");
        CHECK(ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs, 1'000, 2'000),
              "api-error: prompt stamp OLDER than the tail write (the errored turn's own prompt) -> fires normally");
        CHECK(ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs, 1'500, 1'500),
              "api-error: stamp == tail write -> not strictly newer, fires (the error line's own flush)");
        CHECK(ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs, 0, 2'000),
              "api-error: hookless session (no prompt stamp) -> guard inert, fires");
        CHECK(ShouldSynthesizeError(SessionState::Running, true, kScanStopQuiescenceMs, 2'000, 0),
              "api-error: unknown tail-write time -> guard self-disables (never suppress blind)");
    }
    // Agentmaster (REGRESSION — a live Done session with an errored tail must read Error; session
    // 33f54bdd, 2026-07-25 "why is this idle/done while it is clearly still running"). A bogus
    // `--model` 404s: Claude Code writes the isApiErrorMessage line, fires SessionEnd (-> Done) 1.5s
    // after the prompt, and STAYS UP telling you to run /model. SessionEnd beat this synth's 2s
    // quiescence by ~1.2s, so the old `state == Done` arm let the label win over the evidence and the
    // failure showed as a green "Done" card on a live tab — unrecoverable, since Done is the one state
    // no pull path accepts. An unrecovered API-error tail outranks the SessionEnd label. Only LIVE
    // sessions reach here (the caller skips !live), and the error tail is still strictly required.
    {
        CHECK(ShouldSynthesizeError(SessionState::Done, true, kScanStopQuiescenceMs),
              "api-error: Done + error tail -> Error (SessionEnd means aborted, not clean — the 33f54bdd model-404)");
        CHECK(!ShouldSynthesizeError(SessionState::Done, false, kScanStopQuiescenceMs),
              "api-error: Done WITHOUT an error tail -> stays Done (a genuinely clean end is untouched)");
        CHECK(!ShouldSynthesizeError(SessionState::Done, true, kScanStopQuiescenceMs - 1),
              "api-error: Done + error tail but unsettled -> wait (same quiescence as every other source state)");
    }
    // Agentmaster (active-leaf distinction — ApiErrorIsActiveLeaf): the error is "the last message" while it
    // is positionally newest (lastWasApiError) AND the active leaf is the error, its UNMOVED anchor
    // (== errorEpochLeaf), or on its forward bookkeeping DESCENDANT chain (errorBranchUuids). A double-ESC
    // REWIND repoints the leaf to a uuid that is NONE of these — off the error branch — with NO turn event,
    // so the error is off the active branch even though it stays physically last. (Equality-with-epoch alone
    // was the ORIGINAL test; it missed the forward advance — the post-error last-prompt names the error's
    // turn_duration CHILD, not the pre-error anchor — so a real error never entered Error: the reported bug.)
    {
        const std::unordered_set<std::wstring> branch{ L"E", L"C" }; // {error uuid, its turn_duration child}
        const std::unordered_set<std::wstring> none{ L"E" }; // error seeded, no descendant marker yet
        // Normal error tail: leaf unchanged since the error -> the active leaf.
        CHECK(ApiErrorIsActiveLeaf(true, L"p", L"p", none), "leaf: error is the active leaf (leaf unmoved since the error)");
        // THE FIX — post-error bookkeeping: the last-prompt marker advances the leaf onto the error's OWN
        // turn_duration CHILD (a DESCENDANT, in the frontier), which is NOT a rewind -> still the active leaf.
        CHECK(ApiErrorIsActiveLeaf(true, L"C", L"p", branch),
              "leaf: forward advance onto the error's bookkeeping child (descendant) -> STILL the active leaf");
        // Rewind past the error: a later last-prompt repointed the leaf to an EARLIER prompt (off-branch).
        CHECK(!ApiErrorIsActiveLeaf(true, L"p0", L"p", branch), "leaf: rewind moved the leaf off the error branch -> not the active leaf");
        // No turn-positional error at all -> never the active leaf (a later turn event cleared it).
        CHECK(!ApiErrorIsActiveLeaf(false, L"p", L"p", none), "leaf: positional flag cleared (a turn event) -> not the active leaf");
        // No last-prompt marker ever seen (older/subagent transcript): leaf "" -> positional governs.
        CHECK(ApiErrorIsActiveLeaf(true, L"", L"", none), "leaf: no marker seen -> falls back to positional (empty leaf)");
        // The full ShouldSynthesizeError gate keys on the leaf-refined bool: a rewound error never enters
        // Error even when positionally newest + quiet; an unmoved OR descendant-advanced one DOES.
        CHECK(!ShouldSynthesizeError(SessionState::Running, ApiErrorIsActiveLeaf(true, L"p0", L"p", branch), kScanStopQuiescenceMs),
              "leaf: a rewound error (positionally newest but off-branch) does NOT enter Error");
        CHECK(ShouldSynthesizeError(SessionState::Running, ApiErrorIsActiveLeaf(true, L"C", L"p", branch), kScanStopQuiescenceMs),
              "leaf: a post-error bookkeeping advance (descendant) DOES enter Error (the reported bug, fixed)");
        CHECK(ShouldSynthesizeError(SessionState::Running, ApiErrorIsActiveLeaf(true, L"p", L"p", none), kScanStopQuiescenceMs),
              "leaf: an unmoved-leaf error DOES enter Error");
    }
    // Agentmaster (Error RELEASE on a leaf move — ShouldReleaseErrorOnLeafMove): a session stuck in Error
    // leaves when the leaf rewinds OFF the error branch WITHOUT a turn event (the pure rewind-and-sit).
    // Distinct from recon-run / push (which own the user-RETRIED case, lastWasApiError already cleared).
    {
        const std::unordered_set<std::wstring> branch{ L"E", L"C" };
        // The rewind case: in Error, error still positionally last, leaf moved OFF the branch + quiet -> release.
        CHECK(ShouldReleaseErrorOnLeafMove(SessionState::Error, true, L"p0", L"p", branch, kScanStopQuiescenceMs),
              "release: Error + rewind (leaf off the error branch) + quiet -> release to Waiting");
        // Not quiet yet (the rewind just wrote the marker) -> wait for the settle window.
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::Error, true, L"p0", L"p", branch, kScanStopQuiescenceMs - 1),
              "release: not quiet long enough -> wait");
        // Leaf has NOT moved (error still the active leaf) -> stay Error.
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::Error, true, L"p", L"p", branch, kScanStopQuiescenceMs),
              "release: error still the active leaf (unmoved) -> stay Error");
        // Leaf advanced onto the error's bookkeeping DESCENDANT -> NOT a rewind -> stay Error (the fix's
        // release-side guard: post-error bookkeeping must not bounce the session out of Error).
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::Error, true, L"C", L"p", branch, kScanStopQuiescenceMs),
              "release: forward advance onto a descendant child is NOT a rewind -> stay Error");
        // Positional flag cleared (a turn event) -> recon-run / push owns recovery, not this path.
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::Error, false, L"p0", L"p", branch, kScanStopQuiescenceMs),
              "release: positional cleared (turn event) -> recon-run/push owns it, not the leaf release");
        // Only from Error: a non-Error state has nothing to release here.
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::Running, true, L"p0", L"p", branch, kScanStopQuiescenceMs),
              "release: only from Error (a Running session is not stuck)");
        CHECK(!ShouldReleaseErrorOnLeafMove(SessionState::WaitingForInput, true, L"p0", L"p", branch, kScanStopQuiescenceMs),
              "release: already left Error (Waiting) -> no-op (no re-fire)");
    }
    // The synthesized event's effect through the ONE state machine: UserPromptSubmit-shaped, ts
    // stamped (refreshes the decay anchor), EMPTY promptText (no Auto-Testing side effects — the
    // prompt back-fill stays NoteExternalPrompt's job).
    {
        SessionRegistry reg;
        reg.Upsert(MakeSession(L"run1", SessionState::WaitingForInput));
        HookMessage synth = Msg(L"run1", HookEvent::UserPromptSubmit);
        synth.ts = 777;
        reg.OnHookEvent(synth);
        const auto got = reg.Get(L"run1");
        CHECK(got && got->state == SessionState::Running, "synthesized UserPromptSubmit -> Running (one state machine)");
        CHECK(got && got->lastActivityUnixMs == 777, "synthesized ts stamps lastActivityUnixMs (decay anchor refreshed)");
        CHECK(got && got->queue.empty(), "empty promptText -> no Auto-Testing entry recorded");
    }
    // Agentmaster (API-error synth through the registry): the scanner's [recon-error] event (a
    // Notification carrying apiError) lands SessionState::Error, and the session then COMES OUT of Error
    // on the first new turn event (a UserPromptSubmit -> Running) — the full produce + recover cycle.
    {
        SessionRegistry reg;
        reg.Upsert(MakeSession(L"err1", SessionState::Running));
        HookMessage synthErr = Msg(L"err1", HookEvent::Notification);
        synthErr.apiError = true;
        synthErr.errorMessage = L"API Error: Server is temporarily limiting requests · Rate limited";
        synthErr.errorStatus = 429;
        synthErr.ts = 1000;
        reg.OnHookEvent(synthErr);
        const auto errored = reg.Get(L"err1");
        CHECK(errored && errored->state == SessionState::Error, "recon-error synth -> Error (through the one state machine)");
        // The reason is PRESERVED on the record for the Triage-Board Error card (message + HTTP code).
        CHECK(errored && errored->errorMessage.find(L"Rate limited") != std::wstring::npos && errored->errorStatus == 429,
              "Error preserves errorMessage + errorStatus for the card");
        // First change: the user retries. UserPromptSubmit -> Running (come out of Error on first change).
        HookMessage retry = Msg(L"err1", HookEvent::UserPromptSubmit);
        retry.ts = 2000;
        reg.OnHookEvent(retry);
        const auto recovered = reg.Get(L"err1");
        CHECK(recovered && recovered->state == SessionState::Running, "Error leaves on the first new turn event (UserPromptSubmit -> Running)");
        // Recovery CLEARS the preserved reason, so a recovered card never shows a stale error.
        CHECK(recovered && recovered->errorMessage.empty() && recovered->errorStatus == 0, "recovery clears errorMessage + errorStatus");
    }
    // Agentmaster (Error triage dismissal — the "Move to Idle/Done" offered on an Error card): the manual
    // demote's registry mutation (the SAME mutator both UI surfaces apply: Error -> Idle + the
    // errorDismissed ack the scanner's recon-error gate suppresses off + the preserved reason dropped, per
    // the "Empty/0 outside Error" invariant), and the ack's EXPIRY on a fresh Error entry — OnHookEvent's
    // apiError branch clears it, so a later, undismissed error is never mis-suppressed by a stale ack.
    {
        SessionRegistry reg;
        reg.Upsert(MakeSession(L"err2", SessionState::Running));
        HookMessage synthErr = Msg(L"err2", HookEvent::Notification);
        synthErr.apiError = true;
        synthErr.errorMessage = L"API Error: Overloaded";
        synthErr.errorStatus = 529;
        synthErr.ts = 1000;
        reg.OnHookEvent(synthErr);
        // The UI triage move's mutator (board/tree menu + tab menu): re-check under the lock, demote, ack.
        reg.Update(L"err2", [](SessionInfo& s) {
            if (s.state == SessionState::Error)
            {
                s.state = SessionState::Idle;
                s.manualUnread = false;
                s.errorDismissed = true;
                s.errorMessage.clear();
                s.errorStatus = 0;
            }
        });
        const auto dismissed = reg.Get(L"err2");
        CHECK(dismissed && dismissed->state == SessionState::Idle, "error dismissal: Error -> Idle (the manual Move to Idle/Done)");
        CHECK(dismissed && dismissed->errorDismissed, "error dismissal: the ack is recorded (recon-error suppresses off it)");
        CHECK(dismissed && dismissed->errorMessage.empty() && dismissed->errorStatus == 0, "error dismissal: the preserved reason drops (Empty/0 outside Error)");
        // A FRESH Error entry consumes the stale ack — the new error is a new fact the user hasn't acked.
        HookMessage nextErr = Msg(L"err2", HookEvent::Notification);
        nextErr.apiError = true;
        nextErr.errorMessage = L"API Error: Server is temporarily limiting requests · Rate limited";
        nextErr.errorStatus = 429;
        nextErr.ts = 2000;
        reg.OnHookEvent(nextErr);
        const auto reErrored = reg.Get(L"err2");
        CHECK(reErrored && reErrored->state == SessionState::Error, "a fresh apiError entry re-lands Error after a dismissal");
        CHECK(reErrored && !reErrored->errorDismissed, "a fresh Error entry clears the stale dismissal ack");
        CHECK(reErrored && reErrored->errorStatus == 429, "the fresh entry re-preserves the new failure reason");
    }
    // UpdateQuiet mutates the record (and, by contract, fires no observer — exercised here for the mutation)
    {
        SessionRegistry reg;
        int observed = 0;
        reg.AddObserver([&](const SessionInfo&, HookEvent) { ++observed; });
        reg.Upsert(MakeSession(L"s2")); // Upsert notifies -> observed == 1
        const int afterUpsert = observed;
        reg.UpdateQuiet(L"s2", [](SessionInfo& s) { s.lastAssistantText = L"peek"; });
        const auto s = reg.Get(L"s2");
        CHECK(s && s->lastAssistantText == L"peek", "UpdateQuiet mutates the record");
        CHECK(observed == afterUpsert, "UpdateQuiet fires NO observer (no persist/UI churn)");
    }
    // Agentmaster (the 2026-08-14 stuck-Running WEDGE, session 6434e5f8): DecideDeltaNoNewline —
    // the delta reader's no-newline decision. The live wedge: a 1.51 MiB single-line PDF-read
    // tool_result at cursor +0 with 3.74 MB total backlog — the old handling (skip only when
    // avail > 4 MiB, prime only when the whole remainder fit the 1 MiB window) consumed NOTHING
    // on every pass forever, freezing the parse fold mid-turn and killing every pull release
    // (recon-stop / recon-stop-idle / recon-block) while the real Stop had already been eaten by
    // a type-ahead phantom whose documented safety net is exactly the scanner's quiescent synth.
    {
        constexpr int64_t MiB = 1 << 20;
        // THE live wedge numbers: a 1 MiB window read, 3,742,238 bytes of backlog, no newline in
        // the window (the first line alone is 1.51 MiB) -> GROW, never wait forever.
        CHECK(DecideDeltaNoNewline(MiB, 3742238) == DeltaNoNewline::Grow, "wedge repro: 1 MiB window / 3.74 MB backlog -> Grow (was: consume nothing forever)");
        // A grown read that reached the stat'd end without a newline: ONE unterminated append in
        // flight (a monster line still being written) -> caught up on complete lines, re-read later.
        CHECK(DecideDeltaNoNewline(3742238, 3742238) == DeltaNoNewline::PartialInFlight, "grown read to file end, still no newline -> partial line in flight");
        // The classic small case is unchanged: the whole sub-window remainder read, no newline yet.
        CHECK(DecideDeltaNoNewline(512, 512) == DeltaNoNewline::PartialInFlight, "small partial line in flight (classic behavior)");
        // A window read with more backlog beyond it under the force cap -> grow (1-4 MiB lines parse).
        CHECK(DecideDeltaNoNewline(MiB, MiB + 1) == DeltaNoNewline::Grow, "just past the window -> Grow");
        CHECK(DecideDeltaNoNewline(kScanForceConsumeBytes - 1, 10 * MiB) == DeltaNoNewline::Grow, "one byte under the force cap -> still Grow (the cap allows a bigger read)");
        // A FULL force-cap read verified newline-less with backlog beyond it: corrupt/binary — skip
        // the PROVEN run only (the caller advances by got, never teleports to the file end).
        CHECK(DecideDeltaNoNewline(kScanForceConsumeBytes, 10 * MiB) == DeltaNoNewline::SkipRead, "a full 4 MiB newline-less read -> SkipRead (advance past the verified run)");
        // Read-to-end wins over the cap: got >= avail is caught-up even at exactly the force cap.
        CHECK(DecideDeltaNoNewline(kScanForceConsumeBytes, kScanForceConsumeBytes) == DeltaNoNewline::PartialInFlight, "read-to-end at the force cap -> PartialInFlight (not a skip)");
    }
    // Agentmaster (the 2026-09-25 CATCH-UP STALL, release 0.6.8.11, session d1f3f198): the read gate.
    // The live shape: a 3,792,283-byte restored transcript got ONE 1 MiB chunk per APPEND (the old
    // gate was `size != lastSize` alone, stamped after every read — capped ones included). The
    // aborted turn's last append landed, the file went quiet, and the cursor froze at 2,041,106 /
    // 3,088,636 on a two-day-old `stop_reason: tool_use`. recon-stop needs a terminal tail and
    // recon-stop-idle never releases a Running pending tool_use, so the session showed Running for 7+
    // hours while claude's own heartbeat said "idle".
    {
        constexpr int64_t live = 3845791; // the transcript's size after the 10:41 append (never changed again)
        CHECK(ShouldReadTranscriptDelta(live, -1, false), "read gate: a fresh cursor (lastSize -1) always reads");
        CHECK(ShouldReadTranscriptDelta(live, 3792283, true), "read gate: the file grew -> read (the classic change-gate, unchanged)");
        CHECK(!ShouldReadTranscriptDelta(live, live, true), "read gate: unchanged size + the last read reached the end -> no read (the steady state stays one stat, zero reads)");
        CHECK(ShouldReadTranscriptDelta(live, live, false), "read gate (THE STALL): unchanged size but the last read was window-capped -> KEEP READING (was: frozen mid-history until a growth that never came)");
        CHECK(ShouldReadTranscriptDelta(live + 10, live, false), "read gate: grown AND a backlog pending -> read");
    }
    // Agentmaster (FIRST-SIGHT TAIL SEEK): where a fresh cursor starts. Every transcript that fits one
    // window still reads whole from byte 0 (the classic behavior, unchanged); a bigger one starts at its
    // tail window so the latest-wins facts are right on the first pass at the same ≤ one-window cost.
    {
        constexpr int64_t MiB = 1 << 20;
        CHECK(FirstSightReadOffset(0) == 0, "first sight: an empty transcript reads from 0");
        CHECK(FirstSightReadOffset(-5) == 0, "first sight: a nonsense negative size never seeks");
        CHECK(FirstSightReadOffset(512) == 0, "first sight: a small transcript reads WHOLE from 0 (classic)");
        CHECK(FirstSightReadOffset(MiB) == 0, "first sight: exactly one window still reads whole (no seek at the boundary)");
        CHECK(FirstSightReadOffset(MiB + 1) == 1, "first sight: one byte over the window -> seek to size - window");
        CHECK(FirstSightReadOffset(3792283) == 3792283 - MiB, "first sight: the live d1f3f198 restore (3,792,283 bytes) starts at its last MiB, not byte 0");
        CHECK(FirstSightReadOffset(87539800) == 87539800 - MiB, "first sight: the fleet's largest transcript (87.5 MB) costs one window, not 84");
        CHECK(FirstSightReadOffset(100, 40) == 60, "first sight: the window is overridable (tests)");
        CHECK(FirstSightReadOffset(100, 0) == 0, "first sight: a nonsense zero window never seeks");
    }
    // Agentmaster (FIRST-SIGHT TAIL SEEK — alignment): the seek lands mid-line; the first COMPLETE line
    // starts after the window's first newline. No usable boundary (no newline, or only the LAST byte) ->
    // npos, and the caller falls back to the classic replay from 0.
    {
        const auto at = [](const char* s) { return FirstCompleteLineStart(std::string_view{ s }); };
        CHECK(at("ragment\"}\n{\"type\":\"user\"}\n") == 10, "align: drop the leading fragment, start at the first complete line");
        CHECK(at("\n{\"a\":1}\n") == 1, "align: a seek that landed ON a newline starts right after it");
        CHECK(at("frag\n{\"partial\"") == 5, "align: a complete boundary followed by a partial line in flight still aligns (the partial completes with its append)");
        CHECK(at("no newline at all") == std::string_view::npos, "align: no newline -> npos (the window lies inside one giant line)");
        CHECK(at("only the last byte\n") == std::string_view::npos, "align: the ONLY newline is the window's last byte -> npos (nothing complete follows it)");
        CHECK(at("") == std::string_view::npos, "align: an empty window -> npos");
    }
}

// Agentmaster — the CURRENT-MODEL adornment (the board card / per-tab overlay / tab tooltip model):
// ShortModelName + SessionDisplayModel (pure, SessionModels.h), the delta parser's assistant
// message.model capture (the SessionScanner's managed-session source), and the one-pass tail-facts
// extractor the Fleet Observer reads an EXTERNAL session's recap + current model from
// (TailFactsFromTranscriptChunk — RecapFromTranscriptChunk is now a view over it).
void TestCurrentModel()
{
    std::wprintf(L"Current-model adornment (ShortModelName / delta capture / tail facts):\n");

    // --- ShortModelName: every Anthropic id shape in the wild shortens; anything else passes through ---
    {
        CHECK(ShortModelName(L"claude-fable-5") == L"fable-5", "short: claude-fable-5 -> fable-5 (new date-less id)");
        CHECK(ShortModelName(L"claude-opus-4-8") == L"opus-4.8", "short: claude-opus-4-8 -> opus-4.8");
        CHECK(ShortModelName(L"claude-sonnet-5") == L"sonnet-5", "short: claude-sonnet-5 -> sonnet-5");
        CHECK(ShortModelName(L"claude-opus-4-6-20260105") == L"opus-4.6", "short: dated id -> opus-4.6 (the 8-digit date never counts as a version)");
        CHECK(ShortModelName(L"claude-haiku-4-5-20251001") == L"haiku-4.5", "short: claude-haiku-4-5-20251001 -> haiku-4.5");
        CHECK(ShortModelName(L"claude-opus-4-20250514") == L"opus-4", "short: a single version number keeps no dot");
        CHECK(ShortModelName(L"claude-3-7-sonnet-20250219") == L"sonnet-3.7", "short: OLD family-last id -> sonnet-3.7");
        CHECK(ShortModelName(L"claude-3-5-haiku-20241022") == L"haiku-3.5", "short: old id -> haiku-3.5");
        CHECK(ShortModelName(L"claude-3-opus-20240229") == L"opus-3", "short: old id -> opus-3");
        CHECK(ShortModelName(L"claude-instant-1.2") == L"instant-1.2", "short: a dotted version token is kept whole");
        CHECK(ShortModelName(L"claude-3-5-sonnet-latest") == L"sonnet-3.5", "short: the -latest suffix is stripped");
        CHECK(ShortModelName(L"us.anthropic.claude-sonnet-4-5-20250929-v1:0") == L"sonnet-4.5", "short: Bedrock prefix + -v1:0 suffix stripped");
        CHECK(ShortModelName(L"claude-3-5-sonnet-v2@20241022") == L"sonnet-3.5", "short: Vertex @date suffix stripped (the v2 marker drops)");
        // bare aliases users pass to --model (already short) come back unchanged
        CHECK(ShortModelName(L"opus") == L"opus", "short: a bare alias passes through");
        CHECK(ShortModelName(L"sonnet-5") == L"sonnet-5", "short: an alias with a version is already short");
        CHECK(ShortModelName(L"fable") == L"fable", "short: the fable alias passes through");
        CHECK(ShortModelName(L"sonnet-5[1m]") == L"sonnet-5[1m]", "short: a [1m] context marker is preserved");
        CHECK(ShortModelName(L"claude-sonnet-4-5[1m]") == L"sonnet-4.5[1m]", "short: full id + [1m] -> short + [1m]");
        // NON-Anthropic ids are NEVER mangled (a managed Codex's model rides the same display path)
        CHECK(ShortModelName(L"gpt-5.1-codex") == L"gpt-5.1-codex", "short: a Codex model passes through verbatim");
        CHECK(ShortModelName(L"o4-mini") == L"o4-mini", "short: an unknown family passes through verbatim");
        CHECK(ShortModelName(L"<synthetic>") == L"<synthetic>", "short: the API-error pseudo-model passes through (producers skip it upstream)");
        CHECK(ShortModelName(L"").empty(), "short: empty -> empty");
        CHECK(ShortModelName(L"  claude-fable-5  ") == L"fable-5", "short: surrounding whitespace is trimmed");
        CHECK(ShortModelName(L"claude") == L"claude", "short: a bare 'claude' has nothing to shorten");
        CHECK(ShortModelName(L"claude-2") == L"claude-2", "short: a familyless claude-2 keeps its shape");
    }

    // --- SessionDisplayModel: the transcript truth wins; the launch request is the fallback ---
    {
        SessionInfo s = MakeSession(L"m1");
        CHECK(SessionDisplayModel(s).empty(), "display: neither known -> empty (never-prompted bare launch)");
        s.model = L"opus"; // the --model launch request (the observer's cmdline read)
        CHECK(SessionDisplayModel(s) == L"opus", "display: the launch request alone -> shown");
        s.currentModel = L"claude-fable-5"; // the transcript truth (e.g. after a /model switch)
        CHECK(SessionDisplayModel(s) == L"claude-fable-5", "display: the CURRENT model wins over the launch request");
    }

    // --- The CONFIGURABLE family list (AppSettings::modelFamilies -> ParseModelFamilies ->
    // ShortModelName's bare-alias gate; a full "claude-…" id never consults it) ---
    {
        const auto f = ParseModelFamilies(L"Opus, sonnet;  ZEPHYR\nfable\tfable");
        CHECK(f.size() == 4 && f[0] == L"opus" && f[1] == L"sonnet" && f[2] == L"zephyr" && f[3] == L"fable",
              "families: split on comma/semicolon/whitespace, lowercased, deduped, order kept");
        CHECK(ParseModelFamilies(L"").empty(), "families: empty csv -> empty vector (display falls back to built-ins)");
        CHECK(ParseModelFamilies(L" ,;  \n").empty(), "families: separator-only csv -> empty vector");
        CHECK(DefaultModelFamilies().size() == 6 && DefaultModelFamilies()[0] == L"opus",
              "families: the built-ins parse from kDefaultModelFamilies (opus/sonnet/haiku/fable/mythos/instant)");
        // a custom list REPLACES the built-ins for BARE aliases — how a NEW family ships without code
        const auto zeph = ParseModelFamilies(L"zephyr");
        CHECK(ShortModelName(L"Zephyr-3-1", zeph) == L"zephyr-3.1", "families: a configured NEW family shortens a bare alias");
        CHECK(ShortModelName(L"fable-5", zeph) == L"fable-5", "families: an unlisted bare alias passes through (identity here)");
        CHECK(ShortModelName(L"FABLE-5-20260101", zeph) == L"FABLE-5-20260101", "families: an unlisted alias is never normalized (case/date kept verbatim)");
        CHECK(ShortModelName(L"claude-zephyr-3-1") == L"zephyr-3.1", "families: a claude-prefixed id shortens on ANY family — the list is bare-alias-only");
        CHECK(ShortModelName(L"claude-fable-5", zeph) == L"fable-5", "families: a claude-prefixed id ignores the custom list too");
        CHECK(ShortModelName(L"fable-5", {}) == L"fable-5", "families: an empty list -> the built-ins govern (the cleared-box self-heal)");
        // AppSettings persistence: the csv round-trips; an ABSENT key seeds the shipped default
        // (presence-gated like launchModels); a PRESENT empty value is kept verbatim.
        AppSettings as;
        as.modelFamilies = L"opus, zephyr";
        CHECK(AppSettingsFromJson(ToJson(as)).modelFamilies == L"opus, zephyr", "families: modelFamilies round-trips settings.json");
        CHECK(AppSettingsFromJson(json::Value::MkObj()).modelFamilies == std::wstring{ kDefaultModelFamilies },
              "families: an ABSENT key seeds the shipped default list (the cog box shows it, ready to extend)");
        {
            // A fresh object (json::Value::Set APPENDS — re-setting a key on ToJson's output would
            // leave the original entry first, and Find/StrAt read the FIRST match).
            auto j = json::Value::MkObj();
            j.Set(L"modelFamilies", json::Value::MkStr(L""));
            CHECK(AppSettingsFromJson(j).modelFamilies.empty(), "families: a PRESENT empty value is kept (display then uses the built-ins)");
        }
    }

    // --- ParseTranscriptDelta: the assistant line's message.model is captured onto the event ---
    {
        const std::wstring line = LR"j({"type":"assistant","message":{"model":"claude-fable-5","stop_reason":"end_turn","content":[{"type":"text","text":"hi"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].model == L"claude-fable-5", "delta: assistant message.model captured");
    }
    {
        const std::wstring line = LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"hi"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].model.empty(), "delta: a model-less assistant line -> empty (never invents one)");
    }
    {
        // The synthetic API-error line carries "<synthetic>" — the parser extracts it as-is (a plain
        // extractor); the scanner FOLD skips it (the apiError flag + the literal), so it can never
        // become SessionInfo.currentModel.
        const std::wstring line = LR"j({"type":"assistant","isApiErrorMessage":true,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"API Error: Overloaded"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(line);
        CHECK(r.events.size() == 1 && r.events[0].model == L"<synthetic>" && r.events[0].apiError, "delta: the error line's pseudo-model rides WITH the apiError flag (the fold's skip signal)");
    }
    // 2026-11-25 (HOOKS.md, the automatic restart's KEEP HEALING design): a REAL reply carries its own timestamp
    // (SessionInfo::lastRealReplyUnixMs, "the API answered the continuation"); an API-error row, a usage-less line and the
    // "<synthetic>" pseudo-model never do — even with a usage block of zeros, as this morning's bd8f5806 rows carry.
    {
        const std::wstring real = LR"j({"type":"assistant","timestamp":"2026-11-25T05:00:40.634Z","message":{"model":"claude-opus-5-5","stop_reason":"tool_use","usage":{"input_tokens":3,"cache_read_input_tokens":200000,"output_tokens":12},"content":[{"type":"text","text":"ok"}]}})j" L"\n";
        const auto r = ParseTranscriptDelta(real);
        CHECK(r.events.size() == 1 && r.events[0].lineTsMs == 1795582840634LL, "delta: a real reply carries its own timestamp (unix ms)");
        const std::wstring error = LR"j({"type":"assistant","timestamp":"2026-11-25T04:54:04.580Z","isApiErrorMessage":true,"apiErrorStatus":529,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","usage":{"input_tokens":0,"output_tokens":0},"content":[{"type":"text","text":"API Error: Overloaded"}]}})j" L"\n";
        CHECK(ParseTranscriptDelta(error).events.size() == 1 && ParseTranscriptDelta(error).events[0].lineTsMs == 0, "delta: an API-error row never reads as a reply");
        const std::wstring synthetic = LR"j({"type":"assistant","timestamp":"2026-11-25T05:00:41.000Z","message":{"model":"<synthetic>","stop_reason":"stop_sequence","usage":{"input_tokens":5,"output_tokens":1},"content":[{"type":"text","text":"No response requested."}]}})j" L"\n";
        CHECK(ParseTranscriptDelta(synthetic).events[0].lineTsMs == 0, "delta: the <synthetic> pseudo-model (the resume placeholder) never reads as a reply, usage or not");
        const std::wstring noUsage = LR"j({"type":"assistant","timestamp":"2026-11-25T05:00:42.000Z","message":{"model":"claude-opus-5-5","content":[{"type":"text","text":"x"}]}})j" L"\n";
        CHECK(ParseTranscriptDelta(noUsage).events[0].lineTsMs == 0, "delta: a line without usage carries no stamp (the parse is only for real replies)");
    }

    // --- TailFactsFromTranscriptChunk: ONE pass -> recap + current model (the observer's external read) ---
    {
        const std::wstring chunk =
            std::wstring{ LR"j({"type":"assistant","message":{"model":"claude-opus-4-8","content":[{"type":"text","text":"a"}]}})j" } + L"\n" +
            LR"j({"type":"system","subtype":"away_summary","content":"Shipped. (disable recaps in /config)"})j" + L"\n" +
            LR"j({"type":"assistant","message":{"model":"claude-fable-5","content":[{"type":"text","text":"b"}]}})j" + L"\n";
        const auto tf = TailFactsFromTranscriptChunk(chunk);
        CHECK(tf.model == L"claude-fable-5", "tail: the LAST real assistant line's model wins (a /model switch supersedes)");
        CHECK(tf.recap == L"Shipped.", "tail: the recap rides the same pass (normalized)");
    }
    {
        const std::wstring chunk =
            std::wstring{ LR"j({"type":"assistant","message":{"model":"claude-fable-5","content":[{"type":"text","text":"real"}]}})j" } + L"\n" +
            LR"j({"type":"assistant","isApiErrorMessage":true,"message":{"model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"API Error"}]}})j" + L"\n";
        CHECK(TailFactsFromTranscriptChunk(chunk).model == L"claude-fable-5", "tail: a trailing API-error line's <synthetic> never shadows the real model");
    }
    {
        const std::wstring chunk =
            std::wstring{ LR"j({"type":"assistant","message":{"model":"claude-fable-5","content":[{"type":"text","text":"parent"}]}})j" } + L"\n" +
            LR"j({"type":"assistant","isSidechain":true,"message":{"model":"claude-haiku-4-5-20251001","content":[{"type":"text","text":"subagent"}]}})j" + L"\n";
        CHECK(TailFactsFromTranscriptChunk(chunk).model == L"claude-fable-5", "tail: an inlined subagent (isSidechain) line's model never shadows the session's");
    }
    {
        const std::wstring chunk = LR"j({"type":"user","message":{"content":"just me"}})j" L"\n";
        const auto tf = TailFactsFromTranscriptChunk(chunk);
        CHECK(tf.model.empty() && tf.recap.empty(), "tail: an assistant-less chunk yields empty facts (so 'empty never clears' holds at the caller)");
    }
    {
        // A partial LEADING line (a tail read starting mid-line) is skipped; the complete line after it lands.
        const std::wstring chunk = LR"j(odel":"claude-x"}})j" L"\n" LR"j({"type":"assistant","message":{"model":"claude-sonnet-5","content":[{"type":"text","text":"ok"}]}})j" L"\n";
        CHECK(TailFactsFromTranscriptChunk(chunk).model == L"claude-sonnet-5", "tail: a partial leading line is skipped; the complete assistant line is read");
    }
    // RecapFromTranscriptChunk stays the recap-only VIEW over the same pass (one implementation).
    {
        const std::wstring chunk = LR"j({"type":"system","subtype":"away_summary","content":"r1"})j" L"\n";
        CHECK(RecapFromTranscriptChunk(chunk) == TailFactsFromTranscriptChunk(chunk).recap, "tail: RecapFromTranscriptChunk == TailFacts.recap (delegation, no drift)");
    }
}

// Agentmaster — the stuck-state reconcilers (proved against 4 live Desktop sessions):
//   #1 an unanswered AskUserQuestion left the session BLOCKED on the user but showing Running
//      forever (a "tool_use" tail is non-terminal, so the missed-Stop backstop never fired);
//   #2 an INTERRUPTED turn (Esc) showed Running forever (no clean Stop hook, and the interrupt
//      marker cleared the stop_reason, disarming the backstop);
//   and the original report: a NeedsApproval whose post-approval Stop hook was DROPPED stayed
//   NeedsApproval (the missed-Stop backstop was Running-ONLY). All three now reconcile.
void TestBlockedAndInterruptedStates()
{
    std::wprintf(L"Blocked-on-user / interrupted / needs-approval-exit reconcilers:\n");

    // --- pure decision helpers ---
    CHECK(IsUserInterruptMarker(L"[Request interrupted by user for tool use]"), "interrupt: tool-use variant recognized");
    CHECK(IsUserInterruptMarker(L"[Request interrupted by user]"), "interrupt: bare variant recognized");
    CHECK(!IsUserInterruptMarker(L"please don't interrupt me"), "interrupt: ordinary prompt is not a marker");
    CHECK(IsInteractiveTool(L"AskUserQuestion"), "interactive: AskUserQuestion blocks on the user");
    CHECK(!IsInteractiveTool(L"Bash") && !IsInteractiveTool(L""), "interactive: Bash / none do not block");

    // recon-stop: fires from Running OR NeedsApproval, on a terminal stop_reason OR an interrupt,
    // only once quiescent.
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, 5000), "stop: Running + terminal tail + quiet -> stop");
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"", true, 5000), "stop: Running + interrupt + quiet -> stop (#2 fix)");
    CHECK(ShouldSynthesizeStop(SessionState::NeedsApproval, L"end_turn", false, 5000), "stop: NeedsApproval + terminal tail -> stop (original fix)");
    CHECK(!ShouldSynthesizeStop(SessionState::Running, L"tool_use", false, 5000), "stop: a pending tool_use tail is NOT the turn's end");
    CHECK(!ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, 1000), "stop: not quiescent yet -> hold");
    CHECK(!ShouldSynthesizeStop(SessionState::Idle, L"end_turn", false, 5000), "stop: an Idle session has no turn to end");
    CHECK(!ShouldSynthesizeStop(SessionState::WaitingForInput, L"end_turn", false, 5000), "stop: already settled -> no-op");

    // recon-block: an unanswered interactive tool_use, only from Running, only once quiescent.
    CHECK(ShouldSynthesizeBlockedOnUser(SessionState::Running, L"AskUserQuestion", false, 5000), "block: Running + unanswered question + quiet -> NeedsApproval (#1 fix)");
    CHECK(!ShouldSynthesizeBlockedOnUser(SessionState::Running, L"", false, 5000), "block: no pending interactive tool -> no-op");
    CHECK(!ShouldSynthesizeBlockedOnUser(SessionState::Running, L"Bash", false, 5000), "block: a pending Bash is WORKING, not blocked");
    CHECK(!ShouldSynthesizeBlockedOnUser(SessionState::Running, L"AskUserQuestion", true, 5000), "block: an interrupt takes precedence (-> stop)");
    CHECK(!ShouldSynthesizeBlockedOnUser(SessionState::NeedsApproval, L"AskUserQuestion", false, 5000), "block: idempotent — never re-fires while already NeedsApproval");
    CHECK(!ShouldSynthesizeBlockedOnUser(SessionState::Running, L"AskUserQuestion", false, 1000), "block: not quiescent yet -> hold");

    // recon-resume: the NeedsApproval -> Running edge that was MISSING — a session answered MID-turn
    // (the question/approval resolved + the agent working again) used to show "needs you" (orange)
    // until end-of-turn. Fires only from NeedsApproval, off a fresh primed turn event, with the
    // pending interactive tool cleared and a non-terminal/non-interrupted tail (mutually exclusive
    // with recon-stop). Signature: (state, consumedTurnEvent, primedBeforePass, pendingTool, lastStop, interrupted, sinceWriteMs).
    CHECK(ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"tool_use", false, 500), "resume: answered + working again (pending tool) -> Running");
    CHECK(ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"", false, 500), "resume: answered + plain assistant text (no stop_reason) -> Running");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"AskUserQuestion", L"tool_use", false, 500), "resume: a NEW unanswered question still pending -> stay NeedsApproval");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"tool_use", false, 500), "resume: no new turn event this pass -> no synthesis");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, true, false, L"", L"tool_use", false, 500), "resume: unprimed cursor (history replay) -> no synthesis");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"end_turn", false, 500), "resume: terminal tail = turn ended -> recon-stop's job (Waiting), not Running");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"", true, 500), "resume: an interrupt ended the turn -> recon-stop (Waiting), not a resume");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"tool_use", false, kScanRunRepairFreshMs + 1), "resume: stale write (late scan) -> no synthesis");
    CHECK(!ShouldSynthesizeResumed(SessionState::Running, true, true, L"", L"tool_use", false, 500), "resume: already Running -> no-op");
    CHECK(!ShouldSynthesizeResumed(SessionState::Idle, true, true, L"", L"tool_use", false, 500), "resume: Idle is recon-run's domain, not resume");
    CHECK(!ShouldSynthesizeResumed(SessionState::WaitingForInput, true, true, L"", L"tool_use", false, 500), "resume: Waiting is recon-run's domain, not resume");

    // --- The ANSWER itself as resume evidence (answeredPendingQuestion, the 8th arg) -------------
    // The reported bug: a ToolResult is deliberately NOT a turn event, so the answering tool_result —
    // the one line that PROVES the user answered — could not release NeedsApproval; the release waited
    // for the agent's next assistant append (measured 19.8s on ed5a48a4, 45.3s on d2e77e90 while the
    // agent was demonstrably working). Accepted as an ALTERNATIVE to consumedTurnEvent, NeedsApproval-only.
    CHECK(ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"tool_use", false, 500, true), "resume-answer: the answering tool_result alone (no turn event) -> Running");
    CHECK(ShouldSynthesizeResumed(SessionState::NeedsApproval, true, true, L"", L"tool_use", false, 500, true), "resume-answer: answer + a turn event in the same pass -> Running");
    // Every OTHER guard still applies to the answer path — it relaxes one condition, not the gate:
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, false, L"", L"tool_use", false, 500, true), "resume-answer: unprimed cursor (history replay of an OLD answer) -> no synthesis");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"end_turn", false, 500, true), "resume-answer: answered but the turn ENDED (terminal tail) -> recon-stop's Waiting, not Running");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"tool_use", true, 500, true), "resume-answer: answered but interrupted -> recon-stop, not a resume");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"AskUserQuestion", L"tool_use", false, 500, true), "resume-answer: a SECOND question already pending -> stay NeedsApproval");
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"tool_use", false, kScanRunRepairFreshMs + 1, true), "resume-answer: stale write (late scan) -> no synthesis");
    CHECK(!ShouldSynthesizeResumed(SessionState::Idle, false, true, L"", L"tool_use", false, 500, true), "resume-answer: NeedsApproval-only — a bare tool_result must NEVER light Idle -> Running (ShouldSynthesizeRunning's invariant)");
    CHECK(!ShouldSynthesizeResumed(SessionState::WaitingForInput, false, true, L"", L"tool_use", false, 500, true), "resume-answer: NeedsApproval-only — Waiting is untouched by a tool_result");
    // Default-arg compatibility: the 7-arg form behaves exactly as before (no answer evidence).
    CHECK(!ShouldSynthesizeResumed(SessionState::NeedsApproval, false, true, L"", L"tool_use", false, 500), "resume-answer: omitting the arg == no answer evidence (unchanged legacy behavior)");

    // --- Presence-driven blocked-on-user: the third belt (ShouldSynthesize*FromPresence) ----------
    // claude's OWN heartbeat writes "waiting" (+ waitingFor, e.g. "input needed") at the instant it
    // parks a turn on the user, and rewrites at the instant that clears. Measured: 6.4s EARLIER than
    // the Notification hook (7b40d6cf), and it needs no transcript — that session's AskUserQuestion
    // tool_use line was still unwritten 10+ minutes into the question, so recon-block never fired.
    CHECK(PresenceIsAwaitingUser(L"waiting"), "presence: 'waiting' == blocked on the user");
    CHECK(!PresenceIsAwaitingUser(L"busy"), "presence: 'busy' is working, not blocked");
    CHECK(!PresenceIsAwaitingUser(L"idle"), "presence: 'idle' is at rest, not blocked");
    CHECK(!PresenceIsAwaitingUser(L"shell"), "presence: 'shell' is a live shell job, not blocked");
    CHECK(!PresenceIsAwaitingUser(L""), "presence: no heartbeat is not blocked");
    // ENTRY — the transcript-free twin of recon-block. Fires from the states a pending question is
    // misread as; never from NeedsApproval (idempotent), Error or Done.
    CHECK(ShouldSynthesizeBlockedFromPresence(SessionState::Running, L"waiting", false), "block-presence: Running + heartbeat waiting -> needs you");
    CHECK(ShouldSynthesizeBlockedFromPresence(SessionState::Idle, L"waiting", false), "block-presence: a question raised on a settled (Idle) tail -> needs you");
    // WaitingForInput is EXCLUDED on purpose — it is the termination argument, not a preference:
    // recon-stop can fire from NeedsApproval on a (stale) terminal tail and land Waiting, so including
    // Waiting here would flap NeedsApproval <-> Waiting every pass while the heartbeat stays "waiting".
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::WaitingForInput, L"waiting", false), "block-presence: Waiting is EXCLUDED (already a needs-you state; including it would oscillate against recon-stop)");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::NeedsApproval, L"waiting", false), "block-presence: already NeedsApproval -> no-op (idempotent)");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::Error, L"waiting", false), "block-presence: Error is not overwritten by a question");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::Done, L"waiting", false), "block-presence: Done (claude exited) is never re-parked");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::Running, L"busy", false), "block-presence: a working heartbeat never parks the session");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::Running, L"", false), "block-presence: no heartbeat (old claude / no file) -> fall back to the other belts");
    CHECK(!ShouldSynthesizeBlockedFromPresence(SessionState::Running, L"waiting", true), "block-presence: an INTERRUPTED turn is recon-stop's Waiting, never 'needs you'");
    // EXIT — the waiting->working EDGE. sawWaiting is the latch; without it a bare 'busy' would undo
    // any NeedsApproval whose block does not set "waiting" (unverifiable here: skipPermissions:true
    // means a real permission prompt is auto-approved and never surfaces one to sample).
    CHECK(ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"busy", true, L"tool_use", false), "resume-presence: waiting -> busy == the user answered and work resumed -> Running");
    CHECK(ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"shell", true, L"", false), "resume-presence: waiting -> shell (a live shell job) is also working -> Running");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"busy", false, L"tool_use", false), "resume-presence: LATCH — never saw 'waiting', so this block is not ours to release (protects a permission-prompt NeedsApproval)");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"waiting", true, L"tool_use", false), "resume-presence: still 'waiting' == still unanswered -> stay NeedsApproval");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"idle", true, L"tool_use", false), "resume-presence: waiting -> idle is at REST -> recon-stop's Waiting, not Running");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"", true, L"tool_use", false), "resume-presence: heartbeat gone -> no release on this basis");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"busy", true, L"end_turn", false), "resume-presence: terminal tail = the turn ENDED -> Waiting, never Running (mutually exclusive with recon-stop)");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::NeedsApproval, L"busy", true, L"tool_use", true), "resume-presence: interrupted -> recon-stop owns it");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::Running, L"busy", true, L"tool_use", false), "resume-presence: already Running -> no-op");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::Idle, L"busy", true, L"tool_use", false), "resume-presence: Idle is ShouldSynthesizeRunningFromExternalWork's domain, not this");
    CHECK(!ShouldSynthesizeResumedFromPresence(SessionState::Error, L"busy", true, L"tool_use", false), "resume-presence: Error is not cleared by a heartbeat");

    // --- The answer-blip flash floor (ShouldSuppressAnswerBlipFlash) ------------------------------
    // Releasing NeedsApproval -> Running on the answer means "answered, brief reply, turn ends"
    // (measured 1.06s on bee54051, 1.55s on 98d6805f) now passes THROUGH Running, converting a
    // target->target non-edge into a flash EDGE. Floor exactly that blip; touch nothing else.
    CHECK(ShouldSuppressAnswerBlipFlash(SessionState::WaitingForInput, true, 1060), "flash-floor: the bee54051 blip (1.06s post-answer) does not flash");
    CHECK(ShouldSuppressAnswerBlipFlash(SessionState::Idle, true, 1550), "flash-floor: the 98d6805f blip (1.55s post-answer) does not flash");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::WaitingForInput, true, kFlashMinRunSpanAfterAnswerMs), "flash-floor: exactly at the floor DOES flash (boundary is inclusive)");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::WaitingForInput, true, 60000), "flash-floor: answered, then worked a minute -> it genuinely needs you again, so flash");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::WaitingForInput, false, 500), "flash-floor: an ordinary SHORT turn (not entered from NeedsApproval) flashes exactly as it always did");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::NeedsApproval, true, 500), "flash-floor: the agent asked a SECOND question -> always flash, however brief");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::Error, true, 500), "flash-floor: Error always flashes");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::Done, true, 500), "flash-floor: Done always flashes");
    CHECK(!ShouldSuppressAnswerBlipFlash(SessionState::WaitingForInput, true, 0), "flash-floor: an UNOBSERVED entry edge (span 0) is unknown, not short -> never suppressed");

    // --- Subagent/fork activity: presence "busy" + external-work Running promotion (the recon-subagent gate) ---
    CHECK(PresenceIsBusy(L"busy"), "presence: 'busy' == working");
    CHECK(!PresenceIsBusy(L"idle"), "presence: 'idle' is not working");
    CHECK(!PresenceIsBusy(L"waiting"), "presence: 'waiting' (for the user) is not working");
    CHECK(!PresenceIsBusy(L"shell"), "presence: 'shell' is not working");
    CHECK(!PresenceIsBusy(L""), "presence: no heartbeat is not working");
    // subagentActive arm — a subagent transcript is actively growing (the parent's tail is the pending Task tool_use, non-terminal):
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, true, false, L"", false), "ext-work: Idle + subagent writing (no parent stop_reason) -> Running");
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"tool_use", false), "ext-work: subagent writing + in-flight (tool_use) tail -> Running");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"end_turn", false), "ext-work: turn ENDED (terminal tail) — a subagent's final write lands us before end_turn, so 'fresh subagent' here is the just-finished turn, NOT new work: do NOT bounce Waiting->Running");
    // presenceBusy arm — gated on a NON-terminal tail (no post-Stop flicker):
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, true, L"", false), "ext-work: Idle + presence busy + in-flight tail -> Running (e.g. a freshly /fork'd conversation)");
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, true, L"tool_use", false), "ext-work: presence busy + mid-turn tail -> Running");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, false, true, L"end_turn", false), "ext-work: stale 'busy' right after a real Stop (terminal tail) does NOT bounce Waiting back to Running");
    // interrupt guard (the Running<->Waiting oscillation fix) — an INTERRUPTED turn is recon-stop's job
    // (-> Waiting); after an Esc the dying subagents keep flushing side files + the heartbeat lingers
    // "busy", so promoting here would flip-flop with ShouldSynthesizeStop every tick (the field freeze that
    // flooded hooks.log to ~291 MB). The latch self-clears on a real resume (parser, fresh-append), so this
    // only suppresses while the tail IS still the interrupt marker:
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"", true), "ext-work: INTERRUPTED + subagent still flushing -> do NOT promote Waiting->Running (recon-stop owns the interrupt; else oscillation)");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, true, L"", true), "ext-work: INTERRUPTED + lingering 'busy' heartbeat -> no promotion (the turn was aborted, not resumed)");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, true, L"tool_use", true), "ext-work: INTERRUPTED wins even over a non-terminal tool_use tail with both activity signals set");
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"", false), "ext-work: NON-interrupted subagent work still promotes (the latch self-clears on a real resume)");
    // state gate — only Idle/Waiting are repairable:
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Running, true, true, L"tool_use", false), "ext-work: already Running -> no-op");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::NeedsApproval, true, true, L"", false), "ext-work: NeedsApproval ('needs you') never cleared by activity");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Error, true, true, L"", false), "ext-work: Error never cleared by inference");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Done, true, true, L"", false), "ext-work: Done never revived");
    // neither signal -> unchanged (a genuinely idle session):
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, false, L"tool_use", false), "ext-work: no subagent + not busy -> no synthesis (parent-only path owns it)");

    // --- work that OUTLIVES the turn (teammates / background agents / live shells): "a shell or agent
    //     or teammate still running means Running, not idle/done/waiting-for-you". The 6th arg is the
    //     caller's kScanExternalWorkGraceMs proof that the external activity postdates the parent's
    //     last write by more than the grace margin — ONLY that proof may promote past a terminal /
    //     interrupted tail; margin-less residue (the cases above) keeps the classic settled behavior.
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"end_turn", false, true), "outlive: teammate/agent side-files written LONG after end_turn promote Waiting -> Running");
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, true, L"end_turn", false, true), "outlive: presence 'shell'/'busy' persisting long past turn-end promotes Idle -> Running (a live shell job)");
    CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, false, L"", true, true), "outlive: an INTERRUPTED lead whose background team kept working past the abort still promotes (Esc kills the turn, not the teammates)");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, true, true, L"end_turn", false, false), "outlive: terminal tail WITHOUT the outlive proof is turn-tail residue -> stay settled (byte-identical classic behavior)");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::NeedsApproval, true, true, L"end_turn", false, true), "outlive: NeedsApproval ('needs you') is never cleared, even by outliving work");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Running, true, true, L"end_turn", false, true), "outlive: already Running -> no-op");
    CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Done, true, true, L"end_turn", false, true), "outlive: Done (claude exited) never revived — in-process teammates die with the process");
    // ... and the recon-stop HOLD mirror (ShouldSynthesizeStop's 5th arg): while the SAME expression is
    // true, a Running session is NOT demoted to WaitingForInput on its terminal tail — mutual exclusion
    // by construction, so promotion/demotion can never oscillate. Scoped to Running: the NeedsApproval
    // release (answered -> Waiting) still fires, and the promotion re-lights Running from Waiting.
    CHECK(!ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, 5000, true), "outlive-hold: Running + terminal tail + quiet BUT external work outlives the turn -> HOLD Running (teammates/agent/shell)");
    CHECK(!ShouldSynthesizeStop(SessionState::Running, L"", true, 5000, true), "outlive-hold: interrupted tail also held while background work outlives the abort");
    CHECK(ShouldSynthesizeStop(SessionState::NeedsApproval, L"end_turn", false, 5000, true), "outlive-hold: NeedsApproval release is NOT held (answered -> Waiting; the promotion re-lights Running next pass)");
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, 5000, false), "outlive-hold: no external work -> the classic missed-Stop fires unchanged");
    // PresenceIsWorking — the scanner's activity signal: a turn in flight OR a live shell job.
    CHECK(PresenceIsWorking(L"busy"), "presence-working: 'busy' (a turn in flight)");
    CHECK(PresenceIsWorking(L"shell"), "presence-working: 'shell' (a live shell job claude owns) counts as working");
    CHECK(!PresenceIsWorking(L"idle"), "presence-working: 'idle' is at rest");
    CHECK(!PresenceIsWorking(L"waiting"), "presence-working: 'waiting' (needs-you) is not working");
    CHECK(!PresenceIsWorking(L""), "presence-working: no heartbeat is not working");
    static_assert(kScanExternalWorkGraceMs > kScanSubagentFreshMs, "outlive margin must exceed the dying-subagent flush window");

    // Toast HOLD gates — the NOTIFICATION mirror of the outlive pair. A completion toast fires on
    // the Running -> X push edge BEFORE the outlived-turn promotion can veto the transition (its
    // presence arm needs the transcript quiet past kScanExternalWorkGraceMs), and a shown toast
    // can't be recalled — proven live on 513d1366: "waiting for you" toasted at the Stop edge, the
    // presence=shell promotion re-lit Running 20s later. So the hosting window HOLDS Idle/Waiting
    // toasts while the external-work signal is live, DROPS them on a Running re-light, and FIRES
    // when the signal clears / a hard needs-you state lands / the cap backstop elapses.
    CHECK(ShouldHoldCompletionToast(SessionState::WaitingForInput, true, false), "toast-hold: Waiting + working presence (busy linger or a live shell job) holds");
    CHECK(ShouldHoldCompletionToast(SessionState::Idle, false, true), "toast-hold: Idle + fresh side files (a background agent/teammate) holds");
    CHECK(!ShouldHoldCompletionToast(SessionState::WaitingForInput, false, false), "toast-hold: no signal -> fire immediately (the classic path, unchanged)");
    CHECK(!ShouldHoldCompletionToast(SessionState::NeedsApproval, true, true), "toast-hold: NeedsApproval never holds (external work can't answer a question)");
    CHECK(!ShouldHoldCompletionToast(SessionState::Error, true, true), "toast-hold: Error never holds");
    CHECK(!ShouldHoldCompletionToast(SessionState::Done, true, true), "toast-hold: Done (claude exited) never holds");
    // MINIMUM COMPLETION SPAN — a Running -> Idle/Waiting completion under kNotifyMinCompletionSpanMs
    // yields NO toast at all: it is either the "0 seconds complete but still running" FLICKER (a
    // slow-path Stop landing ~20ms after the NEXT turn's prompt, then an immediate re-light; proven live
    // on 6e2d0b48 / 532dc9ac / e7fa7fcc / 09e226cb) or a turn too brief to be worth interrupting for. A
    // hard floor, NOT a hold: a held toast's span keeps growing and would cross the floor and fire late.
    // Span 0 (entry unseen -> UNKNOWN span) and the hard needs-you states are never floored.
    CHECK(ShouldSuppressShortCompletionToast(SessionState::WaitingForInput, 25), "toast-floor: Waiting after 25ms (the 6e2d0b48 flicker repro) is suppressed outright");
    CHECK(ShouldSuppressShortCompletionToast(SessionState::WaitingForInput, 9000), "toast-floor: a genuine but 9s turn is under the minimum -> no toast (signal over noise)");
    CHECK(ShouldSuppressShortCompletionToast(SessionState::Idle, kNotifyMinCompletionSpanMs - 1), "toast-floor: Idle just under the minimum is suppressed");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::WaitingForInput, kNotifyMinCompletionSpanMs), "toast-floor: exactly at the minimum notifies (the boundary is inclusive)");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::WaitingForInput, 300000), "toast-floor: real long work notifies — the case the whole feature exists for");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::WaitingForInput, 0), "toast-floor: span 0 == entry unseen (adopted mid-turn) -> UNKNOWN, not short; never floored (it may have run for hours)");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::NeedsApproval, 25), "toast-floor: NeedsApproval is NEVER floored (an approval request routinely blocks seconds into a turn)");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::Done, 25), "toast-floor: Done (claude exited) is never floored");
    CHECK(!ShouldSuppressShortCompletionToast(SessionState::Error, 25), "toast-floor: Error is never floored (a fast failure still needs you)");
    CHECK(DecideHeldToast(SessionState::Running, true, true, 5000) == HeldToastVerdict::Drop, "held-toast: re-lit Running -> DROP (the promotion confirmed the completion spurious)");
    CHECK(DecideHeldToast(SessionState::WaitingForInput, false, true, 5000) == HeldToastVerdict::Drop, "held-toast: archived mid-hold -> DROP (no deferred toast off a previous life)");
    CHECK(DecideHeldToast(SessionState::WaitingForInput, true, false, 5000) == HeldToastVerdict::Fire, "held-toast: signal cleared while still at rest -> FIRE (the busy-linger case, one sweep tick late)");
    CHECK(DecideHeldToast(SessionState::NeedsApproval, true, true, 5000) == HeldToastVerdict::Fire, "held-toast: moved to NeedsApproval mid-hold -> FIRE now (genuinely needs you, work or not)");
    CHECK(DecideHeldToast(SessionState::WaitingForInput, true, true, 5000) == HeldToastVerdict::Keep, "held-toast: signal still live inside the cap -> KEEP holding");
    CHECK(DecideHeldToast(SessionState::WaitingForInput, true, true, kNotifyExternalHoldCapMs) == HeldToastVerdict::Fire, "held-toast: the cap backstop fires even with the signal still present");
    CHECK(ShouldSuppressDuplicateToast(100000, 90000), "toast-dedupe: a second toast within the 20s window is suppressed (the W->R->W flap)");
    CHECK(!ShouldSuppressDuplicateToast(100000, 100000 - kNotifyDuplicateToastMs), "toast-dedupe: exactly at the window boundary fires");
    CHECK(!ShouldSuppressDuplicateToast(100000, 0), "toast-dedupe: never-shown fires");
    static_assert(kNotifyExternalHoldCapMs > kScanExternalWorkGraceMs + 2 * kScanSweepMs, "the hold cap must outlast the outlived-turn promotion latency (grace + sweep ticks), else the backstop fires the spurious toast right before the promotion drops it");

    // --- the completion toast's LINE 3: a truncation of the prompt whose turn just finished
    //     (NOTIFICATIONS.md §3). Two pure rules — WHICH prompt (LastDeliveredPrompt) and HOW it is
    //     shortened (PromptPreviewLine, THE one preview rule, shared with the overlay's row 3).
    CHECK(PromptPreviewLine(L"fix the flaky test", 120) == L"fix the flaky test", "toast-line3: a short single-line prompt previews verbatim, no ellipsis");
    CHECK(PromptPreviewLine(L"", 120).empty(), "toast-line3: an empty prompt previews empty (the caller omits the line)");
    CHECK(PromptPreviewLine(L"   \t\r\n  ", 120).empty(), "toast-line3: an all-whitespace prompt previews empty — never a blank quote");
    CHECK(PromptPreviewLine(L"\n\n  real text", 120) == L"real text", "toast-line3: leading blank lines are skipped so a prompt opening with a newline still previews real text");
    CHECK(PromptPreviewLine(L"first line\nsecond line", 120) == L"first line...", "toast-line3: content below the first line => '...' even though the line itself fits");
    CHECK(PromptPreviewLine(L"only line\n\n  \t ", 120) == L"only line", "toast-line3: trailing whitespace-only lines are NOT 'more' — no misleading ellipsis");
    CHECK(PromptPreviewLine(L"trailing spaces here   ", 120) == L"trailing spaces here", "toast-line3: trailing spaces/tabs are trimmed off the line");
    CHECK(PromptPreviewLine(L"abcdefghij", 4) == L"abcd...", "toast-line3: a line past the cap truncates AT the cap and marks it (text content == the cap)");
    CHECK(PromptPreviewLine(L"abcd", 4) == L"abcd", "toast-line3: exactly at the cap is not truncated (the boundary is inclusive)");
    // A real prompt at the real cap: 120 chars of content + the ellipsis marker.
    {
        const std::wstring longPrompt(400, L'x');
        const auto preview = PromptPreviewLine(longPrompt, kNotifyPromptPreviewChars);
        CHECK(preview.size() == kNotifyPromptPreviewChars + 3, "toast-line3: a 400-char prompt yields exactly kNotifyPromptPreviewChars + '...'");
    }
    // WHICH prompt: the newest DELIVERED (Sent) entry, either origin — Pending/Failed/Skipped never win.
    {
        std::vector<QueuedPrompt> q;
        CHECK(LastDeliveredPrompt(q) == nullptr, "toast-line3: an empty queue has no just-finished prompt (never-prompted launch / managed Codex) -> line omitted");
        QueuedPrompt pending;
        pending.text = L"not sent yet";
        pending.status = PromptStatus::Pending;
        q.push_back(pending);
        CHECK(LastDeliveredPrompt(q) == nullptr, "toast-line3: a queue of only PENDING work has no delivered prompt — the toast must not quote a prompt that never ran");
        QueuedPrompt older;
        older.text = L"the older turn";
        older.status = PromptStatus::Sent;
        older.sentAtUnixMs = 1000;
        older.origin = PromptOrigin::Autorun;
        q.push_back(older);
        CHECK(LastDeliveredPrompt(q) && LastDeliveredPrompt(q)->text == L"the older turn", "toast-line3: an AUTORUN prompt counts — the user queued it, and autorunner sessions are the least-watched");
        QueuedPrompt newer;
        newer.text = L"the turn that just finished";
        newer.status = PromptStatus::Sent;
        newer.sentAtUnixMs = 2000;
        newer.origin = PromptOrigin::Typed;
        q.push_back(newer);
        CHECK(LastDeliveredPrompt(q)->text == L"the turn that just finished", "toast-line3: the NEWEST Sent entry wins (a TYPED capture counts equally)");
        // Failure/skip after it must not become "what just finished".
        QueuedPrompt failed;
        failed.text = L"never landed";
        failed.status = PromptStatus::Failed;
        failed.sentAtUnixMs = 3000;
        q.push_back(failed);
        CHECK(LastDeliveredPrompt(q)->text == L"the turn that just finished", "toast-line3: a FAILED (never-delivered) entry is skipped even though it is newer");
        // Reordered in the Auto Testing / persisted by an older build: the STAMP decides, not position.
        std::vector<QueuedPrompt> reordered{ q[3], q[2], q[1] };
        CHECK(LastDeliveredPrompt(reordered)->text == L"the turn that just finished", "toast-line3: out-of-order entries rank by sentAtUnixMs, not position");
        // Legacy entries with no stamp at all fall back to position (append order IS chronological).
        std::vector<QueuedPrompt> unstamped;
        QueuedPrompt a;
        a.text = L"first";
        a.status = PromptStatus::Sent;
        QueuedPrompt b;
        b.text = L"last";
        b.status = PromptStatus::Sent;
        unstamped.push_back(a);
        unstamped.push_back(b);
        CHECK(LastDeliveredPrompt(unstamped)->text == L"last", "toast-line3: zero-stamp legacy entries tie-break by POSITION (later wins)");
    }

    // --- presence-IDLE release: claude's OWN heartbeat says "idle" while we are stuck Running on a
    //     NON-terminal tail (a trailing user prompt that produced no assistant output + a dropped/absent
    //     Stop). The IDLE mirror of PresenceIsBusy; it covers the exact gap ShouldSynthesizeStop cannot
    //     (no terminal stop_reason, no interrupt). PresenceIsAtRest is deliberately "idle"-only.
    CHECK(PresenceIsAtRest(L"idle"), "presence-rest: 'idle' == at rest");
    CHECK(!PresenceIsAtRest(L"busy"), "presence-rest: 'busy' is working, not at rest");
    CHECK(!PresenceIsAtRest(L"waiting"), "presence-rest: 'waiting' (needs-you) left to recon-block, not released here");
    CHECK(!PresenceIsAtRest(L"shell"), "presence-rest: 'shell' is not a claude turn-rest signal");
    CHECK(!PresenceIsAtRest(L""), "presence-rest: no heartbeat is not 'at rest'");
    // the no-op / stuck-Running case: Running + 'idle' heartbeat + cleared (non-terminal) tail, quiet for
    // the LONG floor -> release to WaitingForInput. Signature: (state, presence, lastStop, interrupted, quietForMs).
    CHECK(ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: Running + idle + cleared tail + quiet for the LONG floor -> stop (the no-op / stuck-Running case)");
    // Agentmaster (idle<->running flap fix): a Running cleared tail quiet for only the SHORT base window is
    // NOT released — that shape is indistinguishable from a turn paused behind a "No response from API ·
    // Retrying" backoff / a slow first token, and releasing at 5s oscillated Running<->WaitingForInput
    // against recon-run every scan (the reported "card bg" flap + "jumps to idle while the API retries").
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, kScanPresenceIdleQuiescenceMs), "presence-idle (flap fix): Running + idle + cleared tail quiet only the SHORT 5s window -> HOLD (a transient API-retry / stream pause, not a finished turn)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, kScanPresenceIdleRunningQuiescenceMs - 1), "presence-idle: Running just under the long floor -> hold");
    CHECK(ShouldSynthesizeStopFromPresenceIdle(SessionState::NeedsApproval, L"idle", L"tool_use", false, kScanPresenceIdleQuiescenceMs), "presence-idle: a NeedsApproval stranded by a dropped post-answer Stop is released at the SHORT base floor (no API-retry ambiguity)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::NeedsApproval, L"idle", L"tool_use", false, kScanPresenceIdleQuiescenceMs - 1), "presence-idle: NeedsApproval not quiet long enough -> hold");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"busy", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: heartbeat 'busy' -> never release");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: no heartbeat -> no signal, no release");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"waiting", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: 'waiting' is not released here (recon-block owns needs-you)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"end_turn", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: a TERMINAL tail is plain recon-stop's job (mutually exclusive)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", true, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: an interrupt is plain recon-stop's job (mutually exclusive)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Idle, L"idle", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: an Idle session has no turn to end");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::WaitingForInput, L"idle", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: already settled -> no-op");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Done, L"idle", L"", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: Done is never re-ended/revived");
    // Agentmaster (idle<->running flap fix): a RUNNING session whose tail is a PENDING tool_use is
    // mid-turn — claude is running a tool (a long Bash/build) or waiting/retrying the next API call
    // ("No response from API · Retrying in …"), during which it is not generating so its heartbeat
    // reads "idle" and the transcript sits quiet. Releasing it would flap Running<->Waiting against
    // recon-run every scan (the "card bg" report). It must NOT release regardless of how long quiet;
    // only the cleared-tail no-op turn (above), and only past the long floor, releases for Running.
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"tool_use", false, kScanPresenceIdleRunningQuiescenceMs), "presence-idle: Running + idle + PENDING tool_use tail (mid-tool / API-retry backoff) -> NOT released (would flap against recon-run)");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"tool_use", false, kScanPresenceIdleRunningQuiescenceMs * 100), "presence-idle: a Running pending tool_use stays held no matter how long quiet (a long Bash/build or multi-minute API retry is still the same turn)");

    // --- Waiting-for-you "unread" decay gate (ShouldDecayWaitingToIdle) ---
    // A WaitingForInput card demotes to Idle ONLY once the timeout has elapsed AND it has been READ
    // (readUnixMs >= lastActivity). It waits the FULL timeout regardless of reading, and past the
    // timeout it keeps waiting while still unread. A manual Mark Unread (or a busy heartbeat) never
    // time-decays; 0 minutes == never. Signature: (state, lastActivityMs, readUnixMs, manualUnread,
    // presenceBusy, minutes, nowMs).
    {
        using S = SessionState;
        constexpr uint32_t kMin = 60; // 1h timeout
        constexpr int64_t kTimeout = 60LL * 60000; // 3,600,000 ms
        constexpr int64_t last = 1'000'000; // last activity anchor
        constexpr int64_t pastNow = last + kTimeout; // exactly at the timeout edge
        constexpr int64_t withinNow = last + kTimeout - 1; // 1ms inside the window
        // within the timeout: ALWAYS waits, even when already read
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, last, false, false, kMin, withinNow), "decay-waiting: within the timeout -> waits the full window (even when read)");
        // past the timeout + read -> decays
        CHECK(ShouldDecayWaitingToIdle(S::WaitingForInput, last, last, false, false, kMin, pastNow), "decay-waiting: past timeout + read (readUnixMs == lastActivity) -> Idle");
        CHECK(ShouldDecayWaitingToIdle(S::WaitingForInput, last, last + 5, false, false, kMin, pastNow + 1000), "decay-waiting: past timeout + read AFTER the activity -> Idle");
        // past the timeout but UNREAD -> keeps waiting until read
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, last - 1, false, false, kMin, pastNow), "decay-waiting: past timeout but UNREAD (readUnixMs < lastActivity) -> keep waiting until read");
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, 0, false, false, kMin, pastNow + 999999), "decay-waiting: never read (readUnixMs 0) -> never decays however long");
        // manual Mark Unread is sticky — never time-decays even past timeout + read
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, last, true, false, kMin, pastNow), "decay-waiting: manualUnread sticky -> never time-decays");
        // a busy heartbeat (a long Task/Agent subagent) holds it out of Idle
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, last, false, true, kMin, pastNow), "decay-waiting: presence 'busy' (subagent) -> never raced to Idle");
        // 0 minutes == never; wrong state / no anchor are no-ops
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, last, last, false, false, 0, pastNow), "decay-waiting: 0 minutes == never decay");
        CHECK(!ShouldDecayWaitingToIdle(S::Running, last, last, false, false, kMin, pastNow), "decay-waiting: not WaitingForInput -> no-op");
        CHECK(!ShouldDecayWaitingToIdle(S::WaitingForInput, 0, last, false, false, kMin, pastNow), "decay-waiting: no activity anchor (lastActivity 0) -> no-op");
    }

    // --- ParseTranscriptDelta now surfaces the interactive tool name + a ToolResult marker ---
    {
        const auto p = ParseTranscriptDelta(
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"text\",\"text\":\"hold on\"},{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n");
        CHECK(p.events.size() == 1 && p.events[0].kind == TranscriptEvent::Kind::Assistant, "parse: assistant tool_use line");
        CHECK(p.events[0].toolName == L"AskUserQuestion", "parse: interactive tool name surfaced");
        CHECK(p.events[0].text == L"hold on", "parse: text alongside the tool_use still collected");
    }
    {
        const auto p = ParseTranscriptDelta(
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"Bash\",\"input\":{}}]}}\n");
        CHECK(p.events.size() == 1 && p.events[0].toolName.empty(), "parse: a NON-interactive tool_use sets no toolName");
    }
    {
        const auto p = ParseTranscriptDelta(
            L"{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"content\":\"ok\"}]}}\n");
        CHECK(p.events.size() == 1 && p.events[0].kind == TranscriptEvent::Kind::ToolResult, "parse: tool_result -> ToolResult marker (not a typed prompt)");
    }

    // --- end-to-end: derive the tail (mirroring the scanner) from the REAL transcript tails and
    //     drive the real SessionRegistry through one reconcile pass on a quiescent transcript. ---
    auto deriveTail = [](std::wstring_view chunk) {
        std::wstring lastStop, pendingTool;
        bool interrupted = false;
        for (const auto& ev : ParseTranscriptDelta(chunk).events)
        {
            if (ev.kind == TranscriptEvent::Kind::Assistant) { lastStop = ev.stopReason; interrupted = false; pendingTool = ev.toolName; }
            else if (ev.kind == TranscriptEvent::Kind::ToolResult) { pendingTool.clear(); }
            else { lastStop.clear(); pendingTool.clear(); interrupted = IsUserInterruptMarker(ev.text); }
        }
        return std::make_tuple(lastStop, pendingTool, interrupted);
    };
    auto reconcileQuiescent = [&](SessionRegistry& reg, const std::wstring& id, std::wstring_view chunk) {
        const auto [lastStop, pendingTool, interrupted] = deriveTail(chunk);
        const auto st = reg.Get(id)->state;
        if (ShouldSynthesizeStop(st, lastStop, interrupted, 3000))
        {
            HookMessage stop = Msg(id, HookEvent::Stop); stop.ts = 9000; stop.quiescentStop = true;
            reg.OnHookEvent(stop);
        }
        else if (ShouldSynthesizeBlockedOnUser(st, pendingTool, interrupted, 3000))
        {
            HookMessage n = Msg(id, HookEvent::Notification); n.permissionRequest = true; n.ts = 9000;
            reg.OnHookEvent(n);
        }
    };

    { // #1 oldest (4f2ea3bc): unanswered AskUserQuestion -> the "needs you" column, NOT Running
        SessionRegistry reg; reg.Upsert(MakeSession(L"e1", SessionState::Running));
        reconcileQuiescent(reg, L"e1",
            L"{\"type\":\"user\",\"message\":{\"content\":\"q\"}}\n"
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n");
        CHECK(reg.Get(L"e1")->state == SessionState::NeedsApproval, "e2e #1: unanswered AskUserQuestion -> NeedsApproval (was: stuck Running)");
    }
    { // #2 mid (3de852d6): question rejected then user interrupt -> turn over -> Waiting
        SessionRegistry reg; reg.Upsert(MakeSession(L"e2", SessionState::Running));
        reconcileQuiescent(reg, L"e2",
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n"
            L"{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"content\":\"rejected\"}]}}\n"
            L"{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"[Request interrupted by user for tool use]\"}]}}\n");
        CHECK(reg.Get(L"e2")->state == SessionState::WaitingForInput, "e2e #2: interrupted turn -> WaitingForInput (was: stuck Running)");
    }
    { // original: NeedsApproval whose post-approval Stop was dropped -> a terminal tail releases it
        SessionRegistry reg; reg.Upsert(MakeSession(L"e3", SessionState::Running));
        reg.OnHookEvent([] { HookMessage m = Msg(L"e3", HookEvent::Notification); m.permissionRequest = true; return m; }());
        CHECK(reg.Get(L"e3")->state == SessionState::NeedsApproval, "e2e orig: permission Notification -> NeedsApproval");
        reconcileQuiescent(reg, L"e3",
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"All done.\"}]}}\n");
        CHECK(reg.Get(L"e3")->state == SessionState::WaitingForInput, "e2e orig: dropped post-approval Stop -> terminal tail releases NeedsApproval -> Waiting");
    }
    { // CONTROL: a genuinely-working session (pending NON-interactive Bash) must STAY Running
        SessionRegistry reg; reg.Upsert(MakeSession(L"e4", SessionState::Running));
        reconcileQuiescent(reg, L"e4",
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"Bash\",\"input\":{}}]}}\n");
        CHECK(reg.Get(L"e4")->state == SessionState::Running, "e2e control: pending Bash (working) stays Running — no false positive");
    }

    // --- recon-resume e2e: NeedsApproval -> Running when the user answers + the agent works again
    //     (a FRESH live append, the recon-run-family path — mirrors _reconcileSession). ---
    auto reconcileResume = [&](SessionRegistry& reg, const std::wstring& id, std::wstring_view chunk) {
        const auto [lastStop, pendingTool, interrupted] = deriveTail(chunk);
        bool consumedTurnEvent = false; // an assistant / human line (a bare tool_result never counts — mirrors _readDelta)
        for (const auto& ev : ParseTranscriptDelta(chunk).events)
        {
            if (ev.kind != TranscriptEvent::Kind::ToolResult) { consumedTurnEvent = true; }
        }
        if (ShouldSynthesizeResumed(reg.Get(id)->state, consumedTurnEvent, /*primed*/ true, pendingTool, lastStop, interrupted, /*fresh*/ 500))
        {
            HookMessage r = Msg(id, HookEvent::PostToolUse); r.ts = 9000;
            reg.OnHookEvent(r);
        }
    };

    { // THE bug: AskUserQuestion answered, agent KEEPS WORKING -> Running (was: stuck NeedsApproval/orange until end-of-turn)
        SessionRegistry reg; reg.Upsert(MakeSession(L"r1", SessionState::Running));
        reconcileQuiescent(reg, L"r1", // unanswered question goes quiescent -> NeedsApproval
            L"{\"type\":\"user\",\"message\":{\"content\":\"q\"}}\n"
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n");
        CHECK(reg.Get(L"r1")->state == SessionState::NeedsApproval, "e2e resume #1a: unanswered AskUserQuestion -> NeedsApproval");
        reconcileResume(reg, L"r1", // the answer (tool_result) + the agent resumes working (fresh assistant line, turn not over)
            L"{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"content\":\"Option A\"}]}}\n"
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"text\",\"text\":\"Great, doing it.\"}]}}\n");
        CHECK(reg.Get(L"r1")->state == SessionState::Running, "e2e resume #1b: answered + working again -> Running (THE FIX: was stuck NeedsApproval)");
    }
    { // "not limited to AskUserQuestion": a real permission approval, then the agent works again -> Running
        SessionRegistry reg; reg.Upsert(MakeSession(L"r2", SessionState::Running));
        reg.OnHookEvent([] { HookMessage m = Msg(L"r2", HookEvent::Notification); m.permissionRequest = true; return m; }());
        CHECK(reg.Get(L"r2")->state == SessionState::NeedsApproval, "e2e resume #2a: permission Notification -> NeedsApproval");
        reconcileResume(reg, L"r2", // approved: the tool ran (a fresh assistant line, mid-turn)
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"Bash\",\"input\":{}}]}}\n");
        CHECK(reg.Get(L"r2")->state == SessionState::Running, "e2e resume #2b: approved + working again -> Running (NOT limited to AskUserQuestion)");
    }
    { // CONTROL: a NEW question in the resume window keeps it blocked (must NOT flip to Running)
        SessionRegistry reg; reg.Upsert(MakeSession(L"r3", SessionState::Running));
        reconcileQuiescent(reg, L"r3",
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n");
        reconcileResume(reg, L"r3", // answered the first, but the agent immediately asks ANOTHER
            L"{\"type\":\"user\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"content\":\"A\"}]}}\n"
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"AskUserQuestion\",\"input\":{}}]}}\n");
        CHECK(reg.Get(L"r3")->state == SessionState::NeedsApproval, "e2e resume control: a NEW pending question stays NeedsApproval");
    }
    { // CONTROL: an answer that ENDS the turn is recon-stop's job (-> Waiting), never a Running blip
        SessionRegistry reg; reg.Upsert(MakeSession(L"r4", SessionState::Running));
        reg.OnHookEvent([] { HookMessage m = Msg(L"r4", HookEvent::Notification); m.permissionRequest = true; return m; }());
        reconcileResume(reg, L"r4", // a terminal tail: resume declines (mutually exclusive with recon-stop)
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"All done.\"}]}}\n");
        CHECK(reg.Get(L"r4")->state == SessionState::NeedsApproval, "e2e resume control: terminal tail does NOT resume (recon-stop territory)");
        reconcileQuiescent(reg, L"r4", // and the quiescent recon-stop then releases it the right way
            L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"All done.\"}]}}\n");
        CHECK(reg.Get(L"r4")->state == SessionState::WaitingForInput, "e2e resume control: end-of-turn -> recon-stop -> WaitingForInput");
    }
}

// ===== Fleet Observer O1 (ProcessInspect primitives; doc/agentmaster/OBSERVER.md §6, §8b) =====

// A canned snapshot modelling one WindowsTerminal hosting three tabs: pwsh->claude (tab A),
// cmd->cmd-shim->claude (tab B, 2 levels deep), pwsh->git (tab C, no claude). 201 (claude) also
// has a node child; a claude-rooted search must match the ROOT itself (descendant-or-self —
// the Manager-launched shape: claude IS the ConPTY root, no shell in between).
static std::vector<ProcEntry> CannedSnapshot()
{
    return {
        { 10, 1, L"explorer.exe" },
        { 100, 10, L"WindowsTerminal.exe" },
        { 200, 100, L"pwsh.exe" }, // tab A shell
        { 201, 200, L"claude.exe" }, // claude under tab A (direct)
        { 202, 201, L"node.exe" }, // a tool spawned by claude A
        { 300, 100, L"cmd.exe" }, // tab B shell
        { 301, 300, L"cmd.exe" }, // the .cmd shim
        { 302, 301, L"claude.exe" }, // claude under tab B (2 levels deep)
        { 400, 100, L"pwsh.exe" }, // tab C shell (no claude)
        { 401, 400, L"git.exe" },
    };
}

void TestProcessInspectTree()
{
    std::wprintf(L"ProcessInspect tree helpers (over a canned snapshot):\n");
    const auto snap = CannedSnapshot();

    CHECK(ImageNameEq(L"Claude.exe", L"claude.exe"), "ImageNameEq case-insensitive");
    CHECK(!ImageNameEq(L"claude.exe", L"claude"), "ImageNameEq length-strict");
    CHECK(!ImageNameEq(L"claude.exe", L"codex.exe"), "ImageNameEq distinct names");

    CHECK(FindDescendantByImage(snap, 200, L"claude.exe") == 201, "claude direct child of pwsh");
    CHECK(FindDescendantByImage(snap, 300, L"claude.exe") == 302, "claude 2 levels under cmd shim");
    CHECK(FindDescendantByImage(snap, 400, L"claude.exe") == 0, "no claude under a git tab");
    CHECK(FindDescendantByImage(snap, 999, L"claude.exe") == 0, "unknown root -> 0");
    CHECK(FindDescendantByImage(snap, 100, L"claude.exe") == 201, "BFS finds the shallowest claude (tab A)");
    CHECK(FindDescendantByImage(snap, 201, L"claude.exe") == 201, "descendant-or-self: the root itself matches (a Manager-launched claude IS the ConPTY root)");
    CHECK(FindDescendantByImage(snap, 201, L"node.exe") == 202, "descendant of a claude found");
    CHECK(FindDescendantByImage(snap, 201, L"pwsh.exe") == 0, "never matches upward (the root's parent shell is out of scope)");

    const auto kids = ChildrenOf(snap, 100);
    CHECK(kids.size() == 3, "ChildrenOf(WT) count");
    CHECK(kids.size() == 3 && kids[0] == 200 && kids[1] == 300 && kids[2] == 400, "ChildrenOf preserves snapshot order");
    CHECK(ChildrenOf(snap, 200).size() == 1 && ChildrenOf(snap, 200)[0] == 201, "ChildrenOf(pwsh A) == {claude}");
    CHECK(ChildrenOf(snap, 401).empty(), "ChildrenOf of a leaf is empty");

    // --- O6 busy heuristics: IsShellImage / HasActiveChild (claude) / HasNonShellChild (shell) ---
    CHECK(IsShellImage(L"pwsh.exe") && IsShellImage(L"PowerShell.exe") && IsShellImage(L"cmd.exe"), "IsShellImage: shells");
    CHECK(!IsShellImage(L"claude.exe") && !IsShellImage(L"codex.exe") && !IsShellImage(L"git.exe") && !IsShellImage(L""), "IsShellImage: non-shells");

    CHECK(HasActiveChild(snap, 201), "claude A is busy: has a tool child (node)");
    CHECK(!HasActiveChild(snap, 302), "claude B is idle: no children");
    CHECK(!HasActiveChild(snap, 401), "a leaf process has no active child");
    CHECK(!HasActiveChild(snap, 999), "unknown pid -> no active child");

    CHECK(HasNonShellChild(snap, 400), "pwsh C is busy: running git (a non-shell command)");
    CHECK(!HasNonShellChild(snap, 300), "cmd B's only direct child is the cmd shim (a shell) -> not busy");
    CHECK(HasNonShellChild(snap, 200), "pwsh A has a non-shell child (claude)");

    // console infrastructure (conhost / OpenConsole) is NOT "a command in progress"
    const std::vector<ProcEntry> infra = {
        { 500, 1, L"pwsh.exe" },
        { 501, 500, L"conhost.exe" },
    };
    CHECK(!HasActiveChild(infra, 500), "HasActiveChild ignores a conhost child");
    CHECK(!HasNonShellChild(infra, 500), "HasNonShellChild ignores a conhost child");
    const std::vector<ProcEntry> infra2 = {
        { 600, 1, L"pwsh.exe" },
        { 601, 600, L"OpenConsole.exe" },
        { 602, 600, L"rg.exe" },
    };
    CHECK(HasActiveChild(infra2, 600), "HasActiveChild sees a real (rg) child past OpenConsole");
    CHECK(HasNonShellChild(infra2, 600), "HasNonShellChild sees rg (a non-shell command)");

    // --- CommandChildrenOf: the shell's real command children (the out-of-band cwd source) ---
    // A shell's NATIVE children inherit its live cwd at spawn, so they recover a pwsh tab's cwd
    // (pwsh freezes its own process cwd). Console infra (conhost / OpenConsole) is excluded — it's
    // OS plumbing, not a command, and runs in C:\WINDOWS, which would poison the reading.
    CHECK(CommandChildrenOf(snap, 200).size() == 1 && CommandChildrenOf(snap, 200)[0] == 201, "CommandChildrenOf(pwsh A) == {claude} (a native child)");
    CHECK(CommandChildrenOf(snap, 400).size() == 1 && CommandChildrenOf(snap, 400)[0] == 401, "CommandChildrenOf(pwsh C) == {git}");
    CHECK(CommandChildrenOf(snap, 401).empty(), "CommandChildrenOf of a leaf is empty");
    CHECK(CommandChildrenOf(snap, 999).empty(), "CommandChildrenOf of an unknown pid is empty");
    CHECK(CommandChildrenOf(infra, 500).empty(), "CommandChildrenOf excludes a conhost-only child (would read C:\\WINDOWS)");
    {
        const auto cc = CommandChildrenOf(infra2, 600);
        CHECK(cc.size() == 1 && cc[0] == 602, "CommandChildrenOf skips OpenConsole, keeps the rg command child");
    }

    // --- FindTerminalHostPid: walk a claude up to its hosting WindowsTerminal.exe (the host-label core) ---
    // The label that follows (real WT vs Agentmaster vs Agentmaster Dev) keys on this host process's
    // package family; here we just verify the ancestor walk finds the right terminal (or none).
    CHECK(FindTerminalHostPid(snap, 201) == 100, "claude A -> its hosting WindowsTerminal (via pwsh)");
    CHECK(FindTerminalHostPid(snap, 302) == 100, "claude B -> the hosting WindowsTerminal (past cmd + shim)");
    CHECK(FindTerminalHostPid(snap, 100) == 0, "WindowsTerminal itself has no WT ancestor (skips self)");
    CHECK(FindTerminalHostPid(snap, 999) == 0, "unknown pid -> no host");
    {
        // An orphan: a claude whose parent terminal already exited (not in the snapshot) -> 0, so the
        // label falls back to the AM_SESSION stamp ("Agentmaster") rather than a live host.
        const std::vector<ProcEntry> orphan = { { 700, 690 /*gone*/, L"claude.exe" } };
        CHECK(FindTerminalHostPid(orphan, 700) == 0, "orphaned claude (dead host) -> no terminal host pid");
    }
    {
        // Agentmaster.exe — OUR fork's GUI binary (the renamed WindowsTerminal output): a sibling
        // install's claudes must resolve their hosting terminal under the NEW image name too (the
        // WindowsTerminal.exe case above stays for real WT + pre-rename installs).
        const std::vector<ProcEntry> am = {
            { 800, 1, L"agentmaster.exe" }, // image compare is case-insensitive (ImageNameEq)
            { 801, 800, L"pwsh.exe" },
            { 802, 801, L"claude.exe" },
        };
        CHECK(FindTerminalHostPid(am, 802) == 800, "claude under our renamed Agentmaster.exe host resolves");
    }
}

// Agentmaster (OBSERVER.md §13a — orphaned CONSOLE groups): the pure reap decision + the group walk,
// over the exact 2026-09-04 shape, plus a live sanity read of the harness's own console host.
void TestOrphanConsoleReaper()
{
    std::wprintf(L"Orphaned console groups - the reaper (OBSERVER.md 13a):\n");
    // The live shape: Agentmaster 11144 (dead — NOT in the snapshot) had launched pwsh 32640 on a
    // ConPTY whose host OpenConsole 32632 was TerminateProcess'd (also absent); claude 25520 under the
    // pwsh, a tool bash 700 attached to the same (dead) console, its MCP launcher cmd 900 -> node 901
    // on their OWN conhost 38164 (alive). Beside it a live Store-WT tab: OpenConsole 77596 hosting
    // pwsh 80684 -> claude 20884.
    const std::vector<ProcEntry> snap = {
        { 4, 0, L"System" },
        { 6352, 4, L"explorer.exe" },
        { 79496, 6352, L"WindowsTerminal.exe" },
        { 77596, 79496, L"OpenConsole.exe" }, // a LIVE pty host (the Store WT's)
        { 80684, 79496, L"pwsh.exe" }, // a live WT tab's shell
        { 20884, 80684, L"claude.exe" }, // its claude — host 77596 ALIVE
        { 32640, 11144, L"pwsh.exe" }, // the orphan wrapper (parent 11144 dead, absent)
        { 25520, 32640, L"claude.exe" }, // the orphan claude
        { 700, 25520, L"bash.exe" }, // a tool shell attached to the dead console
        { 900, 25520, L"cmd.exe" }, // the MCP launcher — on its OWN console
        { 901, 900, L"node.exe" }, // the MCP server
        { 38164, 900, L"conhost.exe" }, // the MCP console's host (alive)
    };
    const std::unordered_map<uint32_t, uint32_t> hosts = {
        { 80684, 77596 }, { 20884, 77596 }, // live console
        { 32640, 32632 }, { 25520, 32632 }, { 700, 32632 }, // the DEAD console 32632
        { 900, 38164 }, { 901, 38164 }, // the MCP servers' own live console
    };
    const auto hostOf = [&hosts](uint32_t p) -> uint32_t {
        const auto it = hosts.find(p);
        return it == hosts.end() ? 0u : it->second;
    };

    // --- DecideOrphanReap: every leg is a hard veto ---
    OrphanReapInput in;
    in.amStamped = true;
    in.rostered = false;
    in.consoleHostPid = 32632;
    in.hostAlive = false;
    in.deadSinceMs = 1000;
    in.nowMs = 6000;
    CHECK(DecideOrphanReap(in, 5000), "reap: stamped + host known + dead + grace elapsed");
    {
        auto x = in;
        x.nowMs = 5999;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: grace not yet elapsed (a snapshot race gets a second look)");
    }
    {
        auto x = in;
        x.deadSinceMs = 0;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: first sighting (the caller stamps deadSince this survey)");
    }
    {
        auto x = in;
        x.amStamped = false;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: not stamped (a hand-typed / real-WT / bare-console claude is never ours to touch)");
    }
    {
        auto x = in;
        x.rostered = true;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: rostered (bound to one of our tabs)");
    }
    {
        auto x = in;
        x.consoleHostPid = 0;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: unknown console host (a failed read never reads as dead)");
    }
    {
        auto x = in;
        x.hostAlive = true;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: the host is alive (a client mid-CTRL_CLOSE is never raced)");
    }
    {
        auto x = in;
        x.nowMs = 500;
        CHECK(!DecideOrphanReap(x, 5000), "no reap: clock went backwards");
    }
    CHECK(DecideOrphanReap(in, 0), "reap: a zero grace reaps on the second sighting");

    // --- CollectDeadConsoleGroup: the wrapper + the claude + the attached bash; NEVER the MCP console ---
    const auto group = CollectDeadConsoleGroup(snap, 25520, 32632, hostOf);
    CHECK(group.size() == 3, "group: pwsh wrapper + claude + attached bash (3 members)");
    CHECK(group.size() == 3 && group[0] == 32640 && group[1] == 25520 && group[2] == 700, "group order: ancestors first, then the anchor, then descendants");
    bool crossed = false;
    for (const auto p : group)
    {
        crossed = crossed || p == 900 || p == 901 || p == 38164 || p == 20884 || p == 80684 || p == 77596;
    }
    CHECK(!crossed, "group never crosses into the MCP servers' own console nor touches the live WT tab");
    const auto lone = CollectDeadConsoleGroup(snap, 700, 32632, hostOf);
    CHECK(lone.size() == 3 && lone[0] == 32640 && lone[1] == 25520 && lone[2] == 700, "anchoring at a descendant (the bash) climbs to the wrapper and finds the same group");
    const auto live = CollectDeadConsoleGroup(snap, 20884, 32632, hostOf);
    CHECK(live.size() == 1 && live[0] == 20884, "a live-hosted anchor yields only itself (never its live-console neighbors)");
    CHECK(CollectDeadConsoleGroup(snap, 0, 32632, hostOf).empty() && CollectDeadConsoleGroup(snap, 25520, 0, hostOf).empty(), "no anchor / no host -> empty");
    CHECK(CollectDeadConsoleGroup(snap, 999, 32632, hostOf).size() == 1, "an anchor absent from the snapshot still yields itself (TerminateProcessById is the caller's guard)");
    CHECK(CollectDeadConsoleGroup(snap, 25520, 32632, nullptr).size() == 1, "no host lookup -> the anchor alone (never a guess)");

    // --- live sanity: this harness runs on a console; its host must resolve and be alive ---
    const uint32_t self = ::GetCurrentProcessId();
    const uint32_t host = ReadConsoleHostPid(self);
    if (host != 0)
    {
        CHECK(ProcessAlive(host), "live: the harness's own console host is alive");
        CHECK(host != self, "live: the console host is another process (conhost / OpenConsole)");
    }
    else
    {
        std::wprintf(L"  (no console host resolved for the harness - headless run; live check skipped)\n");
    }
    CHECK(ReadConsoleHostPid(0) == 0, "live: pid 0 -> unknown (0)");
    uint32_t err = 0;
    CHECK(!TerminateProcessById(0, kOrphanReapExitCode, &err) && err == ERROR_INVALID_PARAMETER, "TerminateProcessById(0) refuses with ERROR_INVALID_PARAMETER");
    CHECK(kOrphanReapExitCode == 0xC000013Au, "the reap exit code is STATUS_CONTROL_C_EXIT (a console client's console-close death)");
}

void TestProcessInspectParse()
{
    std::wprintf(L"ProcessInspect cmdline/env parse + classify:\n");
    using Env = std::unordered_map<std::wstring, std::wstring>;

    // --- ExtractCmdlineArg: "--flag value", "--flag=value", quoting, absent/dangling ---
    CHECK(ExtractCmdlineArg(L"claude --model opus --effort high", L"--model") == std::optional<std::wstring>(L"opus"), "extract --model value");
    CHECK(ExtractCmdlineArg(L"claude --model=sonnet", L"--model") == std::optional<std::wstring>(L"sonnet"), "extract --model=value");
    CHECK(ExtractCmdlineArg(L"claude --settings \"C:/a b/s.json\" --x", L"--settings") == std::optional<std::wstring>(L"C:/a b/s.json"), "extract quoted value with a space");
    CHECK(!ExtractCmdlineArg(L"claude --resume", L"--resume").has_value(), "dangling flag -> nullopt");
    CHECK(!ExtractCmdlineArg(L"claude --model opus", L"--effort").has_value(), "absent flag -> nullopt");

    // --- ParseClaudeFacts: a full fresh launch line ---
    {
        ClaudeProcessFacts f;
        Env env{ { L"WT_SESSION", L"wt-1" }, { L"AM_SESSION", L"am-1" } };
        ParseClaudeFacts(L"claude --dangerously-skip-permissions --model opus --effort high --permission-mode plan --settings \"C:/x/s.json\" --session-id abc-123", env, f);
        CHECK(f.model == L"opus", "facts model from --model");
        CHECK(f.effort == L"high", "facts effort from --effort");
        CHECK(f.permissionMode == L"plan", "facts permission-mode");
        CHECK(f.sessionIdArg == L"abc-123", "facts --session-id");
        CHECK(f.resumeTarget.empty(), "fresh launch has no resume target");
        CHECK(f.wtSession == L"wt-1" && f.amSession == L"am-1", "facts WT_SESSION + AM_SESSION from env");
        CHECK(!f.background, "interactive launch is not background");
    }

    // --- resume line + env-derived model/effort fallback ---
    {
        ClaudeProcessFacts f;
        Env env{ { L"CLAUDE_CODE_MODEL", L"haiku" }, { L"CLAUDE_CODE_EFFORT_LEVEL", L"low" } };
        ParseClaudeFacts(L"claude --resume conv-xyz --settings \"C:/x/s.json\"", env, f);
        CHECK(f.resumeTarget == L"conv-xyz", "facts --resume target");
        CHECK(f.model == L"haiku", "facts model falls back to CLAUDE_CODE_MODEL");
        CHECK(f.effort == L"low", "facts effort falls back to CLAUDE_CODE_EFFORT_LEVEL");
    }
    {
        ClaudeProcessFacts f;
        Env env{ { L"ANTHROPIC_MODEL", L"claude-x" } };
        ParseClaudeFacts(L"claude", env, f);
        CHECK(f.model == L"claude-x", "facts model falls back to ANTHROPIC_MODEL");
    }

    // --- background detection (env kind / CLAUDE_BG_* / daemon-run cmdline) ---
    {
        ClaudeProcessFacts f;
        Env env{ { L"CLAUDE_CODE_SESSION_KIND", L"bg" }, { L"CLAUDE_CODE_SESSION_NAME", L"nightly" } };
        ParseClaudeFacts(L"claude", env, f);
        CHECK(f.background, "background via CLAUDE_CODE_SESSION_KIND=bg");
        CHECK(f.sessionName == L"nightly", "background session name");
    }
    {
        ClaudeProcessFacts f;
        Env env{ { L"CLAUDE_BG_HOST", L"x" } };
        ParseClaudeFacts(L"claude", env, f);
        CHECK(f.background, "background via any CLAUDE_BG_* env");
    }
    {
        ClaudeProcessFacts f;
        Env env{};
        ParseClaudeFacts(L"claude daemon run --bg-pty-host", env, f);
        CHECK(f.background, "background via daemon-run cmdline");
    }

    // --- EnvLookup is case-insensitive (Windows env names ignore case) ---
    {
        Env env{ { L"wt_session", L"low-key" } };
        CHECK(EnvLookup(env, L"WT_SESSION") == L"low-key", "EnvLookup case-insensitive key match");
        CHECK(EnvLookup(env, L"missing").empty(), "EnvLookup miss -> empty");
    }

    // --- ClassifyRunningApp truth table (OBSERVER.md §7) ---
    CHECK(ClassifyRunningApp(L"am-1", L"wt-1", L"am-1") == RunningApp::Agentmaster, "classify ours -> Agentmaster");
    CHECK(ClassifyRunningApp(L"am-1", L"", L"am-1") == RunningApp::Agentmaster, "classify ours even without WT_SESSION");
    CHECK(ClassifyRunningApp(L"", L"wt-1", L"am-1") == RunningApp::WindowsTerminal, "classify bare WT_SESSION -> WindowsTerminal");
    CHECK(ClassifyRunningApp(L"", L"", L"am-1") == RunningApp::Other, "classify neither -> Other");
    CHECK(ClassifyRunningApp(L"am-2", L"wt-1", L"am-1") == RunningApp::Other, "classify a FOREIGN AM_SESSION -> Other (never ours)");
    CHECK(ClassifyRunningApp(L"", L"wt-1", L"") == RunningApp::WindowsTerminal, "classify with our stamp unminted: empty am + WT -> WindowsTerminal");
    CHECK(ClassifyRunningApp(L"", L"", L"") == RunningApp::Other, "classify all-empty -> Other (no false Agentmaster)");

    // §19-Q1: AM_SESSION may be "<guid>:<windowId>" (a Launched session) — classify on the GUID prefix.
    CHECK(ClassifyRunningApp(L"am-1:win-9", L"wt-1", L"am-1") == RunningApp::Agentmaster, "classify ours with :<windowId> suffix -> Agentmaster (prefix match)");
    CHECK(ClassifyRunningApp(L"am-2:win-9", L"wt-1", L"am-1") == RunningApp::Other, "classify a FOREIGN am with :<windowId> -> Other");
    CHECK(WindowIdFromAmSession(L"am-1:win-9") == L"win-9", "extract windowId from <guid>:<windowId>");
    CHECK(WindowIdFromAmSession(L"am-1").empty(), "bare <guid> has no windowId");
    CHECK(WindowIdFromAmSession(L"").empty(), "empty AM_SESSION -> no windowId");

    // --- IsClaudeDesktopGuiApp: tell the Claude Code CLI (console) from the Claude desktop app (GUI) ---
    // The desktop Electron app (and its renderer/gpu/utility children) share the leaf name Claude.exe
    // and run with cwd C:\WINDOWS\system32; only the PE subsystem separates them. Excluding them keeps
    // the External census free of bogus "system32 sessions".
    {
        ClaudeProcessFacts cli;
        cli.subsystem = 3; // IMAGE_SUBSYSTEM_WINDOWS_CUI
        CHECK(!IsClaudeDesktopGuiApp(cli), "console-subsystem claude is the CLI -> not the desktop app");
        ClaudeProcessFacts desktop;
        desktop.subsystem = 2; // IMAGE_SUBSYSTEM_WINDOWS_GUI
        desktop.cwd = L"C:\\WINDOWS\\system32";
        CHECK(IsClaudeDesktopGuiApp(desktop), "GUI-subsystem Claude.exe is the desktop app -> excluded");
        ClaudeProcessFacts unknown; // 0 == undeterminable (denied/elevated/WOW64): never hide a real session
        CHECK(!IsClaudeDesktopGuiApp(unknown), "undeterminable subsystem -> treated as CLI (not hidden)");
    }
}

static FILETIME UnixMsToFileTime(int64_t ms)
{
    ULARGE_INTEGER u;
    u.QuadPart = static_cast<uint64_t>(ms) * 10000ull + 116444736000000000ull;
    FILETIME ft;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    return ft;
}

static void MakeJsonl(const std::wstring& path, const std::string& content, int64_t mtimeMs, int64_t ctimeMs)
{
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        return;
    }
    if (!content.empty())
    {
        DWORD w = 0;
        ::WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &w, nullptr);
    }
    const FILETIME c = UnixMsToFileTime(ctimeMs);
    const FILETIME m = UnixMsToFileTime(mtimeMs);
    ::SetFileTime(h, &c, nullptr, &m);
    ::CloseHandle(h);
}

void TestTranscriptResolve()
{
    std::wprintf(L"ProcessInspect transcript resolution (encode + newest/tie-break):\n");

    // --- EncodeCwdToProjectDir: every non-[A-Za-z0-9] -> '-', no case folding ---
    CHECK(EncodeCwdToProjectDir(L"C:\\Users\\ELI") == L"C--Users-ELI", "encode plain path");
    CHECK(EncodeCwdToProjectDir(L"C:\\Users\\ELI\\.claude") == L"C--Users-ELI--claude", "encode dotted segment (\\. -> --)");
    CHECK(EncodeCwdToProjectDir(L"C:\\Program Files (x86)\\X") == L"C--Program-Files--x86--X", "encode spaces + parens");
    CHECK(EncodeCwdToProjectDir(L"K:/source/NumSharp") == L"K--source-NumSharp", "encode forward slashes, keep case");

    // --- ExtractCwdFromTranscriptHead: pull the cwd off the user/assistant lines ---
    {
        const std::wstring head =
            LR"j({"type":"mode","mode":"x"})j" L"\n"
            LR"j({"type":"user","cwd":"C:\\Users\\ELI","message":{"content":"hi"}})j" L"\n";
        CHECK(ExtractCwdFromTranscriptHead(head) == L"C:\\Users\\ELI", "extract cwd (backslash-unescaped) from head");
        CHECK(ExtractCwdFromTranscriptHead(LR"j({"type":"mode"})j").empty(), "no cwd in head -> empty");
    }

    // --- PickNewestTranscript (PURE): newest mtime; tie-break by ctime ~ start ---
    {
        std::vector<TranscriptCandidate> c{
            { L"old", 1000, 1000 },
            { L"new", 9000, 9000 },
        };
        CHECK(PickNewestTranscript(c, 0) == L"new", "newest mtime wins (no start hint)");
        CHECK(PickNewestTranscript({}, 0).empty(), "no candidates -> empty");
    }
    {
        // Two written within the tie window of each other; the one created closest to the claude's
        // start time wins (the same-cwd, two-claudes disambiguation).
        std::vector<TranscriptCandidate> c{
            { L"a", 5000, 100 },
            { L"b", 5000, 4000 },
        };
        CHECK(PickNewestTranscript(c, 4200) == L"b", "tie-break: ctime closest to start");
        CHECK(PickNewestTranscript(c, 50) == L"a", "tie-break: other start picks the other");
    }
    {
        // IDENTITY is by creation time, not activity: a claude resolves to the transcript CREATED
        // near its start (its own), even when ANOTHER transcript in the cwd is more recently written.
        std::vector<TranscriptCandidate> c{
            { L"mine", 5200, 5000 }, // created at my start (5000), lightly written
            { L"other", 9000, 100 }, // created long before me (100), very active (mtime 9000)
        };
        CHECK(PickNewestTranscript(c, 5000) == L"mine", "resolve to the transcript created near MY start, not the busiest other");
    }
    {
        // Never-prompted: only transcripts predating this claude's start exist -> resolve to "" (no
        // collapse onto a stale / another claude's transcript). The same-cwd, 0-message case (§11d).
        std::vector<TranscriptCandidate> c{
            { L"old1", 1000, 100 },
            { L"old2", 2000, 500 },
        };
        CHECK(PickNewestTranscript(c, 8000).empty(), "no transcript created at/after start -> empty (never-prompted; no stale collapse)");
    }

    // --- ResolveSessionIdIn over a temp projects root (real glob) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_obs_test_" + std::to_wstring(::GetCurrentProcessId());
        const std::wstring projRoot = root + L"\\projects";
        const std::wstring cwd = L"C:\\AmObsTest\\proj";
        const std::wstring dir = projRoot + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        MakeJsonl(dir + L"\\older-id.jsonl", "{}", 1000, 1000);
        MakeJsonl(dir + L"\\newer-id.jsonl", "{}", 9000, 9000);

        CHECK(ResolveSessionIdIn(projRoot, cwd, 0) == L"newer-id", "ResolveSessionIdIn picks the newest transcript in the encoded dir (no start hint)");
        CHECK(ResolveSessionIdIn(projRoot, L"C:\\Nope\\missing", 0).empty(), "ResolveSessionIdIn empty when the encoded dir has no transcripts");
        CHECK(ResolveSessionIdIn(L"", cwd, 0).empty(), "ResolveSessionIdIn empty for an empty projects root");
        // start-aware (the same-cwd disambiguation over a real glob): resolve to the transcript
        // created nearest the claude's start; "" when none is at/after it.
        CHECK(ResolveSessionIdIn(projRoot, cwd, 1000) == L"older-id", "start near older's ctime -> older-id");
        CHECK(ResolveSessionIdIn(projRoot, cwd, 9000) == L"newer-id", "start near newer's ctime -> newer-id");
        CHECK(ResolveSessionIdIn(projRoot, cwd, 50000).empty(), "start after all transcripts -> empty (never-prompted)");

        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }

    // --- SessionStore: the generalized DURABLE per-session key/value store (titles + future data) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring store = std::wstring{ tmp } + L"am_sstore_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ store }, ec); // a clean slate

        const std::wstring a = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
        const std::wstring b = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";

        // absent -> empty; set -> get (durability across "windows" is just re-reading the same dir).
        CHECK(GetSessionStoreFieldIn(store, a, L"title").empty(), "store: a missing field reads empty");
        CHECK(SetSessionStoreFieldIn(store, a, L"title", L"My Renamed Session"), "store: set title ok");
        CHECK(GetSessionStoreFieldIn(store, a, L"title") == L"My Renamed Session", "store: get returns the set title");

        // generalized: a second arbitrary key on the same session coexists with the first.
        CHECK(SetSessionStoreFieldIn(store, a, L"note", L"hello"), "store: set a second arbitrary field");
        const auto recA = LoadSessionStoreIn(store, a);
        CHECK(recA.size() == 2 && recA.at(L"title") == L"My Renamed Session" && recA.at(L"note") == L"hello", "store: record holds both keys");

        // dedup: setting the same value again still reports success, value unchanged.
        CHECK(SetSessionStoreFieldIn(store, a, L"title", L"My Renamed Session"), "store: redundant set is a no-op success");
        CHECK(GetSessionStoreFieldIn(store, a, L"title") == L"My Renamed Session", "store: value stable after a redundant set");

        // an empty value REMOVES a key; removing the last key deletes the file (record empty).
        CHECK(SetSessionStoreFieldIn(store, a, L"note", L""), "store: empty value removes the key");
        CHECK(GetSessionStoreFieldIn(store, a, L"note").empty(), "store: a removed key reads empty");
        CHECK(LoadSessionStoreIn(store, a).size() == 1, "store: only the title remains");

        // a second session is independent (per-session files; O(1) by id).
        CHECK(SetSessionStoreFieldIn(store, b, L"title", L"Other Session"), "store: set title on a second session");

        // bulk: every session that has the field, in ONE scan (sparse — only titled sessions).
        const auto all = LoadAllSessionStoreFieldIn(store, L"title");
        CHECK(all.size() == 2 && all.at(a) == L"My Renamed Session" && all.at(b) == L"Other Session", "store: LoadAll gathers both titles");
        CHECK(LoadAllSessionStoreFieldIn(store, L"note").empty(), "store: LoadAll for a field no session has is empty");

        // a malformed session id never escapes the store dir; an empty id is inert.
        CHECK(!SetSessionStoreFieldIn(store, L"..\\evil", L"title", L"x"), "store: a path-bearing id is rejected");
        CHECK(GetSessionStoreFieldIn(store, L"", L"title").empty(), "store: an empty id reads empty");

        // --- the FAVORITE key (FAVORITES.md): the durable star, the same store + mechanism. ---
        CHECK(std::wstring{ kSessionStoreFavoriteKey } == L"favorite", "store: the favorite key is \"favorite\"");
        // not favorited until set; a star coexists with a title on the same session.
        CHECK(GetSessionStoreFieldIn(store, a, kSessionStoreFavoriteKey).empty(), "store: a session is not favorite by default");
        CHECK(SetSessionStoreFieldIn(store, a, kSessionStoreFavoriteKey, L"1"), "store: favorite a");
        const auto recFav = LoadSessionStoreIn(store, a);
        CHECK(recFav.size() == 2 && recFav.at(L"title") == L"My Renamed Session" && recFav.at(kSessionStoreFavoriteKey) == L"1", "store: favorite coexists with the title");
        // LoadAll(favorite) gathers ONLY favorited sessions (b has a title but no star).
        const auto favs = LoadAllSessionStoreFieldIn(store, kSessionStoreFavoriteKey);
        CHECK(favs.size() == 1 && favs.count(a) == 1 && favs.count(b) == 0, "store: LoadAll favorites returns only the starred session");
        // un-favorite removes the key (back to title-only) but the second-session star is independent.
        CHECK(SetSessionStoreFieldIn(store, b, kSessionStoreFavoriteKey, L"1"), "store: favorite b too");
        CHECK(SetSessionStoreFieldIn(store, a, kSessionStoreFavoriteKey, L""), "store: un-favorite a (empty removes the key)");
        CHECK(GetSessionStoreFieldIn(store, a, kSessionStoreFavoriteKey).empty(), "store: a is no longer favorite");
        const auto favs2 = LoadAllSessionStoreFieldIn(store, kSessionStoreFavoriteKey);
        CHECK(favs2.size() == 1 && favs2.count(b) == 1 && favs2.count(a) == 0, "store: only b remains favorited");
        CHECK(LoadSessionStoreIn(store, a).size() == 1, "store: un-favorite left the title intact");

        // --- the DRAFT keys (PENDING_INPUT.md §8c): the durable per-session cache of the session's
        // UNSENT input-box draft + its observation stamp. Both keys are ONE fact, so they are written
        // (and cleared) in ONE read-modify-write — a crash between two separate writes must never be
        // able to leave a draft carrying no stamp, or a stamp with no draft.
        CHECK(std::wstring{ kSessionStoreDraftKey } == L"draft" && std::wstring{ kSessionStoreDraftAtKey } == L"draftAtUnixMs", "store: the draft key names");
        CHECK(GetStoredSessionDraftIn(store, a).empty() && GetStoredSessionDraftAtIn(store, a) == 0, "draft-store: nothing stored by default");
        const std::wstring draftText = L"fix the failing tests\nthen update the docs";
        CHECK(SetStoredSessionDraftIn(store, a, draftText, 1770000000123LL), "draft-store: upsert a draft");
        CHECK(GetStoredSessionDraftIn(store, a) == draftText, "draft-store: a MULTI-LINE draft round-trips verbatim");
        CHECK(GetStoredSessionDraftAtIn(store, a) == 1770000000123LL, "draft-store: the observation stamp round-trips");
        {
            // It rides the SAME record as the title (one file per session) and does not disturb it.
            const auto rec = LoadSessionStoreIn(store, a);
            CHECK(rec.size() == 3 && rec.at(L"title") == L"My Renamed Session", "draft-store: coexists with the title on one record");
        }
        // An UPSERT replaces both halves together.
        CHECK(SetStoredSessionDraftIn(store, a, L"changed my mind", 1770000009999LL), "draft-store: upsert again (the draft drifted)");
        CHECK(GetStoredSessionDraftIn(store, a) == L"changed my mind" && GetStoredSessionDraftAtIn(store, a) == 1770000009999LL, "draft-store: upsert replaced text AND stamp");
        // A redundant upsert is a no-op success (the dedup that keeps a per-scan-tick re-publish cheap).
        CHECK(SetStoredSessionDraftIn(store, a, L"changed my mind", 1770000009999LL), "draft-store: a redundant upsert is a no-op success");
        // CLEARING ("empty the cache") removes BOTH keys and leaves the rest of the record alone.
        CHECK(SetStoredSessionDraftIn(store, a, L"", 0), "draft-store: clear");
        CHECK(GetStoredSessionDraftIn(store, a).empty() && GetStoredSessionDraftAtIn(store, a) == 0, "draft-store: cleared draft AND stamp");
        CHECK(LoadSessionStoreIn(store, a).size() == 1, "draft-store: the clear left the title intact");
        // A draft with no usable stamp stores the text alone (the stamp is a hint, never a gate), and a
        // session whose ONLY datum was a draft loses its file entirely when cleared (the store stays sparse).
        const std::wstring c = L"cccccccc-cccc-cccc-cccc-cccccccccccc";
        CHECK(SetStoredSessionDraftIn(store, c, L"stampless draft", 0), "draft-store: a draft with no stamp is storable");
        CHECK(GetStoredSessionDraftIn(store, c) == L"stampless draft" && GetStoredSessionDraftAtIn(store, c) == 0, "draft-store: text kept, stamp absent");
        CHECK(SetStoredSessionDraftIn(store, c, L"", 0), "draft-store: clear the draft-only session");
        CHECK(LoadSessionStoreIn(store, c).empty(), "draft-store: an emptied record is deleted (sparse)");
        // The batch setter's own contract: mixed set + remove in ONE write, and an all-unchanged batch
        // writes nothing.
        CHECK(SetSessionStoreFieldsIn(store, b, SessionStoreRecord{ { L"draft", L"d" }, { L"note", L"n" } }), "store: batch set two fields");
        CHECK(GetSessionStoreFieldIn(store, b, L"draft") == L"d" && GetSessionStoreFieldIn(store, b, L"note") == L"n", "store: batch wrote both");
        CHECK(SetSessionStoreFieldsIn(store, b, SessionStoreRecord{ { L"draft", L"" }, { L"note", L"n2" } }), "store: batch removes one and updates the other");
        CHECK(GetSessionStoreFieldIn(store, b, L"draft").empty() && GetSessionStoreFieldIn(store, b, L"note") == L"n2", "store: batch remove + update applied together");
        CHECK(SetSessionStoreFieldsIn(store, b, SessionStoreRecord{ { L"note", L"n2" } }), "store: an all-unchanged batch is a no-op success");
        CHECK(!SetSessionStoreFieldsIn(store, L"..\\evil", SessionStoreRecord{ { L"draft", L"x" } }), "store: batch rejects a path-bearing id");
        CHECK(!SetSessionStoreFieldsIn(store, b, SessionStoreRecord{}), "store: an empty batch is rejected");

        std::filesystem::remove_all(std::filesystem::path{ store }, ec);
    }

    // --- AnalyzeSessionTranscript: a real user prompt that BEGINS WITH A NEWLINE is kept ----------
    // Regression (the empty-summary bug): a pasted prompt (e.g. a terminal-screen capture) frequently
    // starts with a leading "\n". The summary noise filter ported session-end.js's startsWith('\n')
    // skip rule, which a full-corpus scan (2765 transcripts) proved a 100% false positive — every
    // message it dropped was real content, so a session whose only human input was such a paste showed
    // an EMPTY summary panel. The leading whitespace is now trimmed first and that rule is gone, so the
    // message is KEPT (and its leading newline stripped from the stored text). A leading-newline-THEN-
    // noise message (e.g. "\nCaveat:") is still dropped — the surviving startsWith prefixes see past
    // the trimmed whitespace — and a whitespace-only message still drops out entirely.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_nlmsg_" + std::to_wstring(::GetCurrentProcessId());

        const std::wstring pNl = base + L"_nl.jsonl";
        MakeJsonl(pNl,
                  // (1) a REAL prompt that begins with "\n" -> KEPT (leading newline trimmed off)
                  R"j({"type":"user","userType":"external","message":{"content":"\nrecap: pick up the non-cast task"},"timestamp":"2026-01-24T20:00:00.000Z"})j" "\n"
                  // (2) leading "\n" THEN a Caveat: noise prefix -> still DROPPED (prefix seen post-trim)
                  R"j({"type":"user","userType":"external","message":{"content":"\nCaveat: generated while running a local command"},"timestamp":"2026-01-24T20:01:00.000Z"})j" "\n"
                  // (3) only whitespace/newlines -> DROPPED (trims to empty)
                  R"j({"type":"user","userType":"external","message":{"content":"\n   \n"},"timestamp":"2026-01-24T20:02:00.000Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pNl, 0);
        CHECK(a.userMsgs.size() == 1, "AnalyzeSessionTranscript: a leading-newline real prompt is kept; the Caveat-after-newline + whitespace-only messages are dropped");
        CHECK(!a.userMsgs.empty() && a.userMsgs[0] == L"recap: pick up the non-cast task", "AnalyzeSessionTranscript: the kept message has its leading newline trimmed from the stored text");
        CHECK(a.lastUserTs == L"2026-01-24T20:00:00.000Z", "AnalyzeSessionTranscript: the kept leading-newline prompt advances last-user time (was empty when it was wrongly filtered)");

        std::error_code ecNl;
        std::filesystem::remove(std::filesystem::path{ pNl }, ecNl);
    }

    // --- AnalyzeSessionTranscript: answering an AskUserQuestion advances "last user msg" ----------
    // Regression: the user's answer to AskUserQuestion is a tool_result block (not a typed text
    // prompt), so it once never moved lastUserTs and "last user msg" stayed pinned to the older typed
    // prompt. The answer is now correlated back to the interactive tool_use id and DOES advance the
    // timestamp, while its synthetic "User has answered…" text stays OUT of the Messages list. A
    // NON-interactive tool_result (a Bash result) must NOT advance it.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_lastuser_" + std::to_wstring(::GetCurrentProcessId());

        // Case A: typed prompt (18:00) -> AskUserQuestion (18:06) -> the user's answer (18:10).
        const std::wstring pAsk = base + L"_ask.jsonl";
        MakeJsonl(pAsk,
                  R"j({"type":"user","userType":"external","message":{"content":"do the thing"},"timestamp":"2026-01-24T18:00:00.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"toolu_ASK1","name":"AskUserQuestion","input":{"questions":[]}}]},"timestamp":"2026-01-24T18:06:41.211Z"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":[{"type":"tool_result","content":"User has answered your questions.","tool_use_id":"toolu_ASK1"}]},"timestamp":"2026-01-24T18:10:27.815Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pAsk, 0);
        CHECK(a.lastUserTs == L"2026-01-24T18:10:27.815Z", "AnalyzeSessionTranscript: answering AskUserQuestion advances last-user time to the ANSWER (not the older typed prompt)");
        CHECK(a.userMsgs.size() == 1 && a.userMsgs[0] == L"do the thing", "AnalyzeSessionTranscript: the synthetic answer text stays OUT of the Messages list (only the typed prompt)");

        // Case B (control): typed prompt (19:00) -> Bash tool_use -> a Bash tool_result (19:05). A
        // non-interactive tool result must NOT advance last-user time — it stays at the typed prompt.
        const std::wstring pBash = base + L"_bash.jsonl";
        MakeJsonl(pBash,
                  R"j({"type":"user","userType":"external","message":{"content":"run a build"},"timestamp":"2026-01-24T19:00:00.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"toolu_BASH1","name":"Bash","input":{"command":"echo hi"}}]},"timestamp":"2026-01-24T19:01:00.000Z"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":[{"type":"tool_result","content":"hi","tool_use_id":"toolu_BASH1"}]},"timestamp":"2026-01-24T19:05:00.000Z"})j" "\n",
                  1000, 1000);
        const auto b = AnalyzeSessionTranscript(pBash, 0);
        CHECK(b.lastUserTs == L"2026-01-24T19:00:00.000Z", "AnalyzeSessionTranscript: a non-interactive (Bash) tool_result does NOT advance last-user time");

        std::error_code ec2;
        std::filesystem::remove(std::filesystem::path{ pAsk }, ec2);
        std::filesystem::remove(std::filesystem::path{ pBash }, ec2);
    }

    // --- AnalyzeSessionTranscript: a message typed WHILE claude worked (a mid-turn message) is listed ---
    // Regression (session f62a102b, 2026-10-03, Claude Code 2.1.282): the user's SECOND message, typed
    // while the first turn was still running, never reached the summary. Claude Code does not write such
    // a message as a user line: the running turn absorbs it at its next tool-result boundary, and claude
    // records it as a queued_command ATTACHMENT on the live chain — stamped with the Enter time, written
    // after the tool result — while the analyzer read only user lines. A HUMAN prompt-mode queued_command
    // is now listed like a typed prompt (file order, same filter + dedup); the machine traffic that the
    // same attachment type carries stays out. The shapes are copied from a corpus survey (2,192
    // queued_command lines in 478 transcripts, Claude Code 2.1.111-2.1.282).
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_queued_" + std::to_wstring(::GetCurrentProcessId());

        // Case A: the f62a102b sequence, then every shape that must stay OUT of the Messages list.
        const std::wstring pShapes = base + L"_shapes.jsonl";
        MakeJsonl(pShapes,
                  // (1) the turn's typed prompt -> LISTED
                  R"j({"type":"user","userType":"external","message":{"content":"The summary in the side menu pane, learn all about it"},"timestamp":"2026-10-03T08:14:22.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"toolu_Q1","name":"Grep","input":{"pattern":"x"}}]},"timestamp":"2026-10-03T08:15:20.000Z"})j" "\n"
                  // (2) the queue bookkeeping: uuid-less lines, never a message
                  R"j({"type":"queue-operation","operation":"enqueue","timestamp":"2026-10-03T08:15:22.592Z","content":"The summary there is the current session"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":[{"type":"tool_result","content":"found","tool_use_id":"toolu_Q1"}]},"timestamp":"2026-10-03T08:15:26.000Z"})j" "\n"
                  R"j({"type":"queue-operation","operation":"remove","reason":"absorbed_mid_turn","timestamp":"2026-10-03T08:15:26.567Z","content":"The summary there is the current session"})j" "\n"
                  // (3) the mid-turn message (the 2.1.282 shape), written AFTER the 08:15:26 tool result but
                  //     stamped with its 08:15:22 Enter time -> LISTED, second
                  R"j({"type":"attachment","userType":"external","isSidechain":false,"attachment":{"type":"queued_command","prompt":"The summary there is the current session\nWe should be able to see the entire conversational history although compact.","commandMode":"prompt","origin":{"kind":"human"},"timestamp":"2026-10-03T08:15:22.592Z","humanTurn":true},"timestamp":"2026-10-03T08:15:22.592Z"})j" "\n"
                  // (4) a background task finishing (commandMode task-notification) -> OUT
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"<task-notification>\n<task-id>b1</task-id>\n<status>completed</status>\n</task-notification>","commandMode":"task-notification"},"timestamp":"2026-10-03T08:16:00.000Z"})j" "\n"
                  // (5) an agent's message (origin peer, isMeta on the attachment) -> OUT
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"<agent-message from=\"finder\">\nreport\n</agent-message>","commandMode":"prompt","isMeta":true,"origin":{"kind":"peer","from":"finder"}},"timestamp":"2026-10-03T08:16:10.000Z"})j" "\n"
                  // (6) a peer message WITHOUT the isMeta flag -> still OUT (the origin decides)
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"plain words from a teammate","commandMode":"prompt","origin":{"kind":"peer","from":"teammate"}},"timestamp":"2026-10-03T08:16:15.000Z"})j" "\n"
                  // (7) a task notice delivered in prompt mode (origin task-notification) -> OUT
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"Build finished","commandMode":"prompt","origin":{"kind":"task-notification"}},"timestamp":"2026-10-03T08:16:20.000Z"})j" "\n"
                  // (8) an older build's message (no origin, no attachment timestamp) -> LISTED, third
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"try again","commandMode":"prompt"},"timestamp":"2026-10-03T08:16:30.000Z"})j" "\n"
                  // (9) a pasted image: a content array whose FIRST text block is the message -> LISTED, fourth
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":[{"type":"text","text":"[Image #2] look at this"},{"type":"image","source":{"type":"base64","media_type":"image/png","data":"iVBOR"}}],"commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T08:16:40.000Z"})j" "\n"
                  // (10) a sidechain line -> OUT
                  R"j({"type":"attachment","userType":"external","isSidechain":true,"attachment":{"type":"queued_command","prompt":"subagent side text","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T08:16:50.000Z"})j" "\n"
                  // (11) a meta LINE -> OUT
                  R"j({"type":"attachment","userType":"external","isMeta":true,"attachment":{"type":"queued_command","prompt":"injected context","commandMode":"prompt"},"timestamp":"2026-10-03T08:16:55.000Z"})j" "\n"
                  // (12) another attachment kind -> OUT
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"task_reminder","prompt":"not a message","content":[]},"timestamp":"2026-10-03T08:17:00.000Z"})j" "\n"
                  // (13) noise text in a human mid-turn message -> OUT (the same SeIsCommandNoise as a typed prompt)
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"<system-reminder>x</system-reminder>","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T08:17:05.000Z"})j" "\n"
                  // (14) a userType that is explicitly not "external" -> OUT
                  R"j({"type":"attachment","userType":"internal","attachment":{"type":"queued_command","prompt":"internal text","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T08:17:08.000Z"})j" "\n"
                  // (15) an older build's double delivery (the typed prompt's text again, as an attachment) ->
                  //      deduped, but it still advances "last user msg" (recency is what matters)
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"The summary in the side menu pane, learn all about it","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T08:17:10.000Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pShapes, 0);
        CHECK(a.userMsgs.size() == 4, "queued: the typed prompt + the 3 HUMAN mid-turn messages are listed; machine traffic, sidechain, meta, other kinds, noise, a non-external user and the duplicate are not");
        CHECK(a.userMsgs.size() == 4 && a.userMsgs[0] == L"The summary in the side menu pane, learn all about it", "queued: the typed prompt stays first");
        CHECK(a.userMsgs.size() == 4 && a.userMsgs[1] == L"The summary there is the current session\nWe should be able to see the entire conversational history although compact.",
              "queued: the f62a102b second message (2.1.282 shape) is listed second, in full");
        CHECK(a.userMsgs.size() == 4 && a.userMsgs[2] == L"try again", "queued: an older build's message (no origin field) is listed");
        CHECK(a.userMsgs.size() == 4 && a.userMsgs[3] == L"[Image #2] look at this", "queued: a pasted-image message lists its first text block");
        CHECK(a.lastUserTs == L"2026-10-03T08:17:10.000Z", "queued: a mid-turn message advances last-user time (the newest human one, even a deduped text)");

        // Case B: the "last user msg" clock only moves FORWARD. A mid-turn line is written when the turn
        // absorbs it, so a line carrying a LATER user time (here an AskUserQuestion answer) can precede it;
        // its older Enter time must not pull the clock back — but the message is still listed.
        const std::wstring pClock = base + L"_clock.jsonl";
        MakeJsonl(pClock,
                  R"j({"type":"user","userType":"external","message":{"content":"do the thing"},"timestamp":"2026-10-03T18:00:00.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"toolu_ASKQ","name":"AskUserQuestion","input":{"questions":[]}}]},"timestamp":"2026-10-03T18:01:00.000Z"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":[{"type":"tool_result","content":"User has answered your questions.","tool_use_id":"toolu_ASKQ"}]},"timestamp":"2026-10-03T18:05:00.000Z"})j" "\n"
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"and also this","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T18:03:00.000Z"})j" "\n",
                  1000, 1000);
        const auto b = AnalyzeSessionTranscript(pClock, 0);
        CHECK(b.userMsgs.size() == 2 && b.userMsgs[1] == L"and also this", "queued: a mid-turn message stamped before the previous line is still listed");
        CHECK(b.lastUserTs == L"2026-10-03T18:05:00.000Z", "queued: an older Enter time never pulls last-user time back");

        // Case C: a /compact keeps every mid-turn message in sight. The one typed before the compaction
        // moves to the "previous session" segment (CollectConversationSegments — the same rule), the one
        // typed after it is in the current Messages list.
        const std::wstring pComp = base + L"_compact.jsonl";
        MakeJsonl(pComp,
                  R"j({"type":"user","userType":"external","message":{"content":"before compaction"},"timestamp":"2026-10-03T10:00:00.000Z"})j" "\n"
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"typed mid-turn before compaction","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T10:01:00.000Z"})j" "\n"
                  R"j({"type":"system","subtype":"compact_boundary","compactMetadata":{"trigger":"manual","preTokens":409797,"postTokens":5000},"timestamp":"2026-10-03T10:02:00.000Z"})j" "\n"
                  R"j({"type":"user","userType":"external","isCompactSummary":true,"message":{"content":"This session is being continued from a previous conversation."},"timestamp":"2026-10-03T10:02:01.000Z"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":"after compaction"},"timestamp":"2026-10-03T10:03:00.000Z"})j" "\n"
                  R"j({"type":"attachment","userType":"external","attachment":{"type":"queued_command","prompt":"typed mid-turn after compaction","commandMode":"prompt","origin":{"kind":"human"}},"timestamp":"2026-10-03T10:04:00.000Z"})j" "\n",
                  1000, 1000);
        const auto c = AnalyzeSessionTranscript(pComp, 0);
        CHECK(c.compacted, "queued/compact: the session is flagged compacted");
        CHECK(c.userMsgs.size() == 2 && c.userMsgs[0] == L"after compaction" && c.userMsgs[1] == L"typed mid-turn after compaction",
              "queued/compact: the current segment lists the post-compaction prompt + its mid-turn message");
        CHECK(c.previousSegments.size() == 1 && c.previousSegments[0].userMsgs.size() == 2 &&
                  c.previousSegments[0].userMsgs[0] == L"before compaction" && c.previousSegments[0].userMsgs[1] == L"typed mid-turn before compaction",
              "queued/compact: the previous segment keeps the pre-compaction mid-turn message (one rule for both lists)");

        std::error_code ecQ;
        std::filesystem::remove(std::filesystem::path{ pShapes }, ecQ);
        std::filesystem::remove(std::filesystem::path{ pClock }, ecQ);
        std::filesystem::remove(std::filesystem::path{ pComp }, ecQ);
    }

    // --- Revert-aware DISPLAY: a double-ESC rewind orphans a branch; summary/title must skip it -----
    // Claude stores a conversation as a TREE (each message line carries uuid + parentUuid; a root's
    // parentUuid is null). A double-ESC REWIND (or /rewind) repoints the trailing `leafUuid` marker to
    // an EARLIER node, ORPHANING the abandoned branch — whose lines STAY in the .jsonl, INTERLEAVED
    // with the live ones (in-flight tool results land AFTER the new branch starts, so the discarded set
    // is NOT a contiguous prefix). DISPLAY surfaces (summary panel + title/prompt list) must show only
    // the chain from the current leaf to root; SEARCH/index keeps every line (a reverted message stays
    // findable). Mirrors the real session 1adaa37c, where a typed "test" + a follow-up were rewound away.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_revert_" + std::to_wstring(::GetCurrentProcessId());

        // File order: a discarded "test" branch, then the LIVE branch, with a discarded follow-up
        // ("u_orphan") INTERLEAVED *after* the live root — so a naive file-order parser keeps it.
        const std::string revert =
            R"j({"type":"user","userType":"external","uuid":"u_test","parentUuid":null,"message":{"content":"test"},"timestamp":"2026-06-26T10:00:00.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"u_a1","parentUuid":"u_test","message":{"content":[{"type":"text","text":"hi"}]},"timestamp":"2026-06-26T10:00:01.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"u_live1","parentUuid":null,"message":{"content":"What if my window lags"},"timestamp":"2026-06-26T10:05:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"u_orphan","parentUuid":"u_a1","message":{"content":"ORPHANED follow-up"},"timestamp":"2026-06-26T10:05:30.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"u_a2","parentUuid":"u_live1","message":{"content":[{"type":"text","text":"here is how"}]},"timestamp":"2026-06-26T10:06:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"u_live2","parentUuid":"u_a2","message":{"content":"audit b and then a"},"timestamp":"2026-06-26T10:10:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","lastPrompt":"audit b and then a","leafUuid":"u_live2"})j" "\n";

        // (1) the pure resolver: active == the leaf->root chain; both discarded roots AND the
        // interleaved orphan are excluded.
        const auto active = ActiveBranchUuids(std::wstring{ revert.begin(), revert.end() });
        CHECK(active.size() == 3 && active.count(L"u_live1") && active.count(L"u_a2") && active.count(L"u_live2"),
              "ActiveBranchUuids: exactly the 3 live leaf->root nodes are included");
        CHECK(active.count(L"u_test") == 0 && active.count(L"u_a1") == 0 && active.count(L"u_orphan") == 0,
              "ActiveBranchUuids: the rewound-away branch (incl. the INTERLEAVED orphan after the live root) is excluded");

        // (1b) the per-message property: ClassifyTranscriptLines stamps onActiveBranch ("IsActiveLeaf")
        // on every message; ClassifyTranscriptLine alone captures uuid + defaults onActiveBranch true.
        {
            const auto facts = ClassifyTranscriptLines(std::wstring{ revert.begin(), revert.end() }, 4096, 0);
            auto branchOf = [&facts](const wchar_t* id) -> int {
                for (const auto& f : facts)
                {
                    if (f.uuid == id)
                    {
                        return f.onActiveBranch ? 1 : 0;
                    }
                }
                return -1; // not found
            };
            CHECK(branchOf(L"u_live1") == 1 && branchOf(L"u_a2") == 1 && branchOf(L"u_live2") == 1,
                  "ClassifyTranscriptLines: live nodes carry onActiveBranch=true");
            CHECK(branchOf(L"u_test") == 0 && branchOf(L"u_a1") == 0 && branchOf(L"u_orphan") == 0,
                  "ClassifyTranscriptLines: rewound-away nodes (incl. the interleaved orphan) carry onActiveBranch=false");

            const auto one = ClassifyTranscriptLine(LR"j({"type":"user","uuid":"solo","parentUuid":null,"message":{"content":"hi"}})j", 100, 0);
            CHECK(one.uuid == L"solo" && one.onActiveBranch,
                  "ClassifyTranscriptLine: captures uuid; onActiveBranch defaults true (a single line has no tree context)");

            // markActiveBranch=false (a partial / HEAD read) => nothing is marked inactive (keep-all).
            const auto noMark = ClassifyTranscriptLines(std::wstring{ revert.begin(), revert.end() }, 4096, 0, false);
            bool anyInactive = false;
            for (const auto& f : noMark)
            {
                if (!f.onActiveBranch)
                {
                    anyInactive = true;
                }
            }
            CHECK(!anyInactive, "ClassifyTranscriptLines: markActiveBranch=false leaves every message active (partial/head read)");
        }

        // (2) the summary panel (AnalyzeSessionTranscript, full read): only the live typed prompts; the
        // discarded "test" + the interleaved "ORPHANED follow-up" are gone, and first-activity is the
        // LIVE root's time (the discarded earlier turn never sets it).
        const std::wstring pRevert = base + L"_summary.jsonl";
        MakeJsonl(pRevert, revert, 2000, 1000);
        const auto a = AnalyzeSessionTranscript(pRevert, 0);
        CHECK(a.userMsgs.size() == 2 && a.userMsgs[0] == L"What if my window lags" && a.userMsgs[1] == L"audit b and then a",
              "AnalyzeSessionTranscript: only the LIVE branch's typed prompts (discarded 'test' + interleaved orphan excluded)");
        CHECK(a.firstTs == L"2026-06-26T10:05:00.000Z",
              "AnalyzeSessionTranscript: first activity is the live root's time, not the rewound-away earlier turn");

        // (2b) the "Transcript" COPY (ReadConversationText, full read): the copied conversation is the
        // LIVE branch only — the discarded "test" turn + its reply + the interleaved orphan are excluded.
        const std::wstring convo = ReadConversationText(pRevert, false, 0);
        CHECK(convo.find(L"What if my window lags") != std::wstring::npos &&
                  convo.find(L"here is how") != std::wstring::npos &&
                  convo.find(L"audit b and then a") != std::wstring::npos,
              "ReadConversationText: the live User+Assistant turns are present in the copied transcript");
        CHECK(convo.find(L"test") == std::wstring::npos && convo.find(L"ORPHANED") == std::wstring::npos,
              "ReadConversationText: the rewound-away 'test' branch + the interleaved orphan are excluded");

        // (3) the title + prompt list (ReadTranscriptInfoIn, full read): title is the live first
        // prompt, not the discarded "test"; the prompt list excludes the orphan.
        const std::wstring projectsDir = base + L"_proj";
        const std::wstring cwd = L"K:\\some\\where";
        const std::wstring sub = projectsDir + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ecMk;
        std::filesystem::create_directories(std::filesystem::path{ sub }, ecMk);
        const std::wstring sid = L"11111111-2222-3333-4444-555555555555";
        MakeJsonl(sub + L"\\" + sid + L".jsonl", revert, 2000, 1000);
        const auto ti = ReadTranscriptInfoIn(projectsDir, cwd, sid, 0, 1000);
        CHECK(TranscriptDisplayTitle(ti) == L"What if my window lags",
              "ReadTranscriptInfoIn: the title is the LIVE first prompt, not the rewound-away 'test'");
        CHECK(ti.userPrompts.size() == 2 && ti.userPrompts[0] == L"What if my window lags" && ti.userPrompts[1] == L"audit b and then a",
              "ReadTranscriptInfoIn: the prompt list is the live branch only (no 'test', no interleaved orphan)");

        // (4) backward-compat: a transcript with NO leaf marker => empty set => EVERY line kept (the
        // legacy all-messages behavior); and a leaf naming an ABSENT node likewise degrades to keep-all
        // (never orphan the whole file off a bad pointer).
        const std::string noMarker =
            R"j({"type":"user","userType":"external","uuid":"x1","parentUuid":null,"message":{"content":"alpha"},"timestamp":"2026-06-26T11:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"x2","parentUuid":"x1","message":{"content":"beta"},"timestamp":"2026-06-26T11:01:00.000Z"})j" "\n";
        CHECK(ActiveBranchUuids(std::wstring{ noMarker.begin(), noMarker.end() }).empty(),
              "ActiveBranchUuids: no leafUuid marker => empty (caller keeps every line)");
        const std::string badLeaf = noMarker + R"j({"type":"last-prompt","leafUuid":"NONEXISTENT"})j" "\n";
        CHECK(ActiveBranchUuids(std::wstring{ badLeaf.begin(), badLeaf.end() }).empty(),
              "ActiveBranchUuids: a leaf naming an absent node => empty (never orphan the whole file)");
        const std::wstring pNoMarker = base + L"_nomarker.jsonl";
        MakeJsonl(pNoMarker, noMarker, 2000, 1000);
        const auto an = AnalyzeSessionTranscript(pNoMarker, 0);
        CHECK(an.userMsgs.size() == 2, "AnalyzeSessionTranscript: with no leaf marker, every message is kept (legacy all-messages behavior)");

        std::error_code ecR;
        std::filesystem::remove(std::filesystem::path{ pRevert }, ecR);
        std::filesystem::remove(std::filesystem::path{ pNoMarker }, ecR);
        std::filesystem::remove_all(std::filesystem::path{ projectsDir }, ecR);
    }

    // --- Conversation lineage: in-file /compact splits into previous + current segments -----------
    // A /compact writes a system/compact_boundary (parentUuid:null, logicalParentUuid = the
    // pre-compaction tail) + an isCompactSummary "continued from a previous conversation" bridge. The
    // active chain now CROSSES the boundary through logicalParentUuid (TestCompactionLifecycle pins
    // that), but the Messages list still restarts at it: the current Messages list is the
    // post-compaction segment (leaf-filtered, the summary bridge excluded); the pre-compaction segment
    // surfaces as a numbered "previous session". Mirrors the real session 3751c455.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_compact_" + std::to_wstring(::GetCurrentProcessId());
        const std::string compacted =
            R"j({"type":"user","userType":"external","uuid":"o1","parentUuid":null,"message":{"content":"old prompt one"},"timestamp":"2026-06-26T09:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"o2","parentUuid":"o1","message":{"content":"old prompt two"},"timestamp":"2026-06-26T09:05:00.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"B","parentUuid":null,"logicalParentUuid":"o2","compactMetadata":{"trigger":"manual","preTokens":409797,"postTokens":5012},"timestamp":"2026-06-26T09:06:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"S","parentUuid":"B","message":{"content":"This session is being continued from a previous conversation..."},"timestamp":"2026-06-26T09:06:01.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"n1","parentUuid":"S","message":{"content":"new prompt one"},"timestamp":"2026-06-26T09:10:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"n2","parentUuid":"n1","message":{"content":"new prompt two"},"timestamp":"2026-06-26T09:15:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","lastPrompt":"new prompt two","leafUuid":"n2"})j" "\n";

        // (1) the pure segment collector: 2 segments; seg0 = pre-compaction (labeled), seg1 = current.
        const auto segs = CollectConversationSegments(std::wstring{ compacted.begin(), compacted.end() });
        CHECK(segs.size() == 2, "CollectConversationSegments: a /compact boundary splits into 2 segments");
        CHECK(segs[0].userMsgs.size() == 2 && segs[0].userMsgs[0] == L"old prompt one" && segs[0].userMsgs[1] == L"old prompt two",
              "CollectConversationSegments: segment 0 = the pre-compaction prompts");
        CHECK(segs[0].label.find(L"compacted") != std::wstring::npos && segs[0].label.find(L"manual") != std::wstring::npos && segs[0].label.find(L"409k") != std::wstring::npos,
              "CollectConversationSegments: segment 0's label carries trigger + token counts");
        CHECK(segs[1].userMsgs.size() == 2 && segs[1].userMsgs[0] == L"new prompt one",
              "CollectConversationSegments: segment 1 = the current (post-compaction) prompts");

        // (2) AnalyzeSessionTranscript: current Messages = post-compaction only (leaf-filtered, summary
        // bridge excluded); the pre-compaction segment surfaces as exactly one previous session.
        const std::wstring pComp = base + L"_c.jsonl";
        MakeJsonl(pComp, compacted, 2000, 1000);
        const auto a = AnalyzeSessionTranscript(pComp, 0);
        CHECK(a.compacted, "AnalyzeSessionTranscript: a /compact session is flagged compacted");
        CHECK(a.userMsgs.size() == 2 && a.userMsgs[0] == L"new prompt one" && a.userMsgs[1] == L"new prompt two",
              "AnalyzeSessionTranscript: current Messages = post-compaction only (leaf-filtered; isCompactSummary bridge excluded)");
        bool leak = false;
        for (const auto& m : a.userMsgs)
        {
            if (m.find(L"continued from a previous") != std::wstring::npos)
            {
                leak = true;
            }
        }
        CHECK(!leak, "AnalyzeSessionTranscript: the isCompactSummary bridge does NOT leak into the Messages list");
        CHECK(a.previousSegments.size() == 1 && a.previousSegments[0].userMsgs.size() == 2 && a.previousSegments[0].userMsgs[0] == L"old prompt one",
              "AnalyzeSessionTranscript: the pre-compaction segment surfaces as one numbered previous session");

        // (3) a non-compacted session: one segment, not flagged, no previous.
        const std::string plain =
            R"j({"type":"user","userType":"external","uuid":"p1","parentUuid":null,"message":{"content":"hello there"},"timestamp":"2026-06-26T09:00:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"p1"})j" "\n";
        CHECK(CollectConversationSegments(std::wstring{ plain.begin(), plain.end() }).size() == 1, "CollectConversationSegments: a non-compacted session is one segment");
        const std::wstring pPlain = base + L"_p.jsonl";
        MakeJsonl(pPlain, plain, 2000, 1000);
        const auto ap = AnalyzeSessionTranscript(pPlain, 0);
        CHECK(!ap.compacted && ap.previousSegments.empty(), "AnalyzeSessionTranscript: a non-compacted session has no previous segments");

        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ pComp }, ec);
        std::filesystem::remove(std::filesystem::path{ pPlain }, ec);
    }

    // --- NormalizeRecapText: the one-true recap normalizer (shared by every recap reader) ----------
    CHECK(NormalizeRecapText(L"Did X. Next: Y. (disable recaps in /config)") == L"Did X. Next: Y.", "NormalizeRecapText: trailing disable hint + the space before it are stripped");
    CHECK(NormalizeRecapText(L"  spaced recap \n") == L"spaced recap", "NormalizeRecapText: surrounding whitespace/newlines trimmed");
    CHECK(NormalizeRecapText(L"no hint here") == L"no hint here", "NormalizeRecapText: a recap without the hint is unchanged");
    CHECK(NormalizeRecapText(L"(disable recaps in /config)") == L"", "NormalizeRecapText: a hint-only body normalizes to empty");
    CHECK(NormalizeRecapText(L"") == L"", "NormalizeRecapText: empty stays empty");

    // --- RecapFromTranscriptChunk: the PURE idle-recap extractor the observer's TAIL reader uses ------
    // The Fleet Observer reads an EXTERNAL session's recap from the transcript TAIL (the SAME region the
    // SessionScanner pulls a managed session's recap from — an external has no scanner cursor); this pure
    // helper does the per-chunk extraction (ReadTranscriptRecapTail = ReadFileTail + this). Tested with no
    // file IO. Mirrors ParseTranscriptDelta.recap / AnalyzeSessionTranscript semantics (shared
    // NormalizeRecapText, "last wins", "empty never clears"), PLUS the tail-specific tolerance of a
    // PARTIAL leading line (a tail read can begin mid-line).
    {
        const std::wstring one = LR"j({"type":"system","subtype":"away_summary","content":"Shipped the fix. Next: deploy. (disable recaps in /config)"})j" L"\n";
        CHECK(RecapFromTranscriptChunk(one) == L"Shipped the fix. Next: deploy.", "RecapFromTranscriptChunk: single away_summary captured + disable hint stripped");

        const std::wstring multi =
            std::wstring{ LR"j({"type":"system","subtype":"away_summary","content":"older recap"})j" } + L"\n" +
            LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"hi"}]}})j" + L"\n" +
            LR"j({"type":"system","subtype":"away_summary","content":"newer recap"})j" + L"\n";
        CHECK(RecapFromTranscriptChunk(multi) == L"newer recap", "RecapFromTranscriptChunk: the LAST away_summary in the chunk wins (newer supersedes)");

        CHECK(RecapFromTranscriptChunk(LR"j({"type":"assistant","message":{"stop_reason":"end_turn"}})j" L"\n").empty(),
              "RecapFromTranscriptChunk: a recap-less chunk yields \"\" (so an empty tail never clears a stored recap)");

        // A TAIL read can begin MID-LINE: the leading partial JSON fails json::Parse and is skipped, but
        // a COMPLETE away_summary after the first newline is still captured.
        const std::wstring partialLead =
            std::wstring{ LR"j(xt","text":"...a truncated assistant line from before the tail window..."}]}})j" } + L"\n" +
            LR"j({"type":"system","subtype":"away_summary","content":"recap after a partial leading line"})j" + L"\n";
        CHECK(RecapFromTranscriptChunk(partialLead) == L"recap after a partial leading line",
              "RecapFromTranscriptChunk: a partial leading line (tail starting mid-line) is skipped; a complete recap after it is captured");

        CHECK(RecapFromTranscriptChunk(L"").empty(), "RecapFromTranscriptChunk: empty chunk -> empty");
    }

    // --- LastActivityMsFromTranscriptChunk: line-derived last-activity (ignores untimestamped state) --
    // The Fleet Observer feeds SessionInfo.convLastActivityUnixMs from THIS, not the file mtime: a
    // `claude --resume` + a /model / permission-mode / shell-cwd change APPEND UNTIMESTAMPED trailer
    // lines (last-prompt/mode/permission-mode) that bump the file mtime WITHOUT being conversation
    // activity — so a restored tab focused after a restart would otherwise read "active just now" (it
    // only resumed; measured live: 7–32 h gaps between the last real line and the mtime). This is the
    // PURE extractor (no file IO): the NEWEST timestamp among non-meta/compact/sidechain user/assistant
    // lines. Mirrors TranscriptStore::QuickRowFacts (the Sessions browser's line-derived last-activity).
    {
        const std::wstring userEarly = LR"j({"type":"user","userType":"external","message":{"content":"hi"},"timestamp":"2026-02-01T10:00:00.000Z"})j" L"\n";
        const std::wstring asstLate = LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"done"}]},"timestamp":"2026-02-01T10:05:00.000Z"})j" L"\n";
        // The untimestamped trailer/state lines `claude --resume` and mode/permission changes append:
        const std::wstring trailers =
            LR"j({"type":"last-prompt","sessionId":"x"})j" L"\n"
            LR"j({"type":"mode","mode":"default","sessionId":"x"})j" L"\n"
            LR"j({"type":"permission-mode","permissionMode":"bypassPermissions","sessionId":"x"})j" L"\n";

        const int64_t both = LastActivityMsFromTranscriptChunk(userEarly + asstLate);
        const int64_t early = LastActivityMsFromTranscriptChunk(userEarly);
        const int64_t late = LastActivityMsFromTranscriptChunk(asstLate);
        CHECK(both > 0 && early > 0 && late > 0, "LastActivityMsFromTranscriptChunk: timestamped user/assistant lines yield a positive ms");
        CHECK(both == late, "LastActivityMsFromTranscriptChunk: the NEWEST conversation timestamp wins (assistant @10:05 > user @10:00)");
        CHECK(late > early, "LastActivityMsFromTranscriptChunk: a later ISO timestamp parses to a greater ms (sanity on the parse)");

        // THE BUG: the untimestamped resume/mode/permission trailer lines must NOT change the answer (the
        // file mtime would jump to resume-time; the line-derived value must stay at the last REAL line).
        CHECK(LastActivityMsFromTranscriptChunk(userEarly + asstLate + trailers) == both,
              "LastActivityMsFromTranscriptChunk: untimestamped resume/mode/permission trailer lines are IGNORED (the fix)");
        CHECK(LastActivityMsFromTranscriptChunk(trailers) == 0,
              "LastActivityMsFromTranscriptChunk: a chunk of only untimestamped state lines yields 0 (-> caller falls back to mtime)");

        // A fork copies its parent's tail VERBATIM (old stamps); a newer real line still wins (max, not last-seen).
        CHECK(LastActivityMsFromTranscriptChunk(asstLate + userEarly) == late,
              "LastActivityMsFromTranscriptChunk: newest wins even when an OLDER stamp appears last (fork-copied tail)");

        // The away_summary RECAP (type "system") is written WHILE idle (~5 min after the last real line):
        // it is NOT conversation activity, so a timestamped system line is excluded.
        const std::wstring recapSys = LR"j({"type":"system","subtype":"away_summary","content":"recap","timestamp":"2026-02-01T10:30:00.000Z"})j" L"\n";
        CHECK(LastActivityMsFromTranscriptChunk(userEarly + recapSys) == early,
              "LastActivityMsFromTranscriptChunk: a timestamped away_summary system line does NOT count as activity");

        // Meta / sidechain (subagent) lines are excluded too (mirrors ReadTranscriptInfo / ParseTranscriptDelta).
        const std::wstring metaLine = LR"j({"type":"user","isMeta":true,"message":{"content":"<command>"},"timestamp":"2026-02-01T11:00:00.000Z"})j" L"\n";
        const std::wstring sideLine = LR"j({"type":"assistant","isSidechain":true,"message":{"content":[{"type":"text","text":"sub"}]},"timestamp":"2026-02-01T11:00:00.000Z"})j" L"\n";
        CHECK(LastActivityMsFromTranscriptChunk(userEarly + metaLine) == early, "LastActivityMsFromTranscriptChunk: isMeta lines are skipped");
        CHECK(LastActivityMsFromTranscriptChunk(userEarly + sideLine) == early, "LastActivityMsFromTranscriptChunk: isSidechain (subagent) lines are skipped");

        // A TAIL read can begin MID-LINE: the partial leading JSON fails to parse and is skipped; a
        // complete conversation line after it is still captured.
        const std::wstring partialLead = std::wstring{ LR"j(...","text":"a truncated line"}]},"timestamp":"2020-01-01T00:00:00.000Z"})j" } + L"\n" + asstLate;
        CHECK(LastActivityMsFromTranscriptChunk(partialLead) == late,
              "LastActivityMsFromTranscriptChunk: a partial leading line (tail starting mid-line) is skipped; a complete line after it is captured");

        CHECK(LastActivityMsFromTranscriptChunk(L"") == 0, "LastActivityMsFromTranscriptChunk: empty chunk -> 0");
    }

    // --- TurnBoundariesFromTranscriptChunk: the MOST RECENT sort's two instants (turn START / turn END) --
    // The order the user asked for: "sorted only by start of turn (user sends turn) and end of turn
    // (assistant finished turn)". Only a REAL human prompt line moves the START and only a turn-ENDING
    // line (a terminal stop_reason assistant line, or the user's Esc-interrupt marker) moves the END.
    // Everything MOST ACTIVE reacts to mid-turn — tool_use assistant lines, tool_result user lines,
    // subagent side-file activity — is invisible here, which is exactly what makes the order sharper.
    {
        const std::wstring prompt = LR"j({"type":"user","userType":"external","message":{"role":"user","content":"fix the tests"},"timestamp":"2026-02-01T10:00:00.000Z"})j" L"\n";
        const std::wstring toolUse = LR"j({"type":"assistant","message":{"stop_reason":"tool_use","content":[{"type":"tool_use","name":"Bash","input":{"command":"ls"}}]},"timestamp":"2026-02-01T10:01:00.000Z"})j" L"\n";
        const std::wstring toolResult = LR"j({"type":"user","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t1","content":"ok"}]},"timestamp":"2026-02-01T10:02:00.000Z"})j" L"\n";
        const std::wstring endTurn = LR"j({"type":"assistant","message":{"stop_reason":"end_turn","content":[{"type":"text","text":"done"}]},"timestamp":"2026-02-01T10:05:00.000Z"})j" L"\n";
        const int64_t promptMs = LastActivityMsFromTranscriptChunk(prompt);
        const int64_t endMs = LastActivityMsFromTranscriptChunk(endTurn);
        int64_t st = -1, en = -1;
        TurnBoundariesFromTranscriptChunk(prompt + toolUse + toolResult + endTurn, st, en);
        CHECK(st == promptMs, "TurnBoundaries: the START is the real human prompt's timestamp");
        CHECK(en == endMs, "TurnBoundaries: the END is the terminal end_turn assistant line's timestamp");

        // THE POINT: tool traffic stamped AFTER the last boundary (a background task's tool_use +
        // tool_result at 10:06/10:07, newer than the 10:05 end_turn) must move NEITHER boundary — while
        // last-activity (MOST ACTIVE's key) DOES follow it to 10:07. That divergence is the whole feature.
        const std::wstring toolUseLate = LR"j({"type":"assistant","message":{"stop_reason":"tool_use","content":[{"type":"tool_use","name":"Bash","input":{"command":"git status"}}]},"timestamp":"2026-02-01T10:06:00.000Z"})j" L"\n";
        const std::wstring toolResultLate = LR"j({"type":"user","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t2","content":"clean"}]},"timestamp":"2026-02-01T10:07:00.000Z"})j" L"\n";
        int64_t st2 = -1, en2 = -1;
        TurnBoundariesFromTranscriptChunk(prompt + endTurn + toolUseLate + toolResultLate, st2, en2);
        CHECK(st2 == promptMs && en2 == endMs, "TurnBoundaries: a LATER tool_use assistant line + tool_result user line move NEITHER boundary (mid-turn activity is invisible)");
        CHECK(LastActivityMsFromTranscriptChunk(prompt + endTurn + toolUseLate + toolResultLate) == LastActivityMsFromTranscriptChunk(toolResultLate),
              "LastActivityMsFromTranscriptChunk: still follows the newest conversation line (the later tool_result) — the shared walk did not change last-activity, and this is exactly where MOST ACTIVE and MOST RECENT diverge");

        // A newer prompt after the end: START > END (a turn is in flight) — the newer boundary wins the sort.
        const std::wstring prompt2 = LR"j({"type":"user","userType":"external","message":{"role":"user","content":"and the docs"},"timestamp":"2026-02-01T10:10:00.000Z"})j" L"\n";
        int64_t st3 = -1, en3 = -1;
        TurnBoundariesFromTranscriptChunk(prompt + endTurn + prompt2 + toolUse, st3, en3);
        CHECK(st3 == LastActivityMsFromTranscriptChunk(prompt2) && en3 == endMs, "TurnBoundaries: a newer prompt advances the START past the END (turn in flight)");

        // The Esc-interrupt marker — a USER line the prompt-noise filters drop — ENDS the turn (no clean
        // Stop follows it), timed by its own line; it never reads as a prompt START.
        const std::wstring interrupted = LR"j({"type":"user","message":{"role":"user","content":"[Request interrupted by user for tool use]"},"timestamp":"2026-02-01T10:12:00.000Z"})j" L"\n";
        int64_t st4 = -1, en4 = -1;
        TurnBoundariesFromTranscriptChunk(prompt + endTurn + prompt2 + toolUse + interrupted, st4, en4);
        CHECK(en4 == LastActivityMsFromTranscriptChunk(interrupted), "TurnBoundaries: the [Request interrupted by user...] marker is a turn END");
        CHECK(st4 == LastActivityMsFromTranscriptChunk(prompt2), "TurnBoundaries: the interrupt marker never counts as a START");

        // A slash-command echo (IsNoiseUserPrompt noise — the registry's own hook-prompt filter) and a
        // sidechain (subagent) end_turn are excluded, like everywhere else.
        const std::wstring cmdEcho = LR"j({"type":"user","message":{"role":"user","content":"<command-name>/clear</command-name>\n<command-message>clear</command-message>\n<command-args></command-args>"},"timestamp":"2026-02-01T10:20:00.000Z"})j" L"\n";
        const std::wstring sideEnd = LR"j({"type":"assistant","isSidechain":true,"message":{"stop_reason":"end_turn","content":[{"type":"text","text":"sub done"}]},"timestamp":"2026-02-01T10:21:00.000Z"})j" L"\n";
        int64_t st5 = -1, en5 = -1;
        TurnBoundariesFromTranscriptChunk(prompt + endTurn + cmdEcho + sideEnd, st5, en5);
        CHECK(st5 == promptMs && en5 == endMs, "TurnBoundaries: a slash-command echo and a sidechain (subagent) end_turn move neither boundary");

        // Every terminal stop_reason ends a turn (IsTerminalStopReason), not just end_turn.
        const std::wstring maxTok = LR"j({"type":"assistant","message":{"stop_reason":"max_tokens","content":[{"type":"text","text":"..."}]},"timestamp":"2026-02-01T10:30:00.000Z"})j" L"\n";
        int64_t st6 = -1, en6 = -1;
        TurnBoundariesFromTranscriptChunk(prompt + endTurn + maxTok, st6, en6);
        CHECK(en6 == LastActivityMsFromTranscriptChunk(maxTok), "TurnBoundaries: a max_tokens stop_reason is a turn END too (IsTerminalStopReason)");

        int64_t st7 = -1, en7 = -1;
        TurnBoundariesFromTranscriptChunk(L"", st7, en7);
        CHECK(st7 == 0 && en7 == 0, "TurnBoundaries: empty chunk -> 0/0 (no turn evidence)");
    }

    // --- AnalyzeSessionTranscript: the idle RECAP (away_summary) is captured into .awaySummary -------
    // The summary panel / Sessions detail / copyable Summary read SessionSummary.awaySummary. The LAST
    // away_summary wins (a session that went idle, came back, and went idle again has a fresher recap),
    // and the "(disable recaps in /config)" UI hint is stripped. A recap is NOT a user message — it must
    // never leak into the numbered Messages list.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring pRecap = std::wstring{ tmp } + L"am_recap_" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl";
        MakeJsonl(pRecap,
                  R"j({"type":"user","userType":"external","message":{"content":"start the work"},"timestamp":"2026-02-01T10:00:00.000Z"})j" "\n"
                  R"j({"type":"system","subtype":"away_summary","content":"Old recap. (disable recaps in /config)","timestamp":"2026-02-01T10:30:00.000Z"})j" "\n"
                  R"j({"type":"user","userType":"external","message":{"content":"keep going"},"timestamp":"2026-02-01T11:00:00.000Z"})j" "\n"
                  R"j({"type":"system","subtype":"away_summary","content":"We did the work; next is to ship it. (disable recaps in /config)","timestamp":"2026-02-01T11:30:00.000Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pRecap, 0);
        CHECK(a.awaySummary == L"We did the work; next is to ship it.", "AnalyzeSessionTranscript: the LATEST away_summary wins + the disable hint is stripped");
        CHECK(a.userMsgs.size() == 2, "AnalyzeSessionTranscript: the two recap lines stay OUT of the Messages list (only the 2 typed prompts)");

        // The shared text box renders a "Recap:" section above the Messages, with the label INLINE with
        // the prose (one line, no wasted break) — "Recap: <text>", not "Recap:\n<text>".
        const auto box = RenderSessionSummaryBox(a, L"sid-recap", L"K:\\x", pRecap, L"claude --resume sid-recap", L"", L"", L"", /*full*/ true);
        CHECK(box.find(L"Recap: We did the work; next is to ship it.") != std::wstring::npos, "RenderSessionSummaryBox: the recap label is INLINE with the prose (one line, no break)");
        CHECK(box.find(L"Recap:") < box.find(L"start the work"), "RenderSessionSummaryBox: the Recap section sits ABOVE the numbered user messages");

        std::error_code ecR;
        std::filesystem::remove(std::filesystem::path{ pRecap }, ecR);
    }

    // --- the recap is shown in FULL — never length-capped (unlike the numbered messages, which cap at
    // 240 chars in this one-line box). A recap far longer than that cap renders whole, no "...".
    {
        SessionSummary big;
        big.found = true;
        big.userMsgs.push_back(std::wstring(500, L'M')); // a long MESSAGE: still capped at 240 (control)
        big.awaySummary = std::wstring(800, L'R') + L" RECAP_TAIL_MARKER"; // a long RECAP: shown whole
        const auto box = RenderSessionSummaryBox(big, L"id", L"K:\\x", L"t.jsonl", L"claude --resume id", L"", L"", L"", /*full*/ false);
        // Isolate the recap line: from "Recap: " up to the section separator before the Messages.
        const size_t rp = box.find(L"Recap: ");
        const size_t sepAfter = rp == std::wstring::npos ? std::wstring::npos : box.find(kSummarySepMark, rp);
        const std::wstring recapLine = rp == std::wstring::npos ? L"" : box.substr(rp, sepAfter == std::wstring::npos ? std::wstring::npos : sepAfter - rp);
        CHECK(recapLine.find(L"RECAP_TAIL_MARKER") != std::wstring::npos, "RenderSessionSummaryBox: a long recap (>240) is rendered in FULL (its tail survives)");
        CHECK(!recapLine.empty() && recapLine.find(L"...") == std::wstring::npos, "RenderSessionSummaryBox: the recap line carries NO '...' truncation");
        CHECK(box.find(L"MMM...") != std::wstring::npos || box.find(L"...") != std::wstring::npos, "RenderSessionSummaryBox: a long numbered MESSAGE is still capped (control — the cap applies to messages, not the recap)");
    }

    // --- AnalyzeSessionTranscript: a Skill tool_use -> the "Skills Loaded" summary section, and the
    // artifacts block renders Skills Loaded / Files Created / Files Edited / Files Read (in THAT order).
    // A Skill tool_use carries the loaded skill's name in input.skill; names are deduped + sorted like
    // the file lists and never leak into the numbered Messages (they are assistant tool calls, not
    // typed prompts). A Write's tool_result classifies created-vs-edited; a plain Read stays under Read.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring pSkill = std::wstring{ tmp } + L"am_skill_" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl";
        MakeJsonl(pSkill,
                  R"j({"type":"user","userType":"external","message":{"content":"do the thing"},"timestamp":"2026-03-01T10:00:00.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"s1","name":"Skill","input":{"skill":"git-grep"}}]},"timestamp":"2026-03-01T10:00:01.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"s2","name":"Skill","input":{"skill":"codex-cli","args":"review foo.cpp"}}]},"timestamp":"2026-03-01T10:00:02.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"s3","name":"Skill","input":{"skill":"git-grep"}}]},"timestamp":"2026-03-01T10:00:03.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"r1","name":"Read","input":{"file_path":"/work/readonly.txt"}}]},"timestamp":"2026-03-01T10:00:04.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"w1","name":"Write","input":{"file_path":"/work/created.txt"}}]},"timestamp":"2026-03-01T10:00:05.000Z"})j" "\n"
                  R"j({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"w1","content":"File created successfully at: /work/created.txt"}]},"timestamp":"2026-03-01T10:00:06.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"e1","name":"Edit","input":{"file_path":"/work/edited.txt"}}]},"timestamp":"2026-03-01T10:00:07.000Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pSkill, 0);
        CHECK(a.skillsLoaded.size() == 2, "AnalyzeSessionTranscript: a repeated Skill load is de-duplicated (git-grep loaded twice -> one entry)");
        CHECK(a.skillsLoaded.size() == 2 && a.skillsLoaded[0] == L"codex-cli" && a.skillsLoaded[1] == L"git-grep",
              "AnalyzeSessionTranscript: skillsLoaded is sorted (codex-cli before git-grep)");
        CHECK(a.userMsgs.size() == 1, "AnalyzeSessionTranscript: Skill tool calls never leak into the numbered Messages");
        CHECK(a.filesCreated.size() == 1 && a.filesCreated[0] == L"created.txt", "AnalyzeSessionTranscript: the Write with a 'File created' result -> Files Created (control)");
        CHECK(a.filesEdited.size() == 1 && a.filesEdited[0] == L"edited.txt", "AnalyzeSessionTranscript: the Edit -> Files Edited (control)");
        CHECK(a.filesRead.size() == 1 && a.filesRead[0] == L"readonly.txt", "AnalyzeSessionTranscript: the read-only file -> Files Read (control)");

        const auto box = RenderSessionSummaryBox(a, L"sid-skill", L"/work", pSkill, L"claude --resume sid-skill", L"", L"", L"", /*full*/ true);
        const size_t pSkills = box.find(L"Skills Loaded:");
        const size_t pCreated = box.find(L"Files Created:");
        const size_t pEdited = box.find(L"Files Edited:");
        const size_t pRead = box.find(L"Files Read:");
        CHECK(pSkills != std::wstring::npos, "RenderSessionSummaryBox: a Skills Loaded section is emitted when skills were loaded");
        CHECK(box.find(L"* codex-cli") != std::wstring::npos && box.find(L"* git-grep") != std::wstring::npos,
              "RenderSessionSummaryBox: each loaded skill is listed under Skills Loaded");
        CHECK(pSkills != std::wstring::npos && pCreated != std::wstring::npos && pEdited != std::wstring::npos && pRead != std::wstring::npos &&
                  pSkills < pCreated && pCreated < pEdited && pEdited < pRead,
              "RenderSessionSummaryBox: the artifacts block order is Skills Loaded < Files Created < Files Edited < Files Read");

        std::error_code ecS;
        std::filesystem::remove(std::filesystem::path{ pSkill }, ecS);
    }

    // --- Agentmaster: a file inside the session SCRATCHPAD (`<temp>\claude\<encoded-cwd>\<session-id>\
    // scratchpad\…`) is labeled `scratchpad/<basename>` in the summary's file lists — sessions write to
    // the scratchpad constantly, and a bare "complex_nan_act.cs" could not say whether the REPO file or
    // the scratch copy was touched. Every other path stays a bare basename; a repo-owned folder that
    // merely happens to be NAMED scratchpad is not the session scratchpad; and each list sorts its
    // scratchpad labels LAST so the scratch files read as one trailing group.
    {
        // The pure label rule.
        CHECK(SeSummaryFileLabel(L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\K--source-Agentmaster\\58d686c8-5e36-48ae-9c97-18b196345695\\scratchpad\\complex_nan_act.cs") == L"scratchpad/complex_nan_act.cs",
              "SeSummaryFileLabel: a Windows session-scratchpad file -> scratchpad/<basename>");
        CHECK(SeSummaryFileLabel(L"/tmp/claude/K--source-x/sid/scratchpad/x.py") == L"scratchpad/x.py", "SeSummaryFileLabel: the POSIX form of the same shape qualifies too");
        CHECK(SeSummaryFileLabel(L"C:\\Temp\\CLAUDE\\enc\\sid\\SCRATCHPAD\\x.py") == L"scratchpad/x.py", "SeSummaryFileLabel: the two folder names compare case-insensitively + the label prefix is normalized lowercase");
        CHECK(SeSummaryFileLabel(L"C:\\Temp\\claude\\enc\\sid\\scratchpad\\sub\\x.py") == L"scratchpad/x.py", "SeSummaryFileLabel: a file NESTED below the scratchpad still reads scratchpad/<basename> (the leaf, not the sub-path)");
        CHECK(SeSummaryFileLabel(L"C:\\Temp\\claude\\enc\\other-session\\scratchpad\\brief.md") == L"scratchpad/brief.md", "SeSummaryFileLabel: ANY session's scratchpad qualifies (a successor reading its predecessor's briefing)");
        CHECK(SeSummaryFileLabel(L"K:\\repo\\scratchpad\\x.py") == L"x.py", "SeSummaryFileLabel: a repo folder merely NAMED scratchpad is not the session scratchpad -> bare basename");
        CHECK(SeSummaryFileLabel(L"K:\\claude\\enc\\scratchpad\\x.py") == L"x.py", "SeSummaryFileLabel: claude/<one>/scratchpad is not the shape (exactly two components sit between) -> bare basename");
        CHECK(SeSummaryFileLabel(L"K:\\repo\\src\\x.py") == L"x.py" && SeSummaryFileLabel(L"x.py") == L"x.py", "SeSummaryFileLabel: an ordinary path / a bare name -> the basename (the session-end.js look, unchanged)");
        CHECK(SeSummaryFileLabel(L"C:\\Temp\\claude\\enc\\sid\\scratchpad") == L"scratchpad", "SeSummaryFileLabel: the scratchpad dir ITSELF (nothing beneath it) is just a leaf named scratchpad");
        CHECK(SeSummaryFileLabel(L"C:\\Temp\\claude\\\\enc\\sid\\scratchpad\\x.py") == L"scratchpad/x.py", "SeSummaryFileLabel: a doubled separator yields no empty component (the shape still matches)");
        // The list order: plain labels first (ordinal), then the scratchpad group (ordinal).
        CHECK(SeSummaryLabelLess(L"zeta.txt", L"scratchpad/a.txt") && !SeSummaryLabelLess(L"scratchpad/a.txt", L"zeta.txt"), "SeSummaryLabelLess: a plain label sorts BEFORE any scratchpad label, even past it ordinally");
        CHECK(SeSummaryLabelLess(L"a.txt", L"b.txt") && SeSummaryLabelLess(L"scratchpad/a.txt", L"scratchpad/b.txt"), "SeSummaryLabelLess: ordinal within each group");
        CHECK(!SeSummaryLabelLess(L"scratchpad", L"a.txt") && SeSummaryLabelLess(L"a.txt", L"scratchpad"), "SeSummaryLabelLess: a bare leaf named scratchpad (no slash) is a PLAIN label");

        // End to end through the analyzer + the shared box: a scratch file and a repo file with the SAME
        // basename are BOTH listed (distinct labels — they no longer collapse into one basename).
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring pScratch = std::wstring{ tmp } + L"am_scratchlabel_" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl";
        MakeJsonl(pScratch,
                  R"j({"type":"user","userType":"external","message":{"content":"port the NaN activation"},"timestamp":"2026-03-01T10:00:00.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"w1","name":"Write","input":{"file_path":"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\K--source-Agentmaster\\58d686c8-5e36-48ae-9c97-18b196345695\\scratchpad\\complex_nan_act.cs"}}]},"timestamp":"2026-03-01T10:00:01.000Z"})j" "\n"
                  R"j({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"w1","content":"File created successfully at: C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\K--source-Agentmaster\\58d686c8-5e36-48ae-9c97-18b196345695\\scratchpad\\complex_nan_act.cs"}]},"timestamp":"2026-03-01T10:00:02.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"w2","name":"Write","input":{"file_path":"K:\\source\\Agentmaster\\src\\complex_nan_act.cs"}}]},"timestamp":"2026-03-01T10:00:03.000Z"})j" "\n"
                  R"j({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"w2","content":"File created successfully at: K:\\source\\Agentmaster\\src\\complex_nan_act.cs"}]},"timestamp":"2026-03-01T10:00:04.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"e1","name":"Edit","input":{"file_path":"/tmp/claude/K--source-x/sid/scratchpad/notes.md"}}]},"timestamp":"2026-03-01T10:00:05.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"r1","name":"Read","input":{"file_path":"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\enc\\sid\\scratchpad\\sub\\deep.txt"}}]},"timestamp":"2026-03-01T10:00:06.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"r2","name":"Read","input":{"file_path":"K:\\repo\\zeta.txt"}}]},"timestamp":"2026-03-01T10:00:07.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"r3","name":"Read","input":{"file_path":"K:\\repo\\scratchpad\\local.txt"}}]},"timestamp":"2026-03-01T10:00:08.000Z"})j" "\n"
                  R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"r4","name":"Read","input":{"file_path":"K:\\claude\\enc\\scratchpad\\one.txt"}}]},"timestamp":"2026-03-01T10:00:09.000Z"})j" "\n",
                  1000, 1000);
        const auto a = AnalyzeSessionTranscript(pScratch, 0);
        CHECK(a.filesCreated.size() == 2 && a.filesCreated[0] == L"complex_nan_act.cs" && a.filesCreated[1] == L"scratchpad/complex_nan_act.cs",
              "AnalyzeSessionTranscript: the repo file AND its scratchpad namesake are BOTH created entries (distinct labels), repo first");
        CHECK(a.filesEdited.size() == 1 && a.filesEdited[0] == L"scratchpad/notes.md", "AnalyzeSessionTranscript: an Edit of a (POSIX-form) scratchpad file -> scratchpad/<basename> under Files Edited");
        CHECK(a.filesRead.size() == 4 && a.filesRead[0] == L"local.txt" && a.filesRead[1] == L"one.txt" && a.filesRead[2] == L"zeta.txt" && a.filesRead[3] == L"scratchpad/deep.txt",
              "AnalyzeSessionTranscript: Files Read = the plain labels (ordinal; the repo-owned scratchpad folder + the one-between shape stay bare) THEN the scratchpad group");

        const auto box = RenderSessionSummaryBox(a, L"sid-scratch", L"K:\\source\\Agentmaster", pScratch, L"claude --resume sid-scratch", L"", L"", L"", /*full*/ true);
        CHECK(box.find(L"* scratchpad/complex_nan_act.cs") != std::wstring::npos && box.find(L"* complex_nan_act.cs") != std::wstring::npos,
              "RenderSessionSummaryBox: the scratch copy renders as '* scratchpad/<basename>' beside the plain '* <basename>' of the repo file");
        CHECK(box.find(L"* zeta.txt") != std::wstring::npos && box.find(L"* scratchpad/deep.txt") != std::wstring::npos && box.find(L"* zeta.txt") < box.find(L"* scratchpad/deep.txt"),
              "RenderSessionSummaryBox: within Files Read the scratchpad entry renders AFTER every plain entry");

        std::error_code ecL;
        std::filesystem::remove(std::filesystem::path{ pScratch }, ecL);
    }
}

// "YYYY\\MM\\DD" in LOCAL time for a unix-ms instant — mirrors ProcessInspect's CodexDayDirLocal
// (same Win32 conversion, so the date dir the test CREATES matches the one the resolver GLOBS).
static std::wstring TestCodexDayDir(int64_t unixMs)
{
    ULARGE_INTEGER u;
    u.QuadPart = static_cast<uint64_t>(unixMs) * 10000ull + 116444736000000000ull;
    FILETIME ut;
    ut.dwLowDateTime = u.LowPart;
    ut.dwHighDateTime = u.HighPart;
    FILETIME lt{};
    ::FileTimeToLocalFileTime(&ut, &lt);
    SYSTEMTIME st{};
    ::FileTimeToSystemTime(&lt, &st);
    wchar_t buf[16]{};
    ::swprintf(buf, 16, L"%04u\\%02u\\%02u", st.wYear, st.wMonth, st.wDay);
    return buf;
}

// Agentmaster Phase C1: Codex (OpenAI Codex CLI) observe-only enrichment. Covers the PURE
// primitives (ParseCodexFacts / CodexRolloutUuid / ParseCodexRolloutText) + the file-read
// (ReadCodexRolloutInfo) + the date-sharded resolution (ResolveCodexSessionIn) over a temp home.
void TestCodexObserve()
{
    std::wprintf(L"Codex (Phase C1) facts/uuid/rollout parse + resolution:\n");
    using Env = std::unordered_map<std::wstring, std::wstring>;

    // --- ParseCodexFacts: flags (--model/-m, --sandbox/-s, --ask-for-approval/-a), env, resume ---
    {
        CodexProcessFacts f;
        Env env{ { L"WT_SESSION", L"wt-9" }, { L"AM_SESSION", L"am-9" }, { L"CODEX_HOME", L"D:/cx" } };
        ParseCodexFacts(L"codex --model gpt-5.5 --sandbox danger-full-access --ask-for-approval never", env, f);
        CHECK(f.model == L"gpt-5.5", "codex facts model from --model");
        CHECK(f.sandbox == L"danger-full-access", "codex facts sandbox from --sandbox");
        CHECK(f.approvalMode == L"never", "codex facts approval from --ask-for-approval");
        CHECK(f.wtSession == L"wt-9" && f.amSession == L"am-9", "codex facts WT_SESSION + AM_SESSION");
        CHECK(f.codexHome == L"D:/cx", "codex facts CODEX_HOME from env");
        CHECK(f.resumeTarget.empty(), "fresh codex launch has no resume target");
    }
    {
        CodexProcessFacts f;
        ParseCodexFacts(L"codex -m o3 -s read-only -a on-request", {}, f);
        CHECK(f.model == L"o3", "codex facts model from -m");
        CHECK(f.sandbox == L"read-only", "codex facts sandbox from -s");
        CHECK(f.approvalMode == L"on-request", "codex facts approval from -a");
    }
    {
        CodexProcessFacts f;
        ParseCodexFacts(L"codex", {}, f); // bare: config.toml carries everything -> nothing on the cmdline
        CHECK(f.model.empty() && f.sandbox.empty() && f.approvalMode.empty() && f.resumeTarget.empty(), "bare codex cmdline -> empty parsed facts");
    }
    {
        CodexProcessFacts f;
        ParseCodexFacts(L"codex resume 019d8aa3-10a5-7273-ae65-a62cba4b63de", {}, f);
        CHECK(f.resumeTarget == L"019d8aa3-10a5-7273-ae65-a62cba4b63de", "codex `resume <guid>` -> authoritative resumeTarget");
        CodexProcessFacts g;
        ParseCodexFacts(L"codex resume --last", {}, g);
        CHECK(g.resumeTarget.empty(), "codex `resume --last` -> no explicit id (cwd discovery)");
    }

    // --- CodexRolloutUuid: the trailing 36-char UUIDv7 of a rollout stem ---
    CHECK(CodexRolloutUuid(L"rollout-2026-04-14T09-17-15-019d8aa3-10a5-7273-ae65-a62cba4b63de") == L"019d8aa3-10a5-7273-ae65-a62cba4b63de", "uuid from a real rollout stem");
    CHECK(CodexRolloutUuid(L"rollout-2026-04-14T09-17-15-not-a-guid-here-xxxx-xxxxxxxxxxxx").empty(), "non-guid tail -> empty");
    CHECK(CodexRolloutUuid(L"short").empty(), "too-short stem -> empty");

    // --- ParseCodexRolloutText: model/effort/sandbox/approval (turn_context), title + prompts
    //     (event_msg/user_message), and the AGENTS.md response_item user message is IGNORED ---
    {
        const std::string roll =
            R"({"type":"session_meta","payload":{"id":"019d8aa3-10a5-7273-ae65-a62cba4b63de","cwd":"K:/AmCodexTest/proj"}})" "\n"
            R"({"type":"turn_context","payload":{"model":"gpt-5.5","approval_policy":"never","sandbox_policy":{"type":"danger-full-access"},"collaboration_mode":{"settings":{"reasoning_effort":"xhigh"}}}})" "\n"
            R"({"type":"response_item","payload":{"type":"message","role":"user","content":[{"type":"input_text","text":"# AGENTS.md instructions for K:/AmCodexTest/proj"}]}})" "\n"
            R"({"type":"event_msg","payload":{"type":"user_message","message":"First real question\nsecond line"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"agent_message","message":"an answer"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"user_message","message":"Second question"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"task_complete","turn_id":"t","last_agent_message":"done"}})" "\n";
        const std::wstring wide(roll.begin(), roll.end()); // ASCII content -> safe narrow->wide
        CodexRolloutInfo info;
        ParseCodexRolloutText(wide, false, 100, info);
        CHECK(info.cwd == L"K:/AmCodexTest/proj", "rollout cwd from session_meta");
        CHECK(info.model == L"gpt-5.5", "rollout model from turn_context");
        CHECK(info.effort == L"xhigh", "rollout effort from collaboration_mode.settings.reasoning_effort");
        CHECK(info.sandbox == L"danger-full-access", "rollout sandbox from sandbox_policy.type");
        CHECK(info.approvalMode == L"never", "rollout approval from approval_policy");
        CHECK(info.title == L"First real question", "title = first user_message, first line");
        CHECK(info.userPrompts.size() == 2, "two human prompts (AGENTS.md response_item ignored)");
        CHECK(info.userPrompts.size() == 2 && info.userPrompts[0] == L"First real question\nsecond line", "first prompt full text");
        CHECK(info.userPrompts.size() == 2 && info.userPrompts[1] == L"Second question", "second prompt");
    }

    // --- ReadCodexRolloutInfo over a temp FILE (path-direct; validates read + timing wiring) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_codex_file_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ root }, ec);
        const std::wstring path = root + L"\\rollout-2025-06-15T10-00-00-019d8aa3-10a5-7273-ae65-a62cba4b63de.jsonl";
        const std::string roll =
            R"({"type":"session_meta","payload":{"cwd":"K:/AmCodexTest/proj"}})" "\n"
            R"({"type":"turn_context","payload":{"model":"gpt-5.5"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"user_message","message":"hello codex"}})" "\n";
        MakeJsonl(path, roll, 7000, 3000);
        const auto info = ReadCodexRolloutInfo(path, 0, 100);
        CHECK(info.found, "ReadCodexRolloutInfo found the file");
        CHECK(info.createdUnixMs == 3000 && info.lastActivityUnixMs == 7000, "rollout ctime/mtime");
        CHECK(info.title == L"hello codex" && info.model == L"gpt-5.5", "rollout title + model from file");
        CHECK(!ReadCodexRolloutInfo(root + L"\\nope.jsonl", 0, 100).found, "missing rollout -> not found");
        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }

    // --- ResolveCodexSessionIn over a temp CODEX_HOME (date-sharded glob + cwd-confirm + pick) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring home = std::wstring{ tmp } + L"am_codex_home_" + std::to_wstring(::GetCurrentProcessId());
        const int64_t startMs = 1750000000000LL; // a fixed instant; the day dir is derived locally from it
        const std::wstring sdir = home + L"\\sessions\\" + TestCodexDayDir(startMs);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ sdir }, ec);
        const std::string metaMine = R"({"type":"session_meta","payload":{"cwd":"K:/AmCodexTest/proj"}})" "\n";
        const std::string metaOther = R"({"type":"session_meta","payload":{"cwd":"K:/Other/dir"}})" "\n";
        const std::wstring uuidMine = L"019d8aa3-10a5-7273-ae65-a62cba4b63de";
        const std::wstring uuidOld = L"019d0000-0000-7000-8000-000000000000";
        const std::wstring uuidOther = L"019dffff-ffff-7fff-bfff-ffffffffffff";
        MakeJsonl(sdir + L"\\rollout-x-" + uuidMine + L".jsonl", metaMine, startMs, startMs); // ctime≈start, my cwd
        MakeJsonl(sdir + L"\\rollout-x-" + uuidOld + L".jsonl", metaMine, startMs - 3600000, startMs - 3600000); // older, my cwd
        MakeJsonl(sdir + L"\\rollout-x-" + uuidOther + L".jsonl", metaOther, startMs + 5000, startMs + 5000); // diff cwd

        const auto sess = ResolveCodexSessionIn(home, L"K:/AmCodexTest/proj", startMs);
        CHECK(sess.sessionId == uuidMine, "resolve: rollout created at my start, in my cwd (ctime≈start identity)");
        CHECK(sess.rolloutPath.find(uuidMine) != std::wstring::npos, "resolve returns the rollout path");
        CHECK(sess.createdUnixMs == startMs, "resolve carries the rollout ctime");

        // resume fallback: start far past every rollout's ctime -> newest-mtime IN my cwd (mine).
        const auto sessR = ResolveCodexSessionIn(home, L"K:/AmCodexTest/proj", startMs + 100000000LL);
        CHECK(sessR.sessionId == uuidMine, "resume fallback: newest-mtime rollout in cwd when none matches start");

        CHECK(ResolveCodexSessionIn(home, L"K:/Nope/x", startMs).sessionId.empty(), "no rollout in cwd -> empty session");
        CHECK(ResolveCodexSessionIn(L"", L"K:/AmCodexTest/proj", startMs).sessionId.empty(), "empty home -> empty session");

        // ResolveCodexRolloutPathIn: find a rollout by its known uuid (the explicit-resume path).
        const auto byId = ResolveCodexRolloutPathIn(home, uuidOther);
        CHECK(byId.find(uuidOther) != std::wstring::npos, "ResolveCodexRolloutPathIn finds a rollout by uuid");
        CHECK(ResolveCodexRolloutPathIn(home, L"019dded0-0000-7000-8000-000000000000").empty(), "ResolveCodexRolloutPathIn: unknown uuid -> empty");

        std::filesystem::remove_all(std::filesystem::path{ home }, ec);
    }

    // ===== Phase C2: rollout-tail turn state (Running / Waiting / Idle) =====================
    std::wprintf(L"Codex (Phase C2) turn-state from rollout tail:\n");

    // --- ClassifyCodexLine: the pure per-line turn-boundary verdict ---
    {
        auto cl = [](const std::string& s) { return ClassifyCodexLine(std::wstring(s.begin(), s.end())); };
        CHECK(cl(R"({"type":"event_msg","payload":{"type":"task_started","turn_id":"t1"}})").isBoundary &&
                  cl(R"({"type":"event_msg","payload":{"type":"task_started"}})").state == CodexState::Running,
              "task_started -> Running boundary");
        {
            const auto b = cl(R"({"type":"event_msg","payload":{"type":"task_complete","last_agent_message":"all done"}})");
            CHECK(b.isBoundary && b.state == CodexState::Waiting, "task_complete -> Waiting boundary");
            CHECK(b.lastAgentMessage == L"all done", "task_complete carries last_agent_message");
        }
        CHECK(cl(R"({"type":"event_msg","payload":{"type":"turn_aborted","reason":"interrupted"}})").state == CodexState::Waiting, "turn_aborted -> Waiting");
        CHECK(cl(R"({"type":"event_msg","payload":{"type":"thread_rolled_back","num_turns":1}})").state == CodexState::Waiting, "thread_rolled_back -> Waiting");
        CHECK(!cl(R"({"type":"event_msg","payload":{"type":"user_message","message":"hi"}})").isBoundary, "user_message is not a turn boundary");
        CHECK(!cl(R"({"type":"event_msg","payload":{"type":"token_count"}})").isBoundary, "token_count is not a boundary");
        CHECK(!cl(R"({"type":"response_item","payload":{"type":"function_call"}})").isBoundary, "response_item is not a boundary");
        CHECK(!cl("not json at all").isBoundary, "non-JSON line -> no boundary");
        CHECK(!cl("").isBoundary, "empty line -> no boundary");
    }

    // --- ReadCodexStateDelta: forward byte-cursor + first-sight tail-seek + partial-line safety ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_codex_state_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ root }, ec);
        const std::wstring path = root + L"\\rollout-state.jsonl";
        const auto writeFile = [](const std::wstring& p, const std::string& b) {
            const HANDLE h = ::CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return;
            }
            DWORD wr = 0;
            ::WriteFile(h, b.data(), static_cast<DWORD>(b.size()), &wr, nullptr);
            ::CloseHandle(h);
        };

        const std::string turn1 =
            R"({"type":"session_meta","payload":{"cwd":"K:/x"}})" "\n"
            R"({"type":"turn_context","payload":{"model":"gpt-5.5"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"task_started","turn_id":"t1"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"agent_message","message":"working"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"task_complete","turn_id":"t1","last_agent_message":"done 1"}})" "\n";
        writeFile(path, turn1);
        int64_t off = 0;
        std::wstring lastMsg;
        CHECK(ReadCodexStateDelta(path, off, CodexState::Unknown, &lastMsg) == CodexState::Waiting, "first read: tail ends on task_complete -> Waiting");
        CHECK(lastMsg == L"done 1", "delta surfaces last_agent_message");
        CHECK(off == static_cast<int64_t>(turn1.size()), "cursor advanced to EOF (whole file consumed)");

        const int64_t offAtEof = off;
        CHECK(ReadCodexStateDelta(path, off, CodexState::Waiting) == CodexState::Waiting && off == offAtEof, "no new bytes -> sticky state, cursor steady");

        // A new turn OPENS (append task_started, no complete) -> Running, reading only the delta.
        const std::string turn2open = turn1 +
            R"({"type":"event_msg","payload":{"type":"task_started","turn_id":"t2"}})" "\n"
            R"({"type":"event_msg","payload":{"type":"agent_message","message":"thinking"}})" "\n";
        writeFile(path, turn2open);
        CHECK(ReadCodexStateDelta(path, off, CodexState::Waiting) == CodexState::Running, "appended task_started (open turn) -> Running");

        const std::string turn2done = turn2open +
            R"({"type":"event_msg","payload":{"type":"task_complete","turn_id":"t2","last_agent_message":"done 2"}})" "\n";
        writeFile(path, turn2done);
        CHECK(ReadCodexStateDelta(path, off, CodexState::Running) == CodexState::Waiting, "appended task_complete -> Waiting");

        // First-sight (offset 0) tail-seek: a fresh reader derives state from the file end.
        int64_t offRest = 0;
        CHECK(ReadCodexStateDelta(path, offRest, CodexState::Unknown) == CodexState::Waiting, "fresh reader, at-rest file -> Waiting");
        writeFile(path, turn2open); // a file whose last boundary is an OPEN turn
        int64_t offMid = 0;
        CHECK(ReadCodexStateDelta(path, offMid, CodexState::Unknown) == CodexState::Running, "fresh reader, mid-turn file -> Running");

        // A partial trailing line (append in flight, no newline) is NOT consumed — the last COMPLETE
        // boundary wins, and the cursor stops before the partial so the next read re-sees it whole.
        writeFile(path, turn2done + R"({"type":"event_msg","payload":{"type":"task_started")"); // truncated, no newline
        int64_t offPartial = 0;
        CHECK(ReadCodexStateDelta(path, offPartial, CodexState::Unknown) == CodexState::Waiting, "partial trailing line ignored -> last complete boundary (Waiting) wins");

        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }
}

void TestProcessInspectLive()
{
    std::wprintf(L"ProcessInspect live PEB self-read (our own process):\n");
    const uint32_t self = ::GetCurrentProcessId();

    const auto snap = SnapshotProcesses();
    CHECK(!snap.empty(), "SnapshotProcesses returns a non-empty census");
    bool foundSelf = false;
    std::wstring selfImage;
    for (const auto& e : snap)
    {
        if (e.pid == self)
        {
            foundSelf = true;
            selfImage = e.image;
        }
    }
    CHECK(foundSelf, "snapshot contains our own pid");
    CHECK(foundSelf && ImageNameEq(selfImage, L"m5_tests.exe"), "snapshot image leaf for self is m5_tests.exe");

    const auto cwd = ReadProcessCwd(self);
    CHECK(!cwd.empty(), "ReadProcessCwd(self) non-empty");
    wchar_t cur[MAX_PATH]{};
    const DWORD n = ::GetCurrentDirectoryW(MAX_PATH, cur);
    std::wstring curw(cur, n);
    while (!curw.empty() && (curw.back() == L'\\' || curw.back() == L'/'))
    {
        curw.pop_back();
    }
    CHECK(NormDirKey(cwd) == NormDirKey(curw), "ReadProcessCwd(self) matches GetCurrentDirectory");

    const auto cl = ReadProcessCommandLine(self);
    CHECK(!cl.empty(), "ReadProcessCommandLine(self) non-empty");
    CHECK(cl.find(L"m5_tests") != std::wstring::npos, "command line carries our exe name");

    const auto env = ReadProcessEnv(self);
    CHECK(!env.empty(), "ReadProcessEnv(self) non-empty");
    CHECK(!EnvLookup(env, L"SystemRoot").empty(), "live env carries SystemRoot");
    CHECK(!EnvLookup(env, L"systemroot").empty(), "EnvLookup case-insensitive against a live env");

    CHECK(ProcessStartUnixMs(self) > 0, "ProcessStartUnixMs(self) > 0");
    CHECK(ProcessAlive(self), "ProcessAlive(self) true");
    CHECK(!ProcessAlive(0), "ProcessAlive(0) false");

    // Full facts read for self (exercises the OS read + parse path end-to-end). We can't assert
    // claude-specific fields, but the PEB-derived ones must be populated.
    const auto facts = ReadClaudeFacts(self);
    CHECK(facts.pid == self, "ReadClaudeFacts carries the pid");
    CHECK(!facts.cwd.empty() && !facts.commandline.empty(), "ReadClaudeFacts filled cwd + commandline from the PEB");
    CHECK(facts.startUnixMs > 0, "ReadClaudeFacts filled start time");
}

void TestBringToFrontHeuristics()
{
    std::wprintf(L"Bring Window To Front heuristics (PathLeaf + tab scorers, PURE):\n");

    // --- PathLeaf: last segment, separator-agnostic, trailing-slash tolerant ---
    CHECK(PathLeaf(L"K:\\source\\Agentmaster") == L"Agentmaster", "PathLeaf backslash path");
    CHECK(PathLeaf(L"K:\\source\\Agentmaster\\") == L"Agentmaster", "PathLeaf trailing backslash");
    CHECK(PathLeaf(L"K:/source/api/") == L"api", "PathLeaf forward slashes");
    CHECK(PathLeaf(L"api") == L"api", "PathLeaf bare leaf");
    CHECK(PathLeaf(L"").empty(), "PathLeaf empty");

    // --- ScoreClaudeTabName tiers: exact (100) > claude word (90) > glyph (80) > containment (70)
    //     > title head (60) > cwd leaf (40) ---
    CHECK(ScoreClaudeTabName(L"npyiter perf?", L"npyiter perf?", L"") == 100, "tab score: exact title match");
    CHECK(ScoreClaudeTabName(L"  npyiter perf? ", L"npyiter PERF?", L"") == 100, "tab score: exact is trimmed + case-insensitive");
    CHECK(ScoreClaudeTabName(L"Claude Code", L"", L"") == 90, "tab score: the word claude");
    CHECK(ScoreClaudeTabName(L"my CLAUDE session", L"", L"") == 90, "tab score: claude case-insensitive");
    CHECK(ScoreClaudeTabName(L"\x2733 Fixing the build", L"", L"") == 80, "tab score: leading OSC status glyph");
    CHECK(ScoreClaudeTabName(L"resume flow", L"the resume flow", L"") == 70, "tab score: name contained in hint");
    CHECK(ScoreClaudeTabName(L"[1] the resume flow (wt)", L"the resume flow", L"") == 70, "tab score: hint contained in name");
    CHECK(ScoreClaudeTabName(L"fixing the build error", L"Fixing the build error in CI", L"") == 70, "tab score: name is a prefix of the hint (containment)");
    CHECK(ScoreClaudeTabName(L"\x2734 fixing the build error CI-side", L"Fixing the build error in CI", L"") == 60, "tab score: title head past a foreign prefix");
    CHECK(ScoreClaudeTabName(L"short", L"shor", L"") == 0, "tab score: tiny hints never match");
    CHECK(ScoreClaudeTabName(L"ELI: Agentmaster", L"", L"Agentmaster") == 40, "tab score: cwd leaf");
    CHECK(ScoreClaudeTabName(L"PowerShell", L"a long enough hint", L"src") == 0, "tab score: no signal");
    CHECK(ScoreClaudeTabName(L"", L"whatever hint", L"dir") == 0, "tab score: empty name");
    // priority: a claude-word name keeps 90 even when weaker tiers also match
    CHECK(ScoreClaudeTabName(L"claude \x2014 Agentmaster", L"claude \x2014 Agentmaster and more", L"Agentmaster") == 90, "tab score: strongest signal wins");

    // --- ScoreTabNameTokens: hand-renamed tab labels vs the conversation corpus (whole words) ---
    const auto corpus = TokenizeTextLower(L"Fix the --resume path so the archived session restores; also the npyiter migration plan.");
    CHECK(ScoreTabNameTokens(L"am resume", corpus) == 50, "token overlap: every >=3-char token present ('am' dropped as noise)");
    CHECK(ScoreTabNameTokens(L"npyiter migration", corpus) == 50, "token overlap: two tokens, both present");
    CHECK(ScoreTabNameTokens(L"am runner", corpus) == 0, "token overlap: one missing token kills the match");
    CHECK(ScoreTabNameTokens(L"npyiter perf", corpus) == 0, "token overlap: all-or-nothing");
    CHECK(ScoreTabNameTokens(L"resumes", corpus) == 0, "token overlap: longer-than-corpus-word is a miss ('resumes' !~ 'resume')");
    CHECK(ScoreTabNameTokens(L"am gh act", TokenizeTextLower(L"do we have gh actions publishes?")) == 50, "token overlap: tab token as a PREFIX of a corpus word (act ~ actions)");
    CHECK(ScoreTabNameTokens(L"gh am", corpus) == 0, "token overlap: only short tokens -> no signal");
    CHECK(ScoreTabNameTokens(L"am resume", {}) == 0, "token overlap: empty corpus");
    CHECK(TokenizeTextLower(L"").empty(), "tokenize: empty text");
    CHECK(TokenizeTextLower(L"a bb ccc").size() == 1, "tokenize: drops tokens under 3 chars");

    // --- PickClaudeTab: the full per-window pick (subset disqualifier + head/full corpus tiers +
    //     unique guard), over the real-world shape that motivated it: a WT window of hand-renamed
    //     claude tabs. ---
    {
        const std::vector<std::wstring> tabs{
            L"npyiter test all x all", L"npyiter perf?", L"npyiter multithread",
            L"npyiter migrate", L"am resume", L"npyiter pr"
        };
        int score = 0;
        bool unique = false;
        // The resume conversation: its tab's one meaningful token is unique among the tabs.
        auto corpus = TokenizeTextLower(L"please fix the --resume path so archived sessions restore");
        int idx = PickClaudeTab(tabs, {}, L"", corpus, corpus, score, unique);
        CHECK(idx == 4 && score == 50 && unique, "pick: token-unique renamed tab wins");
        // The perf conversation mentions npyiter but never 'perf' — the generic-prefix tab
        // ("npyiter pr" == {npyiter}, a strict subset of its siblings) must NOT win by tokens.
        corpus = TokenizeTextLower(L"Can NpyIter make matmul or dot or argsort faster?");
        idx = PickClaudeTab(tabs, {}, L"", corpus, corpus, score, unique);
        CHECK(score == 0, "pick: generic-prefix tab disqualified (strict subset of a sibling)");
        // An exact title hint wins outright.
        idx = PickClaudeTab(tabs, { L"npyiter migrate" }, L"", {}, {}, score, unique);
        CHECK(idx == 3 && score == 100 && unique, "pick: exact title hint wins uniquely");
        // Tied scorers are reported non-unique (the caller must not select).
        const std::vector<std::wstring> twins{ L"PowerShell", L"PowerShell", L"claude one", L"claude two" };
        idx = PickClaudeTab(twins, {}, L"", {}, {}, score, unique);
        CHECK(idx == 2 && score == 90 && !unique, "pick: tied claude tabs -> not unique");
        // Equal token sets stay eligible and tie out (vs the strict-subset disqualifier).
        const std::vector<std::wstring> same{ L"npyiter perf", L"npyiter perf?" };
        corpus = TokenizeTextLower(L"npyiter perf work");
        idx = PickClaudeTab(same, {}, L"", corpus, corpus, score, unique);
        CHECK(score == 50 && !unique, "pick: equal token sets tie (not subset-disqualified)");
        // Head corpus (title + FIRST prompt) outranks the full corpus: a tab named for the
        // conversation's PURPOSE ("am gh act" ~ "gh actions" in the first prompt) beats a tab
        // matching an incidental later-prompt word ("am changes" ~ "changes" said much later).
        const std::vector<std::wstring> mixed{ L"am gh act", L"am changes" };
        const auto head = TokenizeTextLower(L"Do we have publishes in the gh actions?");
        const auto full = TokenizeTextLower(L"Do we have publishes in the gh actions? later: apply the changes to the workflow");
        idx = PickClaudeTab(mixed, {}, L"", head, full, score, unique);
        CHECK(idx == 0 && score == 50 && unique, "pick: head-corpus match (50) outranks full-corpus match (45)");
    }

    // --- ReadTranscriptInfoIn: custom-title lines (the LAST one wins) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_bringfront_test_" + std::to_wstring(::GetCurrentProcessId());
        const std::wstring projRoot = root + L"\\projects";
        const std::wstring cwd = L"C:\\AmBringFront\\proj";
        const std::wstring dir = projRoot + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        const std::string content =
            "{\"type\":\"custom-title\",\"customTitle\":\"old label\",\"sessionId\":\"ct\"}\n"
            "{\"type\":\"user\",\"message\":{\"role\":\"user\",\"content\":\"hello world prompt\"},\"gitBranch\":\"main\"}\n"
            "{\"type\":\"custom-title\",\"customTitle\":\"am resume\",\"sessionId\":\"ct\"}\n";
        MakeJsonl(dir + L"\\ct.jsonl", content, 5000, 1000);
        const auto ti = ReadTranscriptInfoIn(projRoot, cwd, L"ct", 0, 10);
        CHECK(ti.found, "custom-title: transcript read");
        CHECK(ti.customTitle == L"am resume", "custom-title: the LAST custom-title line wins");
        CHECK(ti.title == L"hello world prompt", "custom-title does not displace the first-prompt title field");
        CHECK(ti.gitBranch == L"main", "custom-title lines don't break gitBranch capture");
        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }
}

void TestTranscriptStore()
{
    std::wprintf(L"TranscriptStore (enumerate + classify + stats + quick facts):\n");

    // --- IsSessionIdStem: the uuid filename filter (excludes legacy agent-* files) ---
    CHECK(IsSessionIdStem(L"3f98f88e-b122-41b5-9048-4b93a39fe5fa"), "uuid stem accepted");
    CHECK(!IsSessionIdStem(L"agent-a05bb6b"), "legacy agent-* stem rejected");
    CHECK(!IsSessionIdStem(L"3f98f88e-b122-41b5-9048-4b93a39fe5f"), "35 chars rejected");
    CHECK(!IsSessionIdStem(L"3f98f88e-b122-41b5-9048_4b93a39fe5fa"), "wrong separator rejected");

    // --- ParseTranscriptTimestamp: ISO-Z (the entire recent corpus) + epoch strata ---
    CHECK(ParseTranscriptTimestamp(L"1970-01-01T00:00:00.000Z") == 0, "epoch-zero ISO -> 0 (degenerate, treated as unset)");
    CHECK(ParseTranscriptTimestamp(L"2026-06-10T00:00:00Z") == 1781049600000LL, "ISO without millis");
    CHECK(ParseTranscriptTimestamp(L"2026-06-10T00:00:00.250Z") == 1781049600250LL, "ISO with millis");
    CHECK(ParseTranscriptTimestamp(L"2026-06-10T00:00:00.2Z") == 1781049600200LL, "ISO with 1-digit fraction scales to ms");
    CHECK(ParseTranscriptTimestamp(L"1781049600000") == 1781049600000LL, "pure-digit epoch ms");
    CHECK(ParseTranscriptTimestamp(L"1781049600") == 1781049600000LL, "pure-digit epoch seconds -> ms");
    CHECK(ParseTranscriptTimestamp(L"garbage") == 0, "garbage -> 0");
    CHECK(ParseTranscriptTimestamp(L"") == 0, "empty -> 0");

    // --- IsNoiseUserPrompt: the §6a control-marker rule set ---
    CHECK(IsNoiseUserPrompt(L"<command-name>/clear</command-name>"), "command-name echo is noise");
    CHECK(IsNoiseUserPrompt(L"  <command-message>x</command-message>"), "command-message (leading ws) is noise");
    CHECK(IsNoiseUserPrompt(L"<local-command-stdout>x"), "local-command wrapper is noise");
    CHECK(IsNoiseUserPrompt(L"<bash-input>ls</bash-input>"), "bash-input echo is noise");
    CHECK(IsNoiseUserPrompt(L"<task-notification>done</task-notification>"), "task-notification is noise");
    CHECK(IsNoiseUserPrompt(L"<bash-notification>\n<shell-id>b92b2f3</shell-id>"), "bash-notification (background-shell wake) is noise");
    CHECK(IsNoiseUserPrompt(L"<system-reminder>r</system-reminder>"), "system-reminder is noise");
    CHECK(IsNoiseUserPrompt(L"Caveat: the messages below were generated"), "Caveat preamble is noise");
    CHECK(IsNoiseUserPrompt(L"[Request interrupted by user]"), "interrupt marker is noise");
    CHECK(IsNoiseUserPrompt(L"[Request interrupted by user for tool use]"), "tool interrupt marker is noise");
    CHECK(!IsNoiseUserPrompt(L"fix the build please"), "a real prompt is NOT noise");
    CHECK(!IsNoiseUserPrompt(L"explain <command-name> semantics"), "marker NOT at start is not noise");
    // Agent/teammate wrappers across ALL delivery strata (corpus-audited: 486 bare <teammate-message>
    // deliveries in the older strata + 21 preambled in the newer; <agent-message from=...> and
    // <task-notification> both fingerprinted as UserPromptSubmit texts in the live registries):
    CHECK(IsNoiseUserPrompt(L"<teammate-message teammate_id=\"ingestion\" color=\"green\">\n{\"type\":\"idle_notification\"}"), "BARE teammate-message delivery (older strata, no preamble) is noise");
    CHECK(IsNoiseUserPrompt(L"<agent-message from=\"finder-reuse\">\n[{\"file\": \"x.h\"}]"), "agent-message wrapper (a background Agent reporting back) is noise");
    CHECK(IsNoiseUserPrompt(L"Another Claude session sent a message:\n<agent-message from=\"finder-conventions\">\n[{\"file\": \"y.cpp\"}]"), "PREAMBLED agent-message delivery (the TRANSCRIPT-row shape of the same wire delivery; corpus 2/2 preambled) is noise");
    CHECK(!IsNoiseUserPrompt(L"the <agent-message from=...> wrapper should be filtered"), "agent-message mentioned mid-text is a real prompt");

    // --- Teammate (multi-agent) protocol vs real teammate content (session b2da261d repro) ---
    // Claude Code wraps a peer session's message as "Another Claude session sent a message:" + a
    // <teammate-message> block. A PROTOCOL envelope ({"type":"idle_notification",...}) is machine
    // signaling; a real REPORT (prose payload) is content. The two filters treat them differently:
    //   - IsNoiseUserPrompt (titles / prompt-lists): NEITHER is a user prompt => BOTH are noise (the
    //     preamble prefix fires on the newer strata; the bare "<teammate-message" prefix carries the
    //     OLDER strata, whose deliveries have no preamble — 486 such in the corpus audit).
    //   - SeIsCommandNoise (summary digest): drops ONLY the protocol envelope, KEEPS the real report.
    const std::wstring kTeammateIdle =
        L"Another Claude session sent a message:\n"
        L"<teammate-message teammate_id=\"audit-structure\" color=\"blue\">\n"
        L"{\"type\":\"idle_notification\",\"from\":\"audit-structure\",\"timestamp\":\"2026-06-27T11:13:29.741Z\",\"idleReason\":\"available\"}\n"
        L"</teammate-message>\n\nThis came from another Claude session - not typed by your user.";
    const std::wstring kTeammateReport =
        L"Another Claude session sent a message:\n"
        L"<teammate-message teammate_id=\"audit-cla\" color=\"green\" summary=\"Full CLA audit report delivered\">\n"
        L"# CLA Audit - Agentmaster\n\nThe draft is structurally sound for dual-licensing.\n"
        L"</teammate-message>";
    CHECK(SeIsCommandNoise(kTeammateIdle), "summary: a teammate idle_notification PROTOCOL envelope is noise");
    CHECK(!SeIsCommandNoise(kTeammateReport), "summary: a real teammate REPORT (prose payload) is KEPT");
    CHECK(!SeIsCommandNoise(L"here is json: {\"type\":\"x\"} thoughts?"), "summary: a plain prompt mentioning a JSON type (no teammate wrapper) is NOT noise");
    CHECK(IsNoiseUserPrompt(kTeammateIdle), "prompt-list: the teammate preamble (idle_notification) is noise");
    CHECK(IsNoiseUserPrompt(kTeammateReport), "prompt-list: the teammate preamble (report) is noise too - not a user prompt");

    // --- PickDisplayTitle precedence ---
    CHECK(PickDisplayTitle(L"c", L"a", L"s", L"f") == L"c", "customTitle wins");
    CHECK(PickDisplayTitle(L"", L"a", L"s", L"f") == L"a", "aiTitle second");
    CHECK(PickDisplayTitle(L"", L"", L"s", L"f") == L"s", "legacy summary third");
    CHECK(PickDisplayTitle(L"", L"", L"", L"f") == L"f", "first prompt last");

    // --- ClassifyTranscriptLine: canned lines from the real schema ---
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","timestamp":"2026-06-10T00:00:00Z","cwd":"K:\\x","gitBranch":"main","message":{"role":"user","content":"hello there"}})", 100, 100);
        CHECK(f.kind == TranscriptLineKind::UserPrompt && !f.meta, "user string content -> REAL UserPrompt");
        CHECK(f.userText == L"hello there", "userText extracted");
        CHECK(f.timestampMs == 1781049600000LL, "timestamp parsed");
        CHECK(f.cwd == L"K:\\x" && f.gitBranch == L"main", "cwd + gitBranch extracted");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","message":{"content":"[Request interrupted by user]"}})", 100, 100);
        CHECK(f.kind == TranscriptLineKind::UserPrompt && f.meta && f.userText.empty(), "interrupt marker -> meta, no userText");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","isCompactSummary":true,"message":{"content":"This session is being continued"}})", 100, 100);
        CHECK(f.meta, "isCompactSummary -> meta");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":"42 passed"}]},"toolUseResult":{"stdout":"ok!","stderr":""}})", 100, 100);
        CHECK(f.kind == TranscriptLineKind::UserToolResult, "tool_result blocks -> UserToolResult");
        CHECK(f.agentText.find(L"42 passed") != std::wstring::npos, "tool_result content in agentText");
        CHECK(f.agentText.find(L"ok!") != std::wstring::npos, "toolUseResult stdout in agentText");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"assistant","timestamp":"2026-06-10T00:00:01Z","message":{"role":"assistant","content":[{"type":"thinking","thinking":"hmm secret"},{"type":"text","text":"done."},{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"git log"}},{"type":"tool_use","id":"t2","name":"Read","input":{"file_path":"a.cpp"}}]}})", 0, 200);
        CHECK(f.kind == TranscriptLineKind::Assistant, "assistant line classified");
        CHECK(f.toolUses == 2, "two tool_use blocks counted");
        CHECK(f.agentText.find(L"done.") != std::wstring::npos && f.agentText.find(L"hmm secret") != std::wstring::npos, "text + thinking in agentText");
        CHECK(f.agentText.find(L"Bash") != std::wstring::npos && f.agentText.find(L"git log") != std::wstring::npos, "tool name + input in agentText");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"assistant","isSidechain":true,"timestamp":"2026-06-10T00:00:02Z","message":{"content":[{"type":"text","text":"sub"}]}})", 0, 50);
        CHECK(f.sidechain, "isSidechain flagged");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"custom-title","customTitle":"am resume"})");
        CHECK(f.kind == TranscriptLineKind::CustomTitle && f.title == L"am resume", "custom-title payload");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"ai-title","aiTitle":"Fixing the build"})");
        CHECK(f.kind == TranscriptLineKind::AiTitle && f.title == L"Fixing the build", "ai-title payload");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"summary","summary":"Legacy summary","leafUuid":"x"})");
        CHECK(f.kind == TranscriptLineKind::Summary && f.title == L"Legacy summary", "legacy summary payload");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","forkedFrom":{"sessionId":"f100e8de-b6c5-4fb8-bbe3-9f98eb63ab11","messageUuid":"m1"},"message":{"content":"copied"}})", 50, 0);
        CHECK(f.forkedFromId == L"f100e8de-b6c5-4fb8-bbe3-9f98eb63ab11", "forkedFrom.sessionId extracted");
    }
    {
        const auto f = ClassifyTranscriptLine(LR"({"type":"system","subtype":"away_summary","timestamp":"2026-06-10T01:00:00Z","content":"While you were away..."})", 0, 100);
        CHECK(f.kind == TranscriptLineKind::System && f.agentText.find(L"away") != std::wstring::npos, "system content in agentText");
    }
    {
        const auto f = ClassifyTranscriptLine(L"not json at all");
        CHECK(f.kind == TranscriptLineKind::Other, "non-JSON line tolerated as Other");
    }
    {
        // Caps respected: a 100-char budget truncates, 0 budget extracts nothing.
        const std::wstring big(500, L'x');
        const auto f = ClassifyTranscriptLine(LR"({"type":"user","message":{"content":")" + big + LR"("}})", 100, 0);
        CHECK(f.userText.size() <= 100, "maxUserTextChars cap respected");
        const auto f0 = ClassifyTranscriptLine(LR"({"type":"user","message":{"content":"hi"}})", 0, 0);
        CHECK(f0.userText.empty(), "0 budget -> no text extraction");
    }

    // --- Enumerate + Scan + Stats + QuickFacts over a temp projects root ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_store_test_" + std::to_wstring(::GetCurrentProcessId());
        const std::wstring projRoot = root + L"\\projects";
        const std::wstring dirA = projRoot + L"\\K--source-AmStoreA";
        const std::wstring dirB = projRoot + L"\\K--source-AmStoreB";
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ dirA + L"\\11111111-1111-1111-1111-111111111111" }, ec); // a <sid>/ subdir (subagents home) — must NOT enumerate
        std::filesystem::create_directories(std::filesystem::path{ dirB }, ec);

        const std::string sessA = // a realistic mini-transcript
            "{\"type\":\"permission-mode\",\"permissionMode\":\"bypassPermissions\"}\n"
            "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"cwd\":\"K:\\\\source\\\\AmStoreA\",\"gitBranch\":\"dev\",\"message\":{\"content\":\"Caveat: injected preamble\"}}\n"
            "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:05Z\",\"cwd\":\"K:\\\\source\\\\AmStoreA\",\"message\":{\"content\":\"build the thing\"}}\n"
            "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:09Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"on it\"},{\"type\":\"tool_use\",\"id\":\"t1\",\"name\":\"Bash\",\"input\":{\"command\":\"build\"}}],\"usage\":{\"input_tokens\":50,\"cache_creation_input_tokens\":10,\"cache_read_input_tokens\":500,\"output_tokens\":10}}}\n"
            "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:20Z\",\"message\":{\"content\":[{\"type\":\"tool_result\",\"tool_use_id\":\"t1\",\"content\":\"ok\"}]}}\n"
            "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:30Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"done\"}],\"stop_reason\":\"end_turn\",\"usage\":{\"input_tokens\":100,\"cache_creation_input_tokens\":20,\"cache_read_input_tokens\":2000,\"output_tokens\":30}}}\n"
            "{\"type\":\"system\",\"subtype\":\"away_summary\",\"timestamp\":\"2026-06-01T10:30:00Z\",\"content\":\"away note\"}\n"
            "{\"type\":\"custom-title\",\"customTitle\":\"store test A\"}\n"
            "{\"type\":\"permission-mode\",\"permissionMode\":\"bypassPermissions\"}\n";
        const std::wstring sidA = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
        MakeJsonl(dirA + L"\\" + sidA + L".jsonl", sessA, 5000, 1000);
        MakeJsonl(dirA + L"\\agent-a05bb6b.jsonl", "{}", 6000, 1000); // legacy subagent file — must NOT enumerate
        const std::wstring sidB = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        MakeJsonl(dirB + L"\\" + sidB + L".jsonl", "{\"type\":\"mode\",\"mode\":\"normal\"}\n", 9000, 8000); // never-prompted prefix-only

        const auto all = EnumerateTranscriptsIn(projRoot, 0);
        CHECK(all.size() == 2, "enumerate: exactly the 2 uuid transcripts (agent-*/subdirs excluded)");
        CHECK(all.size() == 2 && all[0].sessionId == sidB && all[1].sessionId == sidA, "enumerate: newest-mtime first");
        CHECK(all.size() == 2 && all[1].projectDirLeaf == L"K--source-AmStoreA" && all[1].sizeBytes > 0, "enumerate: leaf + size filled");
        const auto windowed = EnumerateTranscriptsIn(projRoot, 7000);
        CHECK(windowed.size() == 1 && windowed[0].sessionId == sidB, "enumerate: sinceUnixMs window filters by mtime");
        CHECK(EnumerateTranscriptsIn(projRoot + L"\\missing", 0).empty(), "enumerate: missing root -> empty");

        // Stats: one accumulate over session A.
        TranscriptStats st;
        CHECK(AccumulateTranscriptStats(dirA + L"\\" + sidA + L".jsonl", st), "stats: accumulate ok");
        CHECK(st.userPrompts == 1, "stats: ONE real prompt (Caveat + tool_result filtered)");
        CHECK(st.firstUserPrompt == L"build the thing", "stats: first REAL prompt captured");
        CHECK(st.assistantLines == 2 && st.toolUses == 1, "stats: assistant lines + tool uses counted");
        CHECK(st.contextTokens == 2150, "stats: contextTokens = NEWEST assistant usage (100+20+2000+30), not the first (570)");
        CHECK(st.customTitle == L"store test A", "stats: custom title captured");
        CHECK(st.firstTimestampMs == 1780308000000LL, "stats: first timestamp (2026-06-01T10:00:00Z)");
        CHECK(st.lastTimestampMs == 1780308030000LL, "stats: last activity is the LAST MESSAGE (10:00:30), NOT the away_summary");
        CHECK(st.cwd == L"K:\\source\\AmStoreA" && st.gitBranch == L"dev", "stats: cwd + branch from the lines");
        CHECK(st.parsedBytes == static_cast<int64_t>(sessA.size()), "stats: cursor consumed the whole file");
        CHECK(PickDisplayTitle(st.customTitle, st.aiTitle, st.summary, st.firstUserPrompt) == L"store test A", "stats: display title = custom title");

        // Incremental: append a new turn; re-accumulate picks up ONLY the suffix.
        {
            const std::string more =
                "{\"type\":\"user\",\"timestamp\":\"2026-06-01T11:00:00Z\",\"message\":{\"content\":\"and another thing\"}}\n";
            const HANDLE h = ::CreateFileW((dirA + L"\\" + sidA + L".jsonl").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            DWORD w = 0;
            ::WriteFile(h, more.data(), static_cast<DWORD>(more.size()), &w, nullptr);
            ::CloseHandle(h);
            CHECK(AccumulateTranscriptStats(dirA + L"\\" + sidA + L".jsonl", st), "stats: incremental accumulate ok");
            CHECK(st.userPrompts == 2, "stats: appended prompt counted once");
            CHECK(st.lastTimestampMs == 1780311600000LL, "stats: last activity advanced to the appended turn (11:00:00)");
            CHECK(st.firstUserPrompt == L"build the thing", "stats: first prompt unchanged across resume");
        }
        // Replaced (shrunk) file: stats self-reset and rebuild.
        {
            MakeJsonl(dirA + L"\\" + sidA + L".jsonl", "{\"type\":\"user\",\"timestamp\":\"2026-06-02T00:00:00Z\",\"message\":{\"content\":\"fresh\"}}\n", 9500, 9500);
            CHECK(AccumulateTranscriptStats(dirA + L"\\" + sidA + L".jsonl", st), "stats: shrink-rebuild ok");
            CHECK(st.userPrompts == 1 && st.firstUserPrompt == L"fresh", "stats: shrink resets and rebuilds from 0");
            CHECK(st.contextTokens == 0, "stats: shrink-rebuild clears contextTokens (replaced file has no assistant usage)");
        }
        TranscriptStats gone;
        CHECK(!AccumulateTranscriptStats(dirA + L"\\missing.jsonl", gone) && !gone.found, "stats: vanished file -> found=false");

        // QuickFacts: created from the first timestamped line; last activity skips the
        // trailing away_summary + state lines; fork detection flips created to file birth.
        MakeJsonl(dirA + L"\\" + sidA + L".jsonl", sessA, 5000, 1000); // restore the full fixture
        {
            const auto q = ReadTranscriptQuickFacts(dirA + L"\\" + sidA + L".jsonl", 1000);
            CHECK(q.found, "quick: read ok");
            CHECK(q.createdMs == 1780308000000LL, "quick: created = first line timestamp (not file birth)");
            CHECK(q.lastActivityMs == 1780308030000LL, "quick: last activity = last MESSAGE ts (away_summary + custom-title + permission-mode tail skipped)");
            CHECK(!q.fork && q.cwd == L"K:\\source\\AmStoreA", "quick: not a fork; cwd from head");
        }
        {
            const std::string fork =
                "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:05Z\",\"forkedFrom\":{\"sessionId\":\"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa\",\"messageUuid\":\"m1\"},\"message\":{\"content\":\"build the thing\"}}\n";
            const std::wstring sidF = L"cccccccc-cccc-4ccc-8ccc-cccccccccccc";
            MakeJsonl(dirA + L"\\" + sidF + L".jsonl", fork, 9990, 9990);
            const auto q = ReadTranscriptQuickFacts(dirA + L"\\" + sidF + L".jsonl", 9990);
            CHECK(q.fork && q.forkedFromId == sidA, "quick: fork detected with parent id");
            CHECK(q.createdMs == 9990, "quick: a fork's created = file birth (copied line timestamps lie)");
        }
        {
            const auto q = ReadTranscriptQuickFacts(dirB + L"\\" + sidB + L".jsonl", 8000);
            CHECK(q.found && q.createdMs == 0 && q.lastActivityMs == 0, "quick: prefix-only (never-prompted) file -> zeros (caller falls back to birth/mtime)");
        }

        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }

    // --- live smoke over the REAL corpus (guarded: skips silently when absent) ---
    {
        const auto recent = EnumerateTranscripts(NowMsTest() - 92LL * 24 * 3600 * 1000);
        if (!recent.empty())
        {
            bool allUuid = true;
            for (const auto& r : recent)
            {
                if (!IsSessionIdStem(r.sessionId))
                {
                    allUuid = false;
                }
            }
            CHECK(allUuid, "live: every enumerated stem is a session uuid");
            const auto q = ReadTranscriptQuickFacts(recent[0].path, recent[0].birthMs);
            CHECK(q.found, "live: quick facts read the newest real transcript");
            CHECK(q.lastActivityMs == 0 || q.lastActivityMs <= recent[0].mtimeMs + 60000, "live: last-activity <= mtime (+clock slack) — mtime is the superset");
            std::wprintf(L"  [info] live corpus: %zu transcripts in 92d window; newest lastActivity-vs-mtime gap %lld s\n",
                         recent.size(), q.lastActivityMs ? (recent[0].mtimeMs - q.lastActivityMs) / 1000 : -1);
        }
    }
}

// Cross-file conversation lineage on disk: CollectConversationLineage walks a session's predecessors via
// the SOLID plan-restart parent link ONLY — the explicit "read the full transcript at: <parent>.jsonl"
// reference the child transcript itself carries. The former timing-based /clear predecessor was REMOVED
// (no solid on-disk signal for a /clear successor — /clear leaves no link, /compact is in-place), so a
// /clear successor now has NO traceable lineage. Stages a throwaway CLAUDE_CONFIG_DIR so the resolver
// (ResolveClaudeTranscriptPath) finds the fixtures. [Agentmaster]
void TestConversationLineage()
{
    std::wprintf(L"ConversationLineage (plan-restart parent link ONLY — /clear timing trace removed):\n");
    const auto narrow = [](const std::wstring& w) { std::string s; s.reserve(w.size()); for (wchar_t c : w) { s.push_back(static_cast<char>(c)); } return s; }; // ASCII ids only (explicit cast => no C4244)

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_lineage_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring projects = cfg + L"\\projects";

    // Point Claude's transcript root at our temp dir for the duration of this test, restore after.
    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    // --- (1) a /clear successor has NO traceable lineage. B started shortly after A in the SAME dir —
    // exactly what the old timing heuristic chained — but there is no solid on-disk link, so B must now
    // stand ALONE (the false-positive that merged unrelated conversations is gone). ---
    {
        const std::wstring cwd = L"K:\\am_lin\\clearcase";
        const std::wstring dir = projects + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        const std::wstring idA = L"aaaaaaaa-1111-4aaa-8aaa-aaaaaaaaaaaa";
        const std::wstring idB = L"bbbbbbbb-2222-4bbb-8bbb-bbbbbbbbbbbb";
        const std::string aJson =
            R"j({"type":"user","userType":"external","uuid":"a1","parentUuid":null,"cwd":"K:\\am_lin\\clearcase","message":{"content":"alpha one"},"timestamp":"2026-06-26T09:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"a2","parentUuid":"a1","cwd":"K:\\am_lin\\clearcase","message":{"content":"alpha two"},"timestamp":"2026-06-26T09:05:00.000Z"})j" "\n";
        const std::string bJson =
            R"j({"type":"user","userType":"external","uuid":"b1","parentUuid":null,"cwd":"K:\\am_lin\\clearcase","message":{"content":"beta one"},"timestamp":"2026-06-26T09:06:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"b2","parentUuid":"b1","cwd":"K:\\am_lin\\clearcase","message":{"content":"beta two"},"timestamp":"2026-06-26T09:10:00.000Z"})j" "\n";
        MakeJsonl(dir + L"\\" + idA + L".jsonl", aJson, 100000, 90000);
        MakeJsonl(dir + L"\\" + idB + L".jsonl", bJson, 200000, 190000);

        CHECK(CollectConversationLineage(idB, cwd, 16).empty(), "lineage/disk: a /clear successor has NO lineage (timing trace removed — no false merge)");
        CHECK(CollectConversationLineage(idA, cwd, 16).empty(), "lineage/disk: the origin session A has no previous session");
    }

    // --- (2) plan-restart parent in a DIFFERENT dir — the SOLID link is followed; the parent's OWN
    // (timing) /clear predecessor Q is NOT. C (child dir) --plan--> P (parent dir); Q sits in P's dir as a
    // would-be /clear predecessor of P. The plan hop C->P is an explicit cross-file reference (resolved by
    // id, cwd-independent) and surfaces; Q has no solid link to P, so it must stay INVISIBLE. ---
    {
        const std::wstring childCwd = L"K:\\am_lin\\planchild";
        const std::wstring parentCwd = L"K:\\am_lin\\planparent";
        const std::wstring childDir = projects + L"\\" + EncodeCwdToProjectDir(childCwd);
        const std::wstring parentDir = projects + L"\\" + EncodeCwdToProjectDir(parentCwd);
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ childDir }, ec);
        std::filesystem::create_directories(std::filesystem::path{ parentDir }, ec);
        const std::wstring idQ = L"eeeeeeee-5555-4eee-8eee-eeeeeeeeeeee"; // P's /clear predecessor (parent dir)
        const std::wstring idP = L"cccccccc-3333-4ccc-8ccc-cccccccccccc"; // plan parent (parent dir)
        const std::wstring idC = L"dddddddd-4444-4ddd-8ddd-dddddddddddd"; // plan child (child dir)
        const std::string qJson =
            R"j({"type":"user","userType":"external","uuid":"q1","parentUuid":null,"cwd":"K:\\am_lin\\planparent","message":{"content":"earlier groundwork"},"timestamp":"2026-06-26T09:50:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"q2","parentUuid":"q1","cwd":"K:\\am_lin\\planparent","message":{"content":"more groundwork"},"timestamp":"2026-06-26T09:58:00.000Z"})j" "\n";
        const std::string pJson =
            R"j({"type":"user","userType":"external","uuid":"p1","parentUuid":null,"cwd":"K:\\am_lin\\planparent","message":{"content":"plan the feature"},"timestamp":"2026-06-26T10:00:00.000Z"})j" "\n";
        // The breadcrumb only needs a token whose basename is "<idP>.jsonl" — the parent is then resolved
        // by GLOB on that id (forward slashes keep the embedded path valid JSON), so the link spans dirs.
        const std::string cJson =
            std::string(R"j({"type":"user","userType":"external","uuid":"c1","parentUuid":null,"cwd":"K:\\am_lin\\planchild","message":{"content":"read the full transcript at: /plans/x/)j") +
            narrow(idP) + R"j(.jsonl and continue"},"timestamp":"2026-06-26T10:10:00.000Z"})j" "\n";
        MakeJsonl(parentDir + L"\\" + idQ + L".jsonl", qJson, 100000, 80000);
        MakeJsonl(parentDir + L"\\" + idP + L".jsonl", pJson, 110000, 90000);
        MakeJsonl(childDir + L"\\" + idC + L".jsonl", cJson, 200000, 190000);

        const auto lin = CollectConversationLineage(idC, childCwd, 16);
        CHECK(lin.size() == 1, "lineage/disk: ONLY the solid plan parent P surfaces (Q's /clear timing link is gone)");
        CHECK(lin.size() == 1 && lin[0].userMsgs.size() == 1 && lin[0].userMsgs[0] == L"plan the feature",
              "lineage/disk: the plan PARENT P is the sole previous session; its would-be /clear predecessor Q stays invisible");
    }

    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
}

// Appends `content` to an existing fixture transcript and then stamps its mtime, which is how a test
// simulates "claude appended a burst, then went quiet `quietForMs` ago". Unlike MakeJsonl it never
// truncates, so the scanner's cursor sees a genuine APPEND.
//   path    — the fixture transcript (must already exist; a missing file is a silent no-op, and the
//             test's own CHECKs then fail loudly).
//   content — the raw UTF-8 bytes to append (JSONL lines, each newline-terminated).
//   mtimeMs — the last-write time to stamp AFTER the write (Unix ms), e.g. now - 120 s so every
//             quiescence floor is already satisfied.
// Never throws (plain Win32; failures leave the file as it was).
static void AppendJsonl(const std::wstring& path, const std::string& content, int64_t mtimeMs)
{
    const HANDLE h = ::CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        return;
    }
    if (!content.empty())
    {
        DWORD w = 0;
        ::WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &w, nullptr);
    }
    const FILETIME m = UnixMsToFileTime(mtimeMs);
    ::SetFileTime(h, nullptr, nullptr, &m);
    ::CloseHandle(h);
}

// Agentmaster (the 2026-09-25 stuck-Running report, release 0.6.8.11, session d1f3f198): the scanner's
// catch-up END TO END — a REAL SessionScanner worker thread tailing staged transcripts, not just its
// pure gates. Each scenario is a shape that, under the old `size != lastSize` read gate, froze the
// cursor mid-history on a `stop_reason: tool_use` and left a finished session Running forever
// (recon-stop needs a terminal tail; recon-stop-idle deliberately never releases a pending tool_use):
//   (a) THE INCIDENT — a >1 MiB transcript restored at rest whose last turn produced NO assistant output
//       and fired NO Stop (the bare prompt is the tail), claude's heartbeat "idle". The first-sight tail
//       seek reads the tail window, so the facts are right on the first pass and recon-stop-idle releases.
//   (b) THE APPEND BURST — a primed cursor, then >1 MiB appended in one go ending in end_turn, then
//       quiet. The catch-up must continue on an UNCHANGED size until the end_turn is read.
//   (c) THE ALIGNMENT FALLBACK — the transcript ENDS in a single >1 MiB line, so the tail window lies
//       inside it: the seek must fall back to the classic replay from 0, keep moving without growth,
//       grow past the giant line and reach the end_turn — without looping back to the tail seek.
// Every scenario sets its mtime minutes in the past, so each quiescence floor is already met: the only
// thing that can hold the release is the cursor. Stages a throwaway CLAUDE_CONFIG_DIR (the scanner
// resolves transcripts by id under <config>\projects) and restores it after. [Agentmaster]
void TestScannerCatchUp()
{
    std::wprintf(L"SessionScanner catch-up end to end (the 2026-09-25 stall: tail seek + backlog reads + fallback):\n");

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_scancatchup_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring cwd = L"K:\\am_scan\\catchup";
    const std::wstring dir = cfg + L"\\projects\\" + EncodeCwdToProjectDir(cwd);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ dir }, ec);

    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    // --- fixture lines (the shapes ParseTranscriptDelta folds; ASCII padding keeps sizes exact) ---
    // A mid-turn assistant step: stop_reason tool_use (a NON-interactive Bash, so no pending question).
    const auto toolUse = [](int i, size_t pad) {
        return std::string(R"j({"type":"assistant","uuid":"a)j") + std::to_string(i) +
               R"j(","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"text","text":")j" +
               std::string(pad, 'x') + R"j("},{"type":"tool_use","id":"t)j" + std::to_string(i) +
               R"j(","name":"Bash","input":{"command":"echo"}}]},"timestamp":"2026-09-23T07:00:00.000Z"})j" "\n";
    };
    // Its result: a user line carrying a tool_result block (a ToolResult event — never a human prompt).
    const auto toolResult = [](int i, size_t pad) {
        return std::string(R"j({"type":"user","uuid":"u)j") + std::to_string(i) +
               R"j(","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"t)j" + std::to_string(i) +
               R"j(","content":")j" + std::string(pad, 'y') + R"j("}]},"timestamp":"2026-09-23T07:00:01.000Z"})j" "\n";
    };
    // `count` tool_use/tool_result pairs of ~2*pad bytes each: a busy history whose every assistant
    // line is a pending tool_use — exactly what a mid-history cursor reads as "still mid-tool".
    const auto history = [&](int first, int count, size_t pad) {
        std::string h;
        for (int i = first; i < first + count; ++i)
        {
            h += toolUse(i, pad);
            h += toolResult(i, pad);
        }
        return h;
    };
    const auto endTurn = [](size_t pad) {
        return std::string(R"j({"type":"assistant","uuid":"e1","message":{"role":"assistant","model":"claude-test","stop_reason":"end_turn","content":[{"type":"text","text":"All done)j") +
               std::string(pad, '.') + R"j("}]},"timestamp":"2026-09-23T07:15:43.674Z"})j" "\n";
    };
    const std::string bareprompt =
        R"j({"type":"user","uuid":"p1","message":{"role":"user","content":"Start working until you get a system reminder about context"},"timestamp":"2026-09-25T07:41:08.213Z"})j" "\n";
    const std::string trailers =
        R"j({"type":"last-prompt","lastPrompt":"Start working","leafUuid":"p1"})j" "\n"
        R"j({"type":"mode","mode":"normal"})j" "\n"
        R"j({"type":"permission-mode","permissionMode":"bypassPermissions"})j" "\n";

    const int64_t quietMtime = NowMsTest() - 120000; // two minutes quiet: every quiescence floor (2 s / 5 s / 30 s) already met
    constexpr int64_t MiB = 1 << 20;

    // Runs one scenario: register a LIVE Running session with `presence` (claude's heartbeat as the
    // S-lane would publish it), start a REAL scanner over it, run `afterStart` with the registry (the
    // mid-test append + its sanity probe, if any), and poll until the session leaves Running or
    // `budgetMs` elapses. Returns the final state. The scanner is stopped + joined before returning, so
    // no worker outlives the scenario's fixture.
    const auto runScenario = [&](const std::wstring& id, const std::wstring& presence, const std::function<void(SessionRegistry&)>& afterStart, int budgetMs) {
        auto reg = std::make_shared<SessionRegistry>();
        SessionInfo s = MakeSession(id, SessionState::Running);
        s.workingDir = cwd;
        s.live = true; // the scanner reconciles LIVE sessions only
        s.presenceStatus = presence;
        reg->Upsert(s);
        SessionScanner scanner{ reg };
        scanner.Start();
        if (afterStart)
        {
            afterStart(*reg);
        }
        SessionState finalState = SessionState::Running;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (const auto cur = reg->Get(id); cur && cur->state != SessionState::Running)
            {
                finalState = cur->state;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        scanner.Stop();
        return finalState;
    };

    // --- (a) THE INCIDENT: the restored, aborted no-output turn ---
    {
        const std::wstring id = L"d1f3f198-0000-4000-8000-00000000000a";
        std::string t = history(0, 200, 4000); // ~1.6 MB of pending tool_use history
        t += endTurn(0); // the previous turn DID end cleanly (two days earlier)
        t += bareprompt; // the aborted turn: a prompt, then NOTHING — no assistant line, no Stop hook
        t += trailers;
        CHECK(static_cast<int64_t>(t.size()) > MiB + MiB / 2, "catch-up (a) fixture: the transcript is well past one window (the first 1 MiB is pure tool_use history)");
        MakeJsonl(dir + L"\\" + id + L".jsonl", t, quietMtime, quietMtime - 1000);
        const SessionState got = runScenario(id, L"idle", nullptr, 6000);
        CHECK(got == SessionState::WaitingForInput,
              "catch-up (a) THE INCIDENT: a restored >1 MiB transcript whose tail is a no-output turn + heartbeat idle -> released to WaitingForInput (was: first chunk parked on a mid-history tool_use, stuck Running forever)");
    }

    // --- (b) THE APPEND BURST: a primed cursor, then >1 MiB lands at once and the file goes quiet ---
    {
        const std::wstring id = L"d1f3f198-0000-4000-8000-00000000000b";
        const std::wstring path = dir + L"\\" + id + L".jsonl";
        MakeJsonl(path, history(0, 3, 2000), quietMtime, quietMtime - 1000); // small: fits one window, read whole, primed; tail = tool_use (mid-tool)
        bool stillRunningBeforeBurst = false;
        const SessionState got = runScenario(id, L"" /* no heartbeat: only the transcript can end it */, [&](SessionRegistry& r) {
            // Let the first passes prime on the small file. Its tail is a pending tool_use, so NOTHING may
            // end the turn yet — the sanity half of this scenario: the catch-up fix must not start
            // ending genuinely mid-tool turns.
            std::this_thread::sleep_for(std::chrono::milliseconds(900));
            const auto before = r.Get(id);
            stillRunningBeforeBurst = before && before->state == SessionState::Running;
            std::string burst = history(10, 200, 4000); // ~1.6 MB appended in one write...
            burst += endTurn(0); // ...ending the turn cleanly
            AppendJsonl(path, burst, quietMtime); // then quiet: a finished turn never grows the file again
        },
                                             8000);
        CHECK(stillRunningBeforeBurst, "catch-up (b) sanity: a primed cursor on a pending tool_use tail (no heartbeat) keeps the turn Running — nothing ends a genuinely mid-tool turn");
        CHECK(got == SessionState::WaitingForInput,
              "catch-up (b) THE BURST: >1 MiB appended then quiet -> the catch-up keeps reading on an UNCHANGED size, reaches end_turn, recon-stop releases (was: one 1 MiB chunk, parked on a mid-burst tool_use)");
    }

    // --- (c) THE ALIGNMENT FALLBACK: the transcript ENDS in one >1 MiB line ---
    {
        const std::wstring id = L"d1f3f198-0000-4000-8000-00000000000c";
        std::string t = history(0, 60, 4000); // ~0.5 MB of tool_use history...
        t += endTurn(static_cast<size_t>(MiB + MiB / 5)); // ...then ONE ~1.2 MiB end_turn line: the whole tail window lies inside it
        CHECK(t.find('\n', t.size() - static_cast<size_t>(MiB)) == t.size() - 1, "catch-up (c) fixture: the last window's ONLY newline is its last byte (no alignable line)");
        MakeJsonl(dir + L"\\" + id + L".jsonl", t, quietMtime, quietMtime - 1000);
        const SessionState got = runScenario(id, L"", nullptr, 8000);
        CHECK(got == SessionState::WaitingForInput,
              "catch-up (c) THE FALLBACK: a window inside one giant final line falls back to replay-from-0, keeps moving without growth, grows past the 1.2 MiB line, reaches end_turn -> WaitingForInput (no tail-seek loop)");
    }

    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
}

// Agentmaster (the TURN-START RACE — 2026-10-01, HOOKS.md "State machine", NewerPromptNotYetInTranscript):
// a prompt's UserPromptSubmit sets Running and Wake()s the scanner ~6 ms later. Claude writes the prompt
// line only after its hooks finish, so that pass saw the PREVIOUS turn's end_turn, a transcript quiet for
// minutes and a heartbeat not yet refreshed off "idle". recon-stop (or, after a no-op turn,
// recon-stop-idle) then synthesized a Stop: Running -> Waiting -> Running within ~220 ms. That hit about
// 29% of the day's prompts, 92% of that day's false Waitings, and 1,840 times over 97 days of the
// release log.
// The guard: hold the tail-judging synths while the newest PROMPT-CARRYING UserPromptSubmit's stamp is
// strictly newer than the transcript's last write, for at most kScanPromptLandingGraceMs.
//   Part 1 pins the pure predicate and its wiring into the three gates.
//   Part 2 drives a REAL SessionScanner thread over staged transcripts (the TestScannerCatchUp harness),
//   waking it on every registry notify exactly as Engine.cpp does — the wake IS the race's trigger. It
//   asserts four outcomes:
//     (a) the race holds Running, and the prompt landing keeps it Running;
//     (b) a genuine missed Stop still releases;
//     (c) a prompt that never lands releases once the grace passes;
//     (d) the race after a no-op turn (recon-stop-idle's shape) holds too.
// Stages a throwaway CLAUDE_CONFIG_DIR and restores it after. [Agentmaster]
void TestTurnStartRaceGuard()
{
    std::wprintf(L"Turn-start race guard (a prompt the transcript has not recorded yet holds the turn-end synths):\n");

    // --- Part 1: the pure predicate, then its wiring into each gate ---
    constexpr int64_t P = 1'000'000; // a prompt stamp (the forwarder's start time)
    CHECK(NewerPromptNotYetInTranscript(P, P - 120'000, P + 6),
          "guard: a prompt newer than every transcript byte, 6 ms on -> HOLD (the race)");
    CHECK(!NewerPromptNotYetInTranscript(P, P + 300, P + 400),
          "guard: the transcript was written after the prompt (its line landed) -> release");
    CHECK(!NewerPromptNotYetInTranscript(P, P, P + 10),
          "guard: stamp == last write -> not strictly newer -> release");
    CHECK(!NewerPromptNotYetInTranscript(0, P, P + 10),
          "guard: no prompt stamp (a hookless session) -> inert");
    CHECK(!NewerPromptNotYetInTranscript(P, 0, P + 10),
          "guard: unknown tail write (no stat yet) -> inert, never suppress blind");
    CHECK(NewerPromptNotYetInTranscript(P, P - 120'000, P + kScanPromptLandingGraceMs - 1),
          "guard: still inside the landing grace -> HOLD");
    CHECK(!NewerPromptNotYetInTranscript(P, P - 120'000, P + kScanPromptLandingGraceMs),
          "guard: the grace passed and the prompt never landed -> release (no stuck Running)");
    CHECK(NewerPromptNotYetInTranscript(P, P - 120'000, 0),
          "guard: no clock supplied (a legacy caller) -> unbounded hold, the old recon-error behavior");
    CHECK(NewerPromptNotYetInTranscript(P, P - 120'000, P - 5),
          "guard: a prompt stamped just after the pass read its clock -> HOLD");

    const int64_t quiet = 120'000; // a transcript quiet for two minutes: every quiescence floor met
    CHECK(!ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, quiet, false, P, P - quiet, P + 6),
          "recon-stop: the turn-start race (the previous turn's end_turn, the new prompt not landed) -> HOLD");
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, quiet, false, P - 200'000, P - quiet, P + 6),
          "recon-stop: a genuine missed Stop (the end_turn was written after the turn's own prompt) -> fires");
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, quiet, false, P, P - quiet, P + kScanPromptLandingGraceMs),
          "recon-stop: a prompt that never reached the transcript -> the classic verdict runs once the grace passes");
    CHECK(!ShouldSynthesizeStop(SessionState::NeedsApproval, L"end_turn", false, quiet, false, P, P - quiet, P + 6),
          "recon-stop: NeedsApproval with a new prompt in flight -> HOLD too");
    CHECK(ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, quiet),
          "recon-stop: a legacy call (no stamps) -> the classic behavior, unchanged");
    CHECK(!ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, quiet, P, P - quiet, P + 6),
          "recon-stop-idle: a new prompt after a no-op turn (cleared tail, stale idle heartbeat) -> HOLD");
    CHECK(ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, quiet, P - 200'000, P - quiet, P + 6),
          "recon-stop-idle: the no-op turn's own prompt landed (the tail was written after it) -> releases as before");
    CHECK(ShouldSynthesizeStopFromPresenceIdle(SessionState::Running, L"idle", L"", false, quiet, P, P - quiet, P + kScanPromptLandingGraceMs),
          "recon-stop-idle: a prompt that never landed releases once the grace passes");
    CHECK(!ShouldSynthesizeError(SessionState::Running, true, quiet, P, P - quiet, P + 6),
          "recon-error: a retry not yet in the transcript -> HOLD (the 2b34b07f guard, unchanged inside the grace)");
    CHECK(ShouldSynthesizeError(SessionState::Running, true, quiet, P, P - quiet, P + kScanPromptLandingGraceMs),
          "recon-error: a retry that never reached the transcript re-asserts Error after the grace (so recon-stop cannot land Waiting first)");

    // --- Part 2: END TO END over a REAL scanner thread ---
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_turnstart_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring cwd = L"K:\\am_scan\\turnstart";
    const std::wstring dir = cfg + L"\\projects\\" + EncodeCwdToProjectDir(cwd);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ dir }, ec);

    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    // The previous turn, finished cleanly: a prompt and its end_turn reply.
    const std::string previousTurn =
        R"j({"type":"user","uuid":"p0","message":{"role":"user","content":"the previous question"},"timestamp":"2026-10-01T17:35:00.000Z"})j" "\n"
        R"j({"type":"assistant","uuid":"a0","parentUuid":"p0","message":{"role":"assistant","model":"claude-test","stop_reason":"end_turn","content":[{"type":"text","text":"Done."}]},"timestamp":"2026-10-01T17:35:05.000Z"})j" "\n";
    // A no-op turn: a prompt that produced no assistant output (the presence-idle release's own shape).
    const std::string noOpPrompt =
        R"j({"type":"user","uuid":"p9","message":{"role":"user","content":"a prompt that produced nothing"},"timestamp":"2026-10-01T17:35:10.000Z"})j" "\n";
    // The new prompt's own line, as claude writes it once its UserPromptSubmit hooks finish.
    const std::string newPromptLine =
        R"j({"type":"user","uuid":"p1","parentUuid":"a0","message":{"role":"user","content":"the new prompt"},"timestamp":"2026-10-01T17:37:13.045Z"})j" "\n";

    const int64_t lastWriteMs = NowMsTest() - 120'000; // two minutes quiet: every quiescence floor (2 s / 5 s / 30 s) met

    // What one scenario observed: did the session ever leave Running after it first read Running
    // (recorded by a registry observer, so a ~220 ms flicker cannot slip between polls), and where did
    // it end up.
    struct Outcome
    {
        bool leftRunning;
        SessionState finalState;
    };
    // Runs one scenario on a LIVE session (starting WaitingForInput) whose heartbeat reads `presence`.
    //   id      — the session id (its transcript must already be staged under `dir`).
    //   seed    — runs BEFORE the scanner starts (e.g. a UserPromptSubmit that already set Running).
    //   act     — runs once the scanner has found and primed the transcript (~600 ms in): the mid-scenario
    //             UserPromptSubmit / append, including its own observation sleeps.
    //   watchMs — extra observation time after `act`.
    // The observer also Wake()s the scanner on every notify, the production wiring (Engine.cpp). The
    // scanner is stopped and the observer detached before returning, so nothing outlives the fixture.
    const auto runScenario = [&](const std::wstring& id, const std::wstring& presence,
                                 const std::function<void(SessionRegistry&)>& seed,
                                 const std::function<void(SessionRegistry&)>& act, int watchMs) {
        auto reg = std::make_shared<SessionRegistry>();
        SessionInfo s = MakeSession(id, SessionState::WaitingForInput);
        s.workingDir = cwd;
        s.live = true; // the scanner reconciles LIVE sessions only
        s.presenceStatus = presence;
        reg->Upsert(s);
        if (seed)
        {
            seed(*reg);
        }
        SessionScanner scanner{ reg };
        std::atomic<bool> sawRunning{ false };
        std::atomic<bool> leftRunning{ false };
        const auto token = reg->AddObserver([&](const SessionInfo& si, HookEvent) {
            if (si.id == id)
            {
                if (si.state == SessionState::Running)
                {
                    sawRunning = true;
                }
                else if (sawRunning)
                {
                    leftRunning = true;
                }
            }
            scanner.Wake();
        });
        scanner.Start();
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        if (act)
        {
            act(*reg);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(watchMs));
        scanner.Stop();
        reg->RemoveObserver(token);
        const auto cur = reg->Get(id);
        return Outcome{ leftRunning.load(), cur ? cur->state : SessionState::Idle };
    };
    // A prompt-carrying UserPromptSubmit stamped `tsMs` (the forwarder's start time).
    const auto submit = [](SessionRegistry& r, const std::wstring& id, const std::wstring& text, int64_t tsMs) {
        HookMessage m = UPS(id, text);
        m.ts = tsMs;
        r.OnHookEvent(m);
    };

    // --- (a) THE RACE, then the prompt landing ---
    {
        const std::wstring id = L"cf273521-0000-4000-8000-0000000000a1";
        const std::wstring path = dir + L"\\" + id + L".jsonl";
        MakeJsonl(path, previousTurn, lastWriteMs, lastWriteMs - 5000);
        bool runningBeforeLanding = false;
        bool runningAfterLanding = false;
        const Outcome o = runScenario(id, L"idle", nullptr, [&](SessionRegistry& r) {
            submit(r, id, L"the new prompt", NowMsTest()); // Running; the observer wakes a pass at once, before the line lands
            std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // the race window, and five Running-cadence passes past it
            const auto before = r.Get(id);
            runningBeforeLanding = before && before->state == SessionState::Running;
            AppendJsonl(path, newPromptLine, NowMsTest()); // claude records the prompt once its hooks finish
            std::this_thread::sleep_for(std::chrono::milliseconds(1000));
            const auto after = r.Get(id);
            runningAfterLanding = after && after->state == SessionState::Running;
        },
                                      200);
        CHECK(!o.leftRunning,
              "e2e (a) THE RACE: a prompt the transcript has not recorded yet never lets the session leave Running (was: a synthesized Stop off the previous turn's end_turn ~6 ms after the UPS)");
        CHECK(runningBeforeLanding, "e2e (a) 1.5 s on, the prompt line still unwritten: Running");
        CHECK(runningAfterLanding, "e2e (a) the prompt line lands: still Running (the new turn is under way)");
    }

    // --- (b) THE CONTROL: a genuine missed Stop still releases ---
    {
        const std::wstring id = L"cf273521-0000-4000-8000-0000000000b2";
        MakeJsonl(dir + L"\\" + id + L".jsonl", previousTurn, lastWriteMs, lastWriteMs - 5000);
        const Outcome o = runScenario(id, L"idle", [&](SessionRegistry& r) {
            submit(r, id, L"the previous question", lastWriteMs - 5000); // the turn's OWN prompt, submitted before its end_turn was written; its Stop hook then dropped
        },
                                      nullptr, 1500);
        CHECK(o.finalState == SessionState::WaitingForInput,
              "e2e (b) a genuine missed Stop (the end_turn written AFTER the turn's prompt) still releases to WaitingForInput: the guard never blocks the backstop");
    }

    // --- (c) A PROMPT THAT NEVER LANDED: released once the grace passes ---
    {
        const std::wstring id = L"cf273521-0000-4000-8000-0000000000c3";
        MakeJsonl(dir + L"\\" + id + L".jsonl", previousTurn, lastWriteMs, lastWriteMs - 5000);
        const Outcome o = runScenario(id, L"idle", [&](SessionRegistry& r) {
            // Newer than every transcript byte, but submitted longer ago than the grace: an Esc during the
            // hook phase, or a re-submit before the first one took.
            submit(r, id, L"a prompt claude never recorded", NowMsTest() - (kScanPromptLandingGraceMs + 5'000));
        },
                                      nullptr, 1500);
        CHECK(o.finalState == SessionState::WaitingForInput,
              "e2e (c) a prompt that never reached the transcript releases once kScanPromptLandingGraceMs has passed: no stuck Running (the d1f3f198 shape)");
    }

    // --- (d) THE RACE after a no-op turn: recon-stop-idle's shape ---
    {
        const std::wstring id = L"cf273521-0000-4000-8000-0000000000d4";
        MakeJsonl(dir + L"\\" + id + L".jsonl", previousTurn + noOpPrompt, lastWriteMs, lastWriteMs - 5000);
        const Outcome o = runScenario(id, L"idle", nullptr, [&](SessionRegistry& r) {
            submit(r, id, L"the new prompt", NowMsTest());
            std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        },
                                      200);
        CHECK(!o.leftRunning && o.finalState == SessionState::Running,
              "e2e (d) THE RACE after a no-op turn: a cleared tail + a stale idle heartbeat no longer release a turn that just started (was: recon-stop-idle -> Waiting)");
    }

    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
}

// Agentmaster (QUESTION TOOLS — HOOKS.md "Question tools"; QuestionTools.h): the tools that, like AskUserQuestion, ask the
// user something and wait for the answer, listed in the cog's Claude tab. Pins the pure parts (the anchored,
// case-sensitive glob; the box's lexer and every verdict the cog's border and status line show; the built-in
// AskUserQuestion; the process-wide list and its never-installed default), the parser (every tool_use name kept, the
// interactive one picked under the list in effect), and END TO END over a REAL scanner thread the measured shape the
// feature exists for: claude's heartbeat reads "busy" for the WHOLE time an MCP question waits (2026-11-14: an
// 8-minute AskUserHtmlQuestion, "busy" throughout, its call line the transcript's last line), and the "busy" override of
// the quiet clock used to hold recon-block for exactly that long, so the session read Running until the answer.
// Scenarios: (a) the fix itself, (b) a pending Bash stays Running, (c) a list change reaches a call already pending with
// no new line, (d) the answer releases it to Running, (e) an Esc ends the turn at Waiting with no Running blip, (f) a
// call a dead claude left behind is not taken for an open question when a resumed claude reads "busy", (g) a pending
// AskUserQuestion line under "busy" keeps the classic clock (Running), bit for bit as before.
// Stages a throwaway CLAUDE_CONFIG_DIR like TestTurnStartRaceGuard and restores it, and the process-wide list, before
// returning (the list is shared by every test in this process). [Agentmaster]
void TestQuestionTools()
{
    std::wprintf(L"Question tools (a listed tool that waits for the user reads Needs approval):\n");
    const std::wstring kQ{ kDefaultQuestionTools }; // mcp__ask-user-html-question__AskUserHtmlQuestion
    const auto savedList = ::Agentmaster::detail::QuestionToolPatternsSlot().load();

    // --- Part 1: the glob ---
    CHECK(QuestionToolGlobMatch(kQ, kQ), "glob: a full name matches itself");
    CHECK(!QuestionToolGlobMatch(L"mcp__a__Ask", L"mcp__a__AskLater"), "glob: anchored at the end (never inside a longer name)");
    CHECK(!QuestionToolGlobMatch(L"mcp__a__Ask", L"xmcp__a__Ask"), "glob: anchored at the start");
    CHECK(!QuestionToolGlobMatch(L"mcp__a__ask", L"mcp__a__Ask"), "glob: case-sensitive, like Claude Code's tool names");
    CHECK(QuestionToolGlobMatch(L"mcp__my-survey__*", L"mcp__my-survey__poll") && QuestionToolGlobMatch(L"mcp__my-survey__*", L"mcp__my-survey__"),
          "glob: a trailing * covers every tool of a server (the empty run too)");
    CHECK(!QuestionToolGlobMatch(L"mcp__my-survey__*", L"mcp__my-survey2__ask"), "glob: a * never excuses a literal that differs");
    CHECK(QuestionToolGlobMatch(L"mcp__*__AskHuman", L"mcp__a__AskHuman") && !QuestionToolGlobMatch(L"mcp__*__AskHuman", L"mcp__a__AskHumanLater"),
          "glob: an inner * still needs the literal tail at the very end");
    CHECK(QuestionToolGlobMatch(L"*a*b", L"aaab") && QuestionToolGlobMatch(L"a*b*c", L"aXbYc") && !QuestionToolGlobMatch(L"a*b*c", L"aXbY"),
          "glob: backtracking across several *");
    CHECK(QuestionToolGlobMatch(L"", L"") && !QuestionToolGlobMatch(L"", L"x") && QuestionToolGlobMatch(L"*", L""), "glob: the empty pattern and the lone *");
    CHECK(IsQuestionToolPatternChar(L'-') && IsQuestionToolPatternChar(L'*') && IsQuestionToolPatternChar(L'_') && !IsQuestionToolPatternChar(L' ') &&
              !IsQuestionToolPatternChar(L'.') && !IsQuestionToolPatternChar(L'|'),
          "glob: the accepted characters are a tool name's own plus *");

    // --- Part 2: the box's lexer (the cog's border + status line, and what the engine applies) ---
    {
        const auto r = LexQuestionToolsText(kDefaultQuestionTools);
        CHECK(r.patterns.size() == 1 && r.patterns[0] == kQ && r.ok == 1 && r.warn == 0 && r.error == 0 && r.worst == QuestionToolLineKind::Ok,
              "lex: the shipped default is one clean pattern");
    }
    {
        const auto r = LexQuestionToolsText(L"");
        CHECK(r.patterns.empty() && r.ok == 0 && r.warn == 0 && r.error == 0 && r.worst == QuestionToolLineKind::Ok, "lex: an empty box lists nothing (AskUserQuestion only)");
    }
    {
        const auto r = LexQuestionToolsText(L"# my notes\r\n\r\n   \t");
        CHECK(r.patterns.empty() && r.warn == 0 && r.error == 0, "lex: notes and blank lines apply nothing and report nothing");
    }
    {
        const auto r = LexQuestionToolsText(L"  mcp__x__ask  \r\nmcp__x__ask");
        CHECK(r.patterns.size() == 1 && r.patterns[0] == L"mcp__x__ask" && r.warn == 1 && r.firstIssueLine == 2,
              "lex: a line is trimmed; a repeat warns on ITS line (CRLF counts as one break)");
    }
    {
        const auto r = LexQuestionToolsText(L"AskUserQuestion");
        CHECK(r.patterns.empty() && r.warn == 1 && r.worst == QuestionToolLineKind::Warn, "lex: AskUserQuestion is built in: warned, never added");
    }
    {
        const auto r = LexQuestionToolsText(L"mcp x");
        CHECK(r.patterns.empty() && r.error == 1 && r.worst == QuestionToolLineKind::Error && r.firstIssue.find(L"a space") != std::wstring::npos,
              "lex: a space is refused, and the status names it");
    }
    {
        const auto r = LexQuestionToolsText(L"mcp__a.b");
        CHECK(r.patterns.empty() && r.error == 1, "lex: a character no tool name holds is refused");
    }
    {
        const auto r = LexQuestionToolsText(L"**");
        CHECK(r.patterns.empty() && r.error == 1, "lex: nothing but * is refused (every tool call would read Needs approval)");
    }
    {
        const auto r = LexQuestionToolsText(std::wstring(kMaxQuestionToolPatternChars + 1, L'a'));
        CHECK(r.patterns.empty() && r.error == 1, "lex: an over-long line is refused");
    }
    {
        const auto r = LexQuestionToolsText(L"mcp__a__q\rB*");
        CHECK(r.patterns.size() == 2 && r.ok == 2 && r.warn == 1 && r.firstIssueLine == 2 && r.worst == QuestionToolLineKind::Warn,
              "lex: a pattern that also matches Bash applies, with a warning (the XAML box's CR newlines)");
    }
    {
        const auto r = LexQuestionToolsText(L"bad line\nmcp__ok__x");
        CHECK(r.patterns.size() == 1 && r.patterns[0] == L"mcp__ok__x" && r.error == 1 && r.worst == QuestionToolLineKind::Error,
              "lex: a refused line does not stop the good ones");
    }
    {
        std::wstring many;
        for (size_t i = 0; i <= kMaxQuestionTools; ++i)
        {
            many += L"mcp__s__t" + std::to_wstring(i) + L"\n";
        }
        const auto r = LexQuestionToolsText(many);
        CHECK(r.patterns.size() == kMaxQuestionTools && r.warn == 1, "lex: a line past the cap is warned and ignored");
    }
    CHECK(ParseQuestionToolPatterns(L"mcp__a__q\r# n\rAskUserQuestion\rbad x") == std::vector<std::wstring>{ L"mcp__a__q" },
          "parse: exactly the lexer's applied patterns");

    // --- Part 3: the verdict, and the process-wide list ---
    CHECK(IsQuestionToolIn(L"AskUserQuestion", {}) && !IsQuestionToolIn(L"", { L"*x" }) && IsQuestionToolIn(L"mcp__a__b", { L"mcp__a__*" }) &&
              !IsQuestionToolIn(L"Bash", { L"mcp__a__*" }),
          "verdict: built in, by pattern, and nothing else");
    ::Agentmaster::detail::QuestionToolPatternsSlot().store(nullptr); // a process that never installed a list
    CHECK(IsQuestionTool(kQ) && !IsQuestionTool(L"mcp__other__ask") && IsQuestionTool(L"AskUserQuestion"), "list: never installed -> the shipped default (and the built-in)");
    CHECK(*QuestionToolPatterns() == std::vector<std::wstring>{ kQ }, "list: never installed -> QuestionToolPatterns() reports the shipped default");
    SetQuestionToolPatterns({});
    CHECK(!IsQuestionTool(kQ) && IsQuestionTool(L"AskUserQuestion") && !IsInteractiveTool(kQ) && IsInteractiveTool(L"AskUserQuestion"),
          "list: cleared -> AskUserQuestion only (the scanner's IsInteractiveTool follows)");
    SetQuestionToolPatterns({ L"mcp__srv__*" });
    CHECK(IsInteractiveTool(L"mcp__srv__ask") && !IsInteractiveTool(kQ), "list: a wildcard line covers its server, and only it");
    CHECK(FirstInteractiveToolName({ L"Bash", L"mcp__srv__ask", L"mcp__srv__b" }) == L"mcp__srv__ask" && FirstInteractiveToolName({ L"Bash" }).empty() &&
              FirstInteractiveToolName({}).empty(),
          "list: the first interactive name of a message, else none");

    // --- Part 4: the parser keeps every tool name and picks the interactive one under the list in effect ---
    SetQuestionToolPatterns({ kQ });
    const std::wstring questionLine =
        L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"" + kQ + L"\",\"input\":{}}]}}\n";
    {
        const auto p = ParseTranscriptDelta(questionLine);
        CHECK(p.events.size() == 1 && p.events[0].toolName == kQ && p.events[0].toolUseNames == std::vector<std::wstring>{ kQ },
              "parse: a listed MCP question tool is the message's interactive tool");
    }
    {
        const std::wstring both = L"{\"type\":\"assistant\",\"message\":{\"stop_reason\":\"tool_use\",\"content\":[{\"type\":\"tool_use\",\"name\":\"Bash\",\"input\":{}},"
                                  L"{\"type\":\"tool_use\",\"name\":\"" + kQ + L"\",\"input\":{}}]}}\n";
        const auto p = ParseTranscriptDelta(both);
        CHECK(p.events.size() == 1 && p.events[0].toolName == kQ && p.events[0].toolUseNames.size() == 2 && p.events[0].toolUseNames[0] == L"Bash",
              "parse: every tool name kept in block order, the question picked from them");
    }
    SetQuestionToolPatterns({});
    {
        const auto p = ParseTranscriptDelta(questionLine);
        CHECK(p.events.size() == 1 && p.events[0].toolName.empty() && p.events[0].toolUseNames == std::vector<std::wstring>{ kQ },
              "parse: a tool off the list is no question, but its name is kept for the scanner's re-judge");
    }
    SetQuestionToolPatterns({ kQ });
    CHECK(ShouldSynthesizeBlockedOnUser(SessionState::Running, kQ, false, 5000), "recon-block gate: a listed question tool blocks like AskUserQuestion");

    // --- Part 5: END TO END over a REAL scanner thread, claude's heartbeat on "busy" (the question tool runs) ---
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_qtools_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring cwd = L"K:\\am_scan\\qtools";
    const std::wstring dir = cfg + L"\\projects\\" + EncodeCwdToProjectDir(cwd);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    // The turn as Claude Code writes it: the prompt, then the call — the transcript's last line, no result under it while
    // the question is open (the measured shape). `tool` names the called tool (narrow: the fixture is UTF-8 bytes).
    const std::string promptLine =
        R"j({"type":"user","uuid":"u1","message":{"role":"user","content":"pick a design"},"timestamp":"2026-11-14T05:22:00.000Z"})j" "\n";
    const auto callLine = [](const std::string& tool) {
        return std::string{ R"j({"type":"assistant","uuid":"a1","parentUuid":"u1","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"toolu_a1","name":")j" } +
               tool + R"j(","input":{}}]},"timestamp":"2026-11-14T05:22:47.233Z"})j" "\n";
    };
    const std::string kQNarrow = "mcp__ask-user-html-question__AskUserHtmlQuestion";
    // The answer: the call's result, then the agent working on (a Bash call: a non-terminal tail).
    const std::string answerLines =
        R"j({"type":"user","uuid":"r1","parentUuid":"a1","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"toolu_a1","content":"User answered: Cards"}]},"timestamp":"2026-11-14T05:30:41.280Z"})j" "\n"
        R"j({"type":"assistant","uuid":"a2","parentUuid":"r1","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"toolu_a2","name":"Bash","input":{}}]},"timestamp":"2026-11-14T05:30:44.586Z"})j" "\n";
    // An Esc while the question is open: the aborted call's result, then Claude Code's interrupt marker.
    const std::string escLines =
        R"j({"type":"user","uuid":"r1","parentUuid":"a1","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"toolu_a1","is_error":true,"content":"The user doesn't want to proceed with this tool use."}]},"timestamp":"2026-11-14T05:23:10.000Z"})j" "\n"
        R"j({"type":"user","uuid":"i1","parentUuid":"r1","message":{"role":"user","content":[{"type":"text","text":"[Request interrupted by user for tool use]"}]},"timestamp":"2026-11-14T05:23:10.010Z"})j" "\n";
    const int64_t quietMs = NowMsTest() - 5'000; // the call line landed five seconds ago: past the 2 s settle

    // One scenario: a LIVE, STARTED (a running tab: a dormant one holds the resume promotions), Running session whose
    // heartbeat reads `presence` ("busy" unless a scenario says otherwise), its transcript already staged under `dir`.
    // `act` runs once the scanner primed its cursor (~700 ms in), then the scenario watches `watchMs` more. Every notify
    // Wake()s the scanner, the production wiring (Engine.cpp). The scanner is stopped and the observer detached before
    // returning. Returns the final state.
    const auto runScenario = [&](const std::wstring& id, const std::function<void(SessionRegistry&)>& act, int watchMs, const std::wstring& presence = L"busy") {
        auto reg = std::make_shared<SessionRegistry>();
        SessionInfo s = MakeSession(id, SessionState::Running);
        s.workingDir = cwd;
        s.live = true;
        s.started = true;
        s.presenceStatus = presence;
        reg->Upsert(s);
        SessionScanner scanner{ reg };
        const auto token = reg->AddObserver([&scanner](const SessionInfo&, HookEvent) { scanner.Wake(); });
        scanner.Start();
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        if (act)
        {
            act(*reg);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(watchMs));
        scanner.Stop();
        reg->RemoveObserver(token);
        const auto cur = reg->Get(id);
        return cur ? cur->state : SessionState::Idle;
    };
    const auto stateOf = [](SessionRegistry& r, const std::wstring& id) {
        const auto cur = r.Get(id);
        return cur ? cur->state : SessionState::Idle;
    };

    // (a) THE FIX: a listed MCP question waiting under a "busy" heartbeat -> Needs approval.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000a1";
        MakeJsonl(dir + L"\\" + id + L".jsonl", promptLine + callLine(kQNarrow), quietMs, quietMs - 47'000);
        CHECK(runScenario(id, nullptr, 1500) == SessionState::NeedsApproval,
              "e2e (a) a listed MCP question tool waiting under a busy heartbeat -> NeedsApproval (was: Running until the answer)");
    }
    // (b) CONTROL: a pending Bash under the same "busy" heartbeat is work, not a question.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000b2";
        MakeJsonl(dir + L"\\" + id + L".jsonl", promptLine + callLine("Bash"), quietMs, quietMs - 47'000);
        CHECK(runScenario(id, nullptr, 1500) == SessionState::Running, "e2e (b) control: a pending Bash under a busy heartbeat stays Running");
    }
    // (c) A LIST CHANGE reaches a call already pending: off the list it stays Running; put on the list, the next pass
    //     re-judges the kept tool name and blocks — with no new transcript line.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000c3";
        MakeJsonl(dir + L"\\" + id + L".jsonl", promptLine + callLine(kQNarrow), quietMs, quietMs - 47'000);
        SetQuestionToolPatterns({});
        bool runningWhileOff = false;
        const SessionState ended = runScenario(id, [&](SessionRegistry& r) {
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            runningWhileOff = stateOf(r, id) == SessionState::Running;
            SetQuestionToolPatterns({ kQ }); // the user adds the tool in the cog and saves (the sink installs it)
        },
                                                     1500);
        CHECK(runningWhileOff, "e2e (c) the tool off the list: its open call reads Running");
        CHECK(ended == SessionState::NeedsApproval, "e2e (c) the tool put on the list while its call is open -> NeedsApproval on the next pass");
    }
    // (d) THE ANSWER: the call's result and the agent working on release it to Running (recon-resume on the answer).
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000d4";
        const std::wstring path = dir + L"\\" + id + L".jsonl";
        MakeJsonl(path, promptLine + callLine(kQNarrow), quietMs, quietMs - 47'000);
        bool blockedFirst = false;
        const SessionState ended = runScenario(id, [&](SessionRegistry& r) {
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            blockedFirst = stateOf(r, id) == SessionState::NeedsApproval;
            AppendJsonl(path, answerLines, NowMsTest()); // the user answers; claude records the result and works on
        },
                                                     1500);
        CHECK(blockedFirst, "e2e (d) the open question reads NeedsApproval first");
        CHECK(ended == SessionState::Running, "e2e (d) the answer (the call's result, the agent working on) -> Running");
    }
    // (e) AN ESC while the question is open: the turn ends at Waiting (recon-stop on the interrupt marker, once the
    //     heartbeat leaves "busy"), never through a false Running.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000e5";
        const std::wstring path = dir + L"\\" + id + L".jsonl";
        MakeJsonl(path, promptLine + callLine(kQNarrow), quietMs, quietMs - 47'000);
        bool blockedFirst = false;
        bool sawRunningAfterEsc = false;
        const SessionState ended = runScenario(id, [&](SessionRegistry& r) {
            std::this_thread::sleep_for(std::chrono::milliseconds(800));
            blockedFirst = stateOf(r, id) == SessionState::NeedsApproval;
            AppendJsonl(path, escLines, NowMsTest() - 3'000); // written three seconds ago: past the 2 s stop quiescence
            r.Update(id, [](SessionInfo& x) { x.presenceStatus = L"idle"; }); // claude's heartbeat after the Esc
            for (int i = 0; i < 10; ++i)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(150));
                sawRunningAfterEsc = sawRunningAfterEsc || stateOf(r, id) == SessionState::Running;
            }
        },
                                                     300);
        CHECK(blockedFirst, "e2e (e) the open question reads NeedsApproval first");
        CHECK(!sawRunningAfterEsc, "e2e (e) the Esc never passes through a false Running");
        CHECK(ended == SessionState::WaitingForInput, "e2e (e) the Esc ends the turn -> WaitingForInput");
    }
    // (f) A CALL LEFT BY A CLAUDE THAT DIED: its line is read while no heartbeat says working (the dead claude's is gone),
    //     then a resumed claude reads "busy" while it loads, before its first line. That "busy" is the new claude's own
    //     work, not the old question: the session must stay Running, never a false NeedsApproval (pendingCallUnderWork).
    //     The line is fresh (quiet under 2 s) so no pass blocks it before the heartbeat comes back.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000f6";
        MakeJsonl(dir + L"\\" + id + L".jsonl", promptLine + callLine(kQNarrow), NowMsTest(), NowMsTest() - 47'000);
        bool sawBlocked = false;
        const SessionState ended = runScenario(id, [&](SessionRegistry& r) {
            r.Update(id, [](SessionInfo& x) { x.presenceStatus = L"busy"; }); // the resumed claude's heartbeat
            for (int i = 0; i < 25; ++i) // 2.5 s: well past the line's 2 s settle
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
                sawBlocked = sawBlocked || stateOf(r, id) == SessionState::NeedsApproval;
            }
        },
                                                     200, L"");
        CHECK(!sawBlocked && ended == SessionState::Running,
              "e2e (f) a listed call read with no live heartbeat, then a NEW busy stint (a resumed claude) -> stays Running, no false NeedsApproval");
    }
    // (g) AskUserQuestion keeps the old clock bit for bit: its live heartbeat reads "waiting", and its call line is
    //     written only once answered, so a pending one under "busy" is a stale line and the session stays Running.
    {
        const std::wstring id = L"9a0e5f1c-0000-4000-8000-0000000000a7";
        MakeJsonl(dir + L"\\" + id + L".jsonl", promptLine + callLine("AskUserQuestion"), quietMs, quietMs - 47'000);
        CHECK(runScenario(id, nullptr, 1500) == SessionState::Running,
              "e2e (g) a pending AskUserQuestion line under a busy heartbeat keeps the classic clock -> Running (unchanged)");
    }

    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
    ::Agentmaster::detail::QuestionToolPatternsSlot().store(savedList); // every later test judges by the list it found
}

// Agentmaster (DEACTIVATE == the window-restored state — ScanSessionIsDormant): a DORMANT session (live, ours,
// not started — a window-restored tab nobody entered, or a tab parked by "Deactivate ▸") must never be
// promoted to Running by the scanner. The Deactivate shape END TO END on a REAL SessionScanner thread: a
// session primes its cursor while its claude runs, is parked (started=false, state normalized to Idle), and
// then the closed claude's RESIDUE lands — a fresh mid-turn transcript line (recon-run's input, consumed by
// the already-primed cursor) and a fresh subagent side file (recon-subagent's input). Before the hold, either
// one re-lit the parked tab Running on the next pass, where it stayed until the tab was entered. It must stay
// Idle. Then the SAME residue with the tab started (the woken claude really working) must light Running —
// proving the hold is what kept it at rest, not a quirk of the fixture. Plus the pure predicate's truth
// table. Stages a throwaway CLAUDE_CONFIG_DIR like TestScannerCatchUp and restores it after. [Agentmaster]
void TestScannerDormantHold()
{
    std::wprintf(L"SessionScanner dormant hold (a parked or restored tab is never promoted to Running):\n");

    // --- the pure predicate ---
    {
        SessionInfo p = MakeSession(L"dormant-pure");
        p.live = true;
        p.started = false;
        p.external = false;
        CHECK(ScanSessionIsDormant(p), "dormant: live + ours + never started == dormant");
        p.started = true;
        CHECK(!ScanSessionIsDormant(p), "dormant: a started session is not dormant");
        p.started = false;
        p.external = true;
        CHECK(!ScanSessionIsDormant(p), "dormant: an ADOPTED session is never dormant (its started flag is not maintained)");
        p.external = false;
        p.live = false;
        CHECK(!ScanSessionIsDormant(p), "dormant: an archived session is not dormant (the scanner does not reconcile it anyway)");
    }

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_scandormant_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring cwd = L"K:\\am_scan\\dormant";
    const std::wstring dir = cfg + L"\\projects\\" + EncodeCwdToProjectDir(cwd);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ dir }, ec);

    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    // A completed turn (prompt + end_turn): the transcript the running claude had written when it was parked.
    const std::string completed =
        R"j({"type":"user","uuid":"p1","message":{"role":"user","content":"work on the parser"},"timestamp":"2026-10-01T10:00:00.000Z"})j" "\n"
        R"j({"type":"assistant","uuid":"a1","message":{"role":"assistant","model":"claude-test","stop_reason":"end_turn","content":[{"type":"text","text":"done"}]},"timestamp":"2026-10-01T10:00:05.000Z"})j" "\n";
    // A mid-turn assistant step (a NON-interactive Bash tool_use): a turn event whose tail says "in progress".
    const auto toolUse = [](int i) {
        return std::string(R"j({"type":"assistant","uuid":"m)j") + std::to_string(i) +
               R"j(","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"tu)j" +
               std::to_string(i) + R"j(","name":"Bash","input":{"command":"echo"}}]},"timestamp":"2026-10-01T10:01:00.000Z"})j" "\n";
    };

    const std::wstring id = L"d0a7c1de-0000-4000-8000-0000000000d1";
    const std::wstring path = dir + L"\\" + id + L".jsonl";
    const std::wstring sideDir = dir + L"\\" + id + L"\\subagents";
    std::filesystem::create_directories(std::filesystem::path{ sideDir }, ec);
    const int64_t quiet = NowMsTest() - 120000;
    MakeJsonl(path, completed, quiet, quiet - 1000);

    auto reg = std::make_shared<SessionRegistry>();
    {
        SessionInfo s = MakeSession(id, SessionState::Idle);
        s.workingDir = cwd;
        s.live = true;
        s.started = true; // the claude is running: the cursor primes on its transcript like any live tab's
        reg->Upsert(s);
    }
    SessionScanner scanner{ reg };
    scanner.Start();
    std::this_thread::sleep_for(std::chrono::milliseconds(900)); // the first pass reads the small file whole: the cursor is primed

    // Polls the session for `budgetMs`; returns true as soon as it reads Running.
    const auto becameRunningWithin = [&](int budgetMs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs);
        while (std::chrono::steady_clock::now() < deadline)
        {
            if (const auto cur = reg->Get(id); cur && cur->state == SessionState::Running)
            {
                return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        return false;
    };

    // --- PARK: what _DeactivateManagedTab writes (started=false, state normalized) ---
    reg->Update(id, [](SessionInfo& x) {
        x.started = false;
        x.state = SessionState::Idle;
    });
    scanner.Wake();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    // --- the closed claude's RESIDUE: its last mid-turn line + its subagent's final side-file write ---
    AppendJsonl(path, toolUse(1), NowMsTest());
    MakeJsonl(sideDir + L"\\agent-residue.jsonl", "{\"type\":\"assistant\"}\n", NowMsTest(), NowMsTest() - 500);
    scanner.Wake();
    const bool parkedLit = becameRunningWithin(3500); // > kScanLiveIdleMs: at least one pass consumes the residue even without a wake
    CHECK(!parkedLit, "dormant hold: a PARKED session's residue (a fresh mid-turn line + a fresh subagent file) does NOT promote it to Running (was: recon-run / recon-subagent re-lit the parked tab until it was entered)");
    const auto atRest = reg->Get(id);
    // Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns", 2026-10-09): the residue is a mid-turn
    // tool_use, so the parked tab's transcript now ENDS on a turn that never finished, in a tab that has
    // no process. Until the cut-off rule this read Idle (the state the park normalized to) — which is
    // READY for the autorunner. It now reads Error: the park cut the turn off. It is still never
    // Running, which is what this test is about; TestCutOffTurn pins the cut-off rule itself.
    CHECK(atRest && atRest->state == SessionState::Error, "dormant hold: a session parked MID-TURN reads Error (its turn was cut off), not a ready Idle - and never Running");

    // --- WAKE: the tab is entered, its claude really works — the same shape now lights Running ---
    reg->SetStarted(id, true);
    AppendJsonl(path, toolUse(2), NowMsTest());
    MakeJsonl(sideDir + L"\\agent-residue.jsonl", "{\"type\":\"assistant\"}\n{\"type\":\"assistant\"}\n", NowMsTest(), NowMsTest() - 500);
    scanner.Wake();
    CHECK(becameRunningWithin(5000), "dormant hold: once the tab is started, the same fresh activity lights Running (the hold is the gate, not the fixture)");

    scanner.Stop();
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
}

// Agentmaster (CUT-OFF TURNS — HOOKS.md "Cut-off turns"; the 2026-10-09 incident, release 0.6.8.18,
// session c47e90a2). The app died while the session was mid-turn. On reopen the record read Idle, the
// resumed claude appended its "No response requested." placeholder (a terminal stop_reason), and the
// autorunner sent the next queued prompt into a session whose turn had never finished. A cut-off turn must
// read Error, and it must come back to Running when the turn really goes on.
//   Part 1 — the state machine: the engine-internal turnCutOff flag, a resume keeping Error, and the
//            "still cached" stamp staying untouched.
//   Part 2 — RestoredMidTurnFlag (what the restore seams remember before they normalize the state).
//   Part 3 — the parser: the resume placeholder and claude's interruptedByShutdown flag.
//   Part 4 — the pure rules: ClassifyCutOffTurn, ShouldSynthesizeCutOff, ShouldReleaseStaleError, and
//            the cut-off arm of ShouldSynthesizeRunningFromExternalWork.
//   Part 5 — the registry: what a cut-off synth stores, and when the restore-time hint is spent.
//   Part 6 — END TO END on a REAL SessionScanner thread over staged transcripts, thirteen sessions in one
//            fleet: the incident itself and its three ways back to Running, plus every shape that must
//            NOT read as a cut-off (a live turn, a bare prompt, a fork, a user interrupt).
// Stages a throwaway CLAUDE_CONFIG_DIR like TestScannerCatchUp and restores it after. [Agentmaster]
void TestCutOffTurn()
{
    std::wprintf(L"Cut-off turns (a turn that a shutdown cut off reads Error, and Running again when it resumes):\n");

    // ---------------- Part 1: the state machine ----------------
    {
        HookMessage cut = Msg(L"a", HookEvent::Notification);
        cut.turnCutOff = true;
        for (const SessionState from : { SessionState::Idle, SessionState::WaitingForInput, SessionState::NeedsApproval, SessionState::Done, SessionState::Running, SessionState::Error })
        {
            CHECK(NextSessionState(from, cut) == SessionState::Error, "machine: a turnCutOff synth lands Error from every state (the scanner's gate decides WHEN to send it)");
        }
        TurnAccounting turns;
        turns.queuedPrompts = 2;
        const auto ordered = NextSessionStateOrdered(SessionState::Idle, cut, turns);
        CHECK(ordered.state == SessionState::Error && !ordered.turnComplete && !ordered.staleStop && turns.queuedPrompts == 0,
              "machine: a cut-off settles the type-ahead count and is NOT a turn-complete (no advance, no question-guard)");
        CHECK(!IsApiTurnEvidence(cut), "machine: a cut-off synth is NOT API-turn evidence (it must never light the still-cached hint)");
        CHECK(IsApiTurnEvidence(Msg(L"a", HookEvent::Notification)), "machine: a plain Notification still counts as API-turn evidence (control)");

        HookMessage resume = Msg(L"a", HookEvent::SessionStart);
        resume.source = std::wstring{ kHookSourceResume };
        CHECK(NextSessionState(SessionState::Error, resume) == SessionState::Error, "machine: SessionStart(resume) KEEPS Error (a resume recovers nothing - was: reset to a ready Idle)");
        CHECK(NextSessionState(SessionState::Running, resume) == SessionState::Idle, "machine: SessionStart(resume) from Running -> Idle (unchanged)");
        CHECK(NextSessionState(SessionState::Done, resume) == SessionState::Idle, "machine: SessionStart(resume) from Done -> Idle (unchanged)");
        CHECK(NextSessionState(SessionState::WaitingForInput, resume) == SessionState::WaitingForInput, "machine: SessionStart(resume) keeps WaitingForInput (unchanged)");
        for (const wchar_t* other : { L"", L"startup", L"clear", L"fork" })
        {
            HookMessage start = Msg(L"a", HookEvent::SessionStart);
            start.source = other;
            CHECK(NextSessionState(SessionState::Error, start) == SessionState::Idle, "machine: only a RESUME keeps Error - a fresh start, a /clear and an old forwarder reset it as before");
        }
    }

    // ---------------- Part 2: what the restore seams remember ----------------
    {
        CHECK(RestoredMidTurnFlag(SessionState::Running, false), "restore hint: Running at the seam -> a turn was in flight");
        CHECK(RestoredMidTurnFlag(SessionState::NeedsApproval, false), "restore hint: NeedsApproval at the seam -> the turn was blocked on the user, and that prompt died with the process");
        CHECK(RestoredMidTurnFlag(SessionState::Error, false), "restore hint: Error at the seam -> counts, so a cut-off Error survives a second restart");
        CHECK(!RestoredMidTurnFlag(SessionState::Idle, false), "restore hint: Idle -> no turn was in flight");
        CHECK(!RestoredMidTurnFlag(SessionState::WaitingForInput, false), "restore hint: WaitingForInput -> the turn had finished");
        CHECK(!RestoredMidTurnFlag(SessionState::Done, false), "restore hint: Done -> no turn was in flight");
        CHECK(RestoredMidTurnFlag(SessionState::Idle, true), "restore hint: a flag that is already set is never cleared by a seam (only a turn that starts clears it)");
        // The normalization itself is unchanged: the hint is the ONLY thing that keeps the fact.
        CHECK(RestoredSessionState(SessionState::Running) == SessionState::Idle, "restore hint: RestoredSessionState still normalizes Running to Idle (the fact survives only in the flag)");
    }

    // ---------------- fixture lines (the shapes ParseTranscriptDelta folds) ----------------
    const std::string prompt =
        R"j({"type":"user","uuid":"p1","message":{"role":"user","content":"Manual QA the system with mocks"},"timestamp":"2026-10-01T14:29:25.000Z"})j" "\n";
    // A mid-turn assistant step: a NON-interactive Bash tool_use.
    const std::string toolUse =
        R"j({"type":"assistant","uuid":"a1","parentUuid":"p1","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"tu1","name":"Bash","input":{"command":"echo"}}]},"timestamp":"2026-10-01T14:34:50.000Z"})j" "\n";
    // Its result — the LAST line session c47e90a2 wrote before the app died.
    const std::string toolResult =
        R"j({"type":"user","uuid":"r1","parentUuid":"a1","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"tu1","content":"ok"}]},"timestamp":"2026-10-01T14:34:55.763Z"})j" "\n";
    // What the resumed claude appended 24 minutes later (c47e90a2, line 183): its placeholder.
    const std::string placeholder =
        R"j({"type":"assistant","uuid":"n1","parentUuid":"r1","isApiErrorMessage":false,"message":{"role":"assistant","model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"No response requested."}]},"timestamp":"2026-10-01T14:58:53.775Z"})j" "\n";
    // The meta line a resuming claude writes when it continues the turn by itself (isMeta: skipped by the parser).
    const std::string metaContinue =
        R"j({"type":"user","uuid":"m1","parentUuid":"r1","isMeta":true,"message":{"role":"user","content":[{"type":"text","text":"Continue from where you left off."}]},"timestamp":"2026-10-01T15:37:36.602Z"})j" "\n";
    // The first REAL line of a continued turn.
    const std::string toolUseAfterResume =
        R"j({"type":"assistant","uuid":"a2","parentUuid":"m1","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"tu2","name":"Bash","input":{"command":"echo"}}]},"timestamp":"2026-10-01T15:37:53.266Z"})j" "\n";
    const std::string endTurn =
        R"j({"type":"assistant","uuid":"e1","parentUuid":"p1","message":{"role":"assistant","model":"claude-test","stop_reason":"end_turn","content":[{"type":"text","text":"All done."}]},"timestamp":"2026-10-01T14:30:00.000Z"})j" "\n";
    // An UNANSWERED question: the turn is blocked on the user.
    const std::string askQuestion =
        R"j({"type":"assistant","uuid":"q1","parentUuid":"p1","message":{"role":"assistant","model":"claude-test","stop_reason":"tool_use","content":[{"type":"tool_use","id":"tq1","name":"AskUserQuestion","input":{"questions":[]}}]},"timestamp":"2026-10-01T14:30:00.000Z"})j" "\n";
    const std::string userInterrupt =
        R"j({"type":"user","uuid":"i1","parentUuid":"r1","message":{"role":"user","content":[{"type":"text","text":"[Request interrupted by user]"}]},"timestamp":"2026-10-01T15:00:55.200Z"})j" "\n";
    // The same marker carrying claude's own "a shutdown did this" flag.
    const std::string shutdownInterrupt =
        R"j({"type":"user","uuid":"i2","parentUuid":"r1","interruptedByShutdown":true,"message":{"role":"user","content":[{"type":"text","text":"[Request interrupted by user]"}]},"timestamp":"2026-10-01T15:00:55.200Z"})j" "\n";
    const std::string shutdownToolResult =
        R"j({"type":"user","uuid":"r2","parentUuid":"a1","interruptedByShutdown":true,"toolDenialKind":"interrupted","message":{"role":"user","content":[{"type":"tool_result","tool_use_id":"tu1","is_error":true,"content":"aborted"}]},"timestamp":"2026-10-01T14:34:56.000Z"})j" "\n";
    // A REAL model reply that happens to be the placeholder's sentence (models do write it).
    const std::string realSameText =
        R"j({"type":"assistant","uuid":"x1","message":{"role":"assistant","model":"claude-test","stop_reason":"end_turn","content":[{"type":"text","text":"No response requested."}]},"timestamp":"2026-10-01T14:30:00.000Z"})j" "\n";
    const std::string apiErrorLine =
        R"j({"type":"assistant","uuid":"x2","isApiErrorMessage":true,"apiErrorStatus":529,"message":{"role":"assistant","model":"<synthetic>","stop_reason":"stop_sequence","content":[{"type":"text","text":"API Error: Overloaded"}]},"timestamp":"2026-10-01T14:30:00.000Z"})j" "\n";

    const auto widen = [](const std::string& s) { return std::wstring{ s.begin(), s.end() }; }; // the fixtures are pure ASCII

    // ---------------- Part 3: the parser ----------------
    {
        const auto p = ParseTranscriptDelta(widen(toolResult + placeholder + realSameText + apiErrorLine + shutdownToolResult + shutdownInterrupt + userInterrupt + metaContinue));
        CHECK(p.events.size() == 7, "parser: seven events (the isMeta 'Continue from where you left off.' line is skipped)");
        if (p.events.size() == 7)
        {
            CHECK(p.events[0].kind == TranscriptEvent::Kind::ToolResult && !p.events[0].shutdownInterrupt, "parser: an ordinary tool result carries no shutdown flag");
            CHECK(p.events[1].kind == TranscriptEvent::Kind::Assistant && p.events[1].resumePlaceholder && p.events[1].stopReason == L"stop_sequence",
                  "parser: the synthetic 'No response requested.' line is flagged as the resume placeholder (and stays an Assistant event with its stop_reason)");
            CHECK(p.events[2].kind == TranscriptEvent::Kind::Assistant && !p.events[2].resumePlaceholder, "parser: a REAL model reply with the same sentence is NOT the placeholder (the model is not <synthetic>)");
            CHECK(p.events[3].kind == TranscriptEvent::Kind::Assistant && p.events[3].apiError && !p.events[3].resumePlaceholder, "parser: the synthetic API-error line is NOT the placeholder");
            CHECK(p.events[4].kind == TranscriptEvent::Kind::ToolResult && p.events[4].shutdownInterrupt, "parser: a tool result with interruptedByShutdown carries the flag");
            CHECK(p.events[5].kind == TranscriptEvent::Kind::UserPrompt && IsUserInterruptMarker(p.events[5].text) && p.events[5].shutdownInterrupt,
                  "parser: the interrupt marker with interruptedByShutdown carries the flag");
            CHECK(p.events[6].kind == TranscriptEvent::Kind::UserPrompt && IsUserInterruptMarker(p.events[6].text) && !p.events[6].shutdownInterrupt,
                  "parser: the user's own interrupt marker carries no flag");
        }
        CHECK(IsResumePlaceholder(L"<synthetic>", false, L"No response requested."), "placeholder: synthetic + not an API error + the exact text");
        CHECK(!IsResumePlaceholder(L"<synthetic>", true, L"No response requested."), "placeholder: an API-error line never counts");
        CHECK(!IsResumePlaceholder(L"claude-opus-5-5", false, L"No response requested."), "placeholder: a real model never counts");
        CHECK(!IsResumePlaceholder(L"<synthetic>", false, L"No response requested"), "placeholder: the text must match exactly");
    }

    // ---------------- Part 4: the pure rules ----------------
    {
        const auto ev = [](OpenTurnKind kind) {
            CutOffEvidence e;
            e.openTurn = kind;
            return e;
        };
        // A started tab with an open turn and no evidence against it: the turn is RUNNING.
        CHECK(ClassifyCutOffTurn(ev(OpenTurnKind::ToolResult)) == CutOffReason::None, "classify: an open turn in a started tab with no evidence -> not cut off (it is running)");
        CHECK(ClassifyCutOffTurn(ev(OpenTurnKind::Assistant)) == CutOffReason::None, "classify: the same for an unfinished assistant step");
        CHECK(ClassifyCutOffTurn(ev(OpenTurnKind::None)) == CutOffReason::None, "classify: a closed tail -> not cut off");
        for (const OpenTurnKind kind : { OpenTurnKind::ToolResult, OpenTurnKind::Assistant })
        {
            CutOffEvidence e = ev(kind);
            e.dormant = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::NoProcess, "classify: an open turn in a DORMANT tab -> cut off (no process can be running it)");
            e = ev(kind);
            e.resumeMarkerOnOpenTurn = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::ResumePlaceholder, "classify: the resume placeholder closed an open turn -> cut off");
            e = ev(kind);
            e.openTurnSeenDormant = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::SeenWithoutProcess, "classify: seen open while dormant, the tab started since -> still cut off");
            e = ev(kind);
            e.midTurnAtRestore = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::MidTurnAtRestore, "classify: the record said a turn was in flight at the last restore / restart / park -> cut off");
        }
        {
            // The bare-prompt ambiguity: only the restore-time hint settles it.
            CutOffEvidence e = ev(OpenTurnKind::Prompt);
            e.dormant = true;
            e.resumeMarkerOnOpenTurn = true;
            e.openTurnSeenDormant = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::None, "classify: a BARE PROMPT is not cut off by a dormant tab or the placeholder alone (the user may have pressed Esc before any reply)");
            e.midTurnAtRestore = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::MidTurnAtRestore, "classify: a bare prompt IS cut off when the record still said a turn was in flight");
        }
        {
            CutOffEvidence e = ev(OpenTurnKind::None);
            e.shutdownInterrupt = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::ShutdownFlag, "classify: claude's interruptedByShutdown flag -> cut off, even with the tail closed by the marker");
        }
        {
            // A fork that has not run a turn of its own: every evidence is the SOURCE's.
            CutOffEvidence e = ev(OpenTurnKind::ToolResult);
            e.dormant = true;
            e.resumeMarkerOnOpenTurn = true;
            e.midTurnAtRestore = true;
            e.shutdownInterrupt = true;
            e.forkNotYetMessaged = true;
            CHECK(ClassifyCutOffTurn(e) == CutOffReason::None, "classify: a fork that has not run a turn of its own is never cut off (its tail was copied from the source)");
        }
        for (const CutOffReason r : { CutOffReason::None, CutOffReason::ShutdownFlag, CutOffReason::NoProcess, CutOffReason::ResumePlaceholder, CutOffReason::SeenWithoutProcess, CutOffReason::MidTurnAtRestore })
        {
            CHECK(CutOffReasonText(r) != nullptr && CutOffReasonText(r)[0] != L'\0', "classify: every reason has log text");
        }
        for (const OpenTurnKind k : { OpenTurnKind::None, OpenTurnKind::Prompt, OpenTurnKind::ToolResult, OpenTurnKind::Assistant })
        {
            CHECK(OpenTurnKindText(k) != nullptr && OpenTurnKindText(k)[0] != L'\0', "classify: every open-turn kind has log text");
        }

        // The synth gate.
        for (const SessionState st : { SessionState::Idle, SessionState::WaitingForInput, SessionState::NeedsApproval, SessionState::Done })
        {
            CHECK(ShouldSynthesizeCutOff(st, CutOffReason::NoProcess), "gate: a cut-off turn fires from Idle / WaitingForInput / NeedsApproval / Done");
            CHECK(!ShouldSynthesizeCutOff(st, CutOffReason::None), "gate: no verdict -> never fires");
        }
        CHECK(!ShouldSynthesizeCutOff(SessionState::Running, CutOffReason::NoProcess), "gate: NEVER from Running (a turn event says a turn is in flight now)");
        CHECK(!ShouldSynthesizeCutOff(SessionState::Error, CutOffReason::NoProcess), "gate: idempotent - never re-fires from Error");
        constexpr int64_t P = 1'000'000;
        CHECK(!ShouldSynthesizeCutOff(SessionState::Idle, CutOffReason::NoProcess, P, P - 120'000, P + 6), "gate: HOLDS while a just-submitted prompt has not reached the transcript (the turn-start guard)");
        CHECK(ShouldSynthesizeCutOff(SessionState::Idle, CutOffReason::NoProcess, P, P + 300, P + 400), "gate: fires again once the transcript moved past that prompt");

        // The stale-Error release.
        const int64_t quiet = 120'000;
        CHECK(ShouldReleaseStaleError(SessionState::Error, false, CutOffReason::None, quiet), "release: Error with no API-error tail and no cut-off verdict -> released");
        CHECK(!ShouldReleaseStaleError(SessionState::Error, true, CutOffReason::None, quiet), "release: an API error is still the tail -> Error stands");
        CHECK(!ShouldReleaseStaleError(SessionState::Error, false, CutOffReason::NoProcess, quiet), "release: a cut-off verdict stands -> Error stands");
        CHECK(!ShouldReleaseStaleError(SessionState::Error, false, CutOffReason::None, kScanStopQuiescenceMs - 1), "release: not while the transcript is still settling (or claude's heartbeat reads working)");
        CHECK(!ShouldReleaseStaleError(SessionState::Idle, false, CutOffReason::None, quiet), "release: only from Error");

        // The heartbeat promotion's cut-off arm.
        CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Error, false, true, L"tool_use", false), "promotion: an Error is NOT promoted by a busy heartbeat by default (an API error stays)");
        CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Error, false, true, L"tool_use", false, false, true), "promotion: a CUT-OFF Error + a busy heartbeat -> Running (claude is continuing the turn)");
        CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Error, false, false, L"tool_use", false, false, true), "promotion: a cut-off Error with no activity signal stays");
        CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::Error, false, true, L"stop_sequence", false, false, true),
              "promotion: the resume placeholder's terminal tail blocks it (claude did NOT continue the turn; a busy heartbeat while it loads is not work)");
        CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::Idle, false, true, L"tool_use", false), "promotion: the classic Idle arm is unchanged");
    }

    // ---------------- Part 5: the registry ----------------
    {
        SessionRegistry reg;
        SessionInfo s = MakeSession(L"reg-cut", SessionState::Idle);
        s.live = true;
        s.midTurnAtRestore = true;
        s.compactingSinceUnixMs = 123; // a compaction that was in flight when the host died
        reg.Upsert(s);

        HookMessage cut = Msg(L"reg-cut", HookEvent::Notification);
        cut.turnCutOff = true;
        cut.ts = NowMsTest();
        cut.errorMessage = std::wstring{ kTurnCutOffErrorMessage };
        reg.OnHookEvent(cut);
        auto r = reg.Get(L"reg-cut");
        CHECK(r && r->state == SessionState::Error, "registry: a cut-off synth lands Error");
        CHECK(r && r->errorMessage == kTurnCutOffErrorMessage && r->errorStatus == 0, "registry: the Error card gets the cut-off message and no HTTP status");
        CHECK(r && r->lastTurnUnixMs == 0, "registry: a cut-off never stamps the API-turn evidence (no still-cached hint)");
        CHECK(r && r->compactingSinceUnixMs == 0, "registry: a cut-off closes a compaction window that died with the process");
        CHECK(r && r->midTurnAtRestore, "registry: entering Error keeps the restore-time hint (the turn is still unfinished)");

        HookMessage resume = Msg(L"reg-cut", HookEvent::SessionStart);
        resume.source = std::wstring{ kHookSourceResume };
        reg.OnHookEvent(resume);
        r = reg.Get(L"reg-cut");
        CHECK(r && r->state == SessionState::Error && r->errorMessage == kTurnCutOffErrorMessage && r->midTurnAtRestore,
              "registry: the resumed claude's SessionStart keeps Error, its message and the hint (opening the tab recovers nothing)");

        // claude's working heartbeat promotes it (the scanner's recon-subagent synth).
        HookMessage busy = Msg(L"reg-cut", HookEvent::PostToolUse);
        busy.externalWorkActivity = true;
        busy.ts = NowMsTest();
        reg.OnHookEvent(busy);
        r = reg.Get(L"reg-cut");
        CHECK(r && r->state == SessionState::Running && r->errorMessage.empty() && !r->midTurnAtRestore,
              "registry: Running clears the Error message AND the hint (the cut-off episode is over)");

        // The user's message is the other way out.
        SessionInfo s2 = MakeSession(L"reg-cut-2", SessionState::Error);
        s2.live = true;
        s2.midTurnAtRestore = true;
        reg.Upsert(s2);
        reg.OnHookEvent(UPS(L"reg-cut-2", L"continue"));
        const auto r2 = reg.Get(L"reg-cut-2");
        CHECK(r2 && r2->state == SessionState::Running && !r2->midTurnAtRestore, "registry: the user's next message leaves Error for Running and spends the hint");

        // A SessionEnd / a Stop proves no turn ran: the hint stays.
        SessionInfo s3 = MakeSession(L"reg-cut-3", SessionState::Idle);
        s3.live = true;
        s3.midTurnAtRestore = true;
        reg.Upsert(s3);
        reg.OnHookEvent(Msg(L"reg-cut-3", HookEvent::SessionEnd));
        const auto r3 = reg.Get(L"reg-cut-3");
        CHECK(r3 && r3->midTurnAtRestore, "registry: a SessionEnd does not spend the hint");
    }

    // ---------------- Part 6: END TO END over a REAL scanner thread ----------------
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring cfg = std::wstring{ tmp } + L"am_cutoff_cfg_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring cwd = L"K:\\am_scan\\cutoff";
    const std::wstring dir = cfg + L"\\projects\\" + EncodeCwdToProjectDir(cwd);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ dir }, ec);

    wchar_t prevBuf[2048]{};
    const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
    const std::wstring prevCfg{ prevBuf, prevN };
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());

    const int64_t quietMs = NowMsTest() - 20 * 60 * 1000; // the transcripts went quiet twenty minutes ago (the app was down)
    const std::string midTurn = prompt + toolUse + toolResult; // the c47e90a2 tail: a turn stopped on a tool result

    auto reg = std::make_shared<SessionRegistry>();
    // Stages one transcript and registers its session as a LIVE tab of ours.
    //   id         — the session id (also the transcript's file name).
    //   transcript — the transcript content (JSONL).
    //   state      — the state the record holds (what the restore left).
    //   started    — false == a DORMANT tab (restored and not entered); true == its claude is running.
    //   tweak      — optional last-minute record edits (the hint, a fork link, a queue).
    // Returns the transcript path (for the later appends).
    const auto stage = [&](const std::wstring& id, const std::string& transcript, SessionState state, bool started, const std::function<void(SessionInfo&)>& tweak = nullptr) {
        const std::wstring path = dir + L"\\" + id + L".jsonl";
        MakeJsonl(path, transcript, quietMs, quietMs - 60000);
        SessionInfo s = MakeSession(id, state);
        s.workingDir = cwd;
        s.live = true; // the scanner reconciles LIVE sessions only
        s.started = started;
        if (tweak)
        {
            tweak(s);
        }
        reg->Upsert(s);
        return path;
    };

    const std::wstring idA = L"c0ffee00-0000-4000-8000-00000000000a"; // THE INCIDENT, then the user's message
    const std::wstring idB = L"c0ffee00-0000-4000-8000-00000000000b"; // resumed by claude's heartbeat
    const std::wstring idC = L"c0ffee00-0000-4000-8000-00000000000c"; // resumed by fresh transcript lines
    const std::wstring idD = L"c0ffee00-0000-4000-8000-00000000000d"; // CONTROL: a live turn (started, no evidence)
    const std::wstring idE = L"c0ffee00-0000-4000-8000-00000000000e"; // a bare prompt, no hint
    const std::wstring idF = L"c0ffee00-0000-4000-8000-00000000000f"; // a bare prompt WITH the hint
    const std::wstring idG = L"c0ffee00-0000-4000-8000-000000000010"; // a fork that has not run a turn of its own
    const std::wstring idH = L"c0ffee00-0000-4000-8000-000000000011"; // NeedsApproval on a question that died
    const std::wstring idI = L"c0ffee00-0000-4000-8000-000000000012"; // dismissed by the user
    const std::wstring idJ = L"c0ffee00-0000-4000-8000-000000000013"; // a stale Error over a FINISHED turn
    const std::wstring idK = L"c0ffee00-0000-4000-8000-000000000014"; // started, never seen dormant: the placeholder is the evidence
    const std::wstring idL = L"c0ffee00-0000-4000-8000-000000000015"; // the USER interrupted: not a cut-off
    const std::wstring idM = L"c0ffee00-0000-4000-8000-000000000016"; // claude's own shutdown flag

    const std::wstring pathA = stage(idA, midTurn, SessionState::Idle, false, [](SessionInfo& s) {
        // The restore re-arms the autorunner, and a prompt is waiting in the queue: the incident's setup.
        s.autorunner.mode = AutorunnerMode::Full;
        QueuedPrompt next;
        next.id = L"next-1";
        next.text = L"the next queued prompt";
        s.queue.push_back(next);
    });
    stage(idB, midTurn, SessionState::Idle, false);
    const std::wstring pathC = stage(idC, midTurn, SessionState::Idle, false);
    stage(idD, midTurn, SessionState::Idle, true);
    stage(idE, prompt, SessionState::Idle, false);
    stage(idF, prompt, SessionState::Idle, false, [](SessionInfo& s) { s.midTurnAtRestore = true; });
    stage(idG, midTurn, SessionState::Idle, false, [](SessionInfo& s) { s.forkParentId = L"5055ce00-0000-4000-8000-000000000001"; });
    stage(idH, prompt + askQuestion, SessionState::NeedsApproval, false);
    const std::wstring pathI = stage(idI, midTurn, SessionState::Idle, false);
    stage(idJ, prompt + endTurn, SessionState::Idle, true);
    stage(idK, midTurn + placeholder, SessionState::Idle, true);
    stage(idL, midTurn + userInterrupt + placeholder, SessionState::Idle, false);
    stage(idM, prompt + toolUse + shutdownToolResult + shutdownInterrupt, SessionState::Idle, false);
    {
        // idJ: put it in Error over a transcript that shows a finished turn — the leftover a resume keeps.
        HookMessage stale = Msg(idJ, HookEvent::Notification);
        stale.turnCutOff = true;
        stale.ts = NowMsTest();
        stale.errorMessage = std::wstring{ kTurnCutOffErrorMessage };
        reg->OnHookEvent(stale);
    }

    // Every state each session passes through, in order (a flicker cannot slip between two polls).
    std::mutex historyMtx;
    std::unordered_map<std::wstring, std::vector<SessionState>> history;
    SessionScanner scanner{ reg };
    const auto token = reg->AddObserver([&](const SessionInfo& si, HookEvent) {
        {
            std::lock_guard guard{ historyMtx };
            auto& h = history[si.id];
            if (h.empty() || h.back() != si.state)
            {
                h.push_back(si.state);
            }
        }
        scanner.Wake(); // the production wiring (Engine.cpp): every registry notify wakes a pass
    });
    scanner.Start();

    const auto stateOf = [&](const std::wstring& id) {
        const auto cur = reg->Get(id);
        return cur ? cur->state : SessionState::Idle;
    };
    // Polls until every listed session reads `want`, or `budgetMs` passes. Returns true when all did.
    const auto allReach = [&](std::initializer_list<std::wstring> ids, SessionState want, int budgetMs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs);
        for (;;)
        {
            bool all = true;
            for (const auto& id : ids)
            {
                if (stateOf(id) != want)
                {
                    all = false;
                    break;
                }
            }
            if (all || std::chrono::steady_clock::now() >= deadline)
            {
                return all;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
    };
    // Did the session read `st` at any moment AFTER it first read Error?
    const auto sawAfterError = [&](const std::wstring& id, SessionState st) {
        std::lock_guard guard{ historyMtx };
        bool afterError = false;
        for (const SessionState h : history[id])
        {
            if (afterError && h == st)
            {
                return true;
            }
            if (h == SessionState::Error)
            {
                afterError = true;
            }
        }
        return false;
    };

    // ---- Phase 1: the reopened fleet settles ----
    const bool cutOffsRead = allReach({ idA, idB, idC, idF, idH, idI, idK, idM }, SessionState::Error, 8000);
    const bool staleReleased = allReach({ idJ }, SessionState::WaitingForInput, 8000);
    std::this_thread::sleep_for(std::chrono::milliseconds(1200)); // the negatives must still be at rest several passes later
    CHECK(cutOffsRead, "e2e: every cut-off session reads Error after the reopen");
    CHECK(stateOf(idA) == SessionState::Error, "e2e (A) THE INCIDENT: a restored tab whose transcript stops on a tool result reads Error (was: a ready Idle)");
    {
        const auto a = reg->Get(idA);
        CHECK(a && a->errorMessage == kTurnCutOffErrorMessage && a->errorStatus == 0, "e2e (A) the Error card says that the turn did not finish (no HTTP status)");
        CHECK(a && a->lastTurnUnixMs == 0, "e2e (A) the cut-off stamps no API-turn evidence");
        if (a)
        {
            // The scheduler's view. Settle disabled (0) so only the READY test decides.
            CHECK(DecideAdvance(*a, NowMsTest(), 0, false, 0).action == AdvanceAction::None, "e2e (A) the autorunner does NOT send the next queued prompt into the cut-off session");
            SessionInfo asBefore = *a; // the same record as the old code left it: a started, ready Idle
            asBefore.state = SessionState::Idle;
            asBefore.started = true;
            CHECK(DecideAdvance(asBefore, NowMsTest(), 0, false, 0).action == AdvanceAction::Send, "e2e (A) control: as Idle, the same record WAS sent to (the incident)");
        }
    }
    CHECK(stateOf(idD) == SessionState::Idle, "e2e (D) CONTROL: a STARTED tab mid-turn with no evidence is not cut off (its turn is running; only its hooks were lost)");
    CHECK(stateOf(idE) == SessionState::Idle, "e2e (E) a dormant tab on a BARE PROMPT with no hint stays as it was (the user may have pressed Esc before any reply)");
    CHECK(stateOf(idF) == SessionState::Error, "e2e (F) the same bare prompt reads Error when the record said a turn was in flight");
    CHECK(stateOf(idG) == SessionState::Idle, "e2e (G) a fork that has not run a turn of its own is not cut off (its tail is the source's copy)");
    CHECK(stateOf(idH) == SessionState::Error, "e2e (H) a restored NeedsApproval whose question died with its process reads Error, not a false 'needs approval'");
    CHECK(staleReleased && stateOf(idJ) == SessionState::WaitingForInput, "e2e (J) an Error that the tail no longer shows (a finished turn) is released to WaitingForInput");
    CHECK(stateOf(idK) == SessionState::Error, "e2e (K) a STARTED tab never seen dormant: the resume placeholder after a tool result is the evidence");
    CHECK(stateOf(idL) == SessionState::Idle, "e2e (L) a turn the USER interrupted is not a cut-off, with or without the placeholder after it");
    CHECK(stateOf(idM) == SessionState::Error, "e2e (M) claude's own interruptedByShutdown flag reads Error");

    // ---- Phase 2: the tabs are opened (claude --resume) ----
    const auto openTab = [&](const std::wstring& id) {
        reg->SetStarted(id, true); // the control started: the tab is no longer dormant
        HookMessage start = Msg(id, HookEvent::SessionStart);
        start.source = std::wstring{ kHookSourceResume };
        start.ts = NowMsTest();
        reg->OnHookEvent(start); // the resumed claude's SessionStart hook
    };
    // (I) the user dismisses the cut-off first (the triage "Move to Idle / Done").
    reg->Update(idI, [](SessionInfo& x) {
        x.state = SessionState::Idle;
        x.errorDismissed = true;
        x.errorMessage.clear();
        x.errorStatus = 0;
    });
    openTab(idA);
    openTab(idB);
    openTab(idC);
    openTab(idI);
    CHECK(stateOf(idA) == SessionState::Error, "e2e (A) opening the tab keeps Error (the resumed claude's SessionStart recovers nothing)");
    AppendJsonl(pathA, placeholder, NowMsTest()); // A: claude does NOT continue the turn - it writes its placeholder
    AppendJsonl(pathI, placeholder, NowMsTest()); // I: the same, on the dismissed session
    reg->Update(idB, [](SessionInfo& x) { x.presenceStatus = L"busy"; }); // B: claude continues the turn - its heartbeat reads busy
    AppendJsonl(pathC, metaContinue + toolUseAfterResume, NowMsTest()); // C: claude continues the turn - its first real line lands
    scanner.Wake();
    const bool resumedByHeartbeat = allReach({ idB }, SessionState::Running, 8000);
    const bool resumedByTranscript = allReach({ idC }, SessionState::Running, 8000);
    std::this_thread::sleep_for(std::chrono::milliseconds(1500)); // A and I must hold several passes past the placeholder
    CHECK(resumedByHeartbeat, "e2e (B) the cut-off turn RESUMED: claude's working heartbeat brings the session back to Running, before any transcript line");
    CHECK(resumedByTranscript, "e2e (C) the cut-off turn RESUMED: its first real assistant line brings the session back to Running");
    {
        const auto b = reg->Get(idB);
        CHECK(b && b->errorMessage.empty() && !b->midTurnAtRestore, "e2e (B) Running cleared the Error message");
    }
    CHECK(stateOf(idA) == SessionState::Error, "e2e (A) THE INCIDENT: the resume placeholder does NOT read as a finished turn - still Error (was: a ready Idle, and a prompt was sent 40 s later)");
    CHECK(!sawAfterError(idA, SessionState::Idle) && !sawAfterError(idA, SessionState::WaitingForInput),
          "e2e (A) and the session never read ready at any moment between the reopen and now");
    CHECK(stateOf(idI) == SessionState::Idle, "e2e (I) a dismissed cut-off stays dismissed when its tab is opened (the placeholder is not a turn event)");

    // ---- Phase 3: the user's next message ----
    {
        HookMessage ups = UPS(idA, L"continue");
        ups.ts = NowMsTest();
        reg->OnHookEvent(ups);
        CHECK(stateOf(idA) == SessionState::Running, "e2e (A) the user's next message leaves Error for Running");
        AppendJsonl(pathA,
                    R"j({"type":"user","uuid":"p2","parentUuid":"n1","message":{"role":"user","content":"continue"},"timestamp":"2026-10-01T15:36:47.032Z"})j" "\n",
                    NowMsTest());
        scanner.Wake();
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
        const auto a = reg->Get(idA);
        CHECK(a && a->state == SessionState::Running && a->errorMessage.empty(), "e2e (A) and it stays Running once the prompt line lands (the old tail is behind it)");
    }

    scanner.Stop();
    reg->RemoveObserver(token);
    ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
    std::error_code ecCleanup;
    std::filesystem::remove_all(std::filesystem::path{ cfg }, ecCleanup);
}

void TestSessionSearch()
{
    std::wprintf(L"SessionSearch (regex/match/snippet + fast phase + history + presence + index):\n");

    // --- BuildSearchRegex: literal escape + fuzzy lazy-gap join ---
    CHECK(BuildSearchRegex(L"a.b", false) == LR"(a\.b)", "regex: literal dot escaped");
    CHECK(BuildSearchRegex(L"abc", true) == LR"(a.*?b.*?c)", "regex: fuzzy lazy-gap join");
    CHECK(BuildSearchRegex(L"a c", true) == LR"(a.*?c)", "regex: fuzzy drops whitespace");
    CHECK(BuildSearchRegex(L"x(y)", false) == LR"(x\(y\))", "regex: parens escaped");

    // --- MatchesQueryText (pre-folded inputs) ---
    CHECK(MatchesQueryText(L"the quick brown fox", L"quick", false), "match: substring");
    CHECK(!MatchesQueryText(L"the quick brown fox", L"quirk", false), "match: non-substring misses");
    CHECK(MatchesQueryText(L"the quick brown fox", L"qbf", true), "match: fuzzy subsequence");
    CHECK(!MatchesQueryText(L"the quick brown fox", L"fbq", true), "match: fuzzy order matters");
    CHECK(MatchesQueryText(L"anything", L"", true), "match: empty query matches");

    // --- MatchesPathQuery: '/' and '\' equivalent for directory haystacks (pre-folded) ---
    CHECK(MatchesPathQuery(L"c:\\users\\src\\foo", L"src/foo", false), "pathmatch: forward-slash query finds a backslash dir");
    CHECK(MatchesPathQuery(L"c:/users/src/foo", L"src\\foo", false), "pathmatch: backslash query finds a forward-slash dir");
    CHECK(MatchesPathQuery(L"c:\\users\\src\\foo", L"src\\foo", false), "pathmatch: backslash query, backslash dir (unchanged)");
    CHECK(MatchesPathQuery(L"c:/users/src/foo", L"src/foo", false), "pathmatch: forward query, forward dir (unchanged)");
    CHECK(!MatchesPathQuery(L"c:\\users\\src\\foo", L"src/bar", false), "pathmatch: a non-substring still misses");
    CHECK(MatchesPathQuery(L"c:\\users\\src\\foo", L"users/src/foo", true), "pathmatch: fuzzy honors slash equivalence");
    // A separator-free needle behaves EXACTLY like MatchesQueryText (the allocation-free fast path).
    CHECK(MatchesPathQuery(L"c:\\users\\src\\foo", L"src", false) == MatchesQueryText(L"c:\\users\\src\\foo", L"src", false), "pathmatch: separator-free needle == MatchesQueryText");
    CHECK(MatchesPathQuery(L"the quick brown fox", L"", false), "pathmatch: empty query matches");

    // --- MakeSnippet ---
    {
        const std::wstring text = L"prefix prefix prefix prefix prefix prefix THE-NEEDLE suffix\nsecond line";
        const auto s = MakeSnippet(text, L"the-needle", false, 60);
        CHECK(s.find(L"THE-NEEDLE") != std::wstring::npos, "snippet: contains the match");
        CHECK(s.find(L'\n') == std::wstring::npos, "snippet: single-line collapsed");
        CHECK(!s.empty() && s.front() == L'…', "snippet: left-context ellipsis when clipped");
    }

    // --- IsGuidToken / ParseSessionQuery: the term grammar ("quoted" exact + whole-guid id terms) ---
    {
        CHECK(IsGuidToken(L"dddddddd-dddd-4ddd-8ddd-dddddddddddd"), "guid: bare uuid accepted");
        CHECK(IsGuidToken(L"{DDDDDDDD-DDDD-4DDD-8DDD-DDDDDDDDDDDD}"), "guid: braced uppercase accepted");
        CHECK(!IsGuidToken(L"dddddddd-dddd-4ddd-8ddd-ddddddddddd"), "guid: 35 chars rejected");
        CHECK(!IsGuidToken(L"ddddddddxdddd-4ddd-8ddd-dddddddddddd"), "guid: misplaced dash rejected");
        CHECK(!IsGuidToken(L"gddddddd-dddd-4ddd-8ddd-dddddddddddd"), "guid: non-hex rejected");
        CHECK(!IsGuidToken(L""), "guid: empty rejected");

        auto t = ParseSessionQuery(L"  foo   bar ");
        CHECK(t.size() == 2 && t[0].text == L"foo" && t[1].text == L"bar" && !t[0].exact && !t[0].isGuid, "parse: whitespace-split plain terms");
        t = ParseSessionQuery(L"\"foo bar\" baz");
        CHECK(t.size() == 2 && t[0].text == L"foo bar" && t[0].exact && t[1].text == L"baz" && !t[1].exact, "parse: quoted phrase is ONE exact term");
        t = ParseSessionQuery(L"\"unterminated tail");
        CHECK(t.size() == 1 && t[0].text == L"unterminated tail" && t[0].exact, "parse: unterminated quote runs to the end");
        CHECK(ParseSessionQuery(L"\"\"").empty(), "parse: empty quotes drop (no terms)");
        CHECK(ParseSessionQuery(L"   ").empty(), "parse: whitespace-only -> no terms");
        t = ParseSessionQuery(L"{dddddddd-dddd-4ddd-8ddd-dddddddddddd}");
        CHECK(t.size() == 1 && t[0].isGuid && t[0].text == L"dddddddd-dddd-4ddd-8ddd-dddddddddddd", "parse: braced guid term, braces stripped");
        t = ParseSessionQuery(L"\"dddddddd-dddd-4ddd-8ddd-dddddddddddd\"");
        CHECK(t.size() == 1 && !t[0].isGuid && t[0].exact, "parse: QUOTED guid is a pure text term");
        t = ParseSessionQuery(L"DDDDDDDD-DDDD-4DDD-8DDD-DDDDDDDDDDDD");
        CHECK(t.size() == 1 && t[0].isGuid && t[0].textLower == L"dddddddd-dddd-4ddd-8ddd-dddddddddddd", "parse: guid term pre-folded for the id compare");

        const SearchTerm plain{ L"a", L"a", false, false };
        const SearchTerm exact{ L"a", L"a", true, false };
        const SearchTerm guid{ L"a", L"a", false, true };
        CHECK(TermIsFuzzy(plain, true) && !TermIsFuzzy(exact, true) && !TermIsFuzzy(guid, true) && !TermIsFuzzy(plain, false), "terms: (F) applies to plain terms only");
    }

    // --- SearchIndexFast: toggle semantics over canned entries ---
    {
        std::vector<SessionIndexEntry> entries(3);
        entries[0].sessionId = L"s-title";
        entries[0].stats.customTitle = L"Fix the BUILD pipeline";
        entries[0].stats.cwd = L"K:\\source\\alpha";
        entries[1].sessionId = L"s-dir";
        entries[1].stats.firstUserPrompt = L"unrelated";
        entries[1].stats.cwd = L"K:\\source\\BravoProj";
        entries[1].stats.pathsAccessed = { L"K:\\source\\BravoProj\\src\\widget.cpp" };
        entries[2].sessionId = L"s-file";
        entries[2].stats.cwd = L"K:\\elsewhere";
        entries[2].stats.pathsAccessed = { L"C:\\temp\\notes\\Findings.md" };

        SessionQuery q;
        q.text = L"build";
        auto r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-title", "fast: title matches (case-insensitive), both scopes off");

        q.text = L"bravoproj";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-dir", "fast: cwd matches in the baseline");

        q.text = L"findings.md";
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: an accessed FILE does not match without the file scope");
        q.scopeFiles = true;
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-file", "fast: file scope matches the path LEAF");

        q = {};
        q.text = L"temp\\notes";
        q.scopeDirs = true;
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-file", "fast: dir scope matches the path's DIRECTORY part");
        q.scopeDirs = false;
        q.scopeFiles = true;
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: dir text does not match the file scope's leaf");

        q = {};
        q.text = L"";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 3, "fast: empty text lists everything (window-only)");

        q.text = L"fbp";
        q.fuzzy = true;
        r = SearchIndexFast(entries, q);
        CHECK(!r.empty() && r[0] == L"s-title", "fast: fuzzy subsequence over the title");
    }

    // --- SearchIndexFast: directory matching is slash-insensitive (cwd + 📁), both directions ---
    {
        std::vector<SessionIndexEntry> entries(2);
        entries[0].sessionId = L"s-win"; // backslash-stored cwd (the Windows norm)
        entries[0].stats.cwd = L"K:\\source\\BravoProj";
        entries[0].stats.pathsAccessed = { L"K:\\source\\BravoProj\\src\\widget.cpp" };
        entries[1].sessionId = L"s-posix"; // forward-slash-stored cwd (a transcript can carry either)
        entries[1].stats.cwd = L"/home/user/AlphaProj";
        entries[1].stats.pathsAccessed = { L"/home/user/AlphaProj/lib/core.ts" };

        SessionQuery q;
        q.text = L"source/bravoproj"; // forward-slash query against the backslash cwd
        auto r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-win", "fast: forward-slash cwd query matches the backslash-stored cwd");

        q.text = L"home\\user\\alphaproj"; // backslash query against the forward-slash cwd
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-posix", "fast: backslash cwd query matches the forward-slash-stored cwd");

        q = {};
        q.scopeDirs = true;
        q.text = L"bravoproj/src"; // forward-slash 📁 query against the backslash path's dir part
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-win", "fast: 📁 dir scope is slash-insensitive (forward query, backslash path)");

        q = {};
        q.scopeDirs = true;
        q.text = L"alphaproj\\lib"; // backslash 📁 query against the forward-slash path's dir part
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-posix", "fast: 📁 dir scope is slash-insensitive (backslash query, forward path)");

        q = {};
        q.text = L"source/zeta"; // a genuinely-absent path term still misses (no false positives)
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: slash-insensitivity does not loosen a non-substring miss");
    }

    // --- SearchIndexFast: the 🏷 title scope gates title matching; liveTitle overlay is searchable ---
    {
        std::vector<SessionIndexEntry> entries(2);
        entries[0].sessionId = L"s-titled";
        entries[0].stats.customTitle = L"Refactor the SCHEDULER";
        entries[0].stats.cwd = L"K:\\source\\gamma";
        entries[1].sessionId = L"s-live";
        entries[1].stats.firstUserPrompt = L"do a thing";
        entries[1].stats.cwd = L"K:\\source\\delta";
        entries[1].liveTitle = L"My Renamed Tab"; // an OPEN session's real tab title (UI overlay)

        SessionQuery q; // scopeTitle defaults ON
        q.text = L"scheduler";
        auto r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-titled", "fast: title matches with scopeTitle ON (default)");
        q.scopeTitle = false;
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: scopeTitle OFF excludes a title-only match");

        q = {}; // DMI restores scopeTitle = true
        q.text = L"gamma"; // the cwd — must match even with titles off (cwd is the always-on baseline)
        q.scopeTitle = false;
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-titled", "fast: cwd stays matched with scopeTitle OFF");

        q = {};
        q.text = L"renamed tab"; // present only in the liveTitle overlay
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == L"s-live", "fast: liveTitle (open tab name) is searchable under scopeTitle");
        q.scopeTitle = false;
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: liveTitle is gated by scopeTitle too");
    }

    // --- SearchIndexFast: guid -> session-identity terms, quoted-exact, AND semantics ---
    {
        const std::wstring gidA = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
        const std::wstring gidB = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
        std::vector<SessionIndexEntry> entries(3);
        entries[0].sessionId = gidA;
        entries[0].stats.customTitle = L"Fix the BUILD pipeline";
        entries[0].stats.cwd = L"K:\\source\\alpha";
        entries[1].sessionId = gidB;
        entries[1].stats.customTitle = L"fork child";
        entries[1].stats.forkedFromId = gidA;
        entries[1].stats.cwd = L"K:\\source\\alpha";
        entries[2].sessionId = L"cccccccc-cccc-4ccc-8ccc-cccccccccccc";
        entries[2].stats.customTitle = L"unrelated";
        entries[2].stats.cwd = L"K:\\elsewhere";

        SessionQuery q;
        q.text = gidA;
        auto r = SearchIndexFast(entries, q);
        CHECK(r.size() == 2 && r[0] == gidA && r[1] == gidB, "fast: whole-guid query matches the session id AND its fork");

        q.text = L"{AAAAAAAA-AAAA-4AAA-8AAA-AAAAAAAAAAAA}";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 2 && r[0] == gidA, "fast: guid id match is case-insensitive, braces tolerated");

        q.text = gidA + L" build";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == gidA, "fast: guid + word AND — the fork lacks the word");

        q.text = L"build alpha";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == gidA, "fast: AND terms may hit DIFFERENT fields (title + cwd)");

        q.text = L"\"the build\"";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == gidA, "fast: quoted phrase exact-matches across a space");
        q.text = L"\"build the\"";
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: quoted phrase is order-exact (no token shuffle)");

        q = {};
        q.fuzzy = true;
        q.text = L"fxbld";
        r = SearchIndexFast(entries, q);
        CHECK(r.size() == 1 && r[0] == gidA, "fast: plain term fuzzy-matches under (F)");
        q.text = L"\"fxbld\"";
        r = SearchIndexFast(entries, q);
        CHECK(r.empty(), "fast: quotes suppress (F) for that term");
    }

    // --- temp-root fixtures: history accelerator + presence + slow phase + index sidecar ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_search_test_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ root }, ec);

        // history.jsonl: two sids, one ancient line without a sessionId.
        const std::wstring hist = root + L"\\history.jsonl";
        MakeJsonl(hist,
                  "{\"display\":\"please fix the flaky test\",\"project\":\"K:\\\\a\",\"sessionId\":\"sid-1\",\"timestamp\":1}\n"
                  "{\"display\":\"deploy the build\",\"project\":\"K:\\\\a\",\"sessionId\":\"sid-2\",\"timestamp\":2}\n"
                  "{\"display\":\"fix it again (flaky)\",\"project\":\"K:\\\\a\",\"sessionId\":\"sid-1\",\"timestamp\":3}\n"
                  "{\"display\":\"ancient flaky line, no sid\",\"timestamp\":4}\n",
                  1000, 1000);
        SessionQuery q;
        q.text = L"FLAKY";
        q.scopeUser = true;
        const auto hh = SearchHistoryPrompts(hist, q, 3);
        CHECK(hh.size() == 1 && hh.count(L"sid-1") == 1, "history: per-sid aggregation, case-insensitive, no-sid lines skipped");
        CHECK(hh.count(L"sid-1") && hh.at(L"sid-1").hitCount == 2 && hh.at(L"sid-1").snippets.size() == 2, "history: hit count + snippets");

        // history2.jsonl: guid-sid lines — a guid term scopes hits to that session; "" = exact.
        const std::wstring gid1 = L"11111111-1111-4111-8111-111111111111";
        const std::wstring gid2 = L"22222222-2222-4222-8222-222222222222";
        const std::wstring hist2 = root + L"\\history2.jsonl";
        MakeJsonl(hist2,
                  "{\"display\":\"refactor the parser module\",\"sessionId\":\"11111111-1111-4111-8111-111111111111\",\"timestamp\":1}\n"
                  "{\"display\":\"refactor the lexer\",\"sessionId\":\"22222222-2222-4222-8222-222222222222\",\"timestamp\":2}\n",
                  1000, 1000);
        SessionQuery hq;
        hq.scopeUser = true;
        hq.text = gid1 + L" refactor";
        auto hg = SearchHistoryPrompts(hist2, hq, 3);
        CHECK(hg.size() == 1 && hg.count(gid1) == 1 && hg.at(gid1).hitCount == 1, "history: a guid term scopes hits to that session");
        hq.text = gid1;
        hg = SearchHistoryPrompts(hist2, hq, 3);
        CHECK(hg.empty(), "history: guid-only query -> no content hits (identity is the fast phase's job)");
        hq.text = L"\"the parser\"";
        hg = SearchHistoryPrompts(hist2, hq, 3);
        CHECK(hg.size() == 1 && hg.count(gid1) == 1, "history: quoted phrase exact-matches");
        hq.text = L"\"parser the\"";
        hg = SearchHistoryPrompts(hist2, hq, 3);
        CHECK(hg.empty(), "history: quoted phrase is order-exact");
        hq.text = L"refactor " + gid2;
        hg = SearchHistoryPrompts(hist2, hq, 3);
        CHECK(hg.size() == 1 && hg.count(gid2) == 1, "history: guid term position-independent (word + guid)");

        // presence: one row per file; bad/empty files tolerated.
        const std::wstring presDir = root + L"\\sessions";
        std::filesystem::create_directories(std::filesystem::path{ presDir }, ec);
        MakeJsonl(presDir + L"\\123.json", "{\"pid\":123,\"sessionId\":\"sid-1\",\"cwd\":\"K:\\\\a\",\"status\":\"busy\",\"version\":\"2.1.170\",\"startedAt\":111,\"updatedAt\":222}", 1, 1);
        MakeJsonl(presDir + L"\\999.json", "not json", 1, 1);
        const auto pres = ReadSessionPresenceIn(presDir);
        CHECK(pres.size() == 1 && pres[0].pid == 123 && pres[0].sessionId == L"sid-1" && pres[0].status == L"busy" && pres[0].updatedAtMs == 222, "presence: parsed row; garbage tolerated");

        // slow phase over a transcript (in-process fallback semantics; rg, when present, only
        // pre-filters files — same results either way since this file DOES match).
        const std::wstring projDir = root + L"\\projects\\K--a";
        std::filesystem::create_directories(std::filesystem::path{ projDir }, ec);
        const std::wstring sidT = L"dddddddd-dddd-4ddd-8ddd-dddddddddddd";
        MakeJsonl(projDir + L"\\" + sidT + L".jsonl",
                  "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"message\":{\"content\":\"the magic word is xyzzy\"}}\n"
                  "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:05Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"plugh and xyzzy acknowledged\"}]}}\n",
                  2000, 2000);
        TranscriptRef ref;
        ref.sessionId = sidT;
        ref.path = projDir + L"\\" + sidT + L".jsonl";
        ref.sizeBytes = 0;
        ref.mtimeMs = 2000;
        ref.birthMs = 2000;

        SessionQuery sq;
        sq.text = L"xyzzy";
        sq.scopeUser = true;
        auto hits = SearchTranscriptsSlow({ ref }, sq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1, "slow: user scope hits ONLY the prompt line");
        sq.scopeAgent = true;
        hits = SearchTranscriptsSlow({ ref }, sq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 2, "slow: both scopes hit prompt + assistant");
        sq.scopeUser = false;
        sq.text = L"plugh";
        hits = SearchTranscriptsSlow({ ref }, sq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1 && !hits[0].snippets.empty(), "slow: agent-only scope with snippet");
        sq.scopeAgent = false;
        hits = SearchTranscriptsSlow({ ref }, sq, 4, nullptr);
        CHECK(hits.empty(), "slow: no message scope -> no content search");
        const auto cancelledImmediately = []() { return true; };
        sq.scopeAgent = true;
        hits = SearchTranscriptsSlow({ ref }, sq, 4, cancelledImmediately);
        CHECK(hits.empty(), "slow: cancellation respected");

        // slow phase, term grammar: guid = session-identity scope; "" = exact; per-MESSAGE AND.
        SessionQuery gq;
        gq.scopeUser = true;
        gq.text = sidT + L" xyzzy";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1, "slow: guid+word — the file's own id satisfies the guid term");
        gq.text = L"eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee xyzzy";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.empty(), "slow: a DIFFERENT guid excludes the session (id mismatch, not in text)");
        gq.text = sidT;
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.empty(), "slow: guid-only query -> no content scan (identity is the fast phase's job)");
        gq.text = L"\"magic word\"";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1, "slow: quoted phrase exact-matches the prompt");
        gq.fuzzy = true;
        gq.text = L"\"mgc wrd\"";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.empty(), "slow: quotes suppress (F) inside the phrase");
        gq.text = L"mgc wrd";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1, "slow: the same terms unquoted DO fuzzy-match");
        gq.fuzzy = false;
        gq.scopeAgent = true;
        gq.text = L"magic plugh";
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.empty(), "slow: AND is per-MESSAGE — terms split across two messages don't hit");
        gq.text = L"plugh xyzzy";
        gq.scopeUser = false;
        hits = SearchTranscriptsSlow({ ref }, gq, 4, nullptr);
        CHECK(hits.size() == 1 && hits[0].hitCount == 1, "slow: both terms in ONE assistant message hit");

        // slow phase over MANY refs (2026-10-18, SESSIONS.md §9.15): the reader threads return the hits in the refs'
        // order, the byte prefilter folds ASCII case and never drops the line of a term with no ASCII piece, and more
        // than 64 refs in one projects folder take the folder-wide ripgrep round - the hits are the same either way.
        {
            const std::wstring manyDir = root + L"\\projects\\K--many";
            std::filesystem::create_directories(std::filesystem::path{ manyDir }, ec);
            std::vector<TranscriptRef> many;
            for (int i = 0; i < 70; ++i)
            {
                wchar_t sid[40]{};
                swprintf_s(sid, L"%08x-aaaa-4aaa-8aaa-aaaaaaaaaaaa", 0x10000000 + i);
                // Every third one says it, in capitals, with a Hebrew word (shalom, as UTF-8 bytes) beside it.
                const std::string text = i % 3 == 0 ? "the QUUX gauge " + std::to_string(i) + " \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D" : "nothing here " + std::to_string(i);
                MakeJsonl(manyDir + L"\\" + sid + L".jsonl", "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"message\":{\"content\":\"" + text + "\"}}\n", 3000 + i, 3000 + i);
                TranscriptRef r;
                r.sessionId = sid;
                r.path = manyDir + L"\\" + sid + L".jsonl";
                r.mtimeMs = 3000 + i;
                r.birthMs = 3000 + i;
                many.push_back(std::move(r));
            }
            SessionQuery mq;
            mq.scopeUser = true;
            mq.text = L"quux";
            const auto manyHits = SearchTranscriptsSlow(many, mq, 2, nullptr);
            bool ordered = manyHits.size() == 24;
            for (size_t k = 0; ordered && k < manyHits.size(); ++k)
            {
                ordered = manyHits[k].sessionId == many[k * 3].sessionId && manyHits[k].hitCount == 1;
            }
            CHECK(ordered, "slow, many refs: every hit, in the refs' order (several reader threads), the prefilter case-insensitive");
            mq.text = L"\x05E9\x05DC\x05D5\x05DD"; // the Hebrew word: no ASCII piece, so the prefilter drops no line
            CHECK(SearchTranscriptsSlow(many, mq, 2, nullptr).size() == 24, "slow, many refs: a term with no ASCII piece finds its lines too");
            mq.text = L"quux gauge";
            CHECK(SearchTranscriptsSlow(many, mq, 2, nullptr).size() == 24, "slow, many refs: two terms, both in each line");
            mq.text = L"quux nothing";
            CHECK(SearchTranscriptsSlow(many, mq, 2, nullptr).empty(), "slow, many refs: two terms that never meet in one message");
            const auto stopAtOnce = []() { return true; };
            mq.text = L"quux";
            CHECK(SearchTranscriptsSlow(many, mq, 2, stopAtOnce).empty(), "slow, many refs: a cancel stops every reader");
        }

        // index sidecar: refresh -> hit -> incremental refresh.
        const std::wstring idxDir = root + L"\\sessions-index";
        std::filesystem::create_directories(std::filesystem::path{ idxDir }, ec);
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        ::GetFileAttributesExW(ref.path.c_str(), GetFileExInfoStandard, &fad);
        ref.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;

        auto e1 = LoadOrRefreshSessionIndexIn(idxDir, ref);
        CHECK(e1.valid && e1.stats.userPrompts == 1 && e1.stats.assistantLines == 1, "index: first refresh builds stats");
        CHECK(std::filesystem::exists(std::filesystem::path{ idxDir + L"\\" + sidT + L".json" }), "index: sidecar written");
        auto e2 = LoadOrRefreshSessionIndexIn(idxDir, ref);
        CHECK(e2.valid && e2.stats.userPrompts == 1 && e2.stats.parsedBytes == e1.stats.parsedBytes, "index: (size,mtime) hit loads the sidecar only");
        {
            const std::string more = "{\"type\":\"user\",\"timestamp\":\"2026-06-01T11:00:00Z\",\"message\":{\"content\":\"second prompt\"}}\n";
            const HANDLE h = ::CreateFileW(ref.path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            DWORD w = 0;
            ::WriteFile(h, more.data(), static_cast<DWORD>(more.size()), &w, nullptr);
            ::CloseHandle(h);
            ::GetFileAttributesExW(ref.path.c_str(), GetFileExInfoStandard, &fad);
            ref.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            ref.mtimeMs = 3000; // changed key
            auto e3 = LoadOrRefreshSessionIndexIn(idxDir, ref);
            CHECK(e3.valid && e3.stats.userPrompts == 2, "index: stale key resumes the accumulate incrementally");
        }

        // contextTokens: parsed from message.usage (newest assistant wins), round-trips the sidecar,
        // and an OLD sidecar (written before the ctxTokens key existed) is one-time-backfilled on load.
        {
            const std::wstring sidC = L"ffffffff-ffff-4fff-8fff-ffffffffffff";
            const std::string sessC =
                "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"message\":{\"content\":\"go\"}}\n"
                "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:05Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"a\"}],\"usage\":{\"input_tokens\":50,\"cache_creation_input_tokens\":10,\"cache_read_input_tokens\":500,\"output_tokens\":10}}}\n"
                "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:20Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"b\"}],\"stop_reason\":\"end_turn\",\"usage\":{\"input_tokens\":100,\"cache_creation_input_tokens\":20,\"cache_read_input_tokens\":2000,\"output_tokens\":30}}}\n";
            const std::wstring pathC = projDir + L"\\" + sidC + L".jsonl";
            MakeJsonl(pathC, sessC, 5000, 5000);
            TranscriptRef rc;
            rc.sessionId = sidC;
            rc.path = pathC;
            ::GetFileAttributesExW(pathC.c_str(), GetFileExInfoStandard, &fad);
            rc.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            rc.mtimeMs = 5000;
            rc.birthMs = 5000;
            auto ecx1 = LoadOrRefreshSessionIndexIn(idxDir, rc);
            CHECK(ecx1.valid && ecx1.stats.contextTokens == 2150, "index: contextTokens = newest assistant usage (2150), persisted to the sidecar");
            auto ecx2 = LoadOrRefreshSessionIndexIn(idxDir, rc);
            CHECK(ecx2.valid && ecx2.stats.contextTokens == 2150, "index: contextTokens round-trips a (size,mtime) cache hit");

            // Overwrite the sidecar with an OLD-format one (no ctxTokens key) but a matching
            // (size,mtime) cache key + assistantLines>0 -> the next load BACKFILLS from the transcript
            // instead of trusting the hit with 0 context.
            auto o = json::Value::MkObj();
            o.Set(L"sid", json::Value::MkStr(sidC));
            o.Set(L"size", json::Value::MkNum(static_cast<double>(rc.sizeBytes)));
            o.Set(L"mtime", json::Value::MkNum(5000.0));
            o.Set(L"parsedBytes", json::Value::MkNum(static_cast<double>(sessC.size())));
            o.Set(L"assistantLines", json::Value::MkNum(2));
            const std::wstring dumped = json::Dump(o); // ASCII content -> narrows to valid UTF-8
            MakeJsonl(idxDir + L"\\" + sidC + L".json", std::string(dumped.begin(), dumped.end()), 5000, 5000);
            auto ecx3 = LoadOrRefreshSessionIndexIn(idxDir, rc);
            CHECK(ecx3.valid && ecx3.stats.contextTokens == 2150, "index: an old (no-ctxTokens) sidecar is backfilled from the transcript on load");
        }

        // Agentmaster (HOOKS.md "Compaction" — the stale "Ctx" column): a compact_boundary resets the
        // context to its compactMetadata.postTokens when it is the LAST context-bearing line; a sidecar
        // from before compaction awareness (ctxTokens present, ctxv absent) holding the stale
        // pre-compaction value is rebuilt ONCE; and a later assistant usage supersedes the boundary.
        {
            const std::wstring sidK = L"dddddddd-dddd-4ddd-8ddd-dddddddddddd";
            const std::string big =
                "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:05Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"a\"}],\"stop_reason\":\"end_turn\",\"usage\":{\"input_tokens\":1,\"cache_creation_input_tokens\":0,\"cache_read_input_tokens\":990000,\"output_tokens\":999}}}\n";
            const std::string boundary =
                "{\"type\":\"system\",\"subtype\":\"compact_boundary\",\"parentUuid\":null,\"logicalParentUuid\":\"x\",\"uuid\":\"b1\",\"timestamp\":\"2026-06-01T10:02:00Z\",\"content\":\"Conversation compacted\",\"compactMetadata\":{\"trigger\":\"manual\",\"preTokens\":991000,\"postTokens\":12846}}\n";
            const std::wstring pathK = projDir + L"\\" + sidK + L".jsonl";
            MakeJsonl(pathK, "{\"type\":\"user\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"message\":{\"content\":\"go\"}}\n" + big + boundary, 6000, 6000);
            TranscriptRef rk;
            rk.sessionId = sidK;
            rk.path = pathK;
            ::GetFileAttributesExW(pathK.c_str(), GetFileExInfoStandard, &fad);
            rk.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            rk.mtimeMs = 6000;
            rk.birthMs = 6000;
            const auto ek1 = LoadOrRefreshSessionIndexIn(idxDir, rk);
            CHECK(ek1.valid && ek1.stats.contextTokens == 12846, "index: a compact_boundary after the last assistant line resets ctx to its postTokens");
            // A sidecar written BEFORE compaction awareness: stale ctx, a matching (size,mtime) key, no ctxv.
            auto so = json::Value::MkObj();
            so.Set(L"sid", json::Value::MkStr(sidK));
            so.Set(L"size", json::Value::MkNum(static_cast<double>(rk.sizeBytes)));
            so.Set(L"mtime", json::Value::MkNum(6000.0));
            so.Set(L"parsedBytes", json::Value::MkNum(static_cast<double>(rk.sizeBytes)));
            so.Set(L"assistantLines", json::Value::MkNum(1));
            so.Set(L"ctxTokens", json::Value::MkNum(991000.0));
            const std::wstring sdump = json::Dump(so); // ASCII content -> narrows to valid UTF-8
            MakeJsonl(idxDir + L"\\" + sidK + L".json", std::string(sdump.begin(), sdump.end()), 6000, 6000);
            const auto ek2 = LoadOrRefreshSessionIndexIn(idxDir, rk);
            CHECK(ek2.valid && ek2.stats.contextTokens == 12846, "index: a pre-ctxv sidecar holding the stale pre-compaction ctx is rebuilt once on load");
            const auto ek3 = LoadOrRefreshSessionIndexIn(idxDir, rk);
            CHECK(ek3.valid && ek3.stats.contextTokens == 12846 && ek3.stats.parsedBytes == ek2.stats.parsedBytes, "index: the rewritten (ctxv) sidecar is a plain cache hit afterwards");
            // An assistant line AFTER the boundary supersedes it (file order decides, never the line kind).
            const std::string after =
                "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:03:00Z\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"c\"}],\"stop_reason\":\"end_turn\",\"usage\":{\"input_tokens\":5,\"cache_creation_input_tokens\":0,\"cache_read_input_tokens\":14000,\"output_tokens\":20}}}\n";
            const HANDLE hk = ::CreateFileW(pathK.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            DWORD wk = 0;
            ::WriteFile(hk, after.data(), static_cast<DWORD>(after.size()), &wk, nullptr);
            ::CloseHandle(hk);
            ::GetFileAttributesExW(pathK.c_str(), GetFileExInfoStandard, &fad);
            rk.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            rk.mtimeMs = 7000; // changed key -> incremental resume over the appended line
            const auto ek4 = LoadOrRefreshSessionIndexIn(idxDir, rk);
            CHECK(ek4.valid && ek4.stats.contextTokens == 14025, "index: an assistant usage after the boundary supersedes the boundary's postTokens");
        }

        // pathsAccessed flow into the index + the file/dir scopes end-to-end.
        {
            const std::wstring sidP = L"eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee";
            MakeJsonl(projDir + L"\\" + sidP + L".jsonl",
                      "{\"type\":\"assistant\",\"timestamp\":\"2026-06-01T10:00:00Z\",\"message\":{\"content\":[{\"type\":\"tool_use\",\"id\":\"t\",\"name\":\"Read\",\"input\":{\"file_path\":\"K:\\\\proj\\\\deep\\\\Widget.xaml\"}}]}}\n",
                      4000, 4000);
            TranscriptRef rp;
            rp.sessionId = sidP;
            rp.path = projDir + L"\\" + sidP + L".jsonl";
            ::GetFileAttributesExW(rp.path.c_str(), GetFileExInfoStandard, &fad);
            rp.sizeBytes = (static_cast<int64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
            rp.mtimeMs = 4000;
            const auto ep = LoadOrRefreshSessionIndexIn(idxDir, rp);
            CHECK(ep.valid && ep.stats.pathsAccessed.size() == 1 && ep.stats.pathsAccessed[0] == L"K:\\proj\\deep\\Widget.xaml", "index: tool-touched path captured");
            SessionQuery fq;
            fq.text = L"widget.xaml";
            fq.scopeFiles = true;
            const auto fr = SearchIndexFast({ ep }, fq);
            CHECK(fr.size() == 1, "index->fast: file scope finds the accessed file");
        }

        std::filesystem::remove_all(std::filesystem::path{ root }, ec);
    }

    // --- rg integration smoke (only when ripgrep is on PATH) ---
    if (!ResolveRipgrep().empty())
    {
        std::wprintf(L"  [info] rg resolved: %ls\n", ResolveRipgrep().c_str());
        CHECK(ResolveRipgrep().find(L"rg") != std::wstring::npos, "rg: resolved path names rg");
    }
    else
    {
        std::wprintf(L"  [info] rg not on PATH — in-process fallback paths exercised above\n");
    }
}

// --- Bookmark tags (SessionStore "tags" key + the pure tag primitives) -----------------------
// The tab strip's bookmark badges + the tab menu's Tag panel ride these: NormalizeTagName /
// FoldTagName canonicalize a user-typed name, Encode/DecodeTagList JSON-pack the list into the ONE
// store value, Add/Remove/Get/SetSessionTagsIn are the durable CRUD (empty list => key removed =>
// sparse store), CollectGlobalTags derives the GLOBAL universe (fold-merged, max-activity-stamped,
// sorted desc — the panel's ordering), and ClampMaxTags is the settings cap band (default 20,
// ceiling 40) shared by the Persistence load and the cog Save.
void TestSessionTags()
{
    std::wprintf(L"\n[TestSessionTags]\n");

    // --- NormalizeTagName: trim + control-strip + length cap ---
    CHECK(NormalizeTagName(L"  bug  ") == L"bug", "tags: normalize trims surrounding spaces");
    CHECK(NormalizeTagName(L"a\tb\nc") == L"abc", "tags: normalize strips control chars (tab/newline)");
    CHECK(NormalizeTagName(L"   ").empty(), "tags: whitespace-only normalizes to empty");
    CHECK(NormalizeTagName(L"").empty(), "tags: empty stays empty");
    CHECK(NormalizeTagName(L"perf hot-path") == L"perf hot-path", "tags: internal spaces/punctuation kept as typed");
    {
        const std::wstring longName(100, L'x');
        CHECK(NormalizeTagName(longName).size() == kMaxTagNameLength, "tags: over-long name capped at kMaxTagNameLength");
    }

    // --- FoldTagName: the case-insensitive identity ---
    CHECK(FoldTagName(L"Bug") == FoldTagName(L"bUG"), "tags: fold is case-insensitive");
    CHECK(FoldTagName(L"Bug") != FoldTagName(L"Bugs"), "tags: fold keeps distinct names distinct");

    // --- Encode/Decode: JSON round-trip, tolerant decode, CI dedupe preserving order ---
    CHECK(EncodeTagList({}).empty(), "tags: an empty list encodes to \"\" (key removed; sparse store)");
    {
        const auto rt = DecodeTagList(EncodeTagList({ L"bug", L"perf", L"UI polish" }));
        CHECK(rt.size() == 3 && rt[0] == L"bug" && rt[1] == L"perf" && rt[2] == L"UI polish", "tags: encode->decode round-trips order + content");
    }
    CHECK(DecodeTagList(L"not json").empty(), "tags: malformed value decodes to no tags (never throws)");
    CHECK(DecodeTagList(L"{\"a\":1}").empty(), "tags: a non-array JSON value decodes to no tags");
    {
        const auto d = DecodeTagList(L"[\"bug\", 7, \"BUG\", \"  \", \"perf\"]");
        CHECK(d.size() == 2 && d[0] == L"bug" && d[1] == L"perf", "tags: decode skips non-strings/blank + CI-dedupes, order preserved");
    }

    // --- the store CRUD (explicit temp dir, like the SessionStore tests) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring store = std::wstring{ tmp } + L"am_tags_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ store }, ec);

        const std::wstring a = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
        const std::wstring b = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";

        CHECK(GetSessionTagsIn(store, a).empty(), "tags: an untagged session reads no tags");
        CHECK(AddSessionTagIn(store, a, L"bug"), "tags: add the first tag");
        CHECK(AddSessionTagIn(store, a, L"  perf  "), "tags: add a second (normalized) tag");
        CHECK(!AddSessionTagIn(store, a, L"BUG"), "tags: a case-variant duplicate add is a no-op (false)");
        {
            const auto t = GetSessionTagsIn(store, a);
            CHECK(t.size() == 2 && t[0] == L"bug" && t[1] == L"perf", "tags: stored in add order, normalized");
        }
        CHECK(AddSessionTagIn(store, b, L"Bug"), "tags: a second session may carry the same tag (its own casing)");

        // the tags key coexists with a title on the same record (the generalized store).
        CHECK(SetSessionStoreFieldIn(store, a, L"title", L"T"), "tags: a title coexists on the same record");
        CHECK(GetSessionTagsIn(store, a).size() == 2, "tags: title write left the tags intact");

        {
            const auto all = LoadAllSessionTagsIn(store);
            CHECK(all.size() == 2 && all.at(a).size() == 2 && all.at(b).size() == 1, "tags: LoadAll gathers both sessions' tags in one scan");
        }

        CHECK(RemoveSessionTagIn(store, a, L"BUG"), "tags: remove is case-insensitive");
        CHECK(!RemoveSessionTagIn(store, a, L"bug"), "tags: removing an absent tag is a no-op (false)");
        {
            const auto t = GetSessionTagsIn(store, a);
            CHECK(t.size() == 1 && t[0] == L"perf", "tags: the other tag survives a remove");
        }
        // removing b's last tag removes the KEY (and the record file — b had nothing else).
        CHECK(RemoveSessionTagIn(store, b, L"bug"), "tags: remove b's only tag");
        CHECK(GetSessionStoreFieldIn(store, b, kSessionStoreTagsKey).empty(), "tags: an emptied list removed the key");
        {
            const auto all = LoadAllSessionTagsIn(store);
            CHECK(all.size() == 1 && all.count(a) == 1, "tags: LoadAll no longer lists the untagged session");
        }
        // SetSessionTagsIn canonicalizes: dupes folded, blanks dropped.
        CHECK(SetSessionTagsIn(store, a, { L"One", L"one", L" ", L"two" }), "tags: bulk set ok");
        {
            const auto t = GetSessionTagsIn(store, a);
            CHECK(t.size() == 2 && t[0] == L"One" && t[1] == L"two", "tags: bulk set stored canonical (CI-deduped, blanks dropped)");
        }

        std::filesystem::remove_all(std::filesystem::path{ store }, ec);
    }

    // --- the TAG-CHANGE EPOCH (SIDE_PANEL.md 2c): moves on every CHANGED tag list / tag color, and only then ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring store = std::wstring{ tmp } + L"am_tagepoch_" + std::to_wstring(::GetCurrentProcessId());
        const std::wstring colorsDir = std::wstring{ tmp } + L"am_tagepoch_colors_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ store }, ec);
        std::filesystem::remove_all(std::filesystem::path{ colorsDir }, ec);
        const std::wstring a = L"cccccccc-cccc-4ccc-8ccc-cccccccccccc";

        uint64_t e = SessionTagsEpoch();
        CHECK(AddSessionTagIn(store, a, L"bug"), "tags epoch: fixture add");
        CHECK(SessionTagsEpoch() > e, "tags epoch: adding a tag moves it");
        e = SessionTagsEpoch();
        CHECK(!AddSessionTagIn(store, a, L"BUG"), "tags epoch: fixture no-op add");
        CHECK(SessionTagsEpoch() == e, "tags epoch: a no-op add (a case-variant duplicate) leaves it");
        CHECK(SetSessionTagsIn(store, a, { L"bug" }), "tags epoch: fixture unchanged bulk set");
        CHECK(SessionTagsEpoch() == e, "tags epoch: re-storing the SAME list (a dedup'd write) leaves it");
        CHECK(SetSessionStoreFieldIn(store, a, L"title", L"T"), "tags epoch: fixture title write");
        CHECK(SetSessionStoreFieldIn(store, a, kSessionStoreFavoriteKey, L"1"), "tags epoch: fixture favorite write");
        CHECK(SessionTagsEpoch() == e, "tags epoch: a title or favorite write on the same record leaves it");
        CHECK(RemoveSessionTagIn(store, a, L"bug"), "tags epoch: fixture remove");
        CHECK(SessionTagsEpoch() > e, "tags epoch: removing a tag moves it");
        e = SessionTagsEpoch();
        // The batched writer moves it only when the batch changes the tags key.
        SessionStoreRecord titleOnly;
        titleOnly[L"title"] = L"T2";
        CHECK(SetSessionStoreFieldsIn(store, a, titleOnly), "tags epoch: fixture batched title write");
        CHECK(SessionTagsEpoch() == e, "tags epoch: a batch without the tags key leaves it");
        SessionStoreRecord withTags;
        withTags[L"title"] = L"T3";
        withTags[kSessionStoreTagsKey] = EncodeTagList({ L"perf" });
        CHECK(SetSessionStoreFieldsIn(store, a, withTags), "tags epoch: fixture batched tags write");
        CHECK(SessionTagsEpoch() > e, "tags epoch: a batch that changes the tags key moves it");
        CHECK(GetSessionTagsIn(store, a).size() == 1 && GetSessionTagsIn(store, a)[0] == L"perf",
              "tags epoch: the batched tags write is what a reader then sees (the bump follows the write)");
        e = SessionTagsEpoch();
        // Tag colors: a stored color moves it, an unchanged re-set and a refused value do not.
        CHECK(SetTagColorIn(colorsDir, L"perf", L"#FF112233"), "tags epoch: fixture color write");
        CHECK(SessionTagsEpoch() > e, "tags epoch: a tag color write moves it (the ribbons change color)");
        e = SessionTagsEpoch();
        CHECK(SetTagColorIn(colorsDir, L"PERF", L"#FF112233"), "tags epoch: fixture unchanged color");
        CHECK(!SetTagColorIn(colorsDir, L"perf", L"red"), "tags epoch: fixture refused color");
        CHECK(SessionTagsEpoch() == e, "tags epoch: an unchanged or refused color leaves it");
        CHECK(SetTagColorIn(colorsDir, L"perf", L""), "tags epoch: fixture color removal");
        CHECK(SessionTagsEpoch() > e, "tags epoch: removing a color (back to the name hash) moves it");

        std::filesystem::remove_all(std::filesystem::path{ store }, ec);
        std::filesystem::remove_all(std::filesystem::path{ colorsDir }, ec);
    }

    // --- tag COLORS: the profile-level tag-colors.json (the tag editor's color picker) ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am_tagcolors_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);

        CHECK(GetTagColorIn(dir, L"bug").empty(), "tag colors: unset tag reads \"\" (hash fallback)");
        CHECK(LoadAllTagColorsIn(dir).empty(), "tag colors: no file -> empty map");
        CHECK(SetTagColorIn(dir, L"Bug", L"#FF112233"), "tag colors: store a #AARRGGBB");
        CHECK(GetTagColorIn(dir, L"bug") == L"#FF112233", "tag colors: keyed by the FOLDED name (case-insensitive identity)");
        CHECK(GetTagColorIn(dir, L"  BUG  ") == L"#FF112233", "tag colors: lookup normalizes first (trim + fold)");
        CHECK(!SetTagColorIn(dir, L"Bug", L"red"), "tag colors: a non-hex value is refused");
        CHECK(!SetTagColorIn(dir, L"Bug", L"#GG112233"), "tag colors: bad hex digits refused");
        CHECK(!SetTagColorIn(dir, L"Bug", L"#123"), "tag colors: wrong length refused");
        CHECK(GetTagColorIn(dir, L"bug") == L"#FF112233", "tag colors: the stored value survives refused writes");
        CHECK(SetTagColorIn(dir, L"Bug", L"#FF112233"), "tag colors: an unchanged re-set is a dedup'd success");
        CHECK(SetTagColorIn(dir, L"perf", L"#4FC3F7"), "tag colors: a legacy #RRGGBB shape is accepted too");
        {
            const auto all = LoadAllTagColorsIn(dir);
            CHECK(all.size() == 2 && all.at(L"bug") == L"#FF112233" && all.at(L"perf") == L"#4FC3F7", "tag colors: LoadAll gathers both, folded-keyed");
        }
        CHECK(SetTagColorIn(dir, L"BUG", L""), "tag colors: \"\" removes the entry (back to the hash)");
        CHECK(GetTagColorIn(dir, L"bug").empty(), "tag colors: removed entry reads \"\"");
        CHECK(SetTagColorIn(dir, L"bug", L""), "tag colors: removing an absent entry is a no-op success");
        CHECK(LoadAllTagColorsIn(dir).size() == 1, "tag colors: the other entry survives a remove");
        CHECK(!SetTagColorIn(dir, L"   ", L"#FF112233"), "tag colors: a blank tag name is refused");
        CHECK(!SetTagColorIn(L"", L"bug", L"#FF112233"), "tag colors: an empty state dir is refused");
        CHECK(GetTagColorIn(L"", L"bug").empty(), "tag colors: an empty state dir reads \"\"");

        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // --- the KNOWN-TAG registry (tags.json): a tag survives 0 carriers until explicitly removed ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am_tagreg_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);

        CHECK(LoadKnownTagsIn(dir).empty(), "tag registry: no file -> empty");
        CHECK(RegisterKnownTagIn(dir, L"Bug"), "tag registry: register a tag");
        CHECK(RegisterKnownTagIn(dir, L"  bug "), "tag registry: a CI/normalized re-register is a no-op success");
        {
            const auto k = LoadKnownTagsIn(dir);
            CHECK(k.size() == 1 && k[0] == L"Bug", "tag registry: registered once, creation casing kept");
        }
        CHECK(RegisterKnownTagIn(dir, L"perf"), "tag registry: register a second tag");
        CHECK(!RegisterKnownTagIn(dir, L"   "), "tag registry: a blank name is refused");
        CHECK(UnregisterKnownTagIn(dir, L"BUG"), "tag registry: unregister is case-insensitive");
        {
            const auto k = LoadKnownTagsIn(dir);
            CHECK(k.size() == 1 && k[0] == L"perf", "tag registry: the other tag survives an unregister");
        }
        CHECK(UnregisterKnownTagIn(dir, L"bug"), "tag registry: unregistering an absent tag is a no-op success");
        CHECK(UnregisterKnownTagIn(dir, L"perf"), "tag registry: empty the registry");
        CHECK(LoadKnownTagsIn(dir).empty(), "tag registry: an emptied registry reads empty (a valid [] file)");
        CHECK(!RegisterKnownTagIn(L"", L"bug"), "tag registry: an empty state dir is refused");
        CHECK(!UnregisterKnownTagIn(L"", L"bug"), "tag registry: an empty state dir is refused (unregister)");

        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // --- CollectGlobalTags + the registry: a 0-carrier known tag stays listed (count 0, sorts last) ---
    {
        std::unordered_map<std::wstring, std::vector<std::wstring>> tbs{
            { L"s1", { L"bug" } },
        };
        std::unordered_map<std::wstring, int64_t> act{
            { L"s1", 1000 },
        };
        const std::vector<std::wstring> known{ L"Idea", L"BUG" }; // Idea uncarried; BUG carried (casing differs)
        const auto u = CollectGlobalTags(tbs, act, known);
        CHECK(u.size() == 2, "tag registry: an uncarried known tag adds ONE row; a carried known tag never duplicates");
        CHECK(u[0].name == L"bug" && u[0].sessionCount == 1 && u[0].lastActivityUnixMs == 1000, "tag registry: a carried tag keeps its carrier casing/count/activity");
        CHECK(u[1].name == L"Idea" && u[1].sessionCount == 0 && u[1].lastActivityUnixMs == 0, "tag registry: the uncarried known tag lists at count 0 / activity 0 (sorts last), registry casing");
        // The 2-arg overload is unchanged: no registry -> the uncarried tag doesn't exist.
        CHECK(CollectGlobalTags(tbs, act).size() == 1, "tag registry: the 2-arg overload stays purely session-derived");
    }

    // --- CollectGlobalTags: fold-merge + max activity + count + ordering + display casing ---
    {
        std::unordered_map<std::wstring, std::vector<std::wstring>> tagsBySession{
            { L"s1", { L"bug", L"perf" } },
            { L"s2", { L"BUG" } }, // the same tag as s1's "bug", different casing — s2 is more active
            { L"s3", { L"idea" } }, // s3 has NO activity entry -> 0
        };
        std::unordered_map<std::wstring, int64_t> activity{
            { L"s1", 1000 },
            { L"s2", 5000 },
        };
        const auto u = CollectGlobalTags(tagsBySession, activity);
        CHECK(u.size() == 3, "tags: universe fold-merges case variants (3 distinct tags)");
        CHECK(u[0].lastActivityUnixMs == 5000 && FoldTagName(u[0].name) == L"bug", "tags: sorted by max activity desc (bug via s2 first)");
        CHECK(u[0].name == L"BUG", "tags: display casing = the highest-activity carrier's");
        CHECK(u[0].sessionCount == 2, "tags: sessionCount counts every carrier across casings");
        CHECK(u[1].name == L"perf" && u[1].lastActivityUnixMs == 1000, "tags: perf second (activity 1000)");
        CHECK(u[2].name == L"idea" && u[2].lastActivityUnixMs == 0, "tags: a session absent from the activity map stamps 0 (sorts last)");
    }
    {
        // determinism on a full tie: activity equal -> folded-name ASC.
        std::unordered_map<std::wstring, std::vector<std::wstring>> tbs{
            { L"s1", { L"zeta", L"alpha" } },
        };
        const auto u = CollectGlobalTags(tbs, {});
        CHECK(u.size() == 2 && u[0].name == L"alpha" && u[1].name == L"zeta", "tags: activity tie breaks by folded name asc");
    }

    // --- ClampMaxTags + the settings round-trip ---
    CHECK(ClampMaxTags(0) == 20, "tags: cap 0/absent -> the 20 default");
    CHECK(ClampMaxTags(1) == 1, "tags: cap floor is 1");
    CHECK(ClampMaxTags(20) == 20, "tags: the default passes through");
    CHECK(ClampMaxTags(40) == 40, "tags: the ceiling passes through");
    CHECK(ClampMaxTags(41) == 40, "tags: over-ceiling clamps to 40");
    {
        AppSettings s;
        CHECK(s.maxTags == 20, "tags: AppSettings default is 20");
        s.maxTags = 33;
        const auto back = AppSettingsFromJson(ToJson(s));
        CHECK(back.maxTags == 33, "tags: maxTags round-trips through settings.json");
        auto o = json::Value::MkObj();
        o.Set(L"maxTags", json::Value::MkNum(999));
        CHECK(AppSettingsFromJson(o).maxTags == 40, "tags: a hand-edited over-ceiling value self-heals to 40 on load");
        auto z = json::Value::MkObj();
        z.Set(L"maxTags", json::Value::MkNum(0));
        CHECK(AppSettingsFromJson(z).maxTags == 20, "tags: a stored 0 self-heals to the 20 default");
    }

    // --- ClampTooltipTagsOpacity + the settings round-trip (the tooltip tag-chip opacity slider) ---
    CHECK(ClampTooltipTagsOpacity(0.0) == 0.9, "tags: opacity 0/absent -> the 0.9 (90%) default");
    CHECK(ClampTooltipTagsOpacity(-1.0) == 0.9, "tags: a negative opacity -> the 0.9 default");
    CHECK(ClampTooltipTagsOpacity(0.05) == 0.1, "tags: opacity floor is 0.1 (10%)");
    CHECK(ClampTooltipTagsOpacity(0.5) == 0.5, "tags: an in-band opacity passes through");
    CHECK(ClampTooltipTagsOpacity(1.0) == 1.0, "tags: the 1.0 ceiling passes through");
    CHECK(ClampTooltipTagsOpacity(2.0) == 1.0, "tags: over-ceiling opacity clamps to 1.0");
    {
        AppSettings s;
        CHECK(s.tooltipTagsOpacity > 0.899 && s.tooltipTagsOpacity < 0.901, "tags: AppSettings tooltipTagsOpacity default is 0.9");
        s.tooltipTagsOpacity = 0.4;
        const auto back = AppSettingsFromJson(ToJson(s));
        CHECK(back.tooltipTagsOpacity > 0.399 && back.tooltipTagsOpacity < 0.401, "tags: tooltipTagsOpacity round-trips through settings.json");
        auto hi = json::Value::MkObj();
        hi.Set(L"tooltipTagsOpacity", json::Value::MkNum(5.0));
        CHECK(AppSettingsFromJson(hi).tooltipTagsOpacity == 1.0, "tags: a hand-edited over-ceiling opacity self-heals to 1.0 on load");
        auto lo = json::Value::MkObj();
        lo.Set(L"tooltipTagsOpacity", json::Value::MkNum(0.0));
        CHECK(AppSettingsFromJson(lo).tooltipTagsOpacity == 0.9, "tags: a stored 0 opacity self-heals to the 0.9 default");
    }
}

// --- SESSION NOTES (SESSION_NOTES.md §2) -------------------------------------------------------------------------------
// The note is two SessionStore keys (`note` + `noteAtUnixMs`) written as ONE fact. This proves the normalizer's rules (line
// breaks, control characters, the trimmed ends, the cap that never splits a surrogate pair), the store's round trip and
// removal, the epoch rule (it moves on a CHANGE of the text or its stamp, never on a no-op or another key), the whole-
// directory read, and the tolerant reads (a mangled stamp, a stamp left without its note, a bad id).
void TestSessionNotes()
{
    std::wprintf(L"\n[TestSessionNotes]\n");

    // --- NormalizeSessionNote: the stored form ---
    CHECK(NormalizeSessionNote(L"  hello  ") == L"hello", "notes: normalize trims the note's ends");
    CHECK(NormalizeSessionNote(L"a\r\nb\rc\nd") == L"a\nb\nc\nd", "notes: CRLF and a lone CR both become LF");
    CHECK(NormalizeSessionNote(L"\n\n  note\n\n") == L"note", "notes: leading and trailing blank lines are trimmed");
    CHECK(NormalizeSessionNote(L"a\n\nb") == L"a\n\nb", "notes: an inside blank line is kept as typed");
    CHECK(NormalizeSessionNote(L"a\tb") == L"a\tb", "notes: an inside tab is kept");
    CHECK(NormalizeSessionNote(L"a\x1b[31mb\x07\x7f\x85") == L"a[31mb", "notes: C0, DEL and C1 control characters are dropped");
    CHECK(NormalizeSessionNote(L"\x00A0note\x3000") == L"note", "notes: a no-break and an ideographic space trim at the ends");
    CHECK(NormalizeSessionNote(L"   \r\n\t ").empty(), "notes: a whitespace-only note normalizes to no note");
    CHECK(NormalizeSessionNote(L"").empty(), "notes: an empty note stays empty");
    CHECK(kMaxSessionNoteLength == 5000, "notes: a note holds 5,000 characters (the user's request of 2026-11-19: 2k -> 5k)");
    {
        const std::wstring longNote(kMaxSessionNoteLength + 1000, L'x');
        CHECK(NormalizeSessionNote(longNote).size() == kMaxSessionNoteLength, "notes: an over-long note is cut to kMaxSessionNoteLength");
        const std::wstring fits(kMaxSessionNoteLength, L'x');
        CHECK(NormalizeSessionNote(fits).size() == kMaxSessionNoteLength, "notes: a note of exactly kMaxSessionNoteLength is kept whole");
    }
    {
        // cap - 1 letters, then U+1F600 (a surrogate pair at the cap's last code unit and the one after it), then more: a cut at
        // the cap would split the pair, so the high half goes too and the note ends on the last letter.
        std::wstring pair(kMaxSessionNoteLength - 1, L'x');
        pair += L"\xD83D\xDE00";
        pair += L"tail";
        const std::wstring cut = NormalizeSessionNote(pair);
        CHECK(cut.size() == kMaxSessionNoteLength - 1 && cut.back() == L'x', "notes: the cap never splits a surrogate pair");
    }
    {
        // A cut that leaves blanks at the new end trims them: the stored form never ends in whitespace.
        std::wstring spaced(kMaxSessionNoteLength - 2, L'y');
        spaced += L"     zzz";
        const std::wstring cut = NormalizeSessionNote(spaced);
        CHECK(!cut.empty() && cut.back() == L'y', "notes: blanks the cap leaves at the end are trimmed");
    }

    // --- the store (an explicit temp dir, like the tags test) ---
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring store = std::wstring{ tmp } + L"am_notes_" + std::to_wstring(::GetCurrentProcessId());
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ store }, ec);

    const std::wstring a = L"aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa";
    const std::wstring b = L"bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb";
    const std::wstring c = L"cccccccc-cccc-4ccc-8ccc-cccccccccccc";

    {
        const auto none = GetSessionNoteIn(store, a);
        CHECK(none.text.empty() && none.atUnixMs == 0, "notes: a session without a note reads no text and no stamp");
    }
    uint64_t epoch = SessionNotesEpoch();
    CHECK(SetSessionNoteIn(store, a, L"  first note \r\nline 2 ", 1000), "notes: save a note");
    CHECK(SessionNotesEpoch() != epoch, "notes: a saved note moves the notes epoch");
    {
        const auto n = GetSessionNoteIn(store, a);
        CHECK(n.text == L"first note \nline 2" && n.atUnixMs == 1000, "notes: the note reads back normalized, with its stamp");
        const auto rec = LoadSessionStoreIn(store, a);
        CHECK(rec.count(kSessionStoreNoteKey) == 1 && rec.count(kSessionStoreNoteAtKey) == 1 && rec.at(kSessionStoreNoteAtKey) == L"1000", "notes: both keys are on the record");
    }

    epoch = SessionNotesEpoch();
    CHECK(SetSessionNoteIn(store, a, L"first note \nline 2", 1000), "notes: re-saving the same note and stamp succeeds");
    CHECK(SessionNotesEpoch() == epoch, "notes: a no-op save leaves the epoch alone");
    CHECK(SetSessionNoteIn(store, a, L"first note \nline 2", 2000), "notes: re-saving the same text with a new stamp succeeds");
    CHECK(SessionNotesEpoch() != epoch && GetSessionNoteIn(store, a).atUnixMs == 2000, "notes: a new stamp alone moves the epoch (the \"edited\" line follows it)");

    epoch = SessionNotesEpoch();
    CHECK(SetSessionStoreFieldIn(store, a, kSessionStoreTitleKey, L"A title"), "notes: a title coexists on the record");
    CHECK(SessionNotesEpoch() == epoch, "notes: another key's write leaves the notes epoch alone");
    CHECK(GetSessionNoteIn(store, a).text == L"first note \nline 2", "notes: the title write left the note intact");

    CHECK(SetSessionNoteIn(store, b, L"note b", 3000) && SetSessionStoreFieldIn(store, c, kSessionStoreTitleKey, L"no note here"), "notes: a second noted session and an un-noted one");
    {
        const auto all = LoadAllSessionNotesIn(store);
        CHECK(all.size() == 2 && all.count(a) == 1 && all.count(b) == 1, "notes: LoadAll lists exactly the noted sessions");
        CHECK(all.count(b) == 1 && all.at(b).text == L"note b" && all.at(b).atUnixMs == 3000, "notes: LoadAll carries each note's text and stamp");
    }

    // Tolerant reads: a mangled stamp reads 0 (the text stays), and a stamp left without its note reads as no note.
    CHECK(SetSessionStoreFieldIn(store, b, kSessionStoreNoteAtKey, L"12ab"), "notes: stage a mangled stamp");
    {
        const auto n = GetSessionNoteIn(store, b);
        CHECK(n.text == L"note b" && n.atUnixMs == 0, "notes: a mangled stamp reads 0 and keeps the text");
    }
    CHECK(SetSessionStoreFieldIn(store, b, kSessionStoreNoteKey, L"") && SetSessionStoreFieldIn(store, b, kSessionStoreNoteAtKey, L"5000"), "notes: stage a stamp without its note");
    {
        const auto n = GetSessionNoteIn(store, b);
        CHECK(n.text.empty() && n.atUnixMs == 0, "notes: a stamp without its note reads as no note");
    }

    // Removal: a blank save removes BOTH keys and moves the epoch once; a second removal is a no-op.
    epoch = SessionNotesEpoch();
    CHECK(SetSessionNoteIn(store, a, L"  \n ", 9000), "notes: a blank save succeeds");
    {
        const auto rec = LoadSessionStoreIn(store, a);
        CHECK(rec.count(kSessionStoreNoteKey) == 0 && rec.count(kSessionStoreNoteAtKey) == 0, "notes: a blank save removes both keys");
        CHECK(rec.count(kSessionStoreTitleKey) == 1, "notes: the removal keeps the record's other keys");
    }
    CHECK(SessionNotesEpoch() != epoch, "notes: the removal moves the epoch");
    epoch = SessionNotesEpoch();
    CHECK(SetSessionNoteIn(store, a, L"", 9000), "notes: removing an absent note succeeds");
    CHECK(SessionNotesEpoch() == epoch, "notes: removing an absent note is a no-op for the epoch");

    // A note saved without a stamp (atUnixMs <= 0) stores the text alone.
    CHECK(SetSessionNoteIn(store, c, L"unstamped", 0), "notes: save a note without a stamp");
    {
        const auto rec = LoadSessionStoreIn(store, c);
        CHECK(rec.count(kSessionStoreNoteKey) == 1 && rec.count(kSessionStoreNoteAtKey) == 0, "notes: no stamp key is written for a stamp of 0");
        CHECK(GetSessionNoteIn(store, c).atUnixMs == 0, "notes: an unstamped note reads stamp 0");
    }

    // A malformed id never writes outside the store (ValidSid), and an empty store dir reads nothing.
    CHECK(!SetSessionNoteIn(store, L"..\\escape", L"x", 1), "notes: an id that is not a safe file stem is refused");
    CHECK(GetSessionNoteIn(L"", a).text.empty() && LoadAllSessionNotesIn(L"").empty(), "notes: an empty store dir reads no note");

    // --- SESSION_NOTES.md §5: a FORK starts with its source's note under "a fork of <source8>" (the user's request of 2026-11-19) ---
    const std::wstring src = L"ab12cd34-1111-4111-8111-111111111111";
    const std::wstring fork1 = L"cd34ef56-2222-4222-8222-222222222222";
    const std::wstring fork2 = L"ef56ab12-3333-4333-8333-333333333333";
    const std::wstring plain = L"0a0b0c0d-4444-4444-8444-444444444444";
    const std::wstring unnoted = L"1a1b1c1d-5555-4555-8555-555555555555";
    CHECK(ForkedSessionNote(L"keep the flags", src) == L"a fork of ab12cd34\nkeep the flags", "fork note: the source's note under 'a fork of <first 8 of its id>'");
    CHECK(ForkedSessionNote(L"", src).empty() && ForkedSessionNote(L" \r\n\t ", src).empty(), "fork note: a source with no (or a blank) note gives no note");
    CHECK(ForkedSessionNote(L"a fork of ab12cd34\nkeep", fork1) == L"a fork of cd34ef56\na fork of ab12cd34\nkeep",
          "fork note: a fork of a fork gets a line per generation, the newest on top");
    CHECK(ForkedSessionNote(L"x", L"abc") == L"a fork of abc\nx", "fork note: an id shorter than 8 characters is named whole");
    {
        const std::wstring atCap = ForkedSessionNote(std::wstring(kMaxSessionNoteLength, L'n'), src);
        CHECK(atCap.size() == kMaxSessionNoteLength && atCap.rfind(L"a fork of ab12cd34\n", 0) == 0, "fork note: a note at the cap keeps the line and loses its tail");
    }
    CHECK(SetSessionNoteIn(store, src, L"keep the flags", 5000), "fork note: the source's note is saved");
    CHECK(CarryNoteIntoForkIn(store, src, fork1, 7000), "fork note: a new fork takes the note");
    {
        const auto n = GetSessionNoteIn(store, fork1);
        CHECK(n.text == L"a fork of ab12cd34\nkeep the flags" && n.atUnixMs == 7000, "fork note: the fork's note is the prefixed copy, stamped at the fork");
        CHECK(GetSessionNoteIn(store, src).text == L"keep the flags", "fork note: the source keeps its note as it was");
    }
    CHECK(!CarryNoteIntoForkIn(store, src, fork1, 8000) && GetSessionNoteIn(store, fork1).atUnixMs == 7000,
          "fork note: a second carry keeps the carried note (idempotent, in either order)");
    CHECK(CarryNoteIntoForkIn(store, fork1, fork2, 9000) && GetSessionNoteIn(store, fork2).text == L"a fork of cd34ef56\na fork of ab12cd34\nkeep the flags",
          "fork note: a fork of the fork stacks a line");
    CHECK(SetSessionNoteIn(store, plain, L"keep the flags", 5000), "fork note: a plain copy (a /branch tab's carry before the branch was known)");
    CHECK(CarryNoteIntoForkIn(store, src, plain, 9500) && GetSessionNoteIn(store, plain).text == L"a fork of ab12cd34\nkeep the flags",
          "fork note: the plain copy of the source's note becomes the fork's note");
    CHECK(SetSessionNoteIn(store, plain, L"my own words", 9600) && !CarryNoteIntoForkIn(store, src, plain, 9700) && GetSessionNoteIn(store, plain).text == L"my own words",
          "fork note: a note written on the fork itself is kept");
    CHECK(!CarryNoteIntoForkIn(store, unnoted, fork2, 9800) && !CarryNoteIntoForkIn(store, src, src, 9800) && !CarryNoteIntoForkIn(store, L"", fork2, 9800) &&
              !CarryNoteIntoForkIn(L"", src, fork2, 9800),
          "fork note: nothing for an un-noted source, the same id, an empty id or an empty store");

    std::filesystem::remove_all(std::filesystem::path{ store }, ec);
}

// --- SessionStore SCAN CACHE (tags perf, 2026-10-10) --------------------------------------------
// The whole-directory reads (LoadAllSessionStoreFieldIn and the typed wrappers over it) used to open
// and parse EVERY record file on every call: ~85 ms per call on the release profile's 2,181 records
// (the user reported more than 5 s for the first call of a run), on the UI thread each time the Tags
// panel opened or a tag was toggled. They now list the directory once and take each record from the in-process cache when the
// listing's (size, mtime) equals the cached stamp.
// This test proves the COST promises by counting file opens (SessionStoreRecordFileReads), not by
// timing: the first read of a directory opens each record once; a repeated read opens none; one
// changed record costs one open. It proves the CORRECTNESS around them too: an external change, add
// or delete is seen; a read-modify-write never writes a stale cached copy back; the warm flag; and
// readers on several threads beside a writer.
// External writes go through MakeJsonl with EXPLICIT modification times, so no check depends on the
// file system's timestamp granularity.

// The write-order guard check's shared state: the parse hook is a plain function pointer (the store's
// test seam takes no closure), so what it writes, and where, lives here. Set and cleared by
// TestSessionStoreScanCache around the one read that uses it.
static std::wstring s_scanGuardStore; // the store directory of the staged record
static std::wstring s_scanGuardSid; // its session id
static bool s_scanGuardRan = false; // the hook has done its one write

void TestSessionStoreScanCache()
{
    std::wprintf(L"\n[TestSessionStoreScanCache]\n");

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring root = std::wstring{ tmp } + L"am_scancache_" + std::to_wstring(::GetCurrentProcessId());
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ root }, ec);

    // A session id for record number i (a GUID-shaped stem, as the real store holds).
    const auto sidOf = [](int i) {
        wchar_t b[40]{};
        ::swprintf(b, 40, L"%08x-0000-4000-8000-000000000000", static_cast<unsigned>(i));
        return std::wstring{ b };
    };
    // A record file's bytes in the store's own format (a JSON object of string members). Every value
    // used here is ASCII, so narrowing the dump gives valid UTF-8.
    const auto recordBytes = [](const std::vector<std::pair<std::wstring, std::wstring>>& fields) {
        auto o = json::Value::MkObj();
        for (const auto& [k, v] : fields)
        {
            o.Set(k, json::Value::MkStr(v));
        }
        const std::wstring dumped = json::Dump(o);
        return std::string(dumped.begin(), dumped.end());
    };

    // --- a directory that does not exist: nothing to read, and it then counts as warm ---
    {
        const std::wstring missing = root + L"\\missing";
        CHECK(!SessionStoreScanIsWarmIn(missing), "scan cache: a directory is not warm before its first whole read");
        CHECK(!SessionStoreScanIsWarmIn(L""), "scan cache: an empty directory name is never warm");
        CHECK(WarmSessionStoreIn(L"") == 0, "scan cache: warming an empty directory name does nothing");
        CHECK(LoadAllSessionTagsIn(missing).empty(), "scan cache: a missing directory reads as no tags");
        CHECK(SessionStoreScanIsWarmIn(missing), "scan cache: a missing directory counts as warm after one read (nothing in it to open)");
    }

    // --- 40 records written BEHIND the store's back (another run's files): cold -> warm ---
    const std::wstring store = root + L"\\store";
    std::filesystem::create_directories(std::filesystem::path{ store }, ec);
    constexpr int kRecords = 40;
    const std::wstring tagged1 = sidOf(3);
    const std::wstring tagged2 = sidOf(17);
    for (int i = 0; i < kRecords; ++i)
    {
        std::vector<std::pair<std::wstring, std::wstring>> fields;
        wchar_t title[16]{};
        ::swprintf(title, 16, L"T%02d", i);
        fields.emplace_back(L"title", title);
        if (i == 3)
        {
            fields.emplace_back(kSessionStoreTagsKey, EncodeTagList({ L"bug", L"perf" }));
        }
        if (i == 17)
        {
            fields.emplace_back(kSessionStoreTagsKey, EncodeTagList({ L"Bug" }));
            fields.emplace_back(kSessionStoreFavoriteKey, L"1");
        }
        MakeJsonl(store + L"\\" + sidOf(i) + L".json", recordBytes(fields), 1'000'000 + i, 1'000'000 + i);
    }
    // Entries the listing must skip, as the old per-file scan did: a non-record file, a record-looking
    // name in the wrong case, and a DIRECTORY whose name ends in ".json".
    MakeJsonl(store + L"\\notes.txt", "not a record", 1'000'000, 1'000'000);
    MakeJsonl(store + L"\\" + sidOf(900) + L".JSON", recordBytes({ { L"title", L"upper-case extension" } }), 1'000'000, 1'000'000);
    std::filesystem::create_directories(std::filesystem::path{ store + L"\\" + sidOf(901) + L".json" }, ec);

    CHECK(!SessionStoreScanIsWarmIn(store), "scan cache: a directory with unread records is not warm");
    {
        const uint64_t before = SessionStoreRecordFileReads();
        CHECK(WarmSessionStoreIn(store) == kRecords, "scan cache: the warm-up visits every record file (and only record files)");
        CHECK(SessionStoreRecordFileReads() - before == kRecords, "scan cache: the FIRST read of a directory opens each record exactly once");
        CHECK(SessionStoreScanIsWarmIn(store), "scan cache: the directory is warm after the pass");
    }
    {
        const uint64_t before = SessionStoreRecordFileReads();
        const uint64_t statsBefore = SessionStoreRecordFileStats();
        const auto tags = LoadAllSessionTagsIn(store);
        CHECK(tags.size() == 2 && tags.count(tagged1) == 1 && tags.count(tagged2) == 1, "scan cache: LoadAll tags finds the two tagged records");
        CHECK(tags.count(tagged1) == 1 && tags.at(tagged1).size() == 2 && tags.at(tagged1)[0] == L"bug" && tags.at(tagged1)[1] == L"perf",
              "scan cache: a record served from the cache carries its real tag list");
        const auto titles = LoadAllSessionStoreFieldIn(store, kSessionStoreTitleKey);
        CHECK(titles.size() == kRecords && titles.count(sidOf(0)) == 1 && titles.at(sidOf(0)) == L"T00" && titles.at(sidOf(39)) == L"T39",
              "scan cache: LoadAll titles returns every record (the skipped entries are not records)");
        const auto favorites = LoadAllSessionStoreFieldIn(store, kSessionStoreFavoriteKey);
        CHECK(favorites.size() == 1 && favorites.count(tagged2) == 1, "scan cache: LoadAll favorites returns the one starred record");
        CHECK(SessionStoreRecordFileReads() == before, "scan cache: three whole-directory reads of a WARM directory open NO file (the old scan opened 120)");
        CHECK(SessionStoreRecordFileStats() == statsBefore,
              "scan cache: and they stat NO record either - the fast path trusts the directory listing's stamp (the listing and the per-file stat report one stamp)");
    }
    {
        // The per-session reads use the same cache, so they agree with the whole-directory read and cost
        // no open either: one stat each, the cache's validation.
        const uint64_t before = SessionStoreRecordFileReads();
        const uint64_t statsBefore = SessionStoreRecordFileStats();
        const auto t = GetSessionTagsIn(store, tagged1);
        CHECK(t.size() == 2 && t[0] == L"bug" && t[1] == L"perf", "scan cache: the per-session read agrees with the whole-directory read");
        CHECK(GetSessionStoreFieldIn(store, sidOf(5), kSessionStoreTitleKey) == L"T05", "scan cache: a single field comes out of the cached record");
        CHECK(GetSessionStoreFieldIn(store, sidOf(5), kSessionStoreTagsKey).empty(), "scan cache: a key the record does not hold reads empty");
        CHECK(SessionStoreRecordFileReads() == before, "scan cache: per-session reads of a warmed directory open no file");
        CHECK(SessionStoreRecordFileStats() - statsBefore == 3, "scan cache: a per-session read costs exactly one stat (three reads, three stats)");
    }

    // --- an EXTERNAL change of one record: same size, a later modification time ---
    {
        MakeJsonl(store + L"\\" + sidOf(5) + L".json", recordBytes({ { L"title", L"X05" } }), 2'000'000, 2'000'000);
        const uint64_t before = SessionStoreRecordFileReads();
        const auto titles = LoadAllSessionStoreFieldIn(store, kSessionStoreTitleKey);
        CHECK(titles.size() == kRecords && titles.at(sidOf(5)) == L"X05", "scan cache: a record changed by another writer is re-read (the stamp moved)");
        CHECK(SessionStoreRecordFileReads() - before == 1, "scan cache: ONE changed record costs ONE file open");
        CHECK(GetSessionStoreFieldIn(store, sidOf(5), kSessionStoreTitleKey) == L"X05", "scan cache: the per-session read sees the change too");
    }
    // --- an EXTERNAL delete and an EXTERNAL add ---
    {
        ::DeleteFileW((store + L"\\" + sidOf(6) + L".json").c_str());
        MakeJsonl(store + L"\\" + sidOf(40) + L".json", recordBytes({ { L"title", L"T40" }, { kSessionStoreTagsKey, EncodeTagList({ L"new" }) } }), 3'000'000, 3'000'000);
        const uint64_t before = SessionStoreRecordFileReads();
        const auto titles = LoadAllSessionStoreFieldIn(store, kSessionStoreTitleKey);
        CHECK(titles.size() == kRecords && titles.count(sidOf(6)) == 0 && titles.count(sidOf(40)) == 1,
              "scan cache: a deleted record is no longer listed and an added one is");
        CHECK(SessionStoreRecordFileReads() - before == 1, "scan cache: only the ADDED record is opened (a delete costs nothing)");
        const auto tags = LoadAllSessionTagsIn(store);
        CHECK(tags.size() == 3 && tags.count(sidOf(40)) == 1, "scan cache: the added record's tags join the universe");
        CHECK(GetSessionStoreFieldIn(store, sidOf(6), kSessionStoreTitleKey).empty(), "scan cache: the deleted record reads empty per session too");
    }

    // --- a write by THIS process is written through: no re-read, even inside one timestamp tick ---
    {
        CHECK(AddSessionTagIn(store, sidOf(7), L"hot"), "scan cache: fixture tag add through the store");
        const uint64_t before = SessionStoreRecordFileReads();
        const uint64_t statsBefore = SessionStoreRecordFileStats();
        const auto tags = LoadAllSessionTagsIn(store);
        CHECK(tags.count(sidOf(7)) == 1 && tags.at(sidOf(7)).size() == 1 && tags.at(sidOf(7))[0] == L"hot",
              "scan cache: a tag added through the store shows in the next whole-directory read");
        CHECK(SessionStoreRecordFileReads() == before && SessionStoreRecordFileStats() == statsBefore,
              "scan cache: the store's own write is cached write-through, so the next whole-directory read opens and stats no file (the stamp stored after the write is the one the listing reports)");
        CHECK(RemoveSessionTagIn(store, sidOf(7), L"HOT"), "scan cache: fixture tag remove through the store");
        CHECK(LoadAllSessionTagsIn(store).count(sidOf(7)) == 0, "scan cache: the removed tag is gone from the next whole-directory read");
        // Removing a record's LAST key deletes its file; the whole-directory read must drop it.
        CHECK(SetSessionStoreFieldIn(store, sidOf(8), kSessionStoreTitleKey, L""), "scan cache: fixture removal of a record's only key");
        CHECK(LoadAllSessionStoreFieldIn(store, kSessionStoreTitleKey).count(sidOf(8)) == 0, "scan cache: a record the store deleted is no longer listed");
    }

    // --- a read-modify-write never writes a STALE cached copy back ---
    // The cache validates by (size, mtime), so a change that keeps both is invisible to a READ until
    // the stamp moves. A WRITE must not inherit that: it reads the file itself. Staged here by rewriting
    // a file with equal-length content and the very same modification time behind the cache.
    {
        const std::wstring sid = sidOf(9);
        const std::wstring path = store + L"\\" + sid + L".json";
        MakeJsonl(path, recordBytes({ { L"title", L"AAA" } }), 4'000'000, 4'000'000);
        CHECK(GetSessionStoreFieldIn(store, sid, kSessionStoreTitleKey) == L"AAA", "scan cache: fixture record cached");
        MakeJsonl(path, recordBytes({ { L"title", L"BBB" } }), 4'000'000, 4'000'000); // same size, same time
        CHECK(SetSessionStoreFieldIn(store, sid, L"note", L"n"), "scan cache: a second key written through the store");
        CHECK(GetSessionStoreFieldIn(store, sid, kSessionStoreTitleKey) == L"BBB",
              "scan cache: the record store's read-modify-write read the FILE, not the stale cache (the other writer's title survives)");
    }
    {
        const std::wstring dir = root + L"\\colors";
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        const std::wstring path = dir + L"\\tag-colors.json";
        MakeJsonl(path, "{\"bug\":\"#FF111111\"}", 5'000'000, 5'000'000);
        CHECK(GetTagColorIn(dir, L"bug") == L"#FF111111", "tag files cache: fixture colors cached");
        CHECK(GetTagColorIn(dir, L"BUG") == L"#FF111111", "tag files cache: a second read is served (same stamp)");
        MakeJsonl(path, "{\"bug\":\"#FF222222\"}", 5'000'000, 5'000'000); // same size, same time: invisible to a read
        CHECK(SetTagColorIn(dir, L"perf", L"#FF333333"), "tag files cache: another tag's color written through the store");
        const auto all = LoadAllTagColorsIn(dir);
        CHECK(all.size() == 2 && all.count(L"bug") == 1 && all.at(L"bug") == L"#FF222222" && all.at(L"perf") == L"#FF333333",
              "tag files cache: SetTagColorIn's read-modify-write read the FILE, not the stale cache (the other writer's color survives)");
        // An external rewrite whose stamp moves is seen by the next read.
        MakeJsonl(path, "{\"bug\":\"#FF444444\",\"idea\":\"#FF555555\"}", 6'000'000, 6'000'000);
        const auto later = LoadAllTagColorsIn(dir);
        CHECK(later.size() == 2 && later.count(L"idea") == 1 && later.at(L"bug") == L"#FF444444", "tag files cache: an external rewrite is seen once the stamp moves");
        ::DeleteFileW(path.c_str());
        CHECK(LoadAllTagColorsIn(dir).empty(), "tag files cache: a deleted colors file reads empty (every tag back on its hash color)");
    }
    {
        const std::wstring dir = root + L"\\registry";
        std::filesystem::create_directories(std::filesystem::path{ dir }, ec);
        const std::wstring path = dir + L"\\tags.json";
        MakeJsonl(path, "[\"Alpha\"]", 7'000'000, 7'000'000);
        CHECK(LoadKnownTagsIn(dir).size() == 1 && LoadKnownTagsIn(dir)[0] == L"Alpha", "tag files cache: fixture registry cached");
        MakeJsonl(path, "[\"Gamma\"]", 7'000'000, 7'000'000); // same size, same time: invisible to a read
        CHECK(RegisterKnownTagIn(dir, L"Beta"), "tag files cache: a tag registered through the store");
        {
            const auto k = LoadKnownTagsIn(dir);
            CHECK(k.size() == 2 && k[0] == L"Gamma" && k[1] == L"Beta",
                  "tag files cache: RegisterKnownTagIn's read-modify-write read the FILE, not the stale cache (the other writer's tag survives)");
        }
        MakeJsonl(path, "[\"Gamma\",\"Beta\",\"Zeta\"]", 8'000'000, 8'000'000);
        CHECK(LoadKnownTagsIn(dir).size() == 3, "tag files cache: an external rewrite of the registry is seen once the stamp moves");
        CHECK(UnregisterKnownTagIn(dir, L"gamma"), "tag files cache: unregister through the store");
        {
            const auto k = LoadKnownTagsIn(dir);
            CHECK(k.size() == 2 && k[0] == L"Beta" && k[1] == L"Zeta", "tag files cache: the unregister is written through (the next read answers with it)");
        }
        ::DeleteFileW(path.c_str());
        CHECK(LoadKnownTagsIn(dir).empty(), "tag files cache: a deleted registry reads empty");
    }

    // --- the WRITE-ORDER GUARD, staged through the store's test seam ---
    // A reader misses the cache and parses the OLD file. Before it stores what it parsed, this process
    // writes the record (the hook below). The reader must not put the old content back over that write.
    // To make a lapse visible, the new file is given the OLD file's stamp: the new title has the old
    // one's length, and the modification time is set back. That is the one case in which the stat
    // validation cannot tell the files apart, so a stale entry would be served until the file changed
    // again. (With different stamps the next read would heal it, and the lapse would go unseen.)
    {
        s_scanGuardStore = store;
        s_scanGuardSid = sidOf(10);
        s_scanGuardRan = false;
        constexpr int64_t kOldTimeMs = 9'000'000;
        const std::wstring path = store + L"\\" + s_scanGuardSid + L".json";
        MakeJsonl(path, recordBytes({ { L"title", L"OLD" } }), kOldTimeMs, kOldTimeMs); // a new stamp: the next read misses
        SetSessionStoreParseHookForTests([]() {
            if (s_scanGuardRan)
            {
                return; // only the first miss is staged; the hook's own write parses without the cache
            }
            s_scanGuardRan = true;
            // This process's own write, landing in the middle of the read.
            SetSessionStoreFieldIn(s_scanGuardStore, s_scanGuardSid, kSessionStoreTitleKey, L"NEW");
            // Give the new file the old file's modification time (its size is equal already).
            const std::wstring p = s_scanGuardStore + L"\\" + s_scanGuardSid + L".json";
            const HANDLE h = ::CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                const FILETIME m = UnixMsToFileTime(9'000'000);
                ::SetFileTime(h, nullptr, nullptr, &m);
                ::CloseHandle(h);
            }
        });
        const std::wstring during = GetSessionStoreFieldIn(store, s_scanGuardSid, kSessionStoreTitleKey);
        SetSessionStoreParseHookForTests(nullptr); // process-wide: never leave it set
        CHECK(s_scanGuardRan, "scan cache: fixture - the staged read missed the cache and the hook wrote the record");
        CHECK(during == L"NEW", "scan cache: a read that overlapped a write of this process answers with the WRITTEN record, not the older file it parsed");
        CHECK(GetSessionStoreFieldIn(store, s_scanGuardSid, kSessionStoreTitleKey) == L"NEW",
              "scan cache: the write-order guard - the older parse was not stored over the write, so the next read is right even under an equal stamp");
        const auto titles = LoadAllSessionStoreFieldIn(store, kSessionStoreTitleKey);
        CHECK(titles.count(s_scanGuardSid) == 1 && titles.at(s_scanGuardSid) == L"NEW", "scan cache: and the whole-directory read agrees");
        s_scanGuardStore.clear();
        s_scanGuardSid.clear();
    }

    // --- readers on several threads beside a writer: no deadlock, no torn result ---
    // The visitors run under the cache lock; a visitor that called back into the store would hang here.
    {
        std::atomic<bool> stop{ false };
        std::atomic<int> badReads{ 0 };
        std::vector<std::thread> readers;
        for (int t = 0; t < 4; ++t)
        {
            readers.emplace_back([&]() {
                while (!stop.load(std::memory_order_relaxed))
                {
                    const auto tags = LoadAllSessionTagsIn(store);
                    // tagged1 is never touched by the writer below: every read must hold it, whole.
                    const auto it = tags.find(tagged1);
                    if (it == tags.end() || it->second.size() != 2)
                    {
                        badReads.fetch_add(1, std::memory_order_relaxed);
                    }
                    (void)GetSessionTagsIn(store, tagged2);
                    (void)WarmSessionStoreIn(store);
                }
            });
        }
        const std::wstring churn = sidOf(20);
        for (int i = 0; i < 60; ++i)
        {
            AddSessionTagIn(store, churn, L"churn");
            RemoveSessionTagIn(store, churn, L"churn");
        }
        CHECK(AddSessionTagIn(store, churn, L"final"), "scan cache: fixture final tag while readers run");
        stop.store(true, std::memory_order_relaxed);
        for (auto& r : readers)
        {
            r.join();
        }
        CHECK(badReads.load() == 0, "scan cache: concurrent whole-directory reads never returned a torn or missing record");
        const auto tags = LoadAllSessionTagsIn(store);
        CHECK(tags.count(churn) == 1 && tags.at(churn).size() == 1 && tags.at(churn)[0] == L"final",
              "scan cache: after the writer stops, the whole-directory read holds its last write");
        CHECK(GetSessionTagsIn(store, churn) == tags.at(churn), "scan cache: and the per-session read agrees");
    }

    std::filesystem::remove_all(std::filesystem::path{ root }, ec);
}

// --- StripSummaryTableRules: COLLAPSE a one-line message's embedded tables (drop rules + de-frame) ---
// When a summary message is flattened to one line (wrap-off panel / the always-one-line Sessions
// detail), an embedded table is pure noise. The collapser (1) DROPS box-drawing "├──┼──┤" / markdown
// "|---|---|" rule rows, and (2) DE-FRAMES data rows: "│ Name │ Age │" -> "Name · Age" (strip the
// │/| bars + padding, rejoin cells with " · " = U+00B7, drop empty cells). Box-drawing chars + the dot
// are written as \x escapes / a built separator so the test is source-encoding independent.

// --- ExtractPathsFromText (tab color modes): absolute-path mining from shell command strings ---
// Quoted paths consume freely to the closing quote (spaces anywhere, leaf included — the shell
// itself demands the quotes for such a command to work, so the quotes are the ground truth).
// Unquoted paths accept ONE interior space only in a NON-LEAF segment (a later separator confirms
// it), so prose after a path is never swallowed. Prose punctuation terminates; unbalanced closers
// and sentence dots trim; drive/UNC roots alone carry no signal; matches dedupe case-insensitively.
void TestExtractPathsFromText()
{
    std::wprintf(L"[extract paths from text]\n");
    const auto one = [](std::wstring_view text) -> std::wstring {
        const auto v = ExtractPathsFromText(text, 8);
        return v.size() == 1 ? v[0] : (v.empty() ? std::wstring{ L"<none>" } : std::wstring{ L"<many:" } + std::to_wstring(v.size()) + L">");
    };

    // Plain absolute path in a command.
    CHECK(one(L"cat K:\\repo\\src\\main.cs") == L"K:\\repo\\src\\main.cs", "plain drive path extracted");
    // Prose after the path is NOT swallowed (the space rule: no later separator => stop at the space).
    CHECK(one(L"cat K:\\repo\\src\\x.txt and then commit") == L"K:\\repo\\src\\x.txt", "prose after a path not swallowed");
    // ONE interior space in a FOLDER name — confirmed by the later separator.
    CHECK(one(L"dir C:\\Program Files\\App\\x.exe") == L"C:\\Program Files\\App\\x.exe", "one space inside a folder name (unquoted) kept");
    // An unquoted leaf-with-space truncates AT the space — the parent (what the inference votes with) stays exact.
    CHECK(one(L"type K:\\repo\\my file.txt") == L"K:\\repo\\my", "unquoted leaf space truncates (parent exact)");
    // Quoted: spaces free-form, leaf included.
    CHECK(one(L"cd \"K:\\My Projects\\some repo\"") == L"K:\\My Projects\\some repo", "quoted path with spaces (incl. leaf) kept whole");
    // Quoted "(x86)" — two spaces in one folder name + a balanced paren pair survive.
    CHECK(one(L"run \"C:\\Program Files (x86)\\App\\tool.exe\"") == L"C:\\Program Files (x86)\\App\\tool.exe", "quoted Program Files (x86) kept whole");
    // A later colon is a line ref / prose, never part of the path.
    CHECK(one(L"see K:\\a\\f.cs:123") == L"K:\\a\\f.cs", "file.cs:123 line ref stops at the colon");
    // Prose punctuation terminates; sentence dot + unbalanced closer trim.
    CHECK(one(L"K:\\a\\b, then more") == L"K:\\a\\b", "comma terminates");
    CHECK(one(L"(in K:\\repo\\src)") == L"K:\\repo\\src", "unbalanced trailing ) trimmed");
    CHECK(one(L"open K:\\repo\\src.") == L"K:\\repo\\src", "sentence dot trimmed");
    // Shell operators terminate.
    CHECK(one(L"cd K:\\a\\b&&echo hi") == L"K:\\a\\b", "&& terminates");
    // A glob tail stops at the wildcard; the dir prefix (trailing sep trimmed) is still the signal.
    CHECK(one(L"del K:\\repo\\*.tmp") == L"K:\\repo", "wildcard stops; dir prefix kept");
    // UNC: a child segment is required below the share root.
    CHECK(one(L"copy \\\\nas\\share\\proj\\a.bin") == L"\\\\nas\\share\\proj\\a.bin", "UNC path extracted");
    CHECK(ExtractPathsFromText(L"ping \\\\nas\\share", 8).empty(), "a bare UNC share root carries no signal");
    // Forward slashes tolerated; the original spelling is returned.
    CHECK(one(L"gcc K:/source/x/file.h") == L"K:/source/x/file.h", "forward-slash spelling preserved");
    // Word boundary: a drive spec mid-token never matches.
    CHECK(ExtractPathsFromText(L"ABCK:\\x\\y", 8).empty(), "no match mid-word (ABCK:)");
    // Bare roots carry no signal.
    CHECK(ExtractPathsFromText(L"K:\\ alone", 8).empty(), "a bare drive root is not a path");
    // Case/separator-insensitive dedupe; first spelling wins; the cap is honored.
    {
        const auto v = ExtractPathsFromText(L"K:\\a\\b K:/a/b k:\\A\\B", 8);
        CHECK(v.size() == 1 && v[0] == L"K:\\a\\b", "case/slash variants dedupe to the first spelling");
        const auto capped = ExtractPathsFromText(L"K:\\a\\1 K:\\a\\2 K:\\a\\3", 2);
        CHECK(capped.size() == 2, "maxPaths cap honored");
    }
    // Two paths in one command line.
    {
        const auto v = ExtractPathsFromText(L"copy K:\\src\\a.txt C:\\dst\\b.txt", 8);
        CHECK(v.size() == 2 && v[0] == L"K:\\src\\a.txt" && v[1] == L"C:\\dst\\b.txt", "two paths in one command both extracted");
    }

    // The ClassifyTranscriptLine wiring: a Bash tool_use `command` feeds toolPaths. The canned line
    // is built via json::Value + Dump so the JSON escaping is exact, never hand-rolled.
    {
        auto input = json::Value::MkObj();
        input.Set(L"command", json::Value::MkStr(L"cd \"K:\\My Projects\\repo\" && type K:\\repo\\src\\main.cs"));
        auto tu = json::Value::MkObj();
        tu.Set(L"type", json::Value::MkStr(L"tool_use"));
        tu.Set(L"name", json::Value::MkStr(L"Bash"));
        tu.Set(L"input", std::move(input));
        auto contentArr = json::Value::MkArr();
        contentArr.Push(std::move(tu));
        auto msg = json::Value::MkObj();
        msg.Set(L"content", std::move(contentArr));
        auto root = json::Value::MkObj();
        root.Set(L"type", json::Value::MkStr(L"assistant"));
        root.Set(L"message", std::move(msg));
        const auto facts = ClassifyTranscriptLine(json::Dump(root));
        bool foundQuoted = false;
        bool foundPlain = false;
        for (const auto& p : facts.toolPaths)
        {
            foundQuoted = foundQuoted || p == L"K:\\My Projects\\repo";
            foundPlain = foundPlain || p == L"K:\\repo\\src\\main.cs";
        }
        CHECK(foundQuoted && foundPlain, "Bash command paths mined into toolPaths (quoted + plain)");
    }
}

// --- InferWorkingDirectory (tab color modes): the pure inferred-workdir picker ---
// RANKED BY OCCURRENCE: every tool-touched path votes for its ancestor DIRECTORY chain (leaf
// excluded) and belongs to one disjoint WORK CLUSTER (its git root via the injected resolver,
// else its top-level dir); clusters are ranked by vote count — the STRICT top wins (plurality;
// a tied top => the fallback cwd). A git cluster answers its repo root AS-IS; a non-git cluster
// answers by LOCAL-MAJORITY DESCENT (a child takes the pick from its base only while it holds
// >50% of the base's own paths — the base-vs-path priority). Keeps a stray one-off read from
// dragging the pick to the drive root the way a plain longest-common-prefix would. Roots never
// win; no usable paths => the fallback (launch cwd).
void TestInferWorkingDirectory()
{
    std::wprintf(L"[infer working directory]\n");
    const std::wstring cwd = L"K:\\fallback";

    // Empty / unusable inputs -> the fallback.
    CHECK(InferWorkingDirectory({}, cwd) == cwd, "no paths -> fallback cwd");
    CHECK(InferWorkingDirectory({ L"" }, cwd) == cwd, "empty path -> fallback cwd");
    CHECK(InferWorkingDirectory({ L"src\\a\\f.cs", L"src\\b\\g.cs" }, cwd) == cwd, "relative paths never vote -> fallback");
    CHECK(InferWorkingDirectory({ L"K:\\rootfile.txt" }, cwd) == cwd, "a drive-root file has no candidate dir -> fallback");

    // One file: its parent chain is 100% — the deepest ancestor (its immediate parent) wins.
    CHECK(InferWorkingDirectory({ L"K:\\repo\\src\\f.cs" }, cwd) == L"K:\\repo\\src", "single file -> its parent dir");

    // All files under one subtree: the deepest FULLY-shared dir wins (not the shallower repo root).
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\src\\app\\a.cs",
            L"K:\\repo\\src\\app\\b.cs",
            L"K:\\repo\\src\\app\\sub\\c.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\src\\app", "deepest majority dir wins (sub only holds 1/3)");
    }

    // Stray-path robustness: a minority of out-of-repo reads must NOT drag the pick toward the
    // root (the longest-common-prefix failure mode) — the repo subtree keeps its strict majority.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\src\\a.cs",
            L"K:\\repo\\src\\b.cs",
            L"K:\\repo\\src\\c.cs",
            L"C:\\Users\\me\\.claude\\CLAUDE.md", // the classic stray read
            L"C:\\Windows\\Temp\\t.tmp",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\src", "stray minority reads don't drag the pick off the majority subtree");
    }

    // Majority ranking across sibling subtrees: neither sibling has >50%, their shared parent does.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\src\\area1\\a.cs",
            L"K:\\repo\\src\\area1\\b.cs",
            L"K:\\repo\\src\\area2\\c.cs",
            L"K:\\repo\\src\\area2\\d.cs",
            L"K:\\repo\\docs\\readme.md",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\src", "siblings below majority -> their shared parent (4/5) wins");
    }

    // Dominant deep subtree: a dir with a strict majority beats its own (also-majority) ancestors
    // by depth — the "most reoccurring occurrence" picks the deepest dominant dir.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\src\\hot\\a.cs",
            L"K:\\repo\\src\\hot\\b.cs",
            L"K:\\repo\\src\\hot\\c.cs",
            L"K:\\repo\\src\\d.cs",
            L"K:\\repo\\e.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\src\\hot", "a deep 3/5-majority dir beats its shallower ancestors");
    }

    // Exactly half is NOT a majority (strict >50%): 2 of 4 under each of two drives -> fallback.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\one\\a.cs",
            L"K:\\one\\b.cs",
            L"C:\\two\\c.cs",
            L"C:\\two\\d.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == cwd, "a 50/50 drive split has no strict majority -> fallback");
    }

    // Separator + case insensitivity (Rule #8): variants collapse onto one key; the returned
    // spelling is the FIRST seen (its case preserved, separators normalized to backslash).
    {
        const std::vector<std::wstring> paths = {
            L"K:/Repo/Src/a.cs",
            L"k:\\repo\\src\\b.cs",
            L"K:\\REPO\\SRC\\c.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\Repo\\Src", "case/slash variants collapse; first-seen case kept, separators normalized");
    }

    // Deduped input contract: pathsAccessed is a per-file SET, so one hot file can't stuff the
    // ballot — but the same file listed once among siblings still counts once per file.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\hot\\same.cs", // one distinct file
            L"K:\\repo\\cold\\a.cs",
            L"K:\\repo\\cold\\b.cs",
            L"K:\\repo\\cold\\c.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\cold", "per-file votes: the 3-file dir outweighs the 1-file dir");
    }

    // UNC: candidates start below the \\server\share root; the share root itself never wins.
    {
        const std::vector<std::wstring> paths = {
            L"\\\\nas\\share\\proj\\a.cs",
            L"\\\\nas\\share\\proj\\b.cs",
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"\\\\nas\\share\\proj", "UNC: deepest majority below the share root");
        CHECK(InferWorkingDirectory({ L"\\\\nas\\share" }, cwd) == cwd, "UNC share root alone has no candidate -> fallback");
    }

    // A searched DIRECTORY input (Grep/Glob path) votes one level shallower (its own parent) —
    // acceptable by design; here it reinforces the same subtree.
    {
        const std::vector<std::wstring> paths = {
            L"K:\\repo\\src\\a.cs",
            L"K:\\repo\\src\\b.cs",
            L"K:\\repo\\src", // a dir input: votes K:\repo (parent chain), not itself
        };
        CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\src", "a dir input can't demote the file majority");
    }

    // Trailing separators are tolerated (a dir input with a trailing slash).
    CHECK(InferWorkingDirectory({ L"K:\\repo\\src\\f.cs", L"K:\\repo\\src\\g.cs\\" }, cwd) == L"K:\\repo\\src", "trailing separator tolerated");

    // --- the git-root arm ("Use .git folder to infer", AppSettings::inferGitRoot) -------------
    // A FAKE resolver (pure — no filesystem): dir -> its enclosing git root. Layout: K:\repoA
    // (a checkout), K:\repoA\.claude\worktrees\wt (a NESTED worktree — nearest root wins),
    // K:\repoB (a second checkout); everything else is outside any repo.
    {
        const auto low = [](std::wstring s) {
            for (auto& c : s)
            {
                c = (c >= L'A' && c <= L'Z') ? static_cast<wchar_t>(c - L'A' + L'a') : (c == L'/' ? L'\\' : c);
            }
            return s;
        };
        const auto fakeGit = [low](const std::wstring& d) -> std::wstring {
            const std::wstring k = low(d);
            if (k.rfind(L"k:\\repoa\\.claude\\worktrees\\wt", 0) == 0)
            {
                return L"K:\\repoA\\.claude\\worktrees\\wt";
            }
            if (k.rfind(L"k:\\repoa", 0) == 0)
            {
                return L"K:\\repoA";
            }
            if (k.rfind(L"k:\\repob", 0) == 0)
            {
                return L"K:\\repoB";
            }
            return {};
        };

        // The reported "switching modes suddenly recolors" case: work CONCENTRATED in a repo
        // subfolder infers the REPO (== the usual launch cwd), never the subfolder — while the
        // classic arm (no resolver) picks the deep majority dir.
        const std::vector<std::wstring> inRepo = {
            L"K:\\repoA\\src\\cascadia\\a.cpp",
            L"K:\\repoA\\src\\cascadia\\b.cpp",
            L"K:\\repoA\\doc\\c.md",
        };
        CHECK(InferWorkingDirectory(inRepo, cwd, fakeGit) == L"K:\\repoA", "git arm: a repo-majority snaps to the repo ROOT, never deeper");
        CHECK(InferWorkingDirectory(inRepo, cwd) == L"K:\\repoA\\src\\cascadia", "no resolver: the classic deepest-majority pick is unchanged");
        CHECK(InferWorkingDirectory(inRepo, cwd, {}) == L"K:\\repoA\\src\\cascadia", "an EMPTY resolver == the classic two-arg behavior");

        // Nested worktree: per-path NEAREST root — worktree paths tally the worktree, outer-repo
        // paths the checkout; the worktree's 3/4 strict majority keys the worktree root.
        const std::vector<std::wstring> wt = {
            L"K:\\repoA\\.claude\\worktrees\\wt\\src\\a.cpp",
            L"K:\\repoA\\.claude\\worktrees\\wt\\src\\b.cpp",
            L"K:\\repoA\\.claude\\worktrees\\wt\\doc\\c.md",
            L"K:\\repoA\\src\\d.cpp",
        };
        CHECK(InferWorkingDirectory(wt, cwd, fakeGit) == L"K:\\repoA\\.claude\\worktrees\\wt", "git arm: a nested worktree majority keys the WORKTREE, not the outer checkout");

        // Two repos split 2/2: a TIED top rank has no single "most reoccurring" cluster -> fallback.
        const std::vector<std::wstring> split = {
            L"K:\\repoA\\src\\a.cpp",
            L"K:\\repoA\\src\\b.cpp",
            L"K:\\repoB\\src\\c.cpp",
            L"K:\\repoB\\src\\d.cpp",
        };
        CHECK(InferWorkingDirectory(split, cwd, fakeGit) == cwd, "git arm: a 50/50 repo split is a tied top rank -> fallback");

        // Plurality — the RANKING headline: 3 vs 2 across two repos needs no majority; the
        // most-occurrences repo wins (the old strict-majority rule fell back to the cwd here).
        const std::vector<std::wstring> plurality = {
            L"K:\\repoA\\src\\a.cpp",
            L"K:\\repoA\\src\\b.cpp",
            L"K:\\repoA\\doc\\c.md",
            L"K:\\repoB\\src\\d.cpp",
            L"K:\\repoB\\src\\e.cpp",
        };
        CHECK(InferWorkingDirectory(plurality, cwd, fakeGit) == L"K:\\repoA", "ranking: a 3-vs-2 repo plurality picks the most-occurrences repo (no majority bar)");

        // Out-of-repo votes DILUTE the git tally but a 3/5 repo majority still snaps to the root.
        const std::vector<std::wstring> diluted = {
            L"K:\\repoA\\src\\a.cpp",
            L"K:\\repoA\\src\\b.cpp",
            L"K:\\repoA\\tools\\c.ps1",
            L"C:\\Users\\me\\.claude\\CLAUDE.md",
            L"C:\\Windows\\Temp\\t.tmp",
        };
        CHECK(InferWorkingDirectory(diluted, cwd, fakeGit) == L"K:\\repoA", "git arm: 3/5 in one repo still snaps to its root");

        // Work mostly OUTSIDE any repo: a repo cluster is ranked like any other, so the 1-vote
        // repo loses to the 3-vote notes cluster, whose descent lands its concentrated subdir.
        const std::vector<std::wstring> notes = {
            L"C:\\notes\\x\\a.md",
            L"C:\\notes\\x\\b.md",
            L"C:\\notes\\x\\c.md",
            L"K:\\repoA\\src\\f.cs",
        };
        CHECK(InferWorkingDirectory(notes, cwd, fakeGit) == L"C:\\notes\\x", "ranking: a 1-vote repo can't outrank the 3-vote notes cluster");

        // A resolver yielding a BARE ROOT is ignored (roots never win — same bar as the ancestor
        // arm): the ancestor pick proceeds untouched.
        const auto rootGit = [](const std::wstring&) -> std::wstring { return L"K:\\"; };
        CHECK(InferWorkingDirectory({ L"K:\\junk\\x\\a.txt", L"K:\\junk\\x\\b.txt" }, cwd, rootGit) == L"K:\\junk\\x", "git arm: a bare drive-root resolver result is rejected");
        const auto shareGit = [](const std::wstring&) -> std::wstring { return L"\\\\nas\\share"; };
        CHECK(InferWorkingDirectory({ L"\\\\nas\\share\\proj\\a.cs", L"\\\\nas\\share\\proj\\b.cs" }, cwd, shareGit) == L"\\\\nas\\share\\proj", "git arm: a bare UNC-share resolver result is rejected");

        // Resolver spelling is normalized (separators -> backslash, trailing sep stripped); a
        // below-share UNC root is a valid winner.
        const auto slashGit = [](const std::wstring&) -> std::wstring { return L"K:/repoA/"; };
        CHECK(InferWorkingDirectory({ L"K:\\repoA\\src\\a.cpp" }, cwd, slashGit) == L"K:\\repoA", "git arm: resolver spelling separator-normalized + trailing sep stripped");
        const auto uncGit = [](const std::wstring&) -> std::wstring { return L"\\\\nas\\share\\proj"; };
        CHECK(InferWorkingDirectory({ L"\\\\nas\\share\\proj\\deep\\a.cs", L"\\\\nas\\share\\proj\\deep\\b.cs" }, cwd, uncGit) == L"\\\\nas\\share\\proj", "git arm: a below-share UNC git root wins");
    }

    // --- occurrence RANKING: clusters by count + the base-vs-child local-majority descent ------
    {
        // Non-git plurality between top-level clusters, then descent within the winner: docs(3)
        // outranks tools(2); inside docs, p holds 2 of its 3 paths (a local majority) -> docs\p.
        {
            const std::vector<std::wstring> paths = {
                L"K:\\docs\\p\\a.md",
                L"K:\\docs\\p\\b.md",
                L"K:\\docs\\q\\c.md",
                L"K:\\tools\\t1.ps1",
                L"K:\\tools\\t2.ps1",
            };
            CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\docs\\p", "ranking: the 3-vote cluster outranks the 2-vote one; descent lands its majority subdir");
        }
        // Base-vs-child by occurrence: hot holds 7 of the repo's OWN 12 paths (a local majority)
        // -> hot takes the pick from its base, even at only 7/20 of the whole corpus (the old
        // global-majority rule stopped at the repo).
        {
            std::vector<std::wstring> paths;
            for (int i = 0; i < 7; ++i)
            {
                paths.push_back(L"K:\\repo\\hot\\f" + std::to_wstring(i) + L".cs");
            }
            for (int i = 0; i < 5; ++i)
            {
                paths.push_back(L"K:\\repo\\m" + std::to_wstring(i) + L".cs");
            }
            for (int i = 0; i < 8; ++i)
            {
                paths.push_back(L"C:\\o\\g" + std::to_wstring(i) + L".txt");
            }
            CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo\\hot", "ranking: a child with the majority of its BASE's paths takes the pick (7 of repo's 12)");
        }
        // ...and when NO child dominates its base (a 2/2/1 sibling split), the BASE keeps it.
        {
            const std::vector<std::wstring> paths = {
                L"K:\\repo\\a\\1.cs",
                L"K:\\repo\\a\\2.cs",
                L"K:\\repo\\b\\3.cs",
                L"K:\\repo\\b\\4.cs",
                L"K:\\repo\\c\\5.cs",
            };
            CHECK(InferWorkingDirectory(paths, cwd) == L"K:\\repo", "ranking: no child holds a majority of the base's paths -> the base keeps the pick");
        }
        // A 1/1/1 three-way top tie has no "most reoccurring" cluster -> fallback.
        {
            const std::vector<std::wstring> paths = {
                L"K:\\x\\a.txt",
                L"C:\\y\\b.txt",
                L"D:\\z\\c.txt",
            };
            CHECK(InferWorkingDirectory(paths, cwd) == cwd, "ranking: a three-way 1/1/1 top tie -> fallback");
        }
    }

    // --- ExcludePathsUnderRoots (the temp-scratch vote filter) ---------------------------------
    // The live NumSharp regression: a session whose ONLY captured path was one scratchpad write
    // under %TEMP% inferred the SCRATCHPAD dir (a 1/1 "majority"; no git root above temp). Temp
    // paths must never vote — filtered out, the corpus empties and the honest cwd fallback wins.
    {
        const std::vector<std::wstring> tempRoots = {
            L"C:\\Users\\ELI\\AppData\\Local\\Temp",
            L"C:\\Windows\\Temp",
        };

        // Segment-boundary containment: the root itself + descendants go; a SIBLING sharing the
        // prefix chars ("C:\Temperature") stays.
        {
            std::vector<std::wstring> paths = {
                L"C:\\Temp\\x\\y.txt",
                L"C:\\Temp",
                L"C:\\Temperature\\probe.log",
                L"K:\\repo\\src\\f.cs",
            };
            ExcludePathsUnderRoots(paths, { L"C:\\Temp" });
            CHECK(paths.size() == 2 && paths[0] == L"C:\\Temperature\\probe.log" && paths[1] == L"K:\\repo\\src\\f.cs",
                  "ExcludePathsUnderRoots: root + descendants dropped; prefix-sibling dir survives");
        }
        // Case / separator / trailing-sep variants fold together (Rule #8).
        {
            std::vector<std::wstring> paths = {
                L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\K--source-NumSharp\\1ffb3335\\scratchpad\\pr-body.md",
                L"c:/users/eli/appdata/local/temp/other.tmp",
                L"K:\\source\\NumSharp\\src\\a.cs",
            };
            ExcludePathsUnderRoots(paths, { L"c:/USERS/eli/AppData/Local/Temp/" });
            CHECK(paths.size() == 1 && paths[0] == L"K:\\source\\NumSharp\\src\\a.cs",
                  "ExcludePathsUnderRoots: case/slash/trailing-sep variants all fold onto the root");
        }
        // Empty roots / empty paths are no-ops.
        {
            std::vector<std::wstring> paths = { L"C:\\Temp\\a.txt" };
            ExcludePathsUnderRoots(paths, {});
            CHECK(paths.size() == 1, "ExcludePathsUnderRoots: empty roots -> no-op");
            std::vector<std::wstring> none;
            ExcludePathsUnderRoots(none, tempRoots);
            CHECK(none.empty(), "ExcludePathsUnderRoots: empty paths -> no-op");
        }

        // THE regression, end-to-end (pure): the lone scratchpad write filters away -> empty
        // corpus -> InferWorkingDirectory falls back to the launch cwd (K:\source\NumSharp).
        {
            const std::wstring nsCwd = L"K:\\source\\NumSharp";
            std::vector<std::wstring> paths = {
                L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\K--source-NumSharp\\1ffb3335\\scratchpad\\pr-body.md",
            };
            CHECK(InferWorkingDirectory(paths, nsCwd) != nsCwd, "regression precondition: unfiltered, the lone temp path WOULD hijack the inference");
            ExcludePathsUnderRoots(paths, tempRoots);
            CHECK(paths.empty(), "regression: the lone scratchpad path is filtered away");
            CHECK(InferWorkingDirectory(paths, nsCwd) == nsCwd, "regression: empty corpus -> the honest cwd fallback (NumSharp)");
        }
        // Temp-FLOOD vs a repo minority: unfiltered, the deep scratchpad chain out-votes the repo;
        // filtered, the repo's 2/2 snaps to its git root.
        {
            const auto repoGit = [](const std::wstring& d) -> std::wstring {
                std::wstring k = d;
                for (auto& ch : k)
                {
                    ch = (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : (ch == L'/' ? L'\\' : ch);
                }
                return k.rfind(L"k:\\source\\numsharp", 0) == 0 ? L"K:\\source\\NumSharp" : std::wstring{};
            };
            std::vector<std::wstring> paths = {
                L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\enc\\sid\\scratchpad\\a.bat",
                L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\enc\\sid\\scratchpad\\b.py",
                L"C:\\Users\\ELI\\AppData\\Local\\Temp\\claude\\enc\\sid\\scratchpad\\c.txt",
                L"K:\\source\\NumSharp\\src\\nd\\x.cs",
                L"K:\\source\\NumSharp\\test\\y.cs",
            };
            ExcludePathsUnderRoots(paths, tempRoots);
            CHECK(paths.size() == 2, "temp flood: the 3 scratchpad votes are gone, the 2 repo votes remain");
            CHECK(InferWorkingDirectory(paths, cwd, repoGit) == L"K:\\source\\NumSharp", "temp flood: the remaining repo majority snaps to the repo root");
        }

        // CollectMachineTempRoots (Win32 smoke): at least the user temp; every root absolute; the
        // first one exists on disk (it's this process's own temp dir).
        {
            const auto roots = CollectMachineTempRoots();
            CHECK(!roots.empty(), "CollectMachineTempRoots: yields at least the user temp dir");
            bool absOk = true;
            for (const auto& r : roots)
            {
                absOk = absOk && r.size() >= 3 && r[1] == L':';
            }
            CHECK(absOk, "CollectMachineTempRoots: every root is drive-absolute");
            if (!roots.empty())
            {
                const DWORD attrs = ::GetFileAttributesW(roots.front().c_str());
                CHECK(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY), "CollectMachineTempRoots: the user temp root exists");
            }
        }
    }

    // --- FindGitRootForDir (the REAL resolver; filesystem smoke) -------------------------------
    {
        CHECK(FindGitRootForDir(L"relative\\x").empty(), "FindGitRootForDir: relative input -> none");
        CHECK(FindGitRootForDir(L"K:\\").empty(), "FindGitRootForDir: a bare drive root -> none (never probed)");
        CHECK(FindGitRootForDir(L"\\\\server\\share").empty(), "FindGitRootForDir: a bare UNC share -> none");
        // The harness runs from the repo's tests dir (run-m5-tests.bat cd's there), so the walk-up
        // from the CURRENT dir must land on a dir that actually holds a .git entry (dir or file —
        // this covers the worktree-file form when run from a worktree checkout). Tolerant when run
        // from outside any repo: only the contract "non-empty => holds .git" is asserted.
        wchar_t cd[MAX_PATH]{};
        if (::GetCurrentDirectoryW(MAX_PATH, cd) > 0)
        {
            const std::wstring root = FindGitRootForDir(cd);
            if (!root.empty())
            {
                CHECK(::GetFileAttributesW((root + L"\\.git").c_str()) != INVALID_FILE_ATTRIBUTES, "FindGitRootForDir: returned dir holds a .git entry");
            }
            else
            {
                CHECK(true, "FindGitRootForDir: cwd outside any repo (tolerated)");
            }
        }
    }

    // --- ResolveWorktreeMainRoot (tab color — worktree sharing): a LINKED worktree resolves to its
    // MAIN repo root; a main checkout / submodule / non-git dir does NOT remap. Builds a minimal
    // git-worktree admin layout under %TEMP% (what `git worktree add` produces) so the .git-file +
    // commondir parse is exercised on the real filesystem. ---
    {
        CHECK(ResolveWorktreeMainRoot(L"relative\\x").empty(), "ResolveWorktreeMainRoot: relative input -> none");
        CHECK(ResolveWorktreeMainRoot(L"K:\\").empty(), "ResolveWorktreeMainRoot: a bare drive root -> none");

        wchar_t tmp[MAX_PATH]{};
        const DWORD tn = ::GetTempPathW(MAX_PATH, tmp);
        if (tn > 0 && tn < MAX_PATH)
        {
            const std::wstring base = std::wstring(tmp, tn) + L"am-wt-colortest";
            const std::wstring mainRoot = base + L"\\main";
            const std::wstring mainGit = mainRoot + L"\\.git";
            const std::wstring wtAdmin = mainGit + L"\\worktrees\\wt";
            const std::wstring wtRoot = base + L"\\wt";
            const std::wstring subRoot = base + L"\\sub"; // a submodule (own git dir, NO commondir)

            std::error_code ec;
            std::filesystem::create_directories(std::filesystem::path(wtAdmin), ec); // makes main\.git\worktrees\wt
            std::filesystem::create_directories(std::filesystem::path(wtRoot), ec);
            std::filesystem::create_directories(std::filesystem::path(subRoot), ec);

            const auto writeFile = [](const std::wstring& path, const std::string& content) {
                const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (h != INVALID_HANDLE_VALUE)
                {
                    DWORD wrote = 0;
                    ::WriteFile(h, content.data(), static_cast<DWORD>(content.size()), &wrote, nullptr);
                    ::CloseHandle(h);
                }
            };
            const auto narrow = [](const std::wstring& w) { return std::string(w.begin(), w.end()); }; // ASCII temp paths
            writeFile(wtAdmin + L"\\commondir", "../..\n"); // -> main\.git
            writeFile(wtRoot + L"\\.git", "gitdir: " + narrow(wtAdmin) + "\n"); // worktree checkout points at its admin dir
            writeFile(subRoot + L"\\.git", "gitdir: " + narrow(mainGit) + "\\modules\\sub\n"); // submodule: no commondir

            const auto sameDir = [](const std::wstring& a, const std::wstring& b) { return NormDirKey(a) == NormDirKey(b); };

            CHECK(sameDir(ResolveWorktreeMainRoot(wtRoot), mainRoot), "ResolveWorktreeMainRoot: a linked worktree -> the MAIN repo root");
            CHECK(sameDir(ResolveWorktreeMainRoot(wtRoot + L"\\src\\deep"), mainRoot), "ResolveWorktreeMainRoot: a (deep, unmade) subdir of a worktree -> the MAIN repo root");
            CHECK(ResolveWorktreeMainRoot(mainRoot).empty(), "ResolveWorktreeMainRoot: the MAIN checkout (.git DIR) -> none (no remap)");
            CHECK(ResolveWorktreeMainRoot(mainRoot + L"\\src").empty(), "ResolveWorktreeMainRoot: a subdir of the MAIN checkout -> none");
            CHECK(ResolveWorktreeMainRoot(subRoot).empty(), "ResolveWorktreeMainRoot: a submodule (.git file, no commondir) -> none (distinct repo)");

            // Best-effort cleanup (temp — never fatal to the run).
            std::filesystem::remove_all(std::filesystem::path(base), ec);
        }
    }
}

// Agentmaster (analyze footprint): ScrubLargeBase64Payloads + the AnalyzeSessionTranscript cache —
// the two halves of the v0.6.x resume crash-loop fix. The scrubber elides pasted-image base64 blobs
// from the raw UTF-8 BEFORE widening (an image-heavy transcript cost 5-8x its size in transient
// allocations for bytes no summary field reads); the cache collapses the resume-time burst (overlay
// panel + Manager Summary pane + Sessions detail/prefetch all analyzing ONE file concurrently) into
// one analyze + copies, keyed (path, maxBytes) and validated by (size, mtime).
void TestAnalyzeFootprint()
{
    std::wprintf(L"Analyze footprint (base64 scrub + analyze cache):\n");

    // --- ScrubLargeBase64Payloads (pure) ------------------------------------------------------
    {
        const std::string run(5000, 'A'); // an unbroken base64 run (image "data" payload shape)

        // A whole-string blob is elided; the placeholder carries the length; siblings + JSON survive.
        const std::string line = "{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":\"image/png\",\"data\":\"" + run + "\"},\"n\":7}";
        const std::string scrubbed = ScrubLargeBase64Payloads(line);
        CHECK(scrubbed.find(run) == std::string::npos, "scrub: a 5000-char whole-string base64 run is elided");
        CHECK(scrubbed.find("<base64 5000 chars elided>") != std::string::npos, "scrub: the placeholder carries the elided length");
        CHECK(scrubbed.find("image/png") != std::string::npos, "scrub: sibling fields are untouched");
        {
            const std::wstring wide(scrubbed.begin(), scrubbed.end()); // pure-ASCII content
            const auto parsed = json::Parse(wide);
            CHECK(parsed && parsed->type == json::Value::Type::Obj, "scrub: the scrubbed line still parses as JSON");
            const auto* src = parsed ? parsed->Find(L"source") : nullptr;
            CHECK(src && src->StrAt(L"media_type") == L"image/png", "scrub: parsed sibling value intact");
        }

        // '=' padding is part of the blob (placeholder counts it); the closing quote is required.
        const std::string padded = "{\"data\":\"" + run + "==\"}";
        const std::string scrubbedPad = ScrubLargeBase64Payloads(padded);
        CHECK(scrubbedPad.find("<base64 5002 chars elided>") != std::string::npos, "scrub: '=' padding is elided with the run");

        // Sub-threshold runs, prose-broken strings, and bare (unquoted) digit runs are untouched.
        const std::string shortRun = "{\"data\":\"" + std::string(100, 'B') + "\"}";
        CHECK(ScrubLargeBase64Payloads(shortRun) == shortRun, "scrub: a short (100-char) run is untouched");
        const std::string prose = "{\"text\":\"" + std::string(3000, 'C') + " " + std::string(3000, 'D') + "\"}";
        CHECK(ScrubLargeBase64Payloads(prose) == prose, "scrub: a space-broken long string is untouched (not a whole-string run)");
        const std::string bigNum = "{\"n\":" + std::string(5000, '7') + "}";
        CHECK(ScrubLargeBase64Payloads(bigNum) == bigNum, "scrub: a bare 5000-digit number (not quote-delimited) is untouched");

        // A blob cut by EOF (truncated head read mid-image, no closing quote) is left alone.
        const std::string cut = "{\"data\":\"" + run;
        CHECK(ScrubLargeBase64Payloads(cut) == cut, "scrub: a truncated blob (no closing quote) is untouched");

        // Two blobs on one line are BOTH elided; the bytes between them survive verbatim.
        const std::string two = "{\"a\":\"" + run + "\",\"keep\":\"middle\",\"b\":\"" + std::string(4200, 'Z') + "\"}";
        const std::string scrubbedTwo = ScrubLargeBase64Payloads(two);
        CHECK(scrubbedTwo.find("<base64 5000 chars elided>") != std::string::npos && scrubbedTwo.find("<base64 4200 chars elided>") != std::string::npos, "scrub: two blobs in one line are both elided");
        CHECK(scrubbedTwo.find("\"keep\":\"middle\"") != std::string::npos, "scrub: the bytes between two blobs survive verbatim");

        // No candidates at all => the input comes back byte-identical (the zero-copy common case).
        const std::string plain = "{\"type\":\"user\",\"message\":{\"content\":\"hello world\"}}";
        CHECK(ScrubLargeBase64Payloads(plain) == plain, "scrub: a no-image line is byte-identical");
    }

    // --- ScrubLargeBase64Payloads in place == the copy-out algorithm it replaced (TRANSCRIPT_PERF.md P5) ----------------
    // The scrub compacts the input buffer itself now (no second buffer, no regrowth). Its output must be byte for byte the
    // old algorithm's - restated here as the reference: the same scan, the kept text and the placeholders appended to a
    // separate string - over seeded random documents mixing text, short strings, blobs (with and without padding, one cut
    // by the end of the input, one broken by a space), bare digit runs and quote-dense stretches.
    {
        const auto reference = [](const std::string& bytes) {
            static constexpr size_t kMinRun = 4096;
            const auto isB64 = [](unsigned char c) {
                return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
            };
            const size_t n = bytes.size();
            std::string out;
            size_t copied = 0;
            bool elided = false;
            size_t i = 0;
            while (i < n)
            {
                if (bytes[i] != '"')
                {
                    ++i;
                    continue;
                }
                size_t j = i + 1;
                while (j < n && isB64(static_cast<unsigned char>(bytes[j])))
                {
                    ++j;
                }
                const size_t runLen = j - (i + 1);
                size_t runEnd = j;
                while (runEnd < n && bytes[runEnd] == '=' && runEnd - (i + 1) - runLen < 2)
                {
                    ++runEnd;
                }
                if (runLen >= kMinRun && runEnd < n && bytes[runEnd] == '"')
                {
                    elided = true;
                    out.append(bytes, copied, (i + 1) - copied);
                    out += "<base64 " + std::to_string(runEnd - (i + 1)) + " chars elided>";
                    copied = runEnd;
                    i = runEnd + 1;
                    continue;
                }
                i = (j > i + 1) ? j : i + 1;
            }
            if (!elided)
            {
                return bytes;
            }
            out.append(bytes, copied, n - copied);
            return out;
        };
        uint64_t state = 0x5C2B64u;
        const auto next = [&state](uint64_t span) {
            state += 0x9E3779B97F4A7C15ull;
            uint64_t z = state;
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return span == 0 ? 0 : z % span;
        };
        size_t documents = 0;
        size_t differ = 0;
        size_t withBlobs = 0;
        for (int round = 0; round < 300; ++round)
        {
            std::string doc;
            const size_t pieces = 1 + next(12);
            for (size_t p = 0; p < pieces; ++p)
            {
                switch (next(7))
                {
                case 0:
                    doc += "{\"type\":\"user\",\"text\":\"hello world\"},";
                    break;
                case 1:
                    doc += "\"" + std::string(next(3000), 'q') + "\""; // a long string below the blob threshold
                    break;
                case 2:
                    doc += "\"data\":\"" + std::string(4096 + next(3000), 'A') + std::string(next(3), '=') + "\""; // a blob
                    break;
                case 3:
                    doc += "\"x\":\"" + std::string(2500, 'B') + " " + std::string(2500, 'C') + "\""; // broken by a space
                    break;
                case 4:
                    doc += std::string(4200 + next(500), '7'); // a bare digit run, never quoted
                    break;
                case 5:
                    doc += "\"\"\"a\"\"=\"=="; // quote-dense
                    break;
                default:
                    doc += "\"img\":\"" + std::string(4100 + next(800), 'Z') + "\"}\n"; // a blob ending a line
                    break;
                }
            }
            if (next(5) == 0)
            {
                doc += "\"cut\":\"" + std::string(5000, 'K'); // a blob the end of the input cuts (no closing quote)
            }
            const std::string want = reference(doc);
            const std::string got = ScrubLargeBase64Payloads(doc);
            ++documents;
            withBlobs += want.size() != doc.size() ? 1 : 0;
            if (got != want)
            {
                ++differ;
            }
        }
        CHECK(differ == 0, "scrub in place: every document comes out byte for byte as the old copy-out algorithm made it");
        CHECK(documents == 300 && withBlobs > 100, "scrub in place: 300 documents, over a hundred of them with blobs elided");
    }

    // --- end-to-end: the analyzer over an image-paste transcript --------------------------------
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring p = std::wstring{ tmp } + L"am_scrub_" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl";
        const std::string img(6000, 'Q');
        MakeJsonl(p,
                  std::string("{\"type\":\"user\",\"userType\":\"external\",\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"look at the shot\"},{\"type\":\"image\",\"source\":{\"type\":\"base64\",\"media_type\":\"image/png\",\"data\":\"") + img + "\"}}]},\"timestamp\":\"2026-01-24T20:00:00.000Z\"}\n",
                  1111, 1111);
        const auto a = AnalyzeSessionTranscript(p, 0);
        CHECK(a.found, "scrub e2e: image-paste transcript analyzes");
        CHECK(a.userMsgs.size() == 1 && a.userMsgs[0] == L"look at the shot", "scrub e2e: the prompt's text block survives the image elide");
        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ p }, ec);
    }

    // --- the analyze cache: hit / invalidation / key / copy semantics ---------------------------
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring p = std::wstring{ tmp } + L"am_acache_" + std::to_wstring(::GetCurrentProcessId()) + L".jsonl";
        // Two payloads of IDENTICAL byte length (so size can't tell them apart — only mtime can).
        const std::string lineA = "{\"type\":\"user\",\"userType\":\"external\",\"message\":{\"content\":\"cache-aaa\"},\"timestamp\":\"2026-01-24T20:00:00.000Z\"}\n";
        const std::string lineB = "{\"type\":\"user\",\"userType\":\"external\",\"message\":{\"content\":\"cache-bbb\"},\"timestamp\":\"2026-01-24T20:00:00.000Z\"}\n";
        CHECK(lineA.size() == lineB.size(), "cache fixture: payloads are size-identical by construction");

        MakeJsonl(p, lineA, 111111, 111111);
        const auto a1 = AnalyzeSessionTranscript(p, 0);
        CHECK(a1.userMsgs.size() == 1 && a1.userMsgs[0] == L"cache-aaa", "cache: first analyze reads the file");

        // Rewrite with DIFFERENT content but IDENTICAL (size, mtime): the cache must serve the OLD
        // result — proof the hit path answers without re-reading. (A real transcript only APPENDS,
        // so identical (size, mtime) with changed bytes cannot happen outside this fixture.)
        MakeJsonl(p, lineB, 111111, 111111);
        const auto a2 = AnalyzeSessionTranscript(p, 0);
        CHECK(a2.userMsgs.size() == 1 && a2.userMsgs[0] == L"cache-aaa", "cache: identical (size,mtime) is served from the cache (no re-read)");

        // Advance mtime: the entry is invalidated and a fresh analyze sees the new content.
        MakeJsonl(p, lineB, 222222, 111111);
        const auto a3 = AnalyzeSessionTranscript(p, 0);
        CHECK(a3.userMsgs.size() == 1 && a3.userMsgs[0] == L"cache-bbb", "cache: an mtime change invalidates -> fresh analyze");

        // A different maxBytes is a DIFFERENT key (a tail-capped read never collides with whole-file).
        const auto a4 = AnalyzeSessionTranscript(p, 1u << 20);
        CHECK(a4.userMsgs.size() == 1 && a4.userMsgs[0] == L"cache-bbb", "cache: a capped-read key analyzes correctly (no cross-key hit)");

        // Callers get a COPY: mutating a returned result must not poison the cached entry.
        auto a5 = AnalyzeSessionTranscript(p, 0);
        a5.userMsgs.clear();
        const auto a6 = AnalyzeSessionTranscript(p, 0);
        CHECK(a6.userMsgs.size() == 1 && a6.userMsgs[0] == L"cache-bbb", "cache: callers mutate a COPY, never the cached result");

        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ p }, ec);
    }

    // --- containment smoke: the wrapped helpers stay total on garbage/absent inputs -------------
    {
        CHECK(FindPlanFileInTranscript(L"").empty(), "contained: FindPlanFileInTranscript('') -> empty");
        CHECK(FindPlanFileInTranscript(L"Z:\\no\\such\\file.jsonl").empty(), "contained: FindPlanFileInTranscript(absent) -> empty");
        CHECK(CollectConversationLineage(L"no-such-session-id", L"C:\\nowhere", 4).empty(), "contained: CollectConversationLineage(absent) -> empty");
    }
}

// Local fixtures for TestTeammateLiveCorpus: read up to the LAST `cap` bytes of a file (the
// engine's own tail reader is TU-internal) and widen UTF-8 for the json parser.
static std::string TeamReadTailBytes(const std::wstring& path, int64_t cap)
{
    std::string bytes;
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        return bytes;
    }
    LARGE_INTEGER sz{};
    if (::GetFileSizeEx(h, &sz) && sz.QuadPart > 0)
    {
        const int64_t take = sz.QuadPart < cap ? sz.QuadPart : cap;
        LARGE_INTEGER off{};
        off.QuadPart = sz.QuadPart - take;
        if (::SetFilePointerEx(h, off, nullptr, FILE_BEGIN))
        {
            bytes.resize(static_cast<size_t>(take));
            DWORD rd = 0;
            if (!::ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &rd, nullptr))
            {
                rd = 0;
            }
            bytes.resize(rd);
        }
    }
    ::CloseHandle(h);
    return bytes;
}

static std::wstring TeamWidenUtf8(const std::string& s)
{
    if (s.empty())
    {
        return {};
    }
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Agentmaster (teammates / background work — LIVE-CORPUS validation): replay the outlived-turn
// promotion + hold (the minimal mechanism), the "cache hint" API-activity split, and the
// teammate-wrapper noise gate against REAL on-disk sessions in the live ~/.claude. The outlive
// block SWEEPS the corpus for the at-rest teammate/background-agent signature (side files that
// postdate their lead transcript's last write — a lead woken/resumed AFTER its team finished has
// an mtime PAST its side files and honestly does not match; measured on this corpus: 7 such
// sessions, deltas from minutes to DAYS). The noise block replays the 2026-07-07 fuzz-team repro:
// lead bd0d5b2f received "Another Claude session sent a message:" <teammate-message> wrapper
// deliveries, each firing a REAL UserPromptSubmit (the push-path noise-gate motivation). Every
// block gates on its fixture existing in the expected shape on this machine and [info]-skips
// otherwise (skip, never fail; the pure-fixture unit tests cover the logic machine-independently).
void TestTeammateLiveCorpus()
{
    std::wprintf(L"Teammate/background-work live corpus (real ~/.claude sessions):\n");
    const std::wstring proj = ClaudeProjectsDir();

    // --- (1) the minimal mechanism against the REAL corpus: sweep every session directory for
    //         subagent/tool-result side files that OUTLIVE their lead transcript's last write —
    //         the at-rest teammate/background-agent signature — and replay the scanner's exact
    //         expressions on the strongest find. (A lead woken/resumed AFTER its team finished has
    //         an mtime PAST its side files and honestly does not match.) -------------------------
    {
        std::wstring bestParent;
        int64_t bestDelta = 0, bestParentMs = 0, bestSubMs = 0;
        std::error_code ec;
        for (std::filesystem::directory_iterator projIt{ std::filesystem::path{ proj }, ec }, projEnd; !ec && projIt != projEnd; projIt.increment(ec))
        {
            std::error_code ed;
            if (!projIt->is_directory(ed))
            {
                continue;
            }
            std::error_code es;
            for (std::filesystem::directory_iterator sesIt{ projIt->path(), es }, sesEnd; !es && sesIt != sesEnd; sesIt.increment(es))
            {
                std::error_code ei;
                if (!sesIt->is_directory(ei))
                {
                    continue;
                }
                const std::wstring parent = sesIt->path().wstring() + L".jsonl";
                WIN32_FILE_ATTRIBUTE_DATA fad{};
                if (!::GetFileAttributesExW(parent.c_str(), GetFileExInfoStandard, &fad))
                {
                    continue; // a side dir without a matching transcript
                }
                ULARGE_INTEGER u{};
                u.LowPart = fad.ftLastWriteTime.dwLowDateTime;
                u.HighPart = fad.ftLastWriteTime.dwHighDateTime;
                const int64_t parentWriteMs = static_cast<int64_t>((u.QuadPart - 116444736000000000ULL) / 10000ULL);
                const int64_t subMs = SubagentActivityUnixMs(parent); // 0 == the session dir has no side files
                if (subMs > 0 && subMs - parentWriteMs > bestDelta)
                {
                    bestDelta = subMs - parentWriteMs;
                    bestParent = parent;
                    bestParentMs = parentWriteMs;
                    bestSubMs = subMs;
                }
            }
        }
        if (bestDelta > kScanExternalWorkGraceMs)
        {
            // Replay the scanner's exact expressions at a simulated instant DURING the run — one
            // second after the last side-file write, when that external work was "fresh".
            const int64_t simNow = bestSubMs + 1000;
            const bool subagentActive = (simNow - bestSubMs) <= kScanSubagentFreshMs;
            const bool outlived = subagentActive && bestSubMs > bestParentMs + kScanExternalWorkGraceMs;
            CHECK(subagentActive && outlived, "live-team: REAL side files outlive their lead's last write by > grace");
            CHECK(ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, subagentActive, false, L"end_turn", false, outlived),
                  "live-team: the terminal-tail promotion fires on the real session's data (Waiting -> Running while the background work runs)");
            CHECK(!ShouldSynthesizeStop(SessionState::Running, L"end_turn", false, 5000, outlived),
                  "live-team: recon-stop HELD on the same expression (mutual exclusion — never oscillates)");
            CHECK(!ShouldSynthesizeRunningFromExternalWork(SessionState::WaitingForInput, subagentActive, false, L"end_turn", false, false),
                  "live-team: without the outlive proof the same freshness does NOT promote (turn-tail residue rule intact)");
            std::wprintf(L"  [info] outlive sweep: %s outlives its lead by %lld s\n",
                         std::filesystem::path{ bestParent }.filename().wstring().c_str(),
                         static_cast<long long>(bestDelta / 1000));

            // --- (2) the cache-hint split on the SAME found session: the folded display value
            //         (which the side files ride) must NOT keep the hint warm past the lead's own
            //         last conversation line — the exact measured teammate false positive --------
            const int64_t apiMs = LastActivityMsFromTranscriptChunk(TeamWidenUtf8(TeamReadTailBytes(bestParent, 4ll << 20)));
            const int64_t foldedMs = apiMs > bestSubMs ? apiMs : bestSubMs; // == ReadTranscriptLastActivityTailIn's fold
            if (apiMs > 0 && foldedMs - apiMs > 5 * 60000)
            {
                SessionInfo si;
                si.id = L"live-team-cache";
                si.live = true;
                si.kind = AgentKind::Claude;
                si.convLastActivityUnixMs = foldedMs; // what the folded (display) value carried
                si.convApiActivityUnixMs = apiMs; // the lead's own last conversation line
                CHECK(!ServerCacheStillWarm(si, 5, foldedMs + 60000),
                      "live-team: cache hint COLD while only the background work was writing — the folded value alone would have lit it (the lead's own cache had expired)");
                std::wprintf(L"  [info] cache split: folded-vs-parent-line delta %lld s\n",
                             static_cast<long long>((foldedMs - apiMs) / 1000));
            }
            else
            {
                std::wprintf(L"  [info] found session's folded/api gap under the cache window -> cache block skipped\n");
            }
        }
        else
        {
            std::wprintf(L"  [info] no at-rest session with side files outliving its lead by > grace -> outlive block skipped\n");
        }
    }

    // --- (3) the noise gate against the REAL wrapper deliveries (lead bd0d5b2f): every on-disk
    //         "Another Claude session sent a message:" main-chain user line is filtered from the
    //         Typed record, while the session's REAL human prompts are not ------------------------
    {
        const std::wstring lead = proj + L"\\K--source-NumSharp\\bd0d5b2f-1ff6-4a04-94c2-8eca1a7167e4.jsonl";
        std::string bytes;
        {
            const HANDLE h = ::CreateFileW(lead.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                LARGE_INTEGER sz{};
                if (::GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64ll << 20))
                {
                    bytes.resize(static_cast<size_t>(sz.QuadPart));
                    DWORD rd = 0;
                    if (!::ReadFile(h, bytes.data(), static_cast<DWORD>(bytes.size()), &rd, nullptr))
                    {
                        bytes.clear();
                    }
                    bytes.resize(rd);
                }
                ::CloseHandle(h);
            }
        }
        if (!bytes.empty())
        {
            const auto widen = [](const std::string& s) -> std::wstring {
                if (s.empty())
                {
                    return {};
                }
                const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
                std::wstring w(static_cast<size_t>(n), L'\0');
                ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
                return w;
            };
            size_t wrappers = 0, realPrompts = 0;
            bool allWrappersNoise = true;
            std::wstring firstWrapper;
            size_t start = 0;
            while (start < bytes.size())
            {
                size_t end = bytes.find('\n', start);
                if (end == std::string::npos)
                {
                    end = bytes.size();
                }
                const std::string line = bytes.substr(start, end - start);
                start = end + 1;
                // Cheap prefilter (the JSON parse below is authoritative): a main-chain user line
                // whose content is a plain STRING (a typed prompt or an injected wrapper).
                if (line.find("\"type\":\"user\"") == std::string::npos || line.find("tool_use_id") != std::string::npos)
                {
                    continue;
                }
                const auto parsed = json::Parse(widen(line));
                if (!parsed || parsed->type != json::Value::Type::Obj)
                {
                    continue;
                }
                if (parsed->StrAt(L"type") != L"user" || parsed->BoolAt(L"isSidechain") || parsed->BoolAt(L"isMeta"))
                {
                    continue;
                }
                const json::Value* msg = parsed->Find(L"message");
                if (!msg || msg->type != json::Value::Type::Obj)
                {
                    continue;
                }
                const json::Value* content = msg->Find(L"content");
                if (!content || content->type != json::Value::Type::Str)
                {
                    continue; // array-form content (tool results etc.) — not a typed/injected prompt
                }
                const std::wstring text = content->AsStr();
                if (text.rfind(L"Another Claude session sent a message:", 0) == 0)
                {
                    ++wrappers;
                    allWrappersNoise = allWrappersNoise && IsNoiseUserPrompt(text);
                    if (firstWrapper.empty())
                    {
                        firstWrapper = text;
                    }
                }
                else if (!text.empty() && !IsNoiseUserPrompt(text))
                {
                    ++realPrompts; // a genuine human prompt must never be classified noise
                }
            }
            if (wrappers > 0)
            {
                CHECK(allWrappersNoise, "live-noise: EVERY real on-disk teammate wrapper is classified noise (IsNoiseUserPrompt)");
                CHECK(realPrompts > 0, "live-noise: the session's REAL human prompts survive the filter (at least one non-noise prompt)");
                // End-to-end through the push path: feed the ACTUAL on-disk wrapper into a live
                // registry — state runs, the Typed record does not.
                SessionRegistry reg;
                reg.Upsert(MakeSession(L"live-noise-1"));
                HookMessage wake;
                wake.event = HookEvent::UserPromptSubmit;
                wake.sessionId = L"live-noise-1";
                wake.promptText = firstWrapper;
                wake.ts = NowMsTest();
                reg.OnHookEvent(wake);
                const auto g = reg.Get(L"live-noise-1");
                CHECK(g && g->queue.empty(), "live-noise: the ACTUAL wrapper text is filtered from the Typed record end-to-end");
                CHECK(g && g->state == SessionState::Running, "live-noise: ...while the wake turn still drives state (a REAL turn)");
                std::wprintf(L"  [info] bd0d5b2f: %zu teammate wrapper deliveries, %zu real prompts\n", wrappers, realPrompts);
            }
            else
            {
                std::wprintf(L"  [info] bd0d5b2f present but no wrapper lines found -> noise block skipped\n");
            }
        }
        else
        {
            std::wprintf(L"  [info] teammate fixture bd0d5b2f not on this machine -> skipped\n");
        }
    }

    // --- (4) the presence heartbeats LIVE: PresenceIsWorking classifies whatever statuses the real
    //         ~/.claude/sessions currently holds ("shell" == a live shell job, measured on sessions
    //         carrying hours-old cmd/bash children) --------------------------------------------
    {
        const auto rows = ReadSessionPresence();
        if (!rows.empty())
        {
            size_t busyN = 0, shellN = 0, restN = 0, otherN = 0;
            bool allClassified = true;
            for (const auto& r : rows)
            {
                if (r.status == L"busy")
                {
                    ++busyN;
                }
                else if (r.status == L"shell")
                {
                    ++shellN;
                }
                else if (r.status == L"idle" || r.status == L"waiting")
                {
                    ++restN;
                }
                else
                {
                    ++otherN;
                }
                allClassified = allClassified &&
                                (PresenceIsWorking(r.status) == (r.status == L"busy" || r.status == L"shell")) &&
                                (PresenceIsAtRest(r.status) == (r.status == L"idle"));
            }
            CHECK(allClassified, "live-presence: PresenceIsWorking/PresenceIsAtRest classify every REAL heartbeat status (busy/shell work; idle rests; waiting neither)");
            std::wprintf(L"  [info] live presence: %zu heartbeats (busy=%zu shell=%zu idle/waiting=%zu other=%zu)\n",
                         rows.size(), busyN, shellN, restN, otherN);
        }
        else
        {
            std::wprintf(L"  [info] no live presence heartbeats -> skipped\n");
        }
    }
}

// --- "Transcript Followup" copy (ReadConversationFollowupText): the per-turn ❯/● brief ----------
// AgentCopyActions.h code 8: a "<Legend>" header naming the two markers, then every turn folded to
// "❯ <the user message, whole>" + "● <the assistant's message at the END of that turn>" — the
// turn's LAST visible assistant text (a mid-turn progress note is superseded), continuation lines
// indented 2 spaces, one paragraph == one turn. The walk/filters are ReadConversationTextImpl's
// VERBATIM (the deliberate lockstep COPY — see ProcessInspect.Content.cpp), so the shared-filter
// behaviors (tool_result turns, command echoes, thinking-only lines, the revert-aware branch skip)
// are re-pinned HERE against the followup reader too: a drift between the two loops fails this suite.
void TestConversationFollowup()
{
    std::wprintf(L"Transcript Followup (the per-turn user/reply brief):\n");
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring base = std::wstring{ tmp } + L"am_followup_" + std::to_wstring(::GetCurrentProcessId());

    // (1) THE FORMAT, pinned exactly. Turn 1: a thinking-only assistant line, a mid-turn progress
    // note, a tool_use + its tool_result "user" line, then the final multi-paragraph reply — only
    // the LAST visible text becomes the ● (and the tool_result must NOT seal the turn early). A
    // <command-name> slash-command echo is not a message. Turn 2: a multi-line user message
    // (continuation lines indent 2 spaces). Turn 3: answerless — its ❯ stands alone, no stray
    // separators, no trailing newline.
    const std::wstring p1 = base + L"_fold.jsonl";
    MakeJsonl(p1,
              R"j({"type":"user","userType":"external","message":{"content":"Test1"},"timestamp":"2026-08-26T10:00:00.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"thinking","thinking":"hmm"}]},"timestamp":"2026-08-26T10:00:01.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"text","text":"Working on it..."}]},"timestamp":"2026-08-26T10:00:02.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"tool_use","id":"t1","name":"Bash","input":{"command":"echo hi"}}]},"timestamp":"2026-08-26T10:00:03.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","message":{"content":[{"type":"tool_result","content":"hi","tool_use_id":"t1"}]},"timestamp":"2026-08-26T10:00:04.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"text","text":"Final answer 1.\n\nSecond paragraph."}]},"timestamp":"2026-08-26T10:00:05.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","message":{"content":"<command-name>/model</command-name><command-message>model</command-message>"},"timestamp":"2026-08-26T10:00:06.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","message":{"content":"Test2 line one\nline two"},"timestamp":"2026-08-26T10:01:00.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"text","text":"Final answer 2."}]},"timestamp":"2026-08-26T10:01:01.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","message":{"content":"Unanswered tail"},"timestamp":"2026-08-26T10:02:00.000Z"})j" "\n",
              1000, 1000);
    {
        const std::wstring fu = ReadConversationFollowupText(p1, false, 0);
        const std::wstring expect =
            L"<Legend>\n"
            L"❯ The user message\n"
            L"● The assistant message\n"
            L"</Legend>\n"
            L"\n"
            L"❯ Test1\n"
            L"● Final answer 1.\n"
            L"\n"
            L"  Second paragraph.\n"
            L"\n"
            L"❯ Test2 line one\n"
            L"  line two\n"
            L"● Final answer 2.\n"
            L"\n"
            L"❯ Unanswered tail";
        CHECK(fu == expect, "followup: exact output — legend + per-turn folding (last text wins; thinking/tool_use/tool_result/command echoes invisible; multi-line indent; answerless tail stands alone)");
    }

    // (2) a type-ahead batch — two prompts consumed by ONE turn fold into one paragraph over the
    // shared reply (no reply between them, so the second ❯ glues onto the first).
    const std::wstring p2 = base + L"_batch.jsonl";
    MakeJsonl(p2,
              R"j({"type":"user","userType":"external","message":{"content":"First"},"timestamp":"2026-08-26T11:00:00.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","message":{"content":"Second"},"timestamp":"2026-08-26T11:00:01.000Z"})j" "\n"
              R"j({"type":"assistant","message":{"content":[{"type":"text","text":"Both done."}]},"timestamp":"2026-08-26T11:00:02.000Z"})j" "\n",
              1000, 1000);
    {
        const std::wstring fu = ReadConversationFollowupText(p2, false, 0);
        CHECK(fu.find(L"❯ First\n❯ Second\n● Both done.") != std::wstring::npos,
              "followup: a type-ahead batch folds its prompts into ONE paragraph over the shared end-of-turn reply");
    }

    // (3) Codex rollout: event_msg user_message/agent_message; the turn's LAST agent_message wins.
    const std::wstring p3 = base + L"_codex.jsonl";
    MakeJsonl(p3,
              R"j({"type":"event_msg","payload":{"type":"user_message","message":"do x"}})j" "\n"
              R"j({"type":"event_msg","payload":{"type":"agent_message","message":"progress note"}})j" "\n"
              R"j({"type":"event_msg","payload":{"type":"agent_message","message":"done x"}})j" "\n"
              R"j({"type":"event_msg","payload":{"type":"user_message","message":"then y"}})j" "\n"
              R"j({"type":"event_msg","payload":{"type":"agent_message","message":"done y"}})j" "\n",
              1000, 1000);
    {
        const std::wstring fu = ReadConversationFollowupText(p3, true, 0);
        CHECK(fu.find(L"❯ do x\n● done x\n\n❯ then y\n● done y") != std::wstring::npos,
              "followup (codex): user_message/agent_message pairs, the turn's LAST agent message winning");
        CHECK(fu.find(L"progress note") == std::wstring::npos,
              "followup (codex): a superseded mid-turn agent message never survives");
    }

    // (4) revert-aware (lockstep with ReadConversationText): a double-ESC rewind's abandoned branch
    // stays OUT of the followup brief — only the live leaf->root chain is folded.
    const std::wstring p4 = base + L"_revert.jsonl";
    MakeJsonl(p4,
              R"j({"type":"user","userType":"external","uuid":"u_dead","parentUuid":null,"message":{"content":"dead prompt"},"timestamp":"2026-08-26T12:00:00.000Z"})j" "\n"
              R"j({"type":"assistant","uuid":"a_dead","parentUuid":"u_dead","message":{"content":[{"type":"text","text":"dead reply"}]},"timestamp":"2026-08-26T12:00:01.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","uuid":"u_live","parentUuid":null,"message":{"content":"live prompt"},"timestamp":"2026-08-26T12:01:00.000Z"})j" "\n"
              R"j({"type":"assistant","uuid":"a_live","parentUuid":"u_live","message":{"content":[{"type":"text","text":"live reply"}]},"timestamp":"2026-08-26T12:01:01.000Z"})j" "\n"
              R"j({"type":"last-prompt","lastPrompt":"live prompt","leafUuid":"a_live"})j" "\n",
              1000, 1000);
    {
        const std::wstring fu = ReadConversationFollowupText(p4, false, 0);
        CHECK(fu.find(L"❯ live prompt\n● live reply") != std::wstring::npos,
              "followup (revert-aware): the live branch's turn is folded");
        CHECK(fu.find(L"dead") == std::wstring::npos,
              "followup (revert-aware): the rewound-away branch is excluded (lockstep with ReadConversationText)");
    }

    // (5) degenerate inputs: an absent file and an all-noise transcript both yield EMPTY — never a
    // legend-only copy (the clipboard write is skipped upstream on empty).
    CHECK(ReadConversationFollowupText(base + L"_missing.jsonl", false, 0).empty(),
          "followup: an absent transcript yields empty (no legend-only output)");
    const std::wstring p5 = base + L"_noise.jsonl";
    MakeJsonl(p5,
              R"j({"type":"user","userType":"external","message":{"content":"<command-name>/clear</command-name>"},"timestamp":"2026-08-26T13:00:00.000Z"})j" "\n",
              1000, 1000);
    CHECK(ReadConversationFollowupText(p5, false, 0).empty(),
          "followup: an all-noise transcript yields empty (no legend-only output)");

    // (5b) STALE-MARKER EXTENSION — the reported 80bdb9f0 bug. A PURELY LINEAR conversation (no
    // rewind) where the last `last-prompt` marker sits MID-TURN (on an attachment line) and the SAME
    // turn keeps streaming assistant/tool lines after it, ending at the real final answer. The old
    // ActiveBranchUuids anchored on that stale marker and orphaned everything after it, so every
    // reader (Transcript / Summary / Followup) dropped the true closing message. The fix extends the
    // anchor to the physical tail because it descends from the marked leaf and was written AFTER the
    // marker. Assert the pure resolver AND both Transcript copies.
    const std::wstring pStale = base + L"_stale.jsonl";
    const std::string staleJsonl =
        R"j({"type":"user","userType":"external","uuid":"u1","parentUuid":null,"message":{"content":"Do the whole job"},"timestamp":"2026-08-26T14:00:00.000Z"})j" "\n"
        R"j({"type":"assistant","uuid":"u2","parentUuid":"u1","message":{"content":[{"type":"text","text":"Mid-turn progress note"}]},"timestamp":"2026-08-26T14:00:01.000Z"})j" "\n"
        R"j({"type":"attachment","uuid":"att","parentUuid":"u2","timestamp":"2026-08-26T14:00:02.000Z"})j" "\n"
        R"j({"type":"last-prompt","lastPrompt":"Do the whole job","leafUuid":"att"})j" "\n"
        R"j({"type":"assistant","uuid":"u3","parentUuid":"att","message":{"content":[{"type":"text","text":"Penultimate note"}]},"timestamp":"2026-08-26T14:00:03.000Z"})j" "\n"
        R"j({"type":"assistant","uuid":"u4","parentUuid":"u3","message":{"content":[{"type":"tool_use","id":"tX","name":"Bash","input":{"command":"echo hi"}}]},"timestamp":"2026-08-26T14:00:04.000Z"})j" "\n"
        R"j({"type":"user","userType":"external","uuid":"u5","parentUuid":"u4","message":{"content":[{"type":"tool_result","content":"hi","tool_use_id":"tX"}]},"timestamp":"2026-08-26T14:00:05.000Z"})j" "\n"
        R"j({"type":"assistant","uuid":"u6","parentUuid":"u5","message":{"content":[{"type":"text","text":"THE REAL FINAL ANSWER"}]},"timestamp":"2026-08-26T14:00:06.000Z"})j" "\n"
        R"j({"type":"system","subtype":"turn_duration","uuid":"sys","parentUuid":"u6","timestamp":"2026-08-26T14:00:07.000Z"})j" "\n";
    MakeJsonl(pStale, staleJsonl, 1000, 1000);
    {
        // Pure resolver (byte-widen — the fixture is ASCII, the existing revert test's idiom): the
        // anchor extends past the stale mid-turn marker to the physical tail's live chain.
        const auto active = ActiveBranchUuids(std::wstring{ staleJsonl.begin(), staleJsonl.end() });
        CHECK(active.count(L"u6") && active.count(L"u3") && active.count(L"u1") && active.count(L"att"),
              "ActiveBranchUuids: a stale mid-turn marker is EXTENDED to the physical tail (post-marker nodes u3/u6 are active)");

        const std::wstring convo = ReadConversationText(pStale, false, 0);
        CHECK(convo.find(L"THE REAL FINAL ANSWER") != std::wstring::npos,
              "ReadConversationText: the post-stale-marker final assistant message is present (not orphaned)");

        const std::wstring fu = ReadConversationFollowupText(pStale, false, 0);
        CHECK(fu.find(L"❯ Do the whole job\n● THE REAL FINAL ANSWER") != std::wstring::npos,
              "followup: the ● is the turn's TRUE final answer past a stale mid-turn marker (not the mid-turn/penultimate note)");
        CHECK(fu.find(L"Mid-turn progress note") == std::wstring::npos && fu.find(L"Penultimate note") == std::wstring::npos,
              "followup: superseded mid-turn notes before the real final answer are dropped");
    }

    // (5c) REWIND-THEN-STOP contrast — the marker is written AFTER the (now-abandoned) tail and
    // NOTHING follows it, so the extension must NOT fire: the anchor stays on the marker's live
    // branch and the abandoned follow-up is excluded (the same guarantee the revert test pins, here
    // asserted against the stale-marker code path so the two can't diverge).
    const std::wstring pRewindStop = base + L"_rewindstop.jsonl";
    MakeJsonl(pRewindStop,
              R"j({"type":"user","userType":"external","uuid":"r1","parentUuid":null,"message":{"content":"Question one"},"timestamp":"2026-08-26T15:00:00.000Z"})j" "\n"
              R"j({"type":"assistant","uuid":"r2","parentUuid":"r1","message":{"content":[{"type":"text","text":"Answer one KEPT"}]},"timestamp":"2026-08-26T15:00:01.000Z"})j" "\n"
              R"j({"type":"user","userType":"external","uuid":"r3","parentUuid":"r2","message":{"content":"Question two REWOUND"},"timestamp":"2026-08-26T15:00:02.000Z"})j" "\n"
              R"j({"type":"assistant","uuid":"r4","parentUuid":"r3","message":{"content":[{"type":"text","text":"Answer two ABANDONED"}]},"timestamp":"2026-08-26T15:00:03.000Z"})j" "\n"
              R"j({"type":"last-prompt","lastPrompt":"Question one","leafUuid":"r2"})j" "\n",
              1000, 1000);
    {
        const std::wstring fu = ReadConversationFollowupText(pRewindStop, false, 0);
        CHECK(fu.find(L"❯ Question one\n● Answer one KEPT") != std::wstring::npos,
              "followup (rewind-then-stop): the marker's live branch is kept");
        CHECK(fu.find(L"REWOUND") == std::wstring::npos && fu.find(L"ABANDONED") == std::wstring::npos,
              "followup (rewind-then-stop): the abandoned post-rewind tail is excluded (extension does NOT fire when nothing follows the marker)");
    }

    // (6) the REAL reference session (guarded): the 3-turn Test1/Test2/Test3 desktop session this
    // format was specified against (c0724e15, cwd C:\Users\ELI\Desktop). Resolved through the normal
    // projects glob so the suite stays machine-independent — absent => [info]-skip; present => pin
    // the real end-to-end shape (legend, the three ❯ turns, each ● the turn's FINAL reply, indents).
    {
        const std::wstring real = ResolveClaudeTranscriptPath(L"c0724e15-580d-49ed-9749-af1880fbe9dd");
        if (real.empty())
        {
            std::wprintf(L"  [info] reference session c0724e15 not on this machine -> live pin skipped\n");
        }
        else
        {
            const std::wstring fu = ReadConversationFollowupText(real, false, 0);
            CHECK(fu.rfind(L"<Legend>\n❯ The user message\n● The assistant message\n</Legend>\n\n❯ Test1\n● Hi Eli", 0) == 0,
                  "followup (live c0724e15): opens with the CLOSED legend + turn 1 (the final reply, not the thinking line)");
            CHECK(fu.find(L"\n\n❯ Test2\n● Still here") != std::wstring::npos,
                  "followup (live c0724e15): turn 2 folded (blank-line separated, reply glued)");
            CHECK(fu.find(L"\n\n❯ Test3\n● Got it") != std::wstring::npos,
                  "followup (live c0724e15): turn 3 folded");
            CHECK(fu.find(L"\n  What would you like to work on?") != std::wstring::npos,
                  "followup (live c0724e15): continuation lines indent 2 spaces under the marker");
            size_t userMarks = 0;
            for (size_t at = fu.find(L"\n❯ "); at != std::wstring::npos; at = fu.find(L"\n❯ ", at + 1))
            {
                ++userMarks;
            }
            CHECK(userMarks == 4, "followup (live c0724e15): exactly the legend line + the 3 real turns carry the user marker");
        }
    }

    std::error_code ec;
    std::filesystem::remove(std::filesystem::path{ p1 }, ec);
    std::filesystem::remove(std::filesystem::path{ p2 }, ec);
    std::filesystem::remove(std::filesystem::path{ p3 }, ec);
    std::filesystem::remove(std::filesystem::path{ p4 }, ec);
    std::filesystem::remove(std::filesystem::path{ p5 }, ec);
    std::filesystem::remove(std::filesystem::path{ pStale }, ec);
    std::filesystem::remove(std::filesystem::path{ pRewindStop }, ec);
}

// Agentmaster (HOOKS.md "Compaction") — the compaction / clear / resume lifecycle, pinned end to end.
// A /compact (manual or auto) is IN-PLACE: same conversation id, same .jsonl, a system/compact_boundary
// line whose parentUuid is NULL (the post-compaction chain starts there) and whose logicalParentUuid
// names the pre-compaction tail. Before this pass: (a) every reader that walks the live branch stopped at
// the boundary, so the summary panel, the prompt list/title, the copied Transcript + Followup and the
// plan-parent link all lost EVERYTHING before the last compaction (measured over the 193 compacted
// transcripts here: 99.2% of pre-compaction typed prompts off-branch; 11.0% after, and those are 97%
// genuine rewinds — the partial-compaction / preserved-tail / never-written-parent / re-append shapes
// below are all real, each taken from a live transcript); (b) the scanner read the silent 1-3+ minute compaction as a finished turn;
// (c) the "ctx" stayed at the pre-compaction size until the next assistant line; and (d) claude's
// presence heartbeat was trusted by pid alone (a recycled pid could lend a dead conversation its id) and
// never consulted for EXTERNAL rows (which therefore could not follow their own /clear). Each part is
// asserted here; the wire + state-machine halves live in TestWire / TestStateMachine /
// TestOrderedStateMachine, the Ctx sidecar half in TestSessionSearch.
void TestCompactionLifecycle()
{
    std::wprintf(L"Compaction / clear / resume lifecycle:\n");

    // (1) CompactionInFlight — the scanner's hold over the SILENT compaction window (nothing is written
    // to the transcript until the summary is in, while the tail still shows a terminal stop_reason).
    {
        const int64_t t0 = 1'790'000'000'000;
        CHECK(!CompactionInFlight(0, t0, L"busy"), "compaction window: none open (0) -> not in flight");
        CHECK(CompactionInFlight(t0, t0 + 1000, L"busy"), "compaction window: a just-opened window holds");
        CHECK(CompactionInFlight(t0, t0 + 1000, L"idle"),
              "compaction window: claude's 'idle' INSIDE the settle period does not release (it can be the stale pre-compaction heartbeat)");
        CHECK(!CompactionInFlight(t0, t0 + kCompactionPresenceSettleMs, L"idle"),
              "compaction window: 'idle' after the settle period releases (a cancelled / failed compaction fires no PostCompact)");
        CHECK(CompactionInFlight(t0, t0 + kCompactionPresenceSettleMs, L"busy"), "compaction window: 'busy' after the settle period keeps holding (a long summarization)");
        CHECK(CompactionInFlight(t0, t0 + kCompactionPresenceSettleMs, L"waiting"), "compaction window: 'waiting' is not at rest (only 'idle' releases)");
        CHECK(CompactionInFlight(t0, t0 + kCompactionPresenceSettleMs, L""), "compaction window: an unknown heartbeat keeps holding");
        CHECK(CompactionInFlight(t0, t0 + kCompactionHoldMaxMs - 1, L"busy"), "compaction window: just under the hard cap still holds");
        CHECK(!CompactionInFlight(t0, t0 + kCompactionHoldMaxMs, L"busy"), "compaction window: the hard cap releases a window whose closing hook was lost");
        CHECK(CompactionInFlight(t0, t0 - 500, L"idle"), "compaction window: a negative age (skewed clock) counts as just opened");
        CHECK(kCompactionHoldMaxMs > 313000, "compaction window: the cap sits above the longest compaction measured (313 s)");
    }

    // (2) The registry opens/closes the window from the hooks (SessionInfo::compactingSinceUnixMs).
    {
        SessionRegistry reg;
        auto s = MakeSession(L"cmpwin", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        HookMessage pre = Msg(L"cmpwin", HookEvent::PreCompact);
        pre.source = L"manual";
        pre.ts = 1'790'000'000'000;
        reg.OnHookEvent(pre);
        auto g = reg.Get(L"cmpwin");
        CHECK(g.has_value() && g->state == SessionState::Running && g->compactingSinceUnixMs == pre.ts,
              "registry: PreCompact(manual) at rest -> Running, and the window opens at the hook's FIRE time");
        CHECK(g.has_value() && CompactionInFlight(g->compactingSinceUnixMs, pre.ts + 60000, L"busy"),
              "registry: a minute into the compaction the scanner still holds it as working");
        HookMessage ups = UPS(L"cmpwin", L"typed while it compacted");
        ups.ts = pre.ts + 3000;
        reg.OnHookEvent(ups);
        g = reg.Get(L"cmpwin");
        CHECK(g.has_value() && g->compactingSinceUnixMs == pre.ts, "registry: a prompt typed DURING the compaction keeps the window open (claude is still summarizing)");
        HookMessage post = Msg(L"cmpwin", HookEvent::PostCompact);
        post.source = L"manual";
        post.ts = pre.ts + 90000;
        reg.OnHookEvent(post);
        g = reg.Get(L"cmpwin");
        CHECK(g.has_value() && g->compactingSinceUnixMs == 0, "registry: PostCompact closes the window");
        CHECK(g.has_value() && g->state == SessionState::Running, "registry: with the typed prompt queued behind it, the session stays Running (claude runs it next)");

        // An AUTO compaction mid-turn: the window opens, and the trailing SessionStart(compact) closes it
        // WITHOUT resetting the running turn to Idle (the blip that made the session READY mid-turn).
        auto t = MakeSession(L"cmpauto", SessionState::Running);
        t.live = true;
        reg.Upsert(t);
        HookMessage apre = Msg(L"cmpauto", HookEvent::PreCompact);
        apre.source = L"auto";
        apre.ts = 1'790'000'100'000;
        reg.OnHookEvent(apre);
        HookMessage astart = Msg(L"cmpauto", HookEvent::SessionStart);
        astart.source = L"compact";
        astart.ts = apre.ts + 120000;
        reg.OnHookEvent(astart);
        const auto a = reg.Get(L"cmpauto");
        CHECK(a.has_value() && a->state == SessionState::Running && a->compactingSinceUnixMs == 0,
              "registry: an auto-compaction's SessionStart(compact) closes the window and keeps the turn Running");
    }

    // (3) ParseTranscriptDelta reports the context a boundary reset to — only while it is the chunk's
    // LAST context-bearing line — and the boundary is never a turn event (never a phantom prompt).
    {
        const std::wstring big =
            LR"j({"type":"assistant","message":{"content":[{"type":"text","text":"a"}],"stop_reason":"end_turn","usage":{"input_tokens":1,"cache_creation_input_tokens":0,"cache_read_input_tokens":990000,"output_tokens":999}}})j" L"\n";
        const std::wstring boundary =
            LR"j({"type":"system","subtype":"compact_boundary","uuid":"b1","parentUuid":null,"logicalParentUuid":"x","compactMetadata":{"trigger":"auto","preTokens":991000,"postTokens":12846}})j" L"\n";
        const std::wstring after =
            LR"j({"type":"assistant","message":{"content":[{"type":"text","text":"c"}],"stop_reason":"end_turn","usage":{"input_tokens":5,"cache_creation_input_tokens":0,"cache_read_input_tokens":14000,"output_tokens":20}}})j" L"\n";
        const auto r1 = ParseTranscriptDelta(big + boundary);
        CHECK(r1.compactPostTokens == 12846, "delta: a compact_boundary after the last usage line reports its postTokens");
        bool phantomPrompt = false;
        for (const auto& ev : r1.events)
        {
            if (ev.kind == TranscriptEvent::Kind::UserPrompt)
            {
                phantomPrompt = true;
            }
        }
        CHECK(!phantomPrompt, "delta: the boundary emits no UserPrompt event (the scanner's bare else would read any unlisted kind as a human prompt)");
        CHECK(ParseTranscriptDelta(boundary + after).compactPostTokens == 0, "delta: a usage-bearing assistant line AFTER the boundary supersedes it (0 == keep the per-line value)");
        CHECK(ParseTranscriptDelta(big).compactPostTokens == 0, "delta: no boundary -> 0");
        const std::wstring oldBoundary =
            LR"j({"type":"system","subtype":"compact_boundary","uuid":"b0","parentUuid":null,"compactMetadata":{"trigger":"manual","preTokens":5000}})j" L"\n";
        CHECK(ParseTranscriptDelta(oldBoundary).compactPostTokens == 0, "delta: a boundary without postTokens (older Claude Code) reports 0 (the fold leaves the prior value)");
    }

    // (4) ActiveBranchUuids CROSSES compaction boundaries through logicalParentUuid.
    {
        const auto uuids = [](const std::string& s) { return ActiveBranchUuids(std::wstring{ s.begin(), s.end() }); };

        // (4a) one boundary: the pre-compaction chain is live again.
        const std::string one =
            R"j({"type":"user","userType":"external","uuid":"o1","parentUuid":null,"message":{"content":"old one"},"timestamp":"2026-09-20T08:00:00.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"o2","parentUuid":"o1","message":{"content":[{"type":"text","text":"old reply"}]},"timestamp":"2026-09-20T08:00:05.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"B","parentUuid":null,"logicalParentUuid":"o2","compactMetadata":{"trigger":"manual","preTokens":409797,"postTokens":5012},"timestamp":"2026-09-20T09:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"S","parentUuid":"B","message":{"content":"This session is being continued from a previous conversation..."},"timestamp":"2026-09-20T09:00:01.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"n1","parentUuid":"S","message":{"content":"new one"},"timestamp":"2026-09-20T09:05:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","lastPrompt":"new one","leafUuid":"n1"})j" "\n";
        const auto a1 = uuids(one);
        CHECK(a1.size() == 5 && a1.count(L"o1") && a1.count(L"o2") && a1.count(L"B") && a1.count(L"S") && a1.count(L"n1"),
              "active branch: the walk crosses the boundary into the pre-compaction chain (o1/o2 live)");

        // (4b) a branch REWOUND before the compaction stays excluded (the logical parent is the kept tail).
        const std::string rewound =
            R"j({"type":"user","userType":"external","uuid":"r1","parentUuid":null,"message":{"content":"q1"}})j" "\n"
            R"j({"type":"assistant","uuid":"r2","parentUuid":"r1","message":{"content":[{"type":"text","text":"a1"}]}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"x1","parentUuid":"r2","message":{"content":"abandoned"}})j" "\n"
            R"j({"type":"assistant","uuid":"x2","parentUuid":"x1","message":{"content":[{"type":"text","text":"abandoned reply"}]}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"r3","parentUuid":"r2","message":{"content":"kept"}})j" "\n"
            R"j({"type":"assistant","uuid":"r4","parentUuid":"r3","message":{"content":[{"type":"text","text":"kept reply"}]}})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"RB","parentUuid":null,"logicalParentUuid":"r4","compactMetadata":{"trigger":"auto"}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"r5","parentUuid":"RB","message":{"content":"after"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"r5"})j" "\n";
        const auto a2 = uuids(rewound);
        CHECK(a2.count(L"r1") && a2.count(L"r2") && a2.count(L"r3") && a2.count(L"r4") && a2.count(L"RB") && a2.count(L"r5"),
              "active branch: the kept pre-compaction chain is live across the boundary");
        CHECK(a2.count(L"x1") == 0 && a2.count(L"x2") == 0, "active branch: a branch rewound away BEFORE the compaction stays excluded");

        // (4c) a STALE marker written before an auto-compaction (the same turn streams on after it): the
        // anchor extension now reaches the marked leaf THROUGH the boundary, so the live post-compaction
        // tail is not orphaned (before, the whole post-compaction conversation read as off-branch).
        const std::string stale =
            R"j({"type":"user","userType":"external","uuid":"s1","parentUuid":null,"message":{"content":"long task"}})j" "\n"
            R"j({"type":"assistant","uuid":"s2","parentUuid":"s1","message":{"content":[{"type":"text","text":"working"}]}})j" "\n"
            R"j({"type":"last-prompt","lastPrompt":"long task","leafUuid":"s2"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"SB","parentUuid":null,"logicalParentUuid":"s2","compactMetadata":{"trigger":"auto"}})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"SS","parentUuid":"SB","message":{"content":"This session is being continued..."}})j" "\n"
            R"j({"type":"assistant","uuid":"s3","parentUuid":"SS","message":{"content":[{"type":"text","text":"done after compaction"}]}})j" "\n";
        const auto a3 = uuids(stale);
        CHECK(a3.count(L"s3") && a3.count(L"SS") && a3.count(L"SB") && a3.count(L"s2") && a3.count(L"s1"),
              "active branch: a stale pre-compaction marker is extended THROUGH the boundary to the live tail");

        // (4d) two compactions: both are crossed.
        const std::string two =
            R"j({"type":"user","userType":"external","uuid":"d1","parentUuid":null,"message":{"content":"first"},"timestamp":"2026-09-20T07:00:00.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"D1","parentUuid":null,"logicalParentUuid":"d1","compactMetadata":{"trigger":"auto","preTokens":170000,"postTokens":9000},"timestamp":"2026-09-20T07:30:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"d2","parentUuid":"D1","message":{"content":"second"},"timestamp":"2026-09-20T08:00:00.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"D2","parentUuid":null,"logicalParentUuid":"d2","compactMetadata":{"trigger":"manual","preTokens":150000,"postTokens":8000},"timestamp":"2026-09-20T08:30:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"d3","parentUuid":"D2","message":{"content":"third"},"timestamp":"2026-09-20T09:00:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"d3"})j" "\n";
        const auto a4 = uuids(two);
        CHECK(a4.size() == 5 && a4.count(L"d1") && a4.count(L"d2") && a4.count(L"d3"), "active branch: every compaction on the chain is crossed");

        // (4e) a boundary WITHOUT logicalParentUuid (1 of 405 measured, an older writer) crosses through
        // its PRE-BOUNDARY LEAF — here the last node written before it (no marker precedes it).
        const std::string legacy =
            R"j({"type":"user","userType":"external","uuid":"l1","parentUuid":null,"message":{"content":"before"}})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"LB","parentUuid":null,"compactMetadata":{"trigger":"manual"}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"l2","parentUuid":"LB","message":{"content":"after"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"l2"})j" "\n";
        const auto a5 = uuids(legacy);
        CHECK(a5.size() == 3 && a5.count(L"LB") && a5.count(L"l2") && a5.count(L"l1"), "active branch: a boundary with no logicalParentUuid crosses via the node written before it");

        // (4f) a malformed logical parent pointing at the boundary's own DESCENDANT (a copied continuation
        // file really writes this: its preserved tail is re-written after the boundary) terminates —
        // the visited set is the cycle guard — and a self-reference is ignored at parse.
        const std::string cyc =
            R"j({"type":"system","subtype":"compact_boundary","uuid":"CB","parentUuid":null,"logicalParentUuid":"c2"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"c1","parentUuid":"CB","message":{"content":"x"}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"c2","parentUuid":"c1","message":{"content":"y"}})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"SELF","parentUuid":null,"logicalParentUuid":"SELF"})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"c2"})j" "\n";
        const auto a6 = uuids(cyc);
        CHECK(a6.size() == 3 && a6.count(L"c2") && a6.count(L"c1") && a6.count(L"CB") && a6.count(L"SELF") == 0,
              "active branch: a logical parent that loops back into the chain terminates (cycle-guarded); an unrelated self-referencing root stays out");

        // (4g) the CURRENT auto-compaction shape (Claude Code 2.1.280, measured on 2026-09-24): the
        // preserved TAIL is written AFTER the summary (a child of it), and the logical parent == that
        // tail — so neither leads back. The preserved LIST (and the pre-boundary leaf) do.
        const std::string preservedTail =
            R"j({"type":"user","userType":"external","uuid":"p1","parentUuid":null,"message":{"content":"early"}})j" "\n"
            R"j({"type":"assistant","uuid":"p2","parentUuid":"p1","message":{"content":[{"type":"text","text":"ok"}]}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"p3","parentUuid":"p2","message":{"content":"kept prompt"}})j" "\n"
            R"j({"type":"assistant","uuid":"p4","parentUuid":"p3","message":{"content":[{"type":"text","text":"kept reply"}]}})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"PB","parentUuid":null,"logicalParentUuid":"p5","compactMetadata":{"trigger":"auto","preservedSegment":{"headUuid":"p3","anchorUuid":"PS","tailUuid":"p5"},"preservedMessages":{"anchorUuid":"PS","uuids":["p3","p4","p5"]}}})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"PS","parentUuid":"PB","message":{"content":"This session is being continued..."}})j" "\n"
            R"j({"type":"attachment","uuid":"p5","parentUuid":"PS"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"p6","parentUuid":"p5","message":{"content":"after"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"p6"})j" "\n";
        const auto a7 = uuids(preservedTail);
        CHECK(a7.count(L"p1") && a7.count(L"p2") && a7.count(L"p3") && a7.count(L"p4") && a7.count(L"p5") && a7.count(L"p6"),
              "active branch: a preserved tail written after the summary still reaches the history (via the preserved list)");

        // (4h) a "summarize from here" PARTIAL compaction: it KEPT the early messages (logical parent + the
        // preserved list name them) and summarized the MIDDLE — only the pre-boundary leaf reaches that.
        const std::string partial =
            R"j({"type":"user","userType":"external","uuid":"e1","parentUuid":null,"message":{"content":"kept early"}})j" "\n"
            R"j({"type":"assistant","uuid":"e2","parentUuid":"e1","message":{"content":[{"type":"text","text":"early reply"}]}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"m1","parentUuid":"e2","message":{"content":"summarized middle"}})j" "\n"
            R"j({"type":"assistant","uuid":"m2","parentUuid":"m1","message":{"content":[{"type":"text","text":"middle reply"}]}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"m2"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"QB","parentUuid":null,"logicalParentUuid":"e2","compactMetadata":{"trigger":"manual","messagesSummarized":2,"preservedMessages":{"anchorUuid":"QS","uuids":["e1","e2"]}}})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"QS","parentUuid":"QB","message":{"content":"This session is being continued..."}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"q1","parentUuid":"QS","message":{"content":"after partial"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"q1"})j" "\n";
        const auto a8 = uuids(partial);
        CHECK(a8.count(L"m1") && a8.count(L"m2") && a8.count(L"e1") && a8.count(L"e2") && a8.count(L"q1"),
              "active branch: the middle a 'summarize from here' compaction folded away is reached through the pre-boundary leaf");

        // (4i) the logical parent was never written to disk: the leaf MARKER in force before the boundary
        // names the pre-compaction tip. A sidechain line written just before the boundary is never taken
        // as that tip (an inlined subagent chain is not the conversation).
        const std::string ghost =
            R"j({"type":"user","userType":"external","uuid":"g1","parentUuid":null,"message":{"content":"before"}})j" "\n"
            R"j({"type":"assistant","uuid":"g2","parentUuid":"g1","message":{"content":[{"type":"text","text":"reply"}]}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"g2"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"GB","parentUuid":null,"logicalParentUuid":"NEVER-WRITTEN","compactMetadata":{"trigger":"manual"}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"g3","parentUuid":"GB","message":{"content":"after"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"g3"})j" "\n";
        const auto a9 = uuids(ghost);
        CHECK(a9.count(L"g1") && a9.count(L"g2") && a9.count(L"g3"), "active branch: an absent logical parent falls back to the leaf marker written before the boundary");
        const std::string side =
            R"j({"type":"user","userType":"external","uuid":"h1","parentUuid":null,"message":{"content":"before"}})j" "\n"
            R"j({"type":"user","userType":"external","isSidechain":true,"uuid":"sc1","parentUuid":null,"message":{"content":"subagent task"}})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"HB","parentUuid":null,"compactMetadata":{"trigger":"auto"}})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"h2","parentUuid":"HB","message":{"content":"after"}})j" "\n"
            R"j({"type":"last-prompt","leafUuid":"h2"})j" "\n";
        const auto a10 = uuids(side);
        CHECK(a10.count(L"h1") && a10.count(L"sc1") == 0, "active branch: the pre-boundary tail skips an inlined sidechain line");

        // (4j) a legacy resume RE-APPENDED the whole history (the same uuids + parents again, Claude Code
        // <= 2.1.147): the walk is unaffected (a set; duplicate edges collapse).
        const std::string reappended = one + std::string{ R"j({"type":"user","userType":"external","uuid":"o1","parentUuid":null,"message":{"content":"old one"},"timestamp":"2026-09-20T08:00:00.000Z"})j" "\n" } +
                                       R"j({"type":"assistant","uuid":"o2","parentUuid":"o1","message":{"content":[{"type":"text","text":"old reply"}]},"timestamp":"2026-09-20T08:00:05.000Z"})j" "\n"
                                       R"j({"type":"last-prompt","leafUuid":"n1"})j" "\n";
        const auto a11 = uuids(reappended);
        CHECK(a11.size() == 5 && a11.count(L"o1") && a11.count(L"n1"), "active branch: a re-appended history changes nothing");
    }

    // (5) The DISPLAY readers over a compacted plan-restart child (the real shape: the compact SUMMARY
    // also says "read the full transcript at: <SELF>.jsonl").
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_compactlife_" + std::to_wstring(::GetCurrentProcessId());
        const std::string parentId = "aaaaaaaa-1111-4111-8111-aaaaaaaaaaaa";
        const std::string selfId = "bbbbbbbb-2222-4222-8222-bbbbbbbbbbbb";
        const std::string compacted =
            R"j({"type":"user","userType":"external","uuid":"c1","parentUuid":null,"message":{"content":"Implement the plan\nread the full transcript at: C:\\Users\\x\\.claude\\projects\\K--p\\)j" + parentId + R"j(.jsonl"},"timestamp":"2026-09-20T08:00:00.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"c2","parentUuid":"c1","message":{"content":[{"type":"text","text":"Reading it"},{"type":"tool_use","id":"t1","name":"Read","input":{"file_path":"K:\\proj\\PreCompact.cs"}}]},"timestamp":"2026-09-20T08:00:05.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"c3","parentUuid":"c2","message":{"content":[{"type":"tool_result","tool_use_id":"t1","content":"ok"}]},"timestamp":"2026-09-20T08:00:06.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"CB","parentUuid":null,"logicalParentUuid":"c3","compactMetadata":{"trigger":"auto","preTokens":180000,"postTokens":9000},"timestamp":"2026-09-20T09:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"CS","parentUuid":"CB","message":{"content":"This session is being continued from a previous conversation that ran out of context.\nIf you need specifics, read the full transcript at: C:\\Users\\x\\.claude\\projects\\K--p\\)j" + selfId + R"j(.jsonl"},"timestamp":"2026-09-20T09:00:01.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"c4","parentUuid":"CS","message":{"content":[{"type":"text","text":"Continuing"},{"type":"tool_use","id":"t2","name":"Edit","input":{"file_path":"K:\\proj\\PostCompact.cs"}}]},"timestamp":"2026-09-20T09:00:10.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"c5","parentUuid":"c4","message":{"content":"now the tests"},"timestamp":"2026-09-20T09:05:00.000Z"})j" "\n"
            R"j({"type":"last-prompt","lastPrompt":"now the tests","leafUuid":"c5"})j" "\n";

        const std::wstring p = base + L"_c.jsonl";
        MakeJsonl(p, compacted, 3000, 1000);
        const auto s = AnalyzeSessionTranscript(p, 0);
        const std::wstring wParent{ parentId.begin(), parentId.end() };
        CHECK(s.parentSessionId == wParent,
              "summary: the plan-parent link comes from the TRUE first prompt (not the compact summary's read-the-transcript-at-<self>)");
        CHECK(s.firstTs == L"2026-09-20T08:00:00.000Z", "summary: the session start (duration) spans the compaction");
        // A plain scan (no <algorithm> dependency in this unity-built TU).
        const auto listed = [](const std::vector<std::wstring>& list, const wchar_t* label) {
            for (const auto& item : list)
            {
                if (item == label)
                {
                    return true;
                }
            }
            return false;
        };
        CHECK(listed(s.filesRead, L"PreCompact.cs"), "summary: a file read BEFORE the compaction stays in Files Read");
        CHECK(listed(s.filesEdited, L"PostCompact.cs"), "summary: a file edited after the compaction is in Files Edited");
        CHECK(s.userMsgs.size() == 1 && s.userMsgs[0] == L"now the tests",
              "summary: Messages is still the CURRENT segment (restarted at the on-branch boundary — no duplicate of the previous session)");
        CHECK(s.compacted && s.previousSegments.size() == 1 && !s.previousSegments[0].userMsgs.empty() &&
                  s.previousSegments[0].userMsgs[0].rfind(L"Implement the plan", 0) == 0,
              "summary: the pre-compaction prompt surfaces once, as the previous session");

        // A truncated HEAD read never cuts (it gets no previousSegments, so a cut would drop prompts).
        const auto h = AnalyzeSessionTranscript(p, 1u << 20);
        CHECK(h.userMsgs.size() == 2 && h.previousSegments.empty(), "summary (head read): no segment cut — every prompt in the window stays listed");

        // The copied Transcript + Followup span the whole conversation (the summary bridge excluded).
        const std::wstring convo = ReadConversationText(p, false, 0);
        CHECK(convo.find(L"Implement the plan") != std::wstring::npos && convo.find(L"Reading it") != std::wstring::npos &&
                  convo.find(L"now the tests") != std::wstring::npos,
              "transcript copy: the pre-compaction turns are included again");
        CHECK(convo.find(L"being continued") == std::wstring::npos, "transcript copy: the compact summary bridge is still excluded");
        const std::wstring fu = ReadConversationFollowupText(p, false, 0);
        CHECK(fu.find(L"Implement the plan") != std::wstring::npos && fu.find(L"now the tests") != std::wstring::npos,
              "followup copy: the pre-compaction turns are included again");

        // The title + prompt list (the External rows, the read-only plan) keep the conversation's TRUE start.
        const std::wstring projectsDir = base + L"_proj";
        const std::wstring cwd = L"K:\\proj";
        const std::wstring sub = projectsDir + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ecMk;
        std::filesystem::create_directories(std::filesystem::path{ sub }, ecMk);
        const std::wstring wSelf{ selfId.begin(), selfId.end() };
        MakeJsonl(sub + L"\\" + wSelf + L".jsonl", compacted, 3000, 1000);
        const auto ti = ReadTranscriptInfoIn(projectsDir, cwd, wSelf, 0, 1000);
        CHECK(TranscriptDisplayTitle(ti) == L"Implement the plan", "title: a compacted conversation keeps its TRUE first prompt as title");
        CHECK(ti.userPrompts.size() == 2 && ti.userPrompts[1] == L"now the tests", "title: the prompt list spans the compaction");

        // No leaf marker (keep-all): the Messages list restarts at the boundary too, so the previous
        // session is never listed twice.
        const std::string noMarker = compacted.substr(0, compacted.rfind(R"j({"type":"last-prompt")j"));
        const std::wstring pn = base + L"_n.jsonl";
        MakeJsonl(pn, noMarker, 3000, 1000);
        const auto sn = AnalyzeSessionTranscript(pn, 0);
        CHECK(sn.userMsgs.size() == 1 && sn.userMsgs[0] == L"now the tests" && sn.previousSegments.size() == 1,
              "summary (no marker): the current segment + one previous session, no duplicate");

        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ p }, ec);
        std::filesystem::remove(std::filesystem::path{ pn }, ec);
        std::filesystem::remove_all(std::filesystem::path{ projectsDir }, ec);
    }

    // (5b) A legacy resume (Claude Code <= 2.1.147) RE-APPENDED the whole history — boundary included —
    // before the conversation went on. Every display reader keeps each message ONCE, at its first
    // (authentic) position: no doubled prompts/turns, and the copied boundary never splits off a bogus
    // extra "previous session" nor re-cuts the current Messages list.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring base = std::wstring{ tmp } + L"am_reappend_" + std::to_wstring(::GetCurrentProcessId());
        const std::string history =
            R"j({"type":"user","userType":"external","uuid":"r1","parentUuid":null,"message":{"content":"first prompt"},"timestamp":"2026-05-22T08:00:00.000Z"})j" "\n"
            R"j({"type":"assistant","uuid":"r2","parentUuid":"r1","message":{"content":[{"type":"text","text":"first reply"}]},"timestamp":"2026-05-22T08:00:05.000Z"})j" "\n"
            R"j({"type":"system","subtype":"compact_boundary","uuid":"RB","parentUuid":null,"logicalParentUuid":"r2","compactMetadata":{"trigger":"manual","preTokens":150000,"postTokens":7000},"timestamp":"2026-05-22T09:00:00.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","isCompactSummary":true,"uuid":"RS","parentUuid":"RB","message":{"content":"This session is being continued..."},"timestamp":"2026-05-22T09:00:01.000Z"})j" "\n"
            R"j({"type":"user","userType":"external","uuid":"r3","parentUuid":"RS","message":{"content":"second prompt"},"timestamp":"2026-05-22T09:05:00.000Z"})j" "\n";
        const std::string reappended = history + history + // the resume's verbatim re-append
                                       R"j({"type":"assistant","uuid":"r4","parentUuid":"r3","message":{"content":[{"type":"text","text":"second reply"}]},"timestamp":"2026-05-23T10:00:00.000Z"})j" "\n"
                                       R"j({"type":"user","userType":"external","uuid":"r5","parentUuid":"r4","message":{"content":"third prompt"},"timestamp":"2026-05-23T10:05:00.000Z"})j" "\n"
                                       R"j({"type":"last-prompt","leafUuid":"r5"})j" "\n";
        const std::wstring p = base + L"_r.jsonl";
        MakeJsonl(p, reappended, 4000, 1000);

        const auto segs = CollectConversationSegments(std::wstring{ reappended.begin(), reappended.end() });
        CHECK(segs.size() == 2 && segs[0].userMsgs.size() == 1 && segs[1].userMsgs.size() == 2,
              "re-append: the copied boundary splits no extra segment (2 segments: 1 previous + the current)");
        const auto s = AnalyzeSessionTranscript(p, 0);
        CHECK(s.userMsgs.size() == 2 && s.userMsgs[0] == L"second prompt" && s.userMsgs[1] == L"third prompt",
              "re-append: the current Messages list is cut at the boundary's FIRST occurrence only");
        CHECK(s.previousSegments.size() == 1 && s.previousSegments[0].userMsgs.size() == 1 && s.previousSegments[0].userMsgs[0] == L"first prompt",
              "re-append: the previous session is listed once");
        const std::wstring convo = ReadConversationText(p, false, 0);
        const auto count = [](const std::wstring& hay, const wchar_t* needle) {
            size_t n = 0;
            for (size_t at = hay.find(needle); at != std::wstring::npos; at = hay.find(needle, at + 1))
            {
                ++n;
            }
            return n;
        };
        CHECK(count(convo, L"first prompt") == 1 && count(convo, L"second prompt") == 1 && count(convo, L"third prompt") == 1,
              "re-append: the copied Transcript carries every message exactly once");
        const std::wstring fu = ReadConversationFollowupText(p, false, 0);
        CHECK(count(fu, L"first prompt") == 1 && count(fu, L"second prompt") == 1, "re-append: the Followup brief carries every turn exactly once");

        const std::wstring projectsDir = base + L"_proj";
        const std::wstring cwd = L"K:\\reappend";
        const std::wstring sub = projectsDir + L"\\" + EncodeCwdToProjectDir(cwd);
        std::error_code ecMk;
        std::filesystem::create_directories(std::filesystem::path{ sub }, ecMk);
        const std::wstring sid = L"cccccccc-3333-4333-8333-cccccccccccc";
        MakeJsonl(sub + L"\\" + sid + L".jsonl", reappended, 4000, 1000);
        const auto ti = ReadTranscriptInfoIn(projectsDir, cwd, sid, 0, 1000);
        CHECK(ti.userPrompts.size() == 3 && ti.userPrompts[0] == L"first prompt" && ti.userPrompts[2] == L"third prompt",
              "re-append: the prompt list has no duplicates");

        std::error_code ec;
        std::filesystem::remove(std::filesystem::path{ p }, ec);
        std::filesystem::remove_all(std::filesystem::path{ projectsDir }, ec);
    }

    // (6) Presence identity: `procStart` (the raw process FILETIME claude writes as a decimal string)
    // is decoded exactly like FileTimeToUnixMs, and a row is trusted only for ITS process.
    {
        // 134347853746656012 - 116444736000000000 = 17903117746656012 ticks -> /10000 (truncated).
        CHECK(PresenceProcStartToUnixMs(L"134347853746656012") == 1790311774665, "presence: procStart decodes like FileTimeToUnixMs (a live row's value)");
        CHECK(PresenceProcStartToUnixMs(L"") == 0 && PresenceProcStartToUnixMs(L"12a4") == 0 && PresenceProcStartToUnixMs(L"-1") == 0,
              "presence: an empty / non-digit procStart reads 0 (unknown)");
        CHECK(PresenceProcStartToUnixMs(L"99999999999999999999") == 0, "presence: an overflowing procStart reads 0 (never a wrapped value)");
        CHECK(PresenceProcStartToUnixMs(L"123456789012345678901") == 0, "presence: a 21-digit procStart reads 0");
        CHECK(PresenceProcStartToUnixMs(L"100") == 0, "presence: a pre-1970 FILETIME reads 0");

        SessionPresenceRow r;
        r.procStartUnixMs = 1790311774665;
        r.startedAtMs = 1790311775872; // 1.2 s after creation, as measured live
        CHECK(PresenceRowMatchesProcess(r, 1790311774665), "presence: the exact procStart matches its process");
        CHECK(PresenceRowMatchesProcess(r, 1790311774666), "presence: a 1 ms rounding edge still matches");
        CHECK(!PresenceRowMatchesProcess(r, 1790311774668),
              "presence: a different process on the same pid is rejected even though startedAt would fit the legacy window");
        CHECK(PresenceRowMatchesProcess(r, 0), "presence: an unknown process start (denied query) accepts");

        SessionPresenceRow legacy; // an older claude: no procStart, startedAt only
        const int64_t start = 1'000'000'000;
        legacy.startedAtMs = start + 1200;
        CHECK(PresenceRowMatchesProcess(legacy, start), "presence (legacy): startedAt shortly after creation matches");
        legacy.startedAtMs = start - kPresenceStartedAtEarlySkewMs;
        CHECK(PresenceRowMatchesProcess(legacy, start), "presence (legacy): the early-skew bound is inclusive");
        legacy.startedAtMs = start - kPresenceStartedAtEarlySkewMs - 1;
        CHECK(!PresenceRowMatchesProcess(legacy, start), "presence (legacy): a file started well BEFORE the process belongs to a previous pid owner");
        legacy.startedAtMs = start + kPresenceStartedAtLateSkewMs + 1;
        CHECK(!PresenceRowMatchesProcess(legacy, start), "presence (legacy): a file started long AFTER the process is not its registration");
        legacy.startedAtMs = 0;
        CHECK(!PresenceRowMatchesProcess(legacy, start), "presence (legacy): no startedAt and no procStart fails a known process start (as before)");

        // The raw read decodes the string form, and never trusts a rounded numeric form.
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring presDir = std::wstring{ tmp } + L"am_presence_ps_" + std::to_wstring(::GetCurrentProcessId());
        std::error_code ec;
        std::filesystem::create_directories(std::filesystem::path{ presDir }, ec);
        MakeJsonl(presDir + L"\\4242.json", "{\"pid\":4242,\"sessionId\":\"s-str\",\"startedAt\":1790311775872,\"procStart\":\"134347853746656012\",\"status\":\"idle\"}", 1, 1);
        MakeJsonl(presDir + L"\\4343.json", "{\"pid\":4343,\"sessionId\":\"s-num\",\"startedAt\":1790311775872,\"procStart\":134347853746656012,\"status\":\"busy\"}", 1, 1);
        const auto rows = ReadSessionPresenceIn(presDir);
        int64_t strMs = -1, numMs = -1;
        for (const auto& row : rows)
        {
            if (row.pid == 4242)
            {
                strMs = row.procStartUnixMs;
            }
            if (row.pid == 4343)
            {
                numMs = row.procStartUnixMs;
            }
        }
        CHECK(strMs == 1790311774665, "presence read: the string procStart is decoded onto the row");
        CHECK(numMs == 0, "presence read: a numeric procStart (would be rounded by a double) reads 0 -> the startedAt fallback");
        std::filesystem::remove_all(std::filesystem::path{ presDir }, ec);
    }
}

// Polls `pred` every 20 ms until it holds or `budgetMs` elapses — the live-watcher assertions wait on a
// background thread's notification (measured ~0.4 ms for Claude's write shape; the budget is generous so a
// loaded CI box cannot flake). Returns the predicate's final value.
static bool WaitUntil(const std::function<bool()>& pred, int budgetMs)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(budgetMs);
    for (;;)
    {
        if (pred())
        {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

// Agentmaster (HOOKS.md "Transcript watcher" — the 2026-09-25 35%-of-a-core scanner): the pure path
// classification, the pure index bookkeeping, the scanner's refresh predicates, and a REAL
// ReadDirectoryChangesW watcher on a scratch tree (subtree on) that must index what exists before it starts,
// follow creates / appends / side files / deletes / folder renames, report per-session change sequences, and
// stay unhealthy (the scanner then polls) on a root that does not exist.
void TestTranscriptWatcher()
{
    std::wprintf(L"Transcript watcher (ReadDirectoryChangesW over projects\\, subtree) + the scanner's refresh gates:\n");

    // --- ClassifyProjectsRelativePath (pure) ---
    {
        const auto t = ClassifyProjectsRelativePath(L"C--proj\\11111111-2222-3333-4444-555555555555.jsonl");
        CHECK(t.kind == ProjectsPathKind::Transcript && t.projectDir == L"C--proj" && t.sessionId == L"11111111-2222-3333-4444-555555555555" &&
                  t.fileName == L"11111111-2222-3333-4444-555555555555.jsonl",
              "watch classify: <proj>\\<id>.jsonl is a transcript named by its stem");
        const auto up = ClassifyProjectsRelativePath(L"C--proj\\ABCDEF00-2222-3333-4444-555555555555.JSONL");
        CHECK(up.kind == ProjectsPathKind::Transcript && up.sessionId == L"abcdef00-2222-3333-4444-555555555555" &&
                  up.fileName == L"ABCDEF00-2222-3333-4444-555555555555.JSONL",
              "watch classify: the id is lowercased (the key), the file name keeps its case (the path)");
        const auto slash = ClassifyProjectsRelativePath(L"C--proj/abc.jsonl");
        CHECK(slash.kind == ProjectsPathKind::Transcript && slash.sessionId == L"abc", "watch classify: a forward slash separates too");
        const auto sub = ClassifyProjectsRelativePath(L"C--proj\\ABC\\subagents\\agent-a1.jsonl");
        CHECK(sub.kind == ProjectsPathKind::SideFile && sub.sessionId == L"abc", "watch classify: <proj>\\<id>\\subagents\\... is side activity of <id>");
        const auto tr = ClassifyProjectsRelativePath(L"C--proj\\abc\\tool-results\\toolu_1.txt");
        CHECK(tr.kind == ProjectsPathKind::SideFile && tr.sessionId == L"abc", "watch classify: <proj>\\<id>\\tool-results\\... is side activity of <id>");
        const auto sideDir = ClassifyProjectsRelativePath(L"C--proj\\abc");
        CHECK(sideDir.kind == ProjectsPathKind::SideFile && sideDir.sessionId == L"abc", "watch classify: the <id> side folder itself is side activity");
        const auto proj = ClassifyProjectsRelativePath(L"C--proj");
        CHECK(proj.kind == ProjectsPathKind::ProjectDir && proj.projectDir == L"C--proj", "watch classify: a single component is a project folder");
        CHECK(ClassifyProjectsRelativePath(L"stray.jsonl").kind == ProjectsPathKind::Ignored, "watch classify: a .jsonl directly under projects\\ is not a transcript (the folder walk never looked there)");
        CHECK(ClassifyProjectsRelativePath(L"C--proj\\abc\\memory\\x.md").kind == ProjectsPathKind::Ignored, "watch classify: deeper non-side content is ignored");
        CHECK(ClassifyProjectsRelativePath(L"").kind == ProjectsPathKind::Ignored, "watch classify: an empty name is ignored");
        CHECK(ClassifyProjectsRelativePath(L"C--proj\\.jsonl").kind != ProjectsPathKind::Transcript, "watch classify: a bare '.jsonl' has no stem, so it is not a transcript");
        const auto dbl = ClassifyProjectsRelativePath(L"C--proj\\\\abc.jsonl\\");
        CHECK(dbl.kind == ProjectsPathKind::Transcript && dbl.sessionId == L"abc", "watch classify: doubled / trailing separators are tolerated");
    }

    // --- TranscriptIndex (pure bookkeeping) ---
    {
        const std::wstring root = L"R:\\projects";
        TranscriptIndex ix;
        uint64_t ts = 0;
        uint64_t ss = 0;
        ix.SequencesFor(L"s1", ts, ss);
        CHECK(ts == 0 && ss == 0 && ix.Resolve(L"s1").empty(), "watch index: an id never seen resolves to nothing, sequences 0/0");

        CHECK(ix.Apply(ProjectsChangeAction::Added, L"P1\\s1.jsonl", root).empty(), "watch index: a transcript ADD needs no folder walk");
        CHECK(ix.Resolve(L"s1") == L"R:\\projects\\P1\\s1.jsonl" && ix.Resolve(L"S1") == L"R:\\projects\\P1\\s1.jsonl", "watch index: ADD indexes root\\proj\\file, looked up case-insensitively");
        ix.SequencesFor(L"s1", ts, ss);
        const uint64_t afterAdd = ts;
        CHECK(afterAdd > 0 && ss == 0 && ix.TranscriptCount() == 1, "watch index: ADD bumps the transcript sequence only");

        ix.Apply(ProjectsChangeAction::Modified, L"P1\\s1.jsonl", root);
        ix.SequencesFor(L"s1", ts, ss);
        CHECK(ts > afterAdd && ix.Resolve(L"s1") == L"R:\\projects\\P1\\s1.jsonl" && ix.TranscriptCount() == 1, "watch index: an append (MODIFIED) bumps the sequence, keeps the path");

        ix.Apply(ProjectsChangeAction::Modified, L"P2\\s2.jsonl", root);
        CHECK(ix.Resolve(L"s2") == L"R:\\projects\\P2\\s2.jsonl", "watch index: a MODIFIED for a never-added file indexes it (a missed ADD is recovered, not dropped)");

        ix.Apply(ProjectsChangeAction::Modified, L"P1\\s1\\subagents\\agent-x.jsonl", root);
        uint64_t ts2 = 0;
        uint64_t ss2 = 0;
        ix.SequencesFor(L"s1", ts2, ss2);
        CHECK(ts2 == ts && ss2 > 0, "watch index: side activity bumps ONLY the side sequence");

        // The same id in two project folders (a resumed conversation copied across cwds): the pick is the
        // case-insensitively smallest path, the order the legacy NTFS walk met its first match in.
        ix.Apply(ProjectsChangeAction::Added, L"a-first\\s1.jsonl", root);
        CHECK(ix.Resolve(L"s1") == L"R:\\projects\\a-first\\s1.jsonl" && ix.TranscriptCount() == 3, "watch index: a duplicate id resolves to the case-insensitively first folder");
        ix.Apply(ProjectsChangeAction::Removed, L"a-first\\s1.jsonl", root);
        CHECK(ix.Resolve(L"s1") == L"R:\\projects\\P1\\s1.jsonl" && ix.TranscriptCount() == 2, "watch index: removing that copy falls back to the other");

        // Renames: the old name leaves, the new one arrives.
        ix.Apply(ProjectsChangeAction::RenamedOld, L"P2\\s2.jsonl", root);
        ix.Apply(ProjectsChangeAction::RenamedNew, L"P2\\s2b.jsonl", root);
        CHECK(ix.Resolve(L"s2").empty() && ix.Resolve(L"s2b") == L"R:\\projects\\P2\\s2b.jsonl", "watch index: a rename moves the index from the old id to the new one");

        // Folder-level events: removal drops every transcript inside; creation asks the caller to walk it;
        // the folder's own last-write MODIFIED (every child change moves it) is ignored.
        CHECK(ix.Apply(ProjectsChangeAction::Modified, L"P1", root).empty() && ix.Resolve(L"s1") == L"R:\\projects\\P1\\s1.jsonl",
              "watch index: a project folder's MODIFIED record changes nothing");
        CHECK(ix.Apply(ProjectsChangeAction::Added, L"P9", root) == L"P9", "watch index: a created project folder is handed back for a walk");
        CHECK(ix.Apply(ProjectsChangeAction::RenamedNew, L"P8", root) == L"P8", "watch index: a folder renamed IN is handed back for a walk (its files report nothing)");
        ix.SequencesFor(L"s1", ts, ss);
        ix.Apply(ProjectsChangeAction::Removed, L"p1", root); // case-insensitive folder match
        uint64_t tsGone = 0;
        uint64_t ssGone = 0;
        ix.SequencesFor(L"s1", tsGone, ssGone);
        CHECK(ix.Resolve(L"s1").empty() && tsGone > ts, "watch index: a removed project folder drops its transcripts (and bumps their sequences)");

        // A full re-index clears paths but must never REUSE a sequence the scanner already recorded.
        ix.Apply(ProjectsChangeAction::Added, L"P3\\s3.jsonl", root);
        ix.SequencesFor(L"s3", ts, ss);
        ix.ClearPaths();
        uint64_t tsClr = 0;
        uint64_t ssClr = 0;
        ix.SequencesFor(L"s3", tsClr, ssClr);
        CHECK(ix.TranscriptCount() == 0 && ix.Resolve(L"s3").empty() && tsClr > ts, "watch index: ClearPaths empties the index and keeps sequences counting");
        CHECK(ix.Apply(ProjectsChangeAction::Added, L"stray.jsonl", root).empty() && ix.TranscriptCount() == 0, "watch index: ignored names change nothing");
    }

    // --- the scanner's refresh predicates (pure) ---
    {
        // Unhealthy / no cache / an epoch or sequence change / a HOT session => refresh (the classic per-pass stat).
        CHECK(ShouldRefreshTranscriptStat(false, true, false, false, false, 0), "stat gate: no healthy watcher -> stat every pass (the old behavior)");
        CHECK(ShouldRefreshTranscriptStat(true, false, false, false, false, 0), "stat gate: nothing cached -> stat");
        CHECK(ShouldRefreshTranscriptStat(true, true, true, false, false, 0), "stat gate: the watcher re-indexed -> stat");
        CHECK(ShouldRefreshTranscriptStat(true, true, false, true, false, 0), "stat gate: the watcher saw a change -> stat");
        CHECK(ShouldRefreshTranscriptStat(true, true, false, false, true, 0), "stat gate: a HOT session keeps its per-pass stat");
        CHECK(!ShouldRefreshTranscriptStat(true, true, false, false, false, kScanColdResyncMs - 1), "stat gate: a cold, unchanged session reuses its cached stat");
        CHECK(ShouldRefreshTranscriptStat(true, true, false, false, false, kScanColdResyncMs), "stat gate: ...until the cold resync comes due");
        CHECK(ShouldRefreshSideActivity(false, true, false, false, false, 0) && ShouldRefreshSideActivity(true, false, false, false, false, 0) &&
                  ShouldRefreshSideActivity(true, true, true, false, false, 0) && ShouldRefreshSideActivity(true, true, false, true, false, 0),
              "side gate: unhealthy / uncached / re-indexed / changed -> walk the side folders");
        CHECK(!ShouldRefreshSideActivity(true, true, false, false, true, kScanHotSideRefreshMs - 1) && ShouldRefreshSideActivity(true, true, false, false, true, kScanHotSideRefreshMs),
              "side gate: a HOT session's belt is kScanHotSideRefreshMs");
        CHECK(!ShouldRefreshSideActivity(true, true, false, false, false, kScanColdResyncMs - 1) && ShouldRefreshSideActivity(true, true, false, false, false, kScanColdResyncMs),
              "side gate: a COLD session's belt is the cold resync");
        SessionInfo s = MakeSession(L"hot-probe", SessionState::Idle);
        CHECK(!ScanNeedsFreshTail(s), "hot: an Idle session with no pending delivery is cold");
        s.state = SessionState::Running;
        CHECK(ScanNeedsFreshTail(s), "hot: Running is hot (recon-stop / presence-idle / recon-block read its tail)");
        s.state = SessionState::NeedsApproval;
        CHECK(ScanNeedsFreshTail(s), "hot: NeedsApproval is hot");
        s.state = SessionState::WaitingForInput;
        QueuedPrompt p;
        p.status = PromptStatus::Sent;
        p.echoed = false;
        s.queue.push_back(p);
        CHECK(ScanNeedsFreshTail(s), "hot: a sent-but-unechoed prompt makes a Waiting session hot (the lost-send verdict must read the echo line)");
        s.queue.back().echoed = true;
        CHECK(!ScanNeedsFreshTail(s), "hot: once echoed, the Waiting session is cold again");
    }

    // --- the live watcher on a scratch tree ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring root = std::wstring{ tmp } + L"am_watch_" + std::to_wstring(::GetCurrentProcessId()) + L"\\projects";
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ root }.parent_path(), ec);
        std::filesystem::create_directories(std::filesystem::path{ root } / L"C--pre", ec);
        const std::wstring pre = root + L"\\C--pre\\aaaaaaaa-0000-4000-8000-000000000001.jsonl";
        MakeJsonl(pre, "{\"type\":\"user\"}\n", NowMsTest(), NowMsTest());

        std::atomic<int> wakes{ 0 };
        TranscriptWatcher w{ root };
        w.Start([&wakes]() { wakes.fetch_add(1); });
        const bool healthy = WaitUntil([&] { return w.Healthy(); }, 5000);
        CHECK(healthy, "live watch: the watcher comes up healthy on an existing projects folder");
        CHECK(w.Resolve(L"aaaaaaaa-0000-4000-8000-000000000001") == pre, "live watch: a transcript that existed BEFORE Start is in the initial index");
        CHECK(WaitUntil([&] { return wakes.load() > 0; }, 2000), "live watch: the initial index announces itself (the scanner re-checks everything)");

        // A brand-new project folder and transcript (Claude's first prompt in a new cwd).
        std::filesystem::create_directories(std::filesystem::path{ root } / L"C--new", ec);
        const std::wstring fresh = root + L"\\C--new\\bbbbbbbb-0000-4000-8000-000000000002.jsonl";
        MakeJsonl(fresh, "{\"type\":\"user\"}\n", NowMsTest(), NowMsTest());
        CHECK(WaitUntil([&] { return w.Resolve(L"bbbbbbbb-0000-4000-8000-000000000002") == fresh; }, 3000),
              "live watch: a transcript created after Start (in a new project folder) is indexed");

        // An append (open, append, close — Claude's write shape) bumps the transcript sequence.
        const auto before = w.Stamp(L"bbbbbbbb-0000-4000-8000-000000000002");
        AppendJsonl(fresh, "{\"type\":\"assistant\"}\n", NowMsTest());
        CHECK(WaitUntil([&] { return w.Stamp(L"bbbbbbbb-0000-4000-8000-000000000002").transcriptSeq > before.transcriptSeq; }, 3000),
              "live watch: an append bumps the session's transcript sequence");
        CHECK(w.Stamp(L"bbbbbbbb-0000-4000-8000-000000000002").healthy, "live watch: the stamp reports the watch healthy");

        // A subagent side file bumps the SIDE sequence (and not the transcript's).
        const auto beforeSide = w.Stamp(L"bbbbbbbb-0000-4000-8000-000000000002");
        std::filesystem::create_directories(std::filesystem::path{ root } / L"C--new" / L"bbbbbbbb-0000-4000-8000-000000000002" / L"subagents", ec);
        MakeJsonl(root + L"\\C--new\\bbbbbbbb-0000-4000-8000-000000000002\\subagents\\agent-a1.jsonl", "{\"x\":1}\n", NowMsTest(), NowMsTest());
        CHECK(WaitUntil([&] { return w.Stamp(L"bbbbbbbb-0000-4000-8000-000000000002").sideSeq > beforeSide.sideSeq; }, 3000),
              "live watch: a nested subagents\\ file bumps the session's side sequence (subtree watch)");

        // A deleted transcript leaves the index.
        std::filesystem::remove(std::filesystem::path{ pre }, ec);
        CHECK(WaitUntil([&] { return w.Resolve(L"aaaaaaaa-0000-4000-8000-000000000001").empty(); }, 3000), "live watch: a deleted transcript leaves the index");

        // A project folder RENAMED with content inside: only the folder reports, so the watcher must walk it.
        const std::wstring moved = root + L"\\C--moved\\bbbbbbbb-0000-4000-8000-000000000002.jsonl";
        // NTFS refuses to rename a folder while any file under it is open, and an antivirus scan of the files
        // just written can hold one for a moment, so the fixture retries briefly instead of flaking.
        const bool renamed = WaitUntil([&] { return ::MoveFileW((root + L"\\C--new").c_str(), (root + L"\\C--moved").c_str()) != FALSE; }, 3000);
        CHECK(renamed, "live watch: fixture — the project folder was renamed");
        CHECK(WaitUntil([&] { return w.Resolve(L"bbbbbbbb-0000-4000-8000-000000000002") == moved; }, 3000),
              "live watch: a renamed project folder re-points its transcripts (the folder is walked, not just the records)");

        w.Stop();
        CHECK(!w.Healthy(), "live watch: a stopped watcher is not healthy (the scanner falls back to polling)");
        std::filesystem::remove_all(std::filesystem::path{ root }.parent_path(), ec);
    }

    // --- a root that does not exist: the watcher stays unhealthy and stops cleanly ---
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring missing = std::wstring{ tmp } + L"am_watch_missing_" + std::to_wstring(::GetCurrentProcessId()) + L"\\projects";
        TranscriptWatcher w{ missing };
        w.Start({});
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        CHECK(!w.Healthy() && !w.Stamp(L"x").healthy, "missing root: the watcher is unhealthy, so the scanner keeps its classic lookups");
        const auto t0 = std::chrono::steady_clock::now();
        w.Stop();
        CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(2), "missing root: Stop() interrupts the retry back-off at once");
    }
}

// The fake TranscriptIndexLookup of TestTranscriptIndexAudit's seam checks: it answers only for the folder it was told
// (g_fakeIndexFolder), Found for g_fakeIndexFoundId with g_fakeIndexFoundPath, Absent for every other id — the shape of the
// real LookupProcessTranscriptIndex, minus the watcher. Never throws (the strings are set before it is installed).
static std::wstring g_fakeIndexFolder;
static std::wstring g_fakeIndexFoundId;
static std::wstring g_fakeIndexFoundPath;
static TranscriptIndexAnswer FakeTranscriptIndexLookup(std::wstring_view projectsDir, std::wstring_view sessionId, std::wstring& path) noexcept
{
    path.clear();
    if (projectsDir != g_fakeIndexFolder)
    {
        return TranscriptIndexAnswer::Unknown;
    }
    if (sessionId == g_fakeIndexFoundId)
    {
        path = g_fakeIndexFoundPath;
        return TranscriptIndexAnswer::Found;
    }
    return TranscriptIndexAnswer::Absent;
}

// Agentmaster (PRESSURE_POINTS.md §6 — the transcript index answers for the whole process): the audit's pure comparison
// (DiffTranscriptAudit) and the index's listing; a REAL watcher with a short audit interval whose folders change while
// audits run must correct nothing (a file made or deleted during a listing is the notification's, never a "miss"); the
// published process index (LookupProcessTranscriptIndex: Found / Absent / Unknown for another folder, the folder spelling
// rules, ProcessTranscriptStamp, withdraw); and ClaudeSpawn's seam (SetTranscriptIndexLookup) — ResolveClaudeTranscriptPath
// takes only a Found from the index and walks otherwise, LookupClaudeTranscriptPath trusts the index's Absent, and with no
// lookup both walk. Returns nothing; failures are counted by CHECK. Throws: std::bad_alloc; file errors fail a CHECK.
void TestTranscriptIndexAudit()
{
    std::wprintf(L"Transcript index audit + the process-wide index (PRESSURE_POINTS.md 6):\n");

    // --- DiffTranscriptAudit + TranscriptIndex::Listing / Holds (pure) ---
    {
        const std::vector<IndexedTranscript> indexed{
            { L"c--a", L"11111111-0000-4000-8000-000000000001", L"R\\c--a\\11111111-0000-4000-8000-000000000001.jsonl" },
            { L"c--b", L"22222222-0000-4000-8000-000000000002", L"R\\c--b\\22222222-0000-4000-8000-000000000002.jsonl" },
        };
        const std::vector<IndexedTranscript> listed{
            { L"C--A", L"11111111-0000-4000-8000-000000000001", L"R\\C--A\\11111111-0000-4000-8000-000000000001.jsonl" },
            { L"C--C", L"33333333-0000-4000-8000-000000000003", L"R\\C--C\\33333333-0000-4000-8000-000000000003.jsonl" },
        };
        const auto suspects = DiffTranscriptAudit(indexed, listed);
        CHECK(suspects.size() == 2, "audit diff: one missing and one gone (the shared transcript matches across case)");
        CHECK(suspects.size() == 2 && suspects[0].missingFromIndex && suspects[0].projectDir == L"C--C" &&
                  suspects[0].sessionId == L"33333333-0000-4000-8000-000000000003" && suspects[0].path == L"R\\C--C\\33333333-0000-4000-8000-000000000003.jsonl",
              "audit diff: on disk but not indexed -> missing, with the listing's spelling and path");
        CHECK(suspects.size() == 2 && !suspects[1].missingFromIndex && suspects[1].projectDir == L"c--b" && suspects[1].sessionId == L"22222222-0000-4000-8000-000000000002",
              "audit diff: indexed but not on disk -> gone, with the index's key");
        CHECK(DiffTranscriptAudit({}, {}).empty() && DiffTranscriptAudit(indexed, indexed).empty(), "audit diff: agreement (or nothing) -> no suspect");

        TranscriptIndex index;
        index.AddTranscript(L"C--Proj", L"abc", L"R\\C--Proj\\abc.jsonl");
        index.AddTranscript(L"C--Other", L"abc", L"R\\C--Other\\abc.jsonl");
        const auto rows = index.Listing();
        CHECK(rows.size() == 2, "index listing: one row per (project, id)");
        bool keyed = rows.size() == 2;
        for (const auto& r : rows)
        {
            keyed = keyed && r.sessionId == L"abc" && (r.projectDir == L"c--proj" || r.projectDir == L"c--other");
        }
        CHECK(keyed, "index listing: the project as its lowercase key, the id lowercase");
        CHECK(index.Holds(L"C--PROJ", L"ABC") && !index.Holds(L"c--none", L"abc") && !index.Holds(L"c--proj", L"zzz"), "index holds: case-insensitive (project, id)");
        index.RemoveTranscript(L"c--proj", L"abc");
        CHECK(!index.Holds(L"c--proj", L"abc") && index.Holds(L"c--other", L"abc") && index.Listing().size() == 1, "index holds: a removal is reflected");
    }

    // --- a live watcher whose folders change while short-interval audits run: nothing is "corrected" ---
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring base = std::wstring{ tmp } + L"am_audit_" + std::to_wstring(::GetCurrentProcessId());
    const std::wstring root = base + L"\\projects";
    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ base }, ec);
    std::filesystem::create_directories(std::filesystem::path{ root } / L"C--a", ec);
    const std::wstring kept = root + L"\\C--a\\aaaaaaaa-0000-4000-8000-0000000000a1.jsonl";
    MakeJsonl(kept, "{\"type\":\"user\"}\n", NowMsTest(), NowMsTest());
    {
        TranscriptWatcher w{ root, 120 }; // an audit every 120 ms: many listings while the files below come and go
        w.Start({});
        CHECK(WaitUntil([&] { return w.Healthy(); }, 5000), "audit: the watcher comes up healthy");
        std::vector<std::wstring> made;
        for (int i = 0; i < 12; ++i)
        {
            wchar_t id[64]{};
            ::swprintf_s(id, L"bbbbbbbb-0000-4000-8000-%012d", i);
            const std::wstring path = root + L"\\C--a\\" + id + L".jsonl";
            MakeJsonl(path, "{\"type\":\"user\"}\n", NowMsTest(), NowMsTest());
            made.push_back(path);
            if (i % 3 == 2)
            {
                std::filesystem::remove(std::filesystem::path{ made[i - 1] }, ec); // a delete between two creates
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
        }
        const uint64_t auditsBefore = w.AuditsRun();
        // A listing that disagreed waits kTranscriptWatchAuditConfirmMs for its confirmation before the next one runs: budget for two.
        CHECK(WaitUntil([&] { return w.AuditsRun() >= auditsBefore + 3; }, 2 * static_cast<int>(kTranscriptWatchAuditConfirmMs) + 5000),
              "audit: the listings keep running on their interval");
        std::this_thread::sleep_for(std::chrono::milliseconds(static_cast<int>(kTranscriptWatchAuditConfirmMs) + 300)); // any confirmation is due
        CHECK(w.AuditCorrections() == 0, "audit: files made and deleted during the listings are never 'corrected' (their notifications win)");
        bool agrees = w.Resolve(L"aaaaaaaa-0000-4000-8000-0000000000a1") == kept;
        for (int i = 0; i < 12; ++i)
        {
            const bool deleted = (i % 3 == 1);
            wchar_t id[64]{};
            ::swprintf_s(id, L"bbbbbbbb-0000-4000-8000-%012d", i);
            agrees = agrees && (w.Resolve(id) == (deleted ? std::wstring{} : made[i]));
        }
        CHECK(agrees, "audit: the index agrees with the folders after the churn");

        // --- the process-wide index over this watcher ---
        std::wstring path;
        CHECK(LookupProcessTranscriptIndex(root, L"aaaaaaaa-0000-4000-8000-0000000000a1", path) == TranscriptIndexAnswer::Unknown,
              "process index: nothing published -> unknown (every reader walks)");
        PublishProcessTranscriptWatcher(&w);
        CHECK(LookupProcessTranscriptIndex(root, L"AAAAAAAA-0000-4000-8000-0000000000A1", path) == TranscriptIndexAnswer::Found && path == kept,
              "process index: a transcript it holds -> found, any case");
        CHECK(LookupProcessTranscriptIndex(root, L"cccccccc-0000-4000-8000-0000000000c1", path) == TranscriptIndexAnswer::Absent && path.empty(),
              "process index: an id it does not hold -> absent");
        std::wstring spelled = root + L"\\";
        std::replace(spelled.begin(), spelled.end(), L'\\', L'/');
        for (auto& ch : spelled)
        {
            ch = static_cast<wchar_t>(std::towupper(ch));
        }
        CHECK(LookupProcessTranscriptIndex(spelled, L"aaaaaaaa-0000-4000-8000-0000000000a1", path) == TranscriptIndexAnswer::Found,
              "process index: the same folder spelled with '/', another case and a trailing separator is the same folder");
        CHECK(LookupProcessTranscriptIndex(base + L"\\elsewhere", L"aaaaaaaa-0000-4000-8000-0000000000a1", path) == TranscriptIndexAnswer::Unknown,
              "process index: another folder -> unknown");
        CHECK(LookupProcessTranscriptIndex(root, L"", path) == TranscriptIndexAnswer::Unknown, "process index: an empty id -> unknown");
        const auto stamp = ProcessTranscriptStamp(L"aaaaaaaa-0000-4000-8000-0000000000a1");
        CHECK(stamp.healthy && stamp.transcriptSeq > 0, "process stamp: the published watcher's stamp, healthy");
        TranscriptWatcher other{ root, 0 };
        PublishProcessTranscriptWatcher(&other); // a second watcher never takes over (only the tests make one)
        WithdrawProcessTranscriptWatcher(&other); // and withdrawing it leaves the first published
        CHECK(LookupProcessTranscriptIndex(root, L"aaaaaaaa-0000-4000-8000-0000000000a1", path) == TranscriptIndexAnswer::Found,
              "process index: the first published watcher stays; a stranger's withdraw is a no-op");
        WithdrawProcessTranscriptWatcher(&w);
        CHECK(LookupProcessTranscriptIndex(root, L"aaaaaaaa-0000-4000-8000-0000000000a1", path) == TranscriptIndexAnswer::Unknown &&
                  !ProcessTranscriptStamp(L"aaaaaaaa-0000-4000-8000-0000000000a1").healthy,
              "process index: withdrawn -> unknown, and the stamp unhealthy");
        w.Stop();
    }

    // --- ClaudeSpawn's seam: which answers the two resolvers take from the index ---
    {
        const std::wstring config = base + L"\\config";
        const std::wstring projects = config + L"\\projects";
        std::filesystem::create_directories(std::filesystem::path{ projects } / L"C--p", ec);
        const std::wstring walkId = L"dddddddd-0000-4000-8000-0000000000d1";
        const std::wstring walkFile = projects + L"\\C--p\\" + walkId + L".jsonl";
        MakeJsonl(walkFile, "{\"type\":\"user\"}\n", NowMsTest(), NowMsTest());
        wchar_t prev[2048]{};
        const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prev, 2048);
        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", config.c_str());
        g_fakeIndexFolder = ClaudeProjectsDir();
        g_fakeIndexFoundId = L"eeeeeeee-0000-4000-8000-0000000000e1";
        g_fakeIndexFoundPath = L"C:\\from-the-index\\eeeeeeee-0000-4000-8000-0000000000e1.jsonl";
        SetTranscriptIndexLookup(&FakeTranscriptIndexLookup);
        CHECK(ResolveClaudeTranscriptPath(g_fakeIndexFoundId) == g_fakeIndexFoundPath && LookupClaudeTranscriptPath(g_fakeIndexFoundId) == g_fakeIndexFoundPath,
              "seam: a Found from the index is taken by both resolvers (no folder walk)");
        CHECK(ResolveClaudeTranscriptPath(walkId) == walkFile && ClaudeConversationExists(walkId),
              "seam: an Absent is CONFIRMED by the walk in ResolveClaudeTranscriptPath (launch decisions keep the walk's verdict)");
        CHECK(LookupClaudeTranscriptPath(walkId).empty(), "seam: the FAST lookup trusts the index's Absent (no walk)");
        SetTranscriptIndexLookup(nullptr);
        CHECK(LookupClaudeTranscriptPath(walkId) == walkFile && ResolveClaudeTranscriptPath(g_fakeIndexFoundId).empty(),
              "seam: with no lookup installed both resolvers walk");
        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevN > 0 && prevN < 2048 ? prev : nullptr);
    }
    std::filesystem::remove_all(std::filesystem::path{ base }, ec);
}

// --- the Sessions page's FOLDER FILTER (SESSIONS.md section 10, SessionFolderFilter.h) --------------
// The pure half of the "Folders" dropdown: which folders the listed sessions worked in (the launch
// folder + the inferred folder, each session once per folder), the two halves' orders (RECENT / MOST
// USED), the find box, what a typed path must look like to be added as is, the filter predicate (OR
// between the picked folders; exact, or with subfolders at a SEGMENT boundary), and GitRootMemo -
// FindGitRootForDir's walk with a memo per ancestor - proven with a counting fake probe, then against
// the REAL FindGitRootForDir and InferWorkingDirectory on a scratch tree under %TEMP%.
// Returns nothing; failures are counted by CHECK. Throws: std::bad_alloc, std::filesystem errors are
// taken through error_code overloads (a scratch-tree failure fails a CHECK, never the run).
void TestSessionFolderFilter()
{
    std::wprintf(L"[sessions folder filter]\n");

    // --- IsAbsoluteFolderPath: what a typed path must look like to be added as a folder of its own ---
    CHECK(IsAbsoluteFolderPath(L"K:\\source\\Agentmaster"), "folders: a drive path is absolute");
    CHECK(IsAbsoluteFolderPath(L"k:/source/x"), "folders: forward slashes after the drive are absolute");
    CHECK(IsAbsoluteFolderPath(L"K:\\"), "folders: a drive root with its separator is absolute");
    CHECK(!IsAbsoluteFolderPath(L"K:"), "folders: a drive-relative K: is not absolute");
    CHECK(!IsAbsoluteFolderPath(L"source\\x"), "folders: a relative path is not absolute");
    CHECK(!IsAbsoluteFolderPath(L"/k/source/x"), "folders: a POSIX path has no drive to anchor on");
    CHECK(!IsAbsoluteFolderPath(L"K--source-Agentmaster"), "folders: the encoded project-folder fallback is no folder");
    CHECK(IsAbsoluteFolderPath(L"\\\\nas\\share"), "folders: a UNC share is absolute");
    CHECK(IsAbsoluteFolderPath(L"\\\\nas\\share\\proj"), "folders: a folder on a UNC share is absolute");
    CHECK(!IsAbsoluteFolderPath(L"\\\\nas"), "folders: a UNC server with no share is not");
    CHECK(!IsAbsoluteFolderPath(L"\\\\nas\\"), "folders: a UNC server with an empty share is not");
    CHECK(!IsAbsoluteFolderPath(L"\\\\?\\C:\\x"), "folders: the \\\\?\\ device namespace is not a folder");
    CHECK(!IsAbsoluteFolderPath(L"\\\\.\\pipe\\x"), "folders: the \\\\.\\ device namespace is not a folder");
    CHECK(!IsAbsoluteFolderPath(L""), "folders: empty is not absolute");

    // --- TrimFolderPath: the display form of a typed / stored folder ---
    CHECK(TrimFolderPath(L"  K:/source/Agentmaster/  ") == L"K:\\source\\Agentmaster", "folders trim: spaces, slashes and the trailing separator");
    CHECK(TrimFolderPath(L"\"C:\\Program Files\\App\"") == L"C:\\Program Files\\App", "folders trim: one pair of double quotes (a path pasted from a shell)");
    CHECK(TrimFolderPath(L"' K:\\x '") == L"K:\\x", "folders trim: single quotes and the spaces inside them");
    CHECK(TrimFolderPath(L"K:\\") == L"K:\\", "folders trim: a drive root keeps its separator");
    CHECK(TrimFolderPath(L"K:\\\\\\") == L"K:\\", "folders trim: repeated trailing separators down to the root");
    CHECK(TrimFolderPath(L"   ").empty(), "folders trim: whitespace only -> empty");
    CHECK(TrimFolderPath(L"\"K:\\x") == L"\"K:\\x", "folders trim: an unmatched quote is kept (not a quoted path)");

    // --- CollectSessionFolders + the two halves' orders ---
    {
        std::vector<SessionFolderFacts> s;
        s.push_back({ L"K:\\repo", L"", 1000 }); // launched in repo
        s.push_back({ L"k:/REPO/", L"", 3000 }); // the same folder, another spelling
        s.push_back({ L"C:\\Users\\me", L"K:\\repo", 5000 }); // launched at home, worked in repo
        s.push_back({ L"C:\\Users\\me", L"K:\\other", 2000 }); // launched at home, worked in other
        s.push_back({ L"K:\\other", L"K:\\other", 4000 }); // inferred == launch: one count, not two
        s.push_back({ L"K--encoded-leaf", L"", 9000 }); // the encoded fallback names no folder
        s.push_back({ L"K--encoded-leaf", L"K:\\deep\\proj", 6000 }); // ...but its real inferred folder counts
        auto folders = CollectSessionFolders(s);
        CHECK(folders.size() == 4, "folders collect: repo, home, other, deep\\proj - the encoded fallback is no folder");
        const auto find = [&](const std::wstring& key) -> const SessionFolderUse* {
            for (const auto& f : folders)
            {
                if (f.key == key)
                {
                    return &f;
                }
            }
            return nullptr;
        };
        const auto* repo = find(L"k:\\repo");
        CHECK(repo && repo->path == L"K:\\repo", "folders collect: the first-seen spelling is the display path");
        CHECK(repo && repo->sessions == 3 && repo->launched == 2 && repo->inferredOnly == 1, "folders collect: repo = 2 launched (case/slash variants collapse) + 1 inferred");
        CHECK(repo && repo->lastActivityMs == 5000, "folders collect: repo's newest activity includes the session that only inferred it");
        const auto* home = find(L"c:\\users\\me");
        CHECK(home && home->sessions == 2 && home->launched == 2 && home->inferredOnly == 0 && home->lastActivityMs == 5000, "folders collect: home = 2 launched there");
        const auto* other = find(L"k:\\other");
        CHECK(other && other->sessions == 2 && other->launched == 1 && other->inferredOnly == 1 && other->lastActivityMs == 4000, "folders collect: a session whose inferred folder IS its launch folder counts once");
        const auto* deep = find(L"k:\\deep\\proj");
        CHECK(deep && deep->sessions == 1 && deep->launched == 0 && deep->inferredOnly == 1 && deep->lastActivityMs == 6000, "folders collect: an inferred folder nobody launched in");

        auto recent = folders;
        SortFoldersByRecency(recent);
        CHECK(recent.size() == 4 && recent[0].key == L"k:\\deep\\proj" && recent[1].key == L"k:\\repo" && recent[2].key == L"c:\\users\\me" && recent[3].key == L"k:\\other",
              "folders RECENT: newest activity first; a tie (repo / home at 5000) goes to more sessions");
        auto used = folders;
        SortFoldersByUse(used);
        CHECK(used.size() == 4 && used[0].key == L"k:\\repo" && used[1].key == L"c:\\users\\me" && used[2].key == L"k:\\other" && used[3].key == L"k:\\deep\\proj",
              "folders MOST USED: most sessions first; a tie (home / other at 2) goes to the more recent");

        // The find box: AND of substrings over the folded key.
        const auto matching = [&](const std::wstring& text) {
            const auto terms = SplitFolderFindTerms(text);
            std::vector<std::wstring> keys;
            for (const auto& f : used)
            {
                if (FolderMatchesFindTerms(f, terms))
                {
                    keys.push_back(f.key);
                }
            }
            return keys;
        };
        CHECK(matching(L"").size() == 4 && matching(L"  \t ").size() == 4, "folders find: no terms -> every folder");
        CHECK(matching(L"  Re ") == std::vector<std::wstring>{ L"k:\\repo" }, "folders find: case-insensitive substring");
        CHECK(matching(L"k:/ ot") == std::vector<std::wstring>{ L"k:\\other" }, "folders find: every term must match, slashes fold to backslashes");
        CHECK(matching(L"deep/") == std::vector<std::wstring>{ L"k:\\deep\\proj" }, "folders find: a trailing slash folds away");
        CHECK(matching(L"nowhere").empty(), "folders find: no match -> nothing");
    }

    // --- FolderKeyCovers / SessionInPickedFolders: the filter predicate ---
    {
        CHECK(FolderKeyCovers(L"k:\\src", L"k:\\src", false), "folders covers: the same folder (exact)");
        CHECK(!FolderKeyCovers(L"k:\\src", L"k:\\src\\app", false), "folders covers: a subfolder is NOT covered without Include subfolders");
        CHECK(FolderKeyCovers(L"k:\\src", L"k:\\src\\app", true), "folders covers: a subfolder is covered with Include subfolders");
        CHECK(!FolderKeyCovers(L"k:\\src", L"k:\\srcfoo", true), "folders covers: a sibling with a longer name is never under it (segment boundary)");
        CHECK(FolderKeyCovers(L"k:\\", L"k:\\anything\\x", true), "folders covers: a picked drive root covers the whole drive");
        CHECK(FolderKeyCovers(L"k:\\", L"k:\\", false), "folders covers: a drive root equals itself");
        CHECK(!FolderKeyCovers(L"", L"k:\\x", true) && !FolderKeyCovers(L"k:\\x", L"", true), "folders covers: an empty key never matches");
        CHECK(FolderKeyCovers(L"\\\\nas\\share", L"\\\\nas\\share\\proj", true), "folders covers: UNC subfolders");

        CHECK(SessionInPickedFolders({}, false, L"K:\\anything", L""), "folders filter: nothing picked -> no constraint");
        const std::vector<std::wstring> repoOnly{ L"K:\\repo" };
        CHECK(SessionInPickedFolders(repoOnly, false, L"k:/REPO/", L""), "folders filter: the launch folder matches, filesystem-aware");
        CHECK(SessionInPickedFolders(repoOnly, false, L"C:\\Users\\me", L"K:\\repo"), "folders filter: the INFERRED folder matches too");
        CHECK(!SessionInPickedFolders(repoOnly, false, L"K:\\repo\\src", L""), "folders filter: a subfolder launch does not match exactly");
        CHECK(SessionInPickedFolders(repoOnly, true, L"K:\\repo\\src", L""), "folders filter: ...but does with Include subfolders");
        const std::vector<std::wstring> two{ L"K:\\a", L"K:\\b" };
        CHECK(SessionInPickedFolders(two, false, L"K:\\b", L""), "folders filter: OR between the picked folders");
        CHECK(!SessionInPickedFolders(two, false, L"K:\\c", L"K:\\d"), "folders filter: a session in none of them is dropped");
        CHECK(!SessionInPickedFolders(repoOnly, true, L"K--repo", L""), "folders filter: the encoded fallback never matches a real folder");
    }

    // --- GitRootMemo with a counting fake probe: FindGitRootForDir's answers, one probe per new ancestor ---
    {
        const std::unordered_set<std::wstring> gitDirs{ L"k:\\repo", L"k:\\repo\\.claude\\worktrees\\w", L"\\\\nas\\share\\proj" };
        int calls = 0;
        GitRootMemo memo([&](const std::wstring& d) {
            ++calls;
            return gitDirs.count(NormDirKey(d)) != 0;
        });
        CHECK(memo.RootOf(L"K:\\repo\\src\\a") == L"K:\\repo", "git memo: the nearest ancestor holding .git");
        CHECK(memo.Probes() == 3, "git memo: the first walk probes each folder up to the root (a, src, repo)");
        CHECK(memo.RootOf(L"K:\\repo\\src\\b") == L"K:\\repo" && memo.Probes() == 4, "git memo: a sibling costs ONE probe (src is memoized)");
        CHECK(memo.RootOf(L"k:/REPO/src/a/") == L"K:\\repo" && memo.Probes() == 4, "git memo: a case / slash variant is a memo hit (no probe)");
        CHECK(memo.RootOf(L"K:\\repo") == L"K:\\repo" && memo.Probes() == 4, "git memo: the root itself is memoized");
        CHECK(memo.RootOf(L"K:\\repo\\.claude\\worktrees\\w\\src") == L"K:\\repo\\.claude\\worktrees\\w" && memo.Probes() == 6, "git memo: a worktree's own .git wins over the outer repo (nearest)");
        CHECK(memo.RootOf(L"K:\\plain\\a\\b").empty() && memo.Probes() == 9, "git memo: no repo up to the drive -> empty, the drive root never probed");
        CHECK(memo.RootOf(L"K:\\plain\\a\\c").empty() && memo.Probes() == 10, "git memo: a 'no repo' answer is memoized too");
        CHECK(memo.RootOf(L"relative\\x").empty() && memo.RootOf(L"K:\\").empty() && memo.RootOf(L"\\\\nas\\share").empty() && memo.Probes() == 10,
              "git memo: relative input, a drive root and a bare share -> empty with no probe");
        CHECK(memo.RootOf(L"\\\\nas\\share\\proj\\src") == L"\\\\nas\\share\\proj" && memo.Probes() == 12, "git memo: UNC folders below the share");
        CHECK(calls == static_cast<int>(memo.Probes()), "git memo: every counted probe called the injected probe once");
        GitRootMemo none{ GitRootMemo::Probe{} };
        CHECK(none.RootOf(L"K:\\repo\\src").empty(), "git memo: an empty probe answers no repo");
    }

    // --- GitRootMemo == FindGitRootForDir on a REAL scratch tree, and the inference the page runs with it ---
    {
        wchar_t tmp[MAX_PATH]{};
        const DWORD tn = ::GetTempPathW(MAX_PATH, tmp);
        if (tn > 0 && tn < MAX_PATH)
        {
            const std::wstring base = std::wstring(tmp, tn) + L"am-folder-filter-" + std::to_wstring(::GetCurrentProcessId());
            std::error_code ec;
            std::filesystem::remove_all(std::filesystem::path{ base }, ec);
            std::filesystem::create_directories(std::filesystem::path{ base + L"\\repo\\.git" }, ec);
            std::filesystem::create_directories(std::filesystem::path{ base + L"\\repo\\src\\app" }, ec);
            std::filesystem::create_directories(std::filesystem::path{ base + L"\\repo\\.claude\\worktrees\\w\\src" }, ec);
            std::filesystem::create_directories(std::filesystem::path{ base + L"\\plain\\a\\b" }, ec);
            {
                // A worktree's .git is a FILE pointing at the main repo's git dir.
                const HANDLE h = ::CreateFileW((base + L"\\repo\\.claude\\worktrees\\w\\.git").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                CHECK(h != INVALID_HANDLE_VALUE, "git memo (real): fixture - the worktree's .git file was created");
                if (h != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(h);
                }
            }
            GitRootMemo memo([](const std::wstring& d) { return ::GetFileAttributesW((d + L"\\.git").c_str()) != INVALID_FILE_ATTRIBUTES; });
            for (const auto& dir : { base + L"\\repo\\src\\app", base + L"\\repo\\src", base + L"\\repo", base + L"\\repo\\.claude\\worktrees\\w\\src", base + L"\\plain\\a\\b", base + L"\\plain" })
            {
                CHECK(NormDirKey(memo.RootOf(dir)) == NormDirKey(FindGitRootForDir(dir)), "git memo (real): the same answer as FindGitRootForDir");
            }
            CHECK(NormDirKey(memo.RootOf(base + L"\\repo\\src\\app")) == NormDirKey(base + L"\\repo"), "git memo (real): a repo subfolder resolves to the repo");
            CHECK(NormDirKey(memo.RootOf(base + L"\\repo\\.claude\\worktrees\\w\\src")) == NormDirKey(base + L"\\repo\\.claude\\worktrees\\w"), "git memo (real): a worktree's .git FILE makes it a root of its own");

            // The page's inference with the memo as the git arm: tool paths in the repo infer the repo.
            const std::vector<std::wstring> paths{ base + L"\\repo\\src\\app\\a.cs", base + L"\\repo\\src\\app\\b.cs", base + L"\\repo\\README.md" };
            const std::wstring inferred = InferWorkingDirectory(paths, base + L"\\plain", [&memo](const std::wstring& d) { return memo.RootOf(d); });
            CHECK(NormDirKey(inferred) == NormDirKey(base + L"\\repo"), "folders inference: repo tool paths infer the repo root through the memo");
            std::filesystem::remove_all(std::filesystem::path{ base }, ec);
        }
    }
}
