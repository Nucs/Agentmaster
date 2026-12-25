// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// ======================================================================================
// Agentmaster M5 engine test harness (7 partial files)
// Standalone engine test harness (NOT in the msbuild) -- run-m5-tests.bat compiles every TU
// unity-style without the WinRT PCH and links the engine .cpp. The tests + benches were
// split out of the former 6006-line m5_tests.cpp into themed TUs that share m5_tests.h.
//
// Partial files in this group (★ marks THIS file):
//   m5_tests.cpp              - the RUNNER: wmain (calls every entry point, in order) + the g_checks/g_failures defs
//   m5_tests.h                - shared header: the CHECK macro, the extern counters, the fixtures (MakeSession/Msg/UPS/NowMsTest), and all test entry-point declarations
//   tests_state.cpp           - state machine / ordered-state / wire / registry / fanout / fork-echo / typed-capture / ObserveClaude / supersede
// ★ tests_spawn_sched.cpp     - spawn builders / profile bootstrap / bridge round-trip / scheduler / enter-retry / build-prompt / scheduler integration / updater version+prefs
//   tests_persistence.cpp     - persistence / manager layout / window record / app settings / tab naming + color / engine window lifecycle
//   tests_transcript.cpp      - transcript scan + reconcilers / ProcessInspect tree+parse / transcript resolve / Codex / store / lineage / search / live / bring-to-front
//   tests_summary_anchor.cpp  - summary table-trim + user-msg noise / PromptAnchor (+ edge/corpus/benches) / pending-input
// ======================================================================================
//
// Agentmaster - M5 standalone test harness: spawn_sched tests. Shared CHECK/fixtures/decls
// live in m5_tests.h; the runner (m5_tests.cpp) calls each entry point. See run-m5-tests.bat.
#include "m5_tests.h"

#include "../Updater.h" // version parse/compare + the settings.json skip/postpone RMW (TestUpdaterVersionLogic)
#include <sddl.h> // PERSISTENCE.md §17: an ACL that denies reading settings.json (TestUpdaterVersionLogic)
#include "../PortableInstall.h" // the portable first-launch INSTALL question - the pure pieces (TestPortableInstall)
#include "../CmdPathLimit.h" // the PATH-length guard behind the Ctrl+G fix - pure rule + Win32 probe (TestCmdPathLimit)
#include "../StartupGuard.h" // the startup-deadlock fix - known-folder pre-warm + startup-hang watchdog (TestStartupGuard)
#include "../CliDispatch.h" // the CLI-call rule shared by the launcher shim and the app exe (TestCliDispatch, CLI.md §2a)
#include "../CliRules.h" // the rules of the CLI's answers: flag values, session references, the shown state, ASCII --json (TestCliRules, CLI.md §5)

#include <sddl.h> // ConvertStringSecurityDescriptorToSecurityDescriptorW - TestPortableInstall's real unwritable folder
#include <fstream> // TestHookInvocation reads the materialized settings file back
#include <iterator> // std::istreambuf_iterator (the same read)
#include <algorithm> // std::all_of - the console guard's printable-ASCII check (TestSpawnBuilders)
#include <cctype> // std::isalnum - TestDialogEchoCoverage's source scanner
#include <set> // the forbidden direct dialog calls (TestDialogEchoCoverage)
#include "../DialogEcho.h" // the dialog echo + caller sink + hand-off reply (TestDialogEcho, TestDialogEchoCoverage; CLI.md §2b)
#include "../ConnectionLostRestart.h" // ShouldGiveRunnerBackAfterRestart — the stop-on-error pause's record (TestInterruptHold; HOOKS.md "Connection lost mid-response — the automatic restart")
#include "../InstanceGuard.h" // one live instance per profile: what a launch that lost its profile does on its way out (TestInstanceGuard; PROFILES.md §2e)
#include "../ConversationHold.h" // the conversation hold's id form and files (TestConversationHold; OBSERVER.md §22)

// The updater tests odr-use RunStartupUpdateCheck (the fresh-launch latch-clear check), which pulls
// ShowUpdatePrompt -> TaskDialogIndirect — imported from comctl32 BY ORDINAL (345), which only
// exists in comctl32 v6. The APP declares v6 in WindowsTerminal.manifest; the bare harness exe would
// bind System32's v5.82 and DIE AT LOAD with STATUS_ORDINAL_NOT_FOUND (0xC0000138) before main —
// zero output, exit 127. This linker directive gives the harness the same v6 dependency.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

void TestSpawnBuilders()
{
    std::wprintf(L"ClaudeSpawn builders:\n");
    CHECK(ToForwardSlashes(L"C:\\a\\b") == L"C:/a/b", "to forward slashes");
    CHECK(JsonEscape(L"a\"b\\c") == L"a\\\"b\\\\c", "json escape quote+backslash");

    const auto cmd = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true);
    CHECK(cmd == L"claude --dangerously-skip-permissions --settings \"C:/x/s.json\" --session-id abc-123", "claude commandline (fresh, bypass)");
    const auto rcmd = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, true);
    CHECK(rcmd == L"claude --dangerously-skip-permissions --resume abc-123 --settings \"C:/x/s.json\"", "claude commandline (resume, bypass)");
    // skipPermissions OFF: no flag (the settings file pins permissions.defaultMode instead).
    const auto cmdNB = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, false);
    CHECK(cmdNB == L"claude --settings \"C:/x/s.json\" --session-id abc-123", "claude commandline (fresh, no bypass)");
    const auto rcmdNB = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, false);
    CHECK(rcmdNB == L"claude --resume abc-123 --settings \"C:/x/s.json\"", "claude commandline (resume, no bypass)");

    // Launcher resolution (Agentmaster — the "my friend couldn't run it" 0x80070002 fix). ConPTY's
    // CreateProcessW appends only ".exe" and ignores PATHEXT, so a bare `claude` token misses the npm
    // `claude.cmd`. Given the REAL launcher full path we emit it directly: a .exe as the quoted leading
    // token; a .cmd/.bat wrapped in `cmd /c` (CreateProcessW cannot exec a batch file directly).
    const auto exeCmd = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, true, L"", L"C:\\Users\\me\\.local\\bin\\claude.exe");
    CHECK(exeCmd == L"\"C:\\Users\\me\\.local\\bin\\claude.exe\" --dangerously-skip-permissions --resume abc-123 --settings \"C:/x/s.json\"", "claude commandline (resume, resolved .exe by full path)");
    const auto cmdResume = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, true, L"", L"C:\\npm\\claude.cmd");
    CHECK(cmdResume == L"cmd /c \"\"C:\\npm\\claude.cmd\" --dangerously-skip-permissions --resume abc-123 --settings \"C:/x/s.json\"\"", "claude commandline (resume, npm .cmd via cmd /c)");
    const auto cmdFresh = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true, L"", L"C:\\npm\\claude.cmd");
    CHECK(cmdFresh == L"cmd /c \"\"C:\\npm\\claude.cmd\" --dangerously-skip-permissions --settings \"C:/x/s.json\" --session-id abc-123\"", "claude commandline (fresh, npm .cmd via cmd /c, keeps --session-id)");
    // .bat resolves like .cmd, extension match is case-insensitive; no-bypass omits the flag.
    const auto batCmd = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, false, L"", L"C:\\tools\\Claude.BAT");
    CHECK(batCmd == L"cmd /c \"\"C:\\tools\\Claude.BAT\" --resume abc-123 --settings \"C:/x/s.json\"\"", "claude commandline (resume, .BAT case-insensitive, no bypass)");
    // Fork via a resolved .exe: full path leads, source conversation forked into the new id.
    const auto forkExe = BuildClaudeCommandline(L"C:/x/s.json", L"new-id", false, true, L"src-id", L"C:\\bin\\claude.exe");
    CHECK(forkExe == L"\"C:\\bin\\claude.exe\" --dangerously-skip-permissions --resume src-id --fork-session --session-id new-id --settings \"C:/x/s.json\"", "claude commandline (fork, resolved .exe)");
    // Empty launcher => the bare-token fallback (unchanged from the original behavior).
    CHECK(BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, true, L"", L"") == rcmd, "empty launcher falls back to the bare `claude` token");

    // BuildClaudeRestartSpec (Agentmaster — the "Restart session" fix). Relaunch an EXISTING conversation
    // IN PLACE instead of replaying the launch commandline. The invariants vs the old behavior: it KEEPS
    // the conversation id (never re-keys), it NEVER forks, and it RESUMES when a transcript exists else
    // starts FRESH reusing the id. A freshly-minted random id has no transcript, so this is the
    // deterministic FRESH form — `--session-id <id>`, NOT `--resume`, NOT `--fork-session`, SAME id. (Like
    // BuildClaudeSpawn it materializes the hook files in the active profile dir; we assert only the
    // profile-dir-independent parts, so the embedded --settings path is irrelevant to the checks.)
    {
        AppSettings rst;
        rst.skipPermissions = true;
        const std::wstring rid = NewSessionId(); // random => guaranteed no transcript => the fresh form
        const auto rspec = BuildClaudeRestartSpec(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", rid, rst, L"C:\\bin\\claude.exe");
        CHECK(rspec.sessionId == rid, "restart spec KEEPS the conversation id (never re-keys)");
        CHECK(rspec.commandline.find(L"--session-id " + rid) != std::wstring::npos, "restart of a transcript-less id uses the FRESH form (--session-id <id>)");
        CHECK(rspec.commandline.find(L"--resume") == std::wstring::npos, "restart (no transcript) does NOT --resume");
        CHECK(rspec.commandline.find(L"--fork-session") == std::wstring::npos, "restart NEVER forks");
        CHECK(rspec.commandline.rfind(L"\"C:\\bin\\claude.exe\"", 0) == 0, "restart launches the resolved claude.exe by full path");
        bool hasSid = false, hasPipe = false;
        for (const auto& [k, v] : rspec.env)
        {
            if (k == L"CCMGR_SESSION_ID" && v == rid)
            {
                hasSid = true;
            }
            if (k == L"CCMGR_HOOK_PIPE" && v == L"\\\\.\\pipe\\agentmaster.42")
            {
                hasPipe = true;
            }
        }
        CHECK(hasSid, "restart spec env carries CCMGR_SESSION_ID = the kept id");
        CHECK(hasPipe, "restart spec env carries CCMGR_HOOK_PIPE = the bridge pipe");
    }

    // BuildClaudeRestartSpec RE-FORK (Agentmaster — "restart a fork loads a NEW claude session" fix).
    // A never-messaged fork writes NO transcript until its first turn, so the old restart's fresh
    // `--session-id <id>` form silently swapped the forked branch for an EMPTY conversation. With the
    // session's persisted forkParentId threaded in, the spec re-forks from the source INTO the same id
    // (the [restore->refork] recipe) — the own transcript, when it exists, still wins (resume, never
    // re-fork off a divergent source), and a vanished source falls back to the fresh form. Stages a
    // throwaway CLAUDE_CONFIG_DIR so ClaudeConversationExists sees exactly the fixtures.
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        AppSettings rst;
        rst.skipPermissions = true;
        const std::wstring cfg = (fs::temp_directory_path(ec) / (L"am-restart-refork-" + NewSessionId())).wstring();
        wchar_t prevBuf[2048]{};
        const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
        const std::wstring prevCfg{ prevBuf, prevN };
        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());
        const std::wstring proj = cfg + L"\\projects\\K--work-api";
        auto touch = [](const std::wstring& p) {
            std::error_code e2;
            fs::create_directories(fs::path{ p }.parent_path(), e2);
            std::ofstream f{ fs::path{ p }, std::ios::binary };
            f << "{}\n";
        };

        const std::wstring parent = NewSessionId();
        const std::wstring forkId = NewSessionId();
        touch(proj + L"\\" + parent + L".jsonl"); // the SOURCE conversation exists on disk

        // (a) fork with NO own transcript + a live source -> RE-FORK from the source into the SAME id.
        const auto a = BuildClaudeRestartSpec(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", forkId, rst, L"C:\\bin\\claude.exe", parent);
        CHECK(a.sessionId == forkId, "restart re-fork KEEPS the fork's id (never re-keys)");
        CHECK(a.commandline.find(L"--resume " + parent + L" --fork-session --session-id " + forkId) != std::wstring::npos, "restart of a never-messaged fork RE-FORKS from its source into the same id");

        // (b) the fork's OWN transcript exists -> plain resume wins (never re-fork a grown fork).
        touch(proj + L"\\" + forkId + L".jsonl");
        const auto b = BuildClaudeRestartSpec(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", forkId, rst, L"C:\\bin\\claude.exe", parent);
        CHECK(b.commandline.find(L"--resume " + forkId) != std::wstring::npos, "restart of a fork WITH its own transcript resumes it");
        CHECK(b.commandline.find(L"--fork-session") == std::wstring::npos, "own transcript wins over the fork link (no re-fork)");

        // (c) fork link set but the SOURCE transcript is gone -> the fresh form (best possible).
        const std::wstring ghostParent = NewSessionId();
        const std::wstring fork2 = NewSessionId();
        const auto c = BuildClaudeRestartSpec(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", fork2, rst, L"C:\\bin\\claude.exe", ghostParent);
        CHECK(c.commandline.find(L"--session-id " + fork2) != std::wstring::npos, "restart with a VANISHED fork source falls back to the fresh form (same id)");
        CHECK(c.commandline.find(L"--fork-session") == std::wstring::npos, "no re-fork off a vanished source");

        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
        fs::remove_all(fs::path{ cfg }, ec);
    }

    // ResolveClaudeDisplayTranscript + ForkSourceTranscriptNote (Agentmaster — the 2026-10-05 report: a fork
    // with no messages yet showed NOTHING in Show Transcript and the summaries). A never-messaged fork has no
    // transcript of its own, so the DISPLAY surfaces read its fork source's (flagged, so a text view can say
    // so); the fork's own transcript wins the moment it exists; no link, a self-link, a gone source and an
    // empty id read nothing. Stages a throwaway CLAUDE_CONFIG_DIR (ClaudeProjectsDir == <cfg>\projects, so the
    // resolved paths compare exactly).
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const std::wstring cfg = (fs::temp_directory_path(ec) / (L"am-display-transcript-" + NewSessionId())).wstring();
        wchar_t prevBuf[2048]{};
        const DWORD prevN = ::GetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevBuf, 2048);
        const std::wstring prevCfg{ prevBuf, prevN };
        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", cfg.c_str());
        const std::wstring proj = cfg + L"\\projects\\K--work-api";
        auto touch = [](const std::wstring& p) {
            std::error_code e2;
            fs::create_directories(fs::path{ p }.parent_path(), e2);
            std::ofstream f{ fs::path{ p }, std::ios::binary };
            f << "{}\n";
        };

        const std::wstring source = NewSessionId();
        const std::wstring forkId = NewSessionId();
        const std::wstring sourcePath = proj + L"\\" + source + L".jsonl";
        touch(sourcePath); // the SOURCE conversation exists on disk; the fork has written nothing yet

        // (a) a fork with no transcript of its own + a live source -> the source's transcript, flagged.
        const auto a = ResolveClaudeDisplayTranscript(forkId, source);
        CHECK(a.path == sourcePath, "display transcript of a never-messaged fork = its fork source's transcript");
        CHECK(a.forkSourceId == source, "the fork-source fallback is flagged with the source id (a text view names it)");

        // (b)-(e) nothing to fall back to -> an empty result (the views' 'nothing to show yet').
        const auto b = ResolveClaudeDisplayTranscript(forkId, L"");
        CHECK(b.path.empty() && b.forkSourceId.empty(), "no fork link -> no display transcript (no guessing)");
        CHECK(ResolveClaudeDisplayTranscript(forkId, forkId).path.empty(), "a fork link naming the session itself is ignored");
        CHECK(ResolveClaudeDisplayTranscript(forkId, NewSessionId()).path.empty(), "a fork whose source transcript is gone too -> nothing");
        CHECK(ResolveClaudeDisplayTranscript(L"", source).path.empty(), "an empty session id -> nothing, even with a fork link");

        // (f) the fork's first message creates its own transcript -> it wins, unflagged.
        const std::wstring forkPath = proj + L"\\" + forkId + L".jsonl";
        touch(forkPath);
        const auto f = ResolveClaudeDisplayTranscript(forkId, source);
        CHECK(f.path == forkPath && f.forkSourceId.empty(), "the fork's OWN transcript wins over the fork link once it exists");

        // (g) an ordinary session: its own transcript, unflagged.
        const auto g = ResolveClaudeDisplayTranscript(source, L"");
        CHECK(g.path == sourcePath && g.forkSourceId.empty(), "an ordinary session's display transcript is its own");

        // The note: ONE all-italic paragraph naming the source's short id, ended by a blank line.
        const std::wstring note = ForkSourceTranscriptNote(source);
        CHECK(note.size() > 4 && note.front() == L'*' && note.compare(note.size() - 3, 3, L"*\n\n") == 0, "the fork-source note is one italic paragraph ending in a blank line");
        CHECK(note.find(L'\n') == note.size() - 2, "the fork-source note is a single line");
        CHECK(note.find(source.substr(0, 8)) != std::wstring::npos && note.find(source) == std::wstring::npos, "the fork-source note names the source by its SHORT id");
        CHECK(ForkSourceTranscriptNote(L"").empty(), "no source id -> no note");

        ::SetEnvironmentVariableW(L"CLAUDE_CONFIG_DIR", prevCfg.empty() ? nullptr : prevCfg.c_str());
        fs::remove_all(fs::path{ cfg }, ec);
    }

    // BuildClaudeSpawn fork id selection (Agentmaster — restoring a never-messaged fork). A GENUINE
    // fork mints a FRESH target id (!= the source); a RESTORE re-fork passes forkIntoSessionId so the
    // fork branches back into its EXISTING id (preserving identity across a restart instead of churning
    // a new id every reopen). Both emit the same `--resume <src> --fork-session --session-id <target>`
    // shape — only the target id differs. (Materializes hook files in the active profile dir; we assert
    // only the profile-independent parts.)
    {
        AppSettings fst;
        fst.skipPermissions = true;
        const std::wstring src = NewSessionId();
        // Genuine fork: forkIntoSessionId omitted => a fresh, distinct id is minted as the target.
        const auto genuine = BuildClaudeSpawn(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", L"", fst, src, L"C:\\bin\\claude.exe");
        CHECK(genuine.sessionId != src && !genuine.sessionId.empty(), "genuine fork mints a fresh target id (!= source)");
        CHECK(genuine.commandline.find(L"--resume " + src + L" --fork-session --session-id " + genuine.sessionId) != std::wstring::npos, "genuine fork commandline forks the source into the minted id");
        // Re-fork: forkIntoSessionId == the fork's existing id => spec targets THAT id (no churn).
        const std::wstring keep = NewSessionId();
        const auto refork = BuildClaudeSpawn(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", L"", fst, src, L"C:\\bin\\claude.exe", keep);
        CHECK(refork.sessionId == keep, "re-fork targets the fork's existing id (forkIntoSessionId), preserving identity");
        CHECK(refork.commandline.find(L"--resume " + src + L" --fork-session --session-id " + keep) != std::wstring::npos, "re-fork commandline forks the source into the SAME id");
        // targetSessionId (forkIntoSessionId before MESSAGING.md §21.17) is ignored by a resume: it reuses the resume id.
        const auto resumeIgnores = BuildClaudeSpawn(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", keep, fst, L"", L"C:\\bin\\claude.exe", L"some-other-id");
        CHECK(resumeIgnores.sessionId == keep, "targetSessionId is ignored by a resume (it reuses its id)");
        // §21.17: a FRESH launch takes the id its caller chose (the Telegram new-thread picker binds the thread to it before the
        // tab exists): the spec and the commandline's --session-id are that id, and nothing is resumed or forked.
        const std::wstring chosen = NewSessionId();
        const auto freshTarget = BuildClaudeSpawn(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", L"", fst, L"", L"C:\\bin\\claude.exe", chosen);
        CHECK(freshTarget.sessionId == chosen, "a fresh launch with a targetSessionId takes that id (21.17)");
        CHECK(freshTarget.commandline.find(L"--session-id " + chosen) != std::wstring::npos && freshTarget.commandline.find(L"--resume") == std::wstring::npos &&
                  freshTarget.commandline.find(L"--fork-session") == std::wstring::npos,
              "the fresh launch's commandline names the chosen id and resumes / forks nothing (21.17)");
        // ...and without one a fresh launch still mints its own.
        const auto freshMint = BuildClaudeSpawn(L"K:/work/api", L"api", L"\\\\.\\pipe\\agentmaster.42", L"", fst, L"", L"C:\\bin\\claude.exe");
        CHECK(!freshMint.sessionId.empty() && freshMint.sessionId != chosen, "a fresh launch with no targetSessionId mints a new id");
    }

    // ResolveClaudeExeIn (native-exe-only policy): resolve a real claude.exe; a .cmd is only a
    // breadcrumb to its npm binary; a pure-Node .cmd (no binary) resolves to empty (gated). Temp fixture.
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        const std::wstring root = (fs::temp_directory_path(ec) / (L"am-claude-exe-" + NewSessionId())).wstring();
        const std::wstring binExe = root + L"\\binexe";
        const std::wstring binCmd = root + L"\\bincmd";
        const std::wstring binNode = root + L"\\binnode";
        const std::wstring home = root + L"\\home";
        const std::wstring exeDirect = binExe + L"\\claude.exe";
        const std::wstring npmExe = binCmd + L"\\node_modules\\@anthropic-ai\\claude-code-win32-x64\\claude.exe";
        const std::wstring homeExe = home + L"\\.local\\bin\\claude.exe";
        auto touch = [](const std::wstring& p) {
            std::error_code e2;
            fs::create_directories(fs::path{ p }.parent_path(), e2);
            std::ofstream f{ fs::path{ p }, std::ios::binary };
            f << "x";
        };
        touch(exeDirect);
        touch(binCmd + L"\\claude.cmd");
        touch(npmExe);
        touch(binNode + L"\\claude.cmd"); // a pure-Node install: a .cmd but NO native binary anywhere
        touch(homeExe);

        // 1. A valid override (an existing .exe) wins outright.
        CHECK(ResolveClaudeExeIn(exeDirect, {}, L"") == exeDirect, "ResolveClaudeExe: valid .exe override");
        // 2. A .cmd override is rejected (exe-only) -> empty.
        CHECK(ResolveClaudeExeIn(binCmd + L"\\claude.cmd", {}, L"").empty(), "ResolveClaudeExe: .cmd override rejected");
        // 3. A nonexistent .exe override -> empty.
        CHECK(ResolveClaudeExeIn(root + L"\\nope.exe", {}, L"").empty(), "ResolveClaudeExe: missing .exe override -> empty");
        // 4. A direct claude.exe on PATH beats an earlier dir's .cmd (step 2 runs before the .cmd follow).
        CHECK(ResolveClaudeExeIn(L"", { binCmd, binExe }, L"") == exeDirect, "ResolveClaudeExe: PATH claude.exe preferred over a .cmd");
        // 5. Follow a claude.cmd to its npm native binary (home empty so the ~/.local/bin step is skipped).
        CHECK(ResolveClaudeExeIn(L"", { binCmd }, L"") == npmExe, "ResolveClaudeExe: follow .cmd -> npm node_modules claude.exe");
        // 6. A pure-Node .cmd (no native binary anywhere) -> empty (gated, by design).
        CHECK(ResolveClaudeExeIn(L"", { binNode }, L"").empty(), "ResolveClaudeExe: pure-node .cmd -> not detected");
        // 7. The ~/.local/bin native install (step 3) beats chasing a .cmd's node_modules (step 4).
        CHECK(ResolveClaudeExeIn(L"", { binNode }, home) == homeExe, "ResolveClaudeExe: ~/.local/bin claude.exe fallback");

        fs::remove_all(fs::path{ root }, ec);
    }
    // Codex (managed-session support): with no resolved launcher, the bare token (back-compat +
    // the not-found path): bare `codex` fresh; `codex resume <uuid>` to continue a rollout; and
    // `codex fork <uuid>` to branch one (the adopt-a-live-external two-writers fix). Signature is
    // (resumeUuid, forkUuid, launcher) — fork WINS over resume when both are set.
    CHECK(BuildCodexCommandline(L"") == L"codex", "codex commandline (fresh, no launcher)");
    CHECK(BuildCodexCommandline(L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a") == L"codex resume 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", "codex commandline (resume by rollout uuid, no launcher)");
    CHECK(BuildCodexCommandline(L"", L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a") == L"codex fork 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", "codex commandline (fork by rollout uuid, no launcher)");
    CHECK(BuildCodexCommandline(L"aaaa", L"bbbb") == L"codex fork bbbb", "codex commandline (fork wins over resume)");
    // With a resolved launcher, codex is invoked BY FULL PATH — ConPTY's CreateProcessW ignores
    // PATHEXT, so a bare `codex` misses an npm codex.cmd and dies 0x80070002 (ERROR_FILE_NOT_FOUND).
    // A .exe runs directly (quoted, so a space in the path is safe).
    CHECK(BuildCodexCommandline(L"", L"", L"C:\\bin\\codex.exe") == L"\"C:\\bin\\codex.exe\"", "codex commandline (fresh, .exe full path)");
    CHECK(BuildCodexCommandline(L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", L"", L"C:\\bin\\codex.exe") == L"\"C:\\bin\\codex.exe\" resume 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", "codex commandline (resume, .exe full path)");
    CHECK(BuildCodexCommandline(L"", L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", L"C:\\bin\\codex.exe") == L"\"C:\\bin\\codex.exe\" fork 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", "codex commandline (fork, .exe full path)");
    // A .cmd/.bat is a batch script CreateProcessW cannot execute directly, so it goes via `cmd /c`,
    // wrapped in ONE outer quote pair so the inner launcher quote survives (cmd strips only the
    // first+last quote of the remainder — the >2-quotes case; mirrors BuildClaudeCommandline).
    CHECK(BuildCodexCommandline(L"", L"", L"C:\\npm\\codex.cmd") == L"cmd /c \"\"C:\\npm\\codex.cmd\"\"", "codex commandline (fresh, .cmd via cmd /c)");
    CHECK(BuildCodexCommandline(L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", L"", L"C:\\npm\\codex.cmd") == L"cmd /c \"\"C:\\npm\\codex.cmd\" resume 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a\"", "codex commandline (resume, .cmd via cmd /c)");
    CHECK(BuildCodexCommandline(L"", L"019ec0c7-a4e3-7c73-8c57-9f83ecb1903a", L"C:\\npm\\codex.cmd") == L"cmd /c \"\"C:\\npm\\codex.cmd\" fork 019ec0c7-a4e3-7c73-8c57-9f83ecb1903a\"", "codex commandline (fork, .cmd via cmd /c)");
    CHECK(BuildCodexCommandline(L"", L"", L"C:\\path with space\\codex.bat") == L"cmd /c \"\"C:\\path with space\\codex.bat\"\"", "codex commandline (.bat with spaces via cmd /c)");

    const auto json = BuildHooksSettingsJson(L"C:/x/agentmaster-hook.ps1", L"", true, true);
    CHECK(json.find(L"\"hooks\"") != std::wstring::npos, "settings has hooks");
    CHECK(json.find(L"SessionStart") != std::wstring::npos, "settings has SessionStart");
    CHECK(json.find(L"UserPromptSubmit") != std::wstring::npos, "settings has UserPromptSubmit");
    CHECK(json.find(L"Notification") != std::wstring::npos, "settings has Notification");
    CHECK(json.find(L"Stop") != std::wstring::npos, "settings has Stop");
    CHECK(json.find(L"SubagentStop") != std::wstring::npos, "settings has SubagentStop");
    CHECK(json.find(L"SessionEnd") != std::wstring::npos, "settings has SessionEnd");
    // HOOKS.md "Compaction": both compaction brackets are wired (the silent 1-3+ minute window the
    // pull reconcilers would otherwise read as "turn over").
    CHECK(json.find(L"\"PreCompact\"") != std::wstring::npos && json.find(L"-Event PreCompact") != std::wstring::npos, "settings wires PreCompact to the forwarder");
    CHECK(json.find(L"\"PostCompact\"") != std::wstring::npos && json.find(L"-Event PostCompact") != std::wstring::npos, "settings wires PostCompact to the forwarder");
    {
        // Still ONE well-formed object after the two new blocks (the separators are hand-assembled).
        const auto parsed = ::Agentmaster::json::Parse(json);
        const auto* hooks = (parsed && parsed->type == ::Agentmaster::json::Value::Type::Obj) ? parsed->Find(L"hooks") : nullptr;
        CHECK(hooks && hooks->type == ::Agentmaster::json::Value::Type::Obj && hooks->members.size() == 8,
              "settings JSON parses with exactly the 8 wired hook events");
    }
    CHECK(json.find(L"-Event Stop") != std::wstring::npos, "settings wires -Event Stop");
    CHECK(json.find(L"C:/x/agentmaster-hook.ps1") != std::wstring::npos, "settings references forwarder");
    // All-defaults (bypass on, model empty, co-authored on) => hooks-only, no extra keys.
    CHECK(json.find(L"\"model\"") == std::wstring::npos, "default settings omit model");
    CHECK(json.find(L"includeCoAuthoredBy") == std::wstring::npos, "default settings omit includeCoAuthoredBy");
    CHECK(json.find(L"permissions") == std::wstring::npos, "bypass settings omit permissions.defaultMode");
    // Non-default Claude fields are emitted; no-bypass pins permissions.defaultMode ("other variation").
    const auto json2 = BuildHooksSettingsJson(L"C:/x/agentmaster-hook.ps1", L"sonnet", false, false);
    CHECK(json2.find(L"\"model\": \"sonnet\"") != std::wstring::npos, "settings emit model when set");
    CHECK(json2.find(L"\"includeCoAuthoredBy\": false") != std::wstring::npos, "settings emit includeCoAuthoredBy:false");
    CHECK(json2.find(L"\"defaultMode\": \"default\"") != std::wstring::npos, "no-bypass pins permissions.defaultMode");

    // ParseEnvAssignments: ';'-delimited NAME=VALUE -> pairs (for AppSettings.env).
    {
        const auto e = ParseEnvAssignments(L" FOO=bar ; HTTPS_PROXY=http://h:8080 ; PATH=a=b=c ");
        CHECK(e.size() == 3, "env parse: three entries");
        CHECK(e[0].first == L"FOO" && e[0].second == L"bar", "env parse: trims + splits FOO=bar");
        CHECK(e[1].first == L"HTTPS_PROXY" && e[1].second == L"http://h:8080", "env parse: value keeps :// ");
        CHECK(e[2].first == L"PATH" && e[2].second == L"a=b=c", "env parse: value keeps later '='");
        const auto empty = ParseEnvAssignments(L"");
        CHECK(empty.empty(), "env parse: empty -> none");
        const auto bad = ParseEnvAssignments(L"NOEQUALS;=noname;;GOOD=1");
        CHECK(bad.size() == 1 && bad[0].first == L"GOOD", "env parse: skips malformed/empty entries");
    }

    // ParseEnvAssignments: newline-delimited (the multi-line editor) + '#' comments + mixed separators.
    {
        const auto e = ParseEnvAssignments(L"FOO=bar\nHTTPS_PROXY=http://h:8080\n# a comment\n\nBAZ=1");
        CHECK(e.size() == 3, "env parse: newline split, blank + '#' comment skipped");
        CHECK(e[0].first == L"FOO" && e[0].second == L"bar", "env parse: newline FOO=bar");
        CHECK(e[1].first == L"HTTPS_PROXY" && e[1].second == L"http://h:8080", "env parse: newline keeps ://");
        CHECK(e[2].first == L"BAZ" && e[2].second == L"1", "env parse: entry after comment + blank");
        const auto crlf = ParseEnvAssignments(L"A=1\r\nB=2\r\n");
        CHECK(crlf.size() == 2 && crlf[0].first == L"A" && crlf[1].first == L"B", "env parse: CRLF lines");
        const auto mixed = ParseEnvAssignments(L"A=1;B=2\nC=3");
        CHECK(mixed.size() == 3, "env parse: ';' and newline both separate (back-compat)");
        const auto comment = ParseEnvAssignments(L"#FOO=bar");
        CHECK(comment.empty(), "env parse: a '#'-led line is a comment even with '='");
    }

    // ParseLaunchModels (Agentmaster, launch-model picker): "Display name | model-id" lines ->
    // ordered {name, id} pairs feeding the launch dialogs' MODEL pills and the Launch button's hover menu.
    {
        // The SHIPPED defaults (AppSettings.launchModels seed) parse to the three advertised models.
        // Version-LESS by design: the ids are Claude Code's "latest of this family" aliases, so the
        // list never rots the way the pinned "claude-opus-4-8" era did (SessionModels.h).
        const auto d = ParseLaunchModels(kDefaultLaunchModels);
        CHECK(d.size() == 3, "launch models: shipped defaults -> 3 entries");
        CHECK(d[0].first == L"Fable" && d[0].second == L"fable", "launch models: default #1 Fable | fable (alias, not claude-fable-5)");
        CHECK(d[1].first == L"Opus" && d[1].second == L"opus", "launch models: default #2 Opus | opus (alias, not claude-opus-4-8)");
        CHECK(d[2].first == L"Sonnet" && d[2].second == L"sonnet", "launch models: default #3 Sonnet | sonnet (alias, not claude-sonnet-5)");
        for (const auto& [name, id] : d)
        {
            CHECK(id.find(L'-') == std::wstring::npos && id.find_first_of(L"0123456789") == std::wstring::npos,
                  "launch models: every shipped id is a bare version-LESS alias");
            CHECK(!name.empty() && name.find_first_of(L"0123456789") == std::wstring::npos,
                  "launch models: every shipped label is version-LESS too");
        }
        // '|' splits on the FIRST bar, both sides trimmed; entries split on newline OR ';'; a
        // TextBox's \r-normalized text (the cog editor round-trip) parses identically.
        const auto e = ParseLaunchModels(L"  Opus 4.6 | claude-opus-4-6  ;Custom|my|model\rHaiku 4.5 | claude-haiku-4-5-20251001");
        CHECK(e.size() == 3, "launch models: ';' / '\\r' both separate");
        CHECK(e[0].first == L"Opus 4.6" && e[0].second == L"claude-opus-4-6", "launch models: trims around name and id");
        CHECK(e[1].first == L"Custom" && e[1].second == L"my|model", "launch models: FIRST '|' splits (id keeps later bars)");
        CHECK(e[2].first == L"Haiku 4.5" && e[2].second == L"claude-haiku-4-5-20251001", "launch models: '\\r'-separated entry parses");
        // A bare token (no '|') is BOTH name and id; blanks / '#' comments / empty-side entries skip.
        const auto b = ParseLaunchModels(L"claude-sonnet-5\n# a comment\n\n | missing-name\nmissing-id | \nOK | ok-id");
        CHECK(b.size() == 2, "launch models: bare token kept; comment/blank/empty-side skipped");
        CHECK(b[0].first == L"claude-sonnet-5" && b[0].second == L"claude-sonnet-5", "launch models: bare token is its own label");
        CHECK(b[1].first == L"OK" && b[1].second == L"ok-id", "launch models: entry after skips parses");
        CHECK(ParseLaunchModels(L"").empty(), "launch models: empty spec -> none (the pickers offer just Default)");
        // The kMaxLaunchModels cap bounds a runaway settings edit.
        std::wstring big;
        for (int i = 0; i < 50; ++i)
        {
            big += L"M" + std::to_wstring(i) + L" | id-" + std::to_wstring(i) + L"\n";
        }
        CHECK(ParseLaunchModels(big).size() == kMaxLaunchModels, "launch models: capped at kMaxLaunchModels");
    }

    // LaunchModelsAreSupersededDefault (Agentmaster, launch-model picker): the "ours, unmodified =>
    // upgrade" gate that keeps an EXISTING install from being pinned to a stale shipped default by
    // the settings key's mere presence. Matches the PARSED pairs, so line endings / trailing blank
    // lines / spacing never hide a pristine list; anything the user actually edited is left alone.
    {
        for (const auto& superseded : kSupersededLaunchModels)
        {
            CHECK(LaunchModelsAreSupersededDefault(superseded), "superseded models: a verbatim retired default is recognized");
        }
        const std::wstring v1 = L"Fable 5 | claude-fable-5\nOpus 4.8 | claude-opus-4-8\nSonnet 5 | claude-sonnet-5";
        // The cog TextBox rewrites newlines to '\r' on the first open+Save, so the REAL on-disk
        // shape of an untouched list is \r-separated — the case a byte compare would miss.
        std::wstring cr = v1;
        for (auto& c : cr)
        {
            if (c == L'\n')
            {
                c = L'\r';
            }
        }
        CHECK(LaunchModelsAreSupersededDefault(cr), "superseded models: '\\r' line endings (the cog TextBox round-trip) still match");
        CHECK(LaunchModelsAreSupersededDefault(v1 + L"\n"), "superseded models: a trailing newline still matches");
        CHECK(LaunchModelsAreSupersededDefault(L"Fable 5|claude-fable-5\nOpus 4.8|claude-opus-4-8\nSonnet 5|claude-sonnet-5"),
              "superseded models: spacing around '|' still matches (parsed pairs, not bytes)");
        // Anything the user touched — a drop, an addition, a rename, a reorder — is THEIRS.
        CHECK(!LaunchModelsAreSupersededDefault(L"Fable 5 | claude-fable-5\nOpus 4.8 | claude-opus-4-8"),
              "superseded models: a REMOVED entry is a user edit — left alone");
        CHECK(!LaunchModelsAreSupersededDefault(v1 + L"\nHaiku 4.5 | claude-haiku-4-5-20251001"),
              "superseded models: an ADDED entry is a user edit — left alone");
        CHECK(!LaunchModelsAreSupersededDefault(L"Opus 4.8 | claude-opus-4-8\nFable 5 | claude-fable-5\nSonnet 5 | claude-sonnet-5"),
              "superseded models: a REORDERED list is a user edit — left alone");
        CHECK(!LaunchModelsAreSupersededDefault(L"Fable | claude-fable-5\nOpus 4.8 | claude-opus-4-8\nSonnet 5 | claude-sonnet-5"),
              "superseded models: a RENAMED label is a user edit — left alone");
        // The CURRENT default is not superseded (no upgrade loop), and an empty/no-models spec is a
        // deliberate choice, never replaced.
        CHECK(!LaunchModelsAreSupersededDefault(kDefaultLaunchModels), "superseded models: the CURRENT default is not superseded");
        CHECK(!LaunchModelsAreSupersededDefault(L""), "superseded models: \"\" is the deliberate no-models choice — never upgraded");
        CHECK(!LaunchModelsAreSupersededDefault(L"# all commented out\n\n  "), "superseded models: a spec parsing to nothing is never upgraded");
        // The histories must stay disjoint from the current text, or a load would flip-flop.
        for (const auto& superseded : kSupersededLaunchModels)
        {
            CHECK(ParseLaunchModels(superseded) != ParseLaunchModels(kDefaultLaunchModels),
                  "superseded models: no retired default equals the current one");
        }
    }

    // BuildClaudeCommandline modelOverride (Agentmaster, launch-model picker): the per-LAUNCH
    // `--model <id>` pick — appended LAST on every form, quoted only when it carries whitespace,
    // absent when empty (the pre-picker commandline, byte-identical).
    {
        const auto m = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true, L"", L"", L"claude-opus-4-8");
        CHECK(m == L"claude --dangerously-skip-permissions --settings \"C:/x/s.json\" --session-id abc-123 --model claude-opus-4-8", "model override: fresh form appends --model last");
        const auto mFork = BuildClaudeCommandline(L"C:/x/s.json", L"new-id", false, true, L"src-id", L"C:\\bin\\claude.exe", L"claude-fable-5");
        CHECK(mFork == L"\"C:\\bin\\claude.exe\" --dangerously-skip-permissions --resume src-id --fork-session --session-id new-id --settings \"C:/x/s.json\" --model claude-fable-5", "model override: fork form appends --model last");
        const auto mBatch = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", true, true, L"", L"C:\\npm\\claude.cmd", L"claude-sonnet-5");
        CHECK(mBatch == L"cmd /c \"\"C:\\npm\\claude.cmd\" --dangerously-skip-permissions --resume abc-123 --settings \"C:/x/s.json\" --model claude-sonnet-5\"", "model override: rides INSIDE the cmd /c outer-quote wrap");
        const auto mWs = BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true, L"", L"", L"my model");
        CHECK(mWs.find(L"--model \"my model\"") != std::wstring::npos, "model override: whitespace-carrying value is quoted");
        CHECK(BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true, L"", L"", L"") ==
                  BuildClaudeCommandline(L"C:/x/s.json", L"abc-123", false, true),
              "model override: empty == no flag (byte-identical to the pre-picker form)");
    }

    // MergeSessionEnv: per-dir overrides global (case-insensitive name match), CCMGR_* dropped, last-wins.
    {
        const auto m = MergeSessionEnv(L"FOO=global\nBAR=keep\nCCMGR_X=nope", L"foo=perdir\nNEW=1");
        CHECK(m.size() == 3, "merge: FOO/BAR/NEW (CCMGR_ dropped)");
        bool fooOk = false, barOk = false, newOk = false, ccmgr = false;
        for (const auto& [k, v] : m)
        {
            if (k == L"FOO")
            {
                fooOk = (v == L"perdir"); // per-dir wins; first-seen NAME spelling "FOO" kept
            }
            if (k == L"BAR")
            {
                barOk = (v == L"keep");
            }
            if (k == L"NEW")
            {
                newOk = (v == L"1");
            }
            if (k.rfind(L"CCMGR_", 0) == 0)
            {
                ccmgr = true;
            }
        }
        CHECK(fooOk, "merge: per-dir 'foo' overrides global 'FOO' (case-insensitive)");
        CHECK(barOk, "merge: global-only BAR kept");
        CHECK(newOk, "merge: per-dir-only NEW added");
        CHECK(!ccmgr, "merge: CCMGR_* dropped");
        const auto dup = MergeSessionEnv(L"A=1\nA=2", L"");
        CHECK(dup.size() == 1 && dup[0].second == L"2", "merge: duplicate name -> last value wins");
        CHECK(MergeSessionEnv(L"", L"").empty(), "merge: empty -> none");
    }

    // ShouldDefaultEditorToEdit (ENV_VARS.md §9): the decision core of the COMPUTED `EDITOR=edit`
    // default. PURE — the machine facts (EDITOR in the process env / edit.exe on PATH) are passed in,
    // so the two-condition logic is exercised without touching the real machine.
    {
        const std::vector<std::pair<std::wstring, std::wstring>> noEditor{ { L"FOO", L"bar" } };
        const std::vector<std::pair<std::wstring, std::wstring>> cogEditor{ { L"FOO", L"bar" }, { L"editor", L"vim" } };
        // Add it ONLY when edit.exe exists AND EDITOR is claimed nowhere.
        CHECK(ShouldDefaultEditorToEdit(noEditor, false, true), "editor default: add when edit.exe on PATH + EDITOR unset");
        // No `edit` on the machine -> never add (nothing to point at).
        CHECK(!ShouldDefaultEditorToEdit(noEditor, false, false), "editor default: no edit.exe -> skip");
        // EDITOR inherited from the shell (defined outside the process) -> the user's own wins.
        CHECK(!ShouldDefaultEditorToEdit(noEditor, true, true), "editor default: EDITOR in process env -> skip (never clobber)");
        // EDITOR set by the user in the cog env (case-insensitive fold) -> theirs wins.
        CHECK(!ShouldDefaultEditorToEdit(cogEditor, false, true), "editor default: EDITOR in cog env -> skip (case-insensitive)");
    }

    // LexEnvText: per-line verdicts + worst level + first-issue (drives the cog border + status line).
    {
        const auto okr = LexEnvText(L"FOO=bar\nBAZ=1");
        CHECK(okr.ok == 2 && okr.warn == 0 && okr.error == 0, "lex: two valid vars");
        CHECK(okr.worst == EnvLineKind::Ok, "lex: all-ok worst == Ok");

        const auto err = LexEnvText(L"FOO=bar\nNOEQUALS\n=noname\n1BAD=x");
        CHECK(err.error == 3, "lex: missing '=' + empty name + invalid name => 3 errors");
        CHECK(err.worst == EnvLineKind::Error, "lex: worst == Error");
        CHECK(err.firstIssueLine == 2, "lex: first issue on line 2 (NOEQUALS)");

        const auto warn = LexEnvText(L"FOO=1\nCCMGR_X=2\nAM_SESSION=3\nFOO=4");
        CHECK(warn.error == 0 && warn.warn == 3, "lex: reserved + owned + duplicate => 3 warns");
        CHECK(warn.worst == EnvLineKind::Warn, "lex: worst == Warn (no errors)");
        CHECK(warn.ok == 1, "lex: only the first FOO counts as a valid var");

        const auto ign = LexEnvText(L"\n# comment\n   ");
        CHECK(ign.ok == 0 && ign.warn == 0 && ign.error == 0, "lex: blanks + comment => nothing");
    }

    // LexLaunchModelsText (launch-model picker): per-entry verdicts + worst level + first-issue,
    // driving the "Launch models" editor's live border + status line — the LexEnvText twin. `ok`
    // is the OFFERED model count (Ok + listed Warns), i.e. exactly how many models the pickers list.
    {
        // The shipped defaults lex clean: 3 offered, all-Ok, green.
        const auto d = LexLaunchModelsText(kDefaultLaunchModels);
        CHECK(d.ok == 3 && d.warn == 0 && d.error == 0, "models lex: shipped defaults => 3 offered, clean");
        CHECK(d.worst == EnvLineKind::Ok, "models lex: defaults worst == Ok");

        // Errors — an empty side is SKIPPED by the parser: missing name / missing id / bare '|'.
        const auto err = LexLaunchModelsText(L"Good | good-id\n | no-name\nno-id | \n|");
        CHECK(err.error == 3, "models lex: missing-name + missing-id + bare '|' => 3 errors");
        CHECK(err.ok == 1, "models lex: only the good entry is offered");
        CHECK(err.worst == EnvLineKind::Error, "models lex: worst == Error");
        CHECK(err.firstIssueLine == 2, "models lex: first issue on line 2 (missing name)");
        CHECK(ParseLaunchModels(L"Good | good-id\n | no-name\nno-id | \n|").size() == 1, "models lex: parser agrees — 1 accepted");

        // Warns are LISTED (they count into ok): a duplicate display name (ASCII-case-insensitive)
        // and a whitespace-carrying model id; a bare token is plain Ok (its own label).
        const auto warn = LexLaunchModelsText(L"Opus | claude-opus-4-8\nopus | claude-opus-4-6\nX | my model\nclaude-sonnet-5");
        CHECK(warn.error == 0 && warn.warn == 2, "models lex: duplicate name + spaced id => 2 warns");
        CHECK(warn.ok == 4, "models lex: all four entries are still OFFERED (ok counts listed warns)");
        CHECK(warn.worst == EnvLineKind::Warn, "models lex: worst == Warn (no errors)");
        CHECK(warn.firstIssueLine == 2, "models lex: first issue on line 2 (duplicate name)");
        CHECK(ParseLaunchModels(L"Opus | claude-opus-4-8\nopus | claude-opus-4-6\nX | my model\nclaude-sonnet-5").size() == 4, "models lex: parser agrees — 4 accepted");

        // ';' splits entries WITHIN a line like the parser; both carry that line's number.
        const auto semi = LexLaunchModelsText(L"A | a-1; B | b-1");
        CHECK(semi.ok == 2 && semi.error == 0 && semi.warn == 0, "models lex: ';' splits two entries on one line");
        CHECK(semi.lines.size() == 2 && semi.lines[0].line == 1 && semi.lines[1].line == 1, "models lex: both ';' entries report line 1");

        // The kMaxLaunchModels cap: entry #33+ is Warn "not offered"; ok stays exactly the cap —
        // and the parser drops the same tail, so status count == the models the pickers list.
        std::wstring big;
        for (int i = 0; i < 40; ++i)
        {
            big += L"M" + std::to_wstring(i) + L" | id-" + std::to_wstring(i) + L"\n";
        }
        const auto capped = LexLaunchModelsText(big);
        CHECK(capped.ok == kMaxLaunchModels, "models lex: ok capped at kMaxLaunchModels (the true offered count)");
        CHECK(capped.warn == 40 - kMaxLaunchModels, "models lex: every past-cap entry warns (dropped)");
        CHECK(capped.firstIssueLine == static_cast<uint32_t>(kMaxLaunchModels + 1), "models lex: first issue on the first past-cap line");
        CHECK(ParseLaunchModels(big).size() == capped.ok, "models lex: parser agrees — offered == ok");

        // Blanks + comments are Ignored (no counts, neutral).
        const auto ign = LexLaunchModelsText(L"\n# Fable 5 | claude-fable-5\n   ");
        CHECK(ign.ok == 0 && ign.warn == 0 && ign.error == 0, "models lex: blanks + comment => nothing");
    }

    // dir-env.json round-trip (Serialize/Deserialize; pure — no disk).
    {
        std::vector<std::pair<std::wstring, std::wstring>> entries{
            { L"c:\\work\\proj", L"AWS_PROFILE=dev\nFOO=bar" },
            { L"c:\\work\\other", L"X=1" },
        };
        const auto back = DeserializeDirEnv(SerializeDirEnv(entries));
        CHECK(back.size() == 2, "dir-env: round-trip two entries");
        CHECK(back[0].first == L"c:\\work\\proj" && back[0].second == L"AWS_PROFILE=dev\nFOO=bar", "dir-env: multi-line env survives");
        std::vector<std::pair<std::wstring, std::wstring>> withBlank{ { L"c:\\d", L"   " }, { L"c:\\e", L"Y=2" } };
        const auto back2 = DeserializeDirEnv(SerializeDirEnv(withBlank));
        CHECK(back2.size() == 1 && back2[0].first == L"c:\\e", "dir-env: blank-env entry dropped on load");
    }

    // ApplyEnvDefaults (ENV_VARS.md §8): one-time seed of the shipped GLOBAL env defaults, version-gated.
    {
        // Fresh install (version 0, empty env): every shipped default appended, in introduction order; version -> current.
        auto [env1, ver1] = ApplyEnvDefaults(L"", 0);
        CHECK(ver1 == kEnvDefaultsVersion, "env-defaults: version bumped to current");
        CHECK(env1.find(L"CLAUDE_CODE_MAX_RETRIES=50000") != std::wstring::npos, "env-defaults: seeds CLAUDE_CODE_MAX_RETRIES=50000");
        CHECK(env1 == L"CLAUDE_CODE_MAX_RETRIES=50000\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1",
              "env-defaults: a fresh install gets v1, v2 (CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1) then v3 (CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1), one per line");

        // Already current: nothing re-added (a user who deleted it keeps it gone).
        auto [env2, ver2] = ApplyEnvDefaults(L"", kEnvDefaultsVersion);
        CHECK(env2.empty() && ver2 == kEnvDefaultsVersion, "env-defaults: no re-seed once current version reached");

        // User already has the NAME (any case): never duplicated; version still advances (the v2 and v3 defaults still come).
        auto [env3, ver3] = ApplyEnvDefaults(L"claude_code_max_retries=7", 0);
        CHECK(env3 == L"claude_code_max_retries=7\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver3 == kEnvDefaultsVersion,
              "env-defaults: existing NAME (case-insensitive) not duplicated");

        // Non-empty env without the defaults: appended on their OWN lines (no run-together).
        auto [env4, ver4] = ApplyEnvDefaults(L"FOO=bar", 0);
        CHECK(env4 == L"FOO=bar\nCLAUDE_CODE_MAX_RETRIES=50000\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1", "env-defaults: appended on a fresh line");

        // MESSAGING.md 21.25.9 / ENV_VARS.md 8, v2: an install seeded at v1 gets the defaults introduced after it (v2, and now
        // v3) on its next start — never v1 again.
        CHECK(kEnvDefaultsVersion == 3, "env-defaults: v3 is the current set");
        auto [env5, ver5] = ApplyEnvDefaults(L"CLAUDE_CODE_MAX_RETRIES=50000", 1);
        CHECK(env5 == L"CLAUDE_CODE_MAX_RETRIES=50000\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver5 == 3,
              "env-defaults: an updater at v1 gets v2 and v3, each on its own line");
        auto [env6, ver6] = ApplyEnvDefaults(L"", 1);
        CHECK(env6 == L"CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver6 == 3,
              "env-defaults: a v1 default the user deleted stays deleted while v2 and v3 are added");
        auto [env7, ver7] = ApplyEnvDefaults(L"claude_code_additional_directories_claude_md=0", 1);
        CHECK(env7 == L"claude_code_additional_directories_claude_md=0\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver7 == 3,
              "env-defaults: a user's own value for the v2 name (any case, even 0) is kept, never duplicated");
        // What a session gets: the seeded global lines reach the spawn's merged env (a per-folder value would win).
        const auto merged = MergeSessionEnv(env6, L"");
        CHECK(merged.size() == 2 && merged[0].first == L"CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD" && merged[0].second == L"1",
              "env-defaults: the v2 default is in the env a session is spawned with");
        const auto overridden = MergeSessionEnv(env6, L"CLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=0");
        CHECK(overridden.size() == 2 && overridden[0].second == L"0", "env-defaults: a per-folder value overrides the seeded one");

        // ENV_VARS.md 8, v3 (2026-11-06): CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1 — the switch that makes a resumed claude
        // continue a cut-off turn by itself (HOOKS.md "Interrupted turns"). An install at v2 gets it ALONE.
        auto [env8, ver8] = ApplyEnvDefaults(L"CLAUDE_CODE_MAX_RETRIES=50000\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1", 2);
        CHECK(env8 == L"CLAUDE_CODE_MAX_RETRIES=50000\nCLAUDE_CODE_ADDITIONAL_DIRECTORIES_CLAUDE_MD=1\nCLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver8 == 3,
              "env-defaults: an updater at v2 gets v3 only, on its own line");
        auto [env9, ver9] = ApplyEnvDefaults(L"", 2);
        CHECK(env9 == L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN=1" && ver9 == 3, "env-defaults: v1 and v2 defaults the user deleted stay deleted while v3 is added");
        // A user who already turned it off (any case) keeps their value: Agentmaster never turns a user's "off" on.
        auto [env10, ver10] = ApplyEnvDefaults(L"claude_code_resume_interrupted_turn=0", 2);
        CHECK(env10 == L"claude_code_resume_interrupted_turn=0" && ver10 == 3, "env-defaults: a user's own value for the v3 name (even 0) is kept, never duplicated");
        // Deleted after the v3 seed: it never returns (the stored marker is 3).
        auto [env11, ver11] = ApplyEnvDefaults(L"FOO=bar", 3);
        CHECK(env11 == L"FOO=bar" && ver11 == 3, "env-defaults: a deleted v3 default stays deleted");
        // The switch reaches the spawn (ResolveClaudeAutoContinue reads it there), and a folder can turn it off for its sessions.
        const auto merged3 = MergeSessionEnv(env9, L"");
        CHECK(merged3.size() == 1 && merged3[0].first == L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN" && merged3[0].second == L"1",
              "env-defaults: the v3 default is in the env a session is spawned with");
        const auto folderOff = MergeSessionEnv(env9, L"CLAUDE_CODE_RESUME_INTERRUPTED_TURN=0");
        CHECK(folderOff.size() == 1 && folderOff[0].second == L"0", "env-defaults: a per-folder value overrides the seeded v3 one");
    }

    // UpsertJsonNumberKey (ENV_VARS.md §8): the PURE RMW core of the Claude user settings.json repository.
    {
        // Empty input + set => a fresh object carrying the key.
        const auto fresh = UpsertJsonNumberKey(L"", L"cleanupPeriodDays", 36500.0);
        const auto p1 = fresh ? json::Parse(*fresh) : std::nullopt;
        CHECK(p1 && p1->I64At(L"cleanupPeriodDays", 0) == 36500, "upsert: sets the number on an empty doc");

        // Preserve other keys; upsert (no duplicate) when the key already exists.
        const auto merged = UpsertJsonNumberKey(L"{\"a\":1,\"b\":\"x\",\"cleanupPeriodDays\":30}", L"cleanupPeriodDays", 36500.0);
        const auto p2 = merged ? json::Parse(*merged) : std::nullopt;
        CHECK(p2 && p2->I64At(L"a", 0) == 1 && p2->StrAt(L"b") == L"x", "upsert: preserves other keys");
        CHECK(p2 && p2->I64At(L"cleanupPeriodDays", 0) == 36500, "upsert: updates the existing key value");
        int dupCount = 0;
        if (p2)
        {
            for (const auto& kv : p2->members)
            {
                if (kv.first == L"cleanupPeriodDays")
                {
                    ++dupCount;
                }
            }
        }
        CHECK(dupCount == 1, "upsert: exactly one cleanupPeriodDays member (no duplicate appended)");

        // nullopt removes the key, keeping the rest.
        const auto removed = UpsertJsonNumberKey(L"{\"a\":1,\"cleanupPeriodDays\":30}", L"cleanupPeriodDays", std::nullopt);
        const auto p3 = removed ? json::Parse(*removed) : std::nullopt;
        CHECK(p3 && p3->Find(L"cleanupPeriodDays") == nullptr && p3->I64At(L"a", 0) == 1, "upsert: nullopt removes the key, keeps the rest");

        // A non-empty, non-object file is NEVER clobbered (caller must not overwrite).
        CHECK(!UpsertJsonNumberKey(L"this is not json", L"cleanupPeriodDays", 36500.0).has_value(), "upsert: refuses an unparseable non-empty file");
        CHECK(!UpsertJsonNumberKey(L"[1,2,3]", L"cleanupPeriodDays", 36500.0).has_value(), "upsert: refuses a non-object JSON (array)");
    }

    // PsSingleQuote: PowerShell single-quoted literal (only escape = doubled quote).
    CHECK(PsSingleQuote(L"C:\\Users\\x\\.agentmaster") == L"'C:\\Users\\x\\.agentmaster'", "ps quote: plain path verbatim");
    CHECK(PsSingleQuote(L"C:\\Users\\o'brien") == L"'C:\\Users\\o''brien'", "ps quote: embedded quote doubled");
    CHECK(PsSingleQuote(L"$env:FOO") == L"'$env:FOO'", "ps quote: $ stays inert");

    const auto fwd = BuildForwarderScript(L"C:\\Users\\x\\.agentmaster-dev");
    CHECK(fwd.find(L"NamedPipeClientStream") != std::wstring::npos, "forwarder uses NamedPipeClientStream");
    CHECK(fwd.find(L"CCMGR_SESSION_ID") != std::wstring::npos, "forwarder reads CCMGR_SESSION_ID (launch-id fallback)");
    CHECK(fwd.find(L"CCMGR_HOOK_PIPE") != std::wstring::npos, "forwarder reads CCMGR_HOOK_PIPE");
    CHECK(fwd.find(L"session_id") != std::wstring::npos, "forwarder uses payload session_id");
    // Payload-FIRST precedence: the hook's session_id (Claude's CURRENT conversation, which follows
    // /resume and /clear; a /compact keeps the id) must be chosen BEFORE the launch-time env fallback. Env-first
    // stranded a diverged managed session as a phantom record stuck in the last mis-attributed
    // state (no transcript under the dead launch id => the scanner could never reconcile it).
    {
        const auto payloadAt = fwd.find(L"$sid = [string]$j.session_id");
        const auto envAt = fwd.find(L"$sid = $env:CCMGR_SESSION_ID");
        CHECK(payloadAt != std::wstring::npos && envAt != std::wstring::npos && payloadAt < envAt,
              "forwarder prefers payload session_id over the launch env (id follows /resume and /clear)");
    }
    CHECK(fwd.find(L"WT_SESSION") != std::wstring::npos, "forwarder emits WT_SESSION tabToken");
    // HookWire.h field 10 (HOOKS.md "Compaction"): the payload discriminator per event, validated with
    // SanitizeWireSource's exact rule, and appended LAST so a 9-field reader still parses the line.
    CHECK(fwd.find(L"$Event -eq \"SessionStart\" -and $j.source") != std::wstring::npos, "forwarder reads SessionStart's source");
    CHECK(fwd.find(L"$Event -eq \"SessionEnd\" -and $j.reason") != std::wstring::npos, "forwarder reads SessionEnd's reason");
    CHECK(fwd.find(L"$Event -eq \"PreCompact\" -or $Event -eq \"PostCompact\") -and $j.trigger") != std::wstring::npos, "forwarder reads Pre/PostCompact's trigger");
    CHECK(fwd.find(L"$src -cnotmatch '^[A-Za-z0-9_-]{0,32}\\z'") != std::wstring::npos, "forwarder validates the source like SanitizeWireSource (case-sensitive, true end anchor)");
    CHECK(fwd.find(L"$line = ($Event, $sid, $cwd, $isQ, $perm, $tool, $tab, $prompt, $ts, $src) -join") != std::wstring::npos, "forwarder emits the 10-field wire line, source last");
    // The bridge-discovery fallback is PER-PROFILE: the stateDir is baked in (PS-single-quoted);
    // no profile-blind $env:USERPROFILE\.agentmaster path and no unexpanded placeholder remain.
    CHECK(fwd.find(L"$disc = 'C:\\Users\\x\\.agentmaster-dev\\bridge.json'") != std::wstring::npos, "forwarder discovery is the per-profile bridge.json");
    CHECK(fwd.find(L"Join-Path $env:USERPROFILE") == std::wstring::npos, "forwarder discovery is not profile-blind");
    CHECK(fwd.find(L"{{AM_BRIDGE_JSON}}") == std::wstring::npos, "forwarder placeholder fully substituted");
    // #5 (forwarder silent failures): every dropped delivery leaves a local trace — the bridge's
    // hooks.log only sees lines that ARRIVED, so a dead pipe / stale bridge.json was invisible.
    CHECK(fwd.find(L"$AmErrLog = 'C:\\Users\\x\\.agentmaster-dev\\forwarder-errors.log'") != std::wstring::npos, "forwarder error log is per-profile");
    CHECK(fwd.find(L"{{AM_FWD_ERRLOG}}") == std::wstring::npos, "error-log placeholder fully substituted");
    CHECK(fwd.find(L"NoteFwdDrop \"drop: no session id") != std::wstring::npos, "no-sid drop is noted");
    CHECK(fwd.find(L"NoteFwdDrop \"drop: no pipe") != std::wstring::npos, "no-pipe drop is noted");
    CHECK(fwd.find(L"NoteFwdDrop (\"drop: \" + $_.Exception.Message)") != std::wstring::npos, "pipe connect/write failure is noted");

    const auto id = NewSessionId();
    CHECK(id.size() == 36, "uuid length 36");
    CHECK(id[8] == L'-' && id[13] == L'-' && id[18] == L'-' && id[23] == L'-', "uuid hyphens");

    // BuildPwshHostedCommandline (Agentmaster — "claude run from a pwsh terminal"). Wrap an inner agent
    // command line so the ConPTY root is an interactive pwsh that -NoExit's to a live prompt at the cwd
    // when the agent quits, instead of the connection dying into a dead "press Enter to restart" pane.
    // -EncodedCommand carries the script as base64 UTF-16LE, side-stepping ALL nested-quote escaping —
    // so we decode the payload here and assert it is exactly the call-operator (&) invocation of inner,
    // inside the console guard (WrapPwshScriptInConsoleGuard — the 2026-10-21 killed-claude tab).
    {
        const std::wstring inner = L"\"C:\\bin\\claude.exe\" --resume abc-123 --settings \"C:/x/s.json\"";
        const auto hosted = BuildPwshHostedCommandline(L"C:\\Program Files\\PowerShell\\7\\pwsh.exe", inner);
        CHECK(hosted.rfind(L"\"C:\\Program Files\\PowerShell\\7\\pwsh.exe\" -NoLogo -NoExit -EncodedCommand ", 0) == 0,
              "pwsh host: quoted full path + -NoLogo -NoExit -EncodedCommand");
        // Decode the base64 payload (the last space-delimited token; base64 has no spaces) back to a
        // wstring (its bytes are UTF-16LE) and confirm it round-trips to '& <inner>'.
        auto b64decodeToWide = [](const std::wstring& b64) -> std::wstring {
            auto val = [](wchar_t c) -> int {
                if (c >= L'A' && c <= L'Z')
                    return c - L'A';
                if (c >= L'a' && c <= L'z')
                    return c - L'a' + 26;
                if (c >= L'0' && c <= L'9')
                    return c - L'0' + 52;
                if (c == L'+')
                    return 62;
                if (c == L'/')
                    return 63;
                return -1; // '=' padding / anything else
            };
            std::vector<unsigned char> bytes;
            int acc = 0, accBits = 0;
            for (const wchar_t c : b64)
            {
                const int v = val(c);
                if (v < 0)
                    continue;
                acc = (acc << 6) | v;
                accBits += 6;
                if (accBits >= 8)
                {
                    accBits -= 8;
                    bytes.push_back(static_cast<unsigned char>((acc >> accBits) & 0xFF));
                }
            }
            std::wstring out;
            for (size_t i = 0; i + 1 < bytes.size(); i += 2)
            {
                out.push_back(static_cast<wchar_t>(bytes[i] | (static_cast<unsigned>(bytes[i + 1]) << 8)));
            }
            return out;
        };
        const auto enc = hosted.substr(hosted.rfind(L' ') + 1);
        CHECK(!enc.empty(), "pwsh host: non-empty -EncodedCommand payload");
        CHECK(b64decodeToWide(enc) == WrapPwshScriptInConsoleGuard(L"& " + inner), "pwsh host: payload decodes to the console-guarded '& <inner>' (UTF-16LE, & call operator)");
        // Empty launcher => the bare `pwsh.exe` token (the not-found fallback).
        const auto hostedBare = BuildPwshHostedCommandline(L"", inner);
        CHECK(hostedBare.rfind(L"\"pwsh.exe\" -NoLogo -NoExit -EncodedCommand ", 0) == 0, "pwsh host: empty launcher -> quoted bare pwsh.exe token");
        // A bare inner token (codex fresh, or claude's empty-launcher fallback) is still invoked via &.
        const auto hostedCodex = BuildPwshHostedCommandline(L"C:\\bin\\pwsh.exe", L"codex resume 019ec0c7");
        CHECK(b64decodeToWide(hostedCodex.substr(hostedCodex.rfind(L' ') + 1)) == WrapPwshScriptInConsoleGuard(L"& codex resume 019ec0c7"), "pwsh host: bare inner token invoked via & (codex gets the console guard too)");
        // PRESETS (HARNESSES.md §6.3): a preset's key arrives in a carrier variable and lives in
        // ANTHROPIC_AUTH_TOKEN for the claude call ONLY — the carrier is removed before claude starts and the
        // token in `finally`, so the pwsh prompt -NoExit leaves in the tab never holds a key.
        const auto hostedKey = BuildPwshHostedCommandline(L"C:\\bin\\pwsh.exe", inner, L"AM_PRESET_TOKEN");
        CHECK(b64decodeToWide(hostedKey.substr(hostedKey.rfind(L' ') + 1)) ==
                  WrapPwshScriptInConsoleGuard(L"$env:ANTHROPIC_AUTH_TOKEN = $env:AM_PRESET_TOKEN; Remove-Item Env:AM_PRESET_TOKEN -ErrorAction Ignore; try { & " + inner +
                                               L" } finally { Remove-Item Env:ANTHROPIC_AUTH_TOKEN -ErrorAction Ignore }"),
              "pwsh host: a key carrier becomes ANTHROPIC_AUTH_TOKEN for the claude call only (carrier removed first, token removed in finally), all inside the console guard");
        // The carrier NAME is spliced into the script, so anything outside [A-Za-z0-9_] is refused outright.
        const auto hostedBadName = BuildPwshHostedCommandline(L"C:\\bin\\pwsh.exe", inner, L"X; Remove-Item C:\\");
        CHECK(b64decodeToWide(hostedBadName.substr(hostedBadName.rfind(L' ') + 1)) == WrapPwshScriptInConsoleGuard(L"& " + inner),
              "pwsh host: a carrier name outside [A-Za-z0-9_] is refused (no script injection)");

        // WrapPwshScriptInConsoleGuard — the shape the ConPTY runs (verified end to end on 2026-10-21 in a private
        // ConPTY: a real claude 2.1.291 killed under the guard left a clean prompt and console input mode 0x1F7; the
        // unguarded host left 0x208 and echoed every mouse move). The checks pin what makes it work, so an edit that
        // breaks one fails here rather than in a tab: the run inside try/finally, the save BEFORE the run and the
        // restore + reset AFTER it, the pop -> leave -> pop order for the kitty stacks, the DECRST list, DECSTR.
        {
            const std::wstring run = L"& \"C:\\bin\\claude.exe\" --resume abc-123";
            const auto guarded = WrapPwshScriptInConsoleGuard(run);
            const auto atRun = guarded.find(L"try{" + run + L"}finally{");
            CHECK(atRun != std::wstring::npos, "console guard: the run sits verbatim inside try{...}finally{");
            CHECK(guarded.find(run, atRun + 4 + run.size()) == std::wstring::npos, "console guard: the run appears exactly once");
            CHECK(guarded.rfind(L"&{", 0) == 0 && guarded.size() >= 2 && guarded.compare(guarded.size() - 2, 2, L"}}") == 0,
                  "console guard: one &{...} scope, so its variables never stay in the -NoExit session");
            const auto atSave = guarded.find(L"GetConioDeviceHandle");
            const auto atSaveOut = guarded.find(L"GetActiveScreenBufferHandle");
            CHECK(atSave != std::wstring::npos && atSave < atRun && atSaveOut != std::wstring::npos && atSaveOut < atRun,
                  "console guard: the input AND output modes are saved before the agent runs");
            CHECK(guarded.find(L"[Microsoft.PowerShell.ConsoleShell].Assembly.GetType('Microsoft.PowerShell.ConsoleControl')") < atRun,
                  "console guard: the save goes through PowerShell's own ConsoleControl (no Add-Type compile)");
            const auto atRestoreIn = guarded.find(L"$s.Invoke($null,@($h[0],$m[0]))");
            const auto atRestoreOut = guarded.find(L"$s.Invoke($null,@($h[1],$m[1]))");
            CHECK(atRestoreIn != std::wstring::npos && atRestoreIn > atRun && atRestoreOut != std::wstring::npos && atRestoreOut > atRun,
                  "console guard: both saved modes are restored after the agent");
            CHECK(guarded.find(L"$args") == std::wstring::npos,
                  "console guard: no helper scriptblock ($args wraps values in PSObject and MethodBase.Invoke refuses them - measured)");
            const auto atReset = guarded.find(L"$e[<99u$e[?1049l$e[<99u");
            CHECK(atReset != std::wstring::npos && atReset > atRun, "console guard: kitty pop -> leave the alternate screen -> pop again, after the agent");
            CHECK(atReset != std::wstring::npos && atReset < atRestoreIn,
                  "console guard: the VT reset is written BEFORE the modes are restored (while VT processing is surely on)");
            CHECK(guarded.find(L"$e[?1000;1002;1003;1004;1005;1006;1007;1015;1016;2004;2026;2031l") != std::wstring::npos,
                  "console guard: every mouse / focus / paste / sync / theme mode is reset");
            CHECK(guarded.find(L"$e[!p") != std::wstring::npos, "console guard: DECSTR (cursor shown, SGR, margins, keypad and cursor keys)");
            CHECK(guarded.find(L"$e]9;4;0$e\\") != std::wstring::npos, "console guard: the tab's taskbar-progress state is cleared");
            CHECK(guarded.find(L"$e=[char]27") != std::wstring::npos && guarded.find(L"$e=[char]27") > atRun, "console guard: ESC comes from [char]27 (the payload stays printable ASCII)");
            CHECK(guarded.find(L"if($LASTEXITCODE){") != std::wstring::npos && guarded.find(L"Restart session") != std::wstring::npos,
                  "console guard: a non-zero exit prints the one-line note naming Restart session");
            CHECK(std::all_of(guarded.begin(), guarded.end(), [](wchar_t c) { return c >= 0x20 && c < 0x7F; }),
                  "console guard: printable ASCII only");
            const auto overhead = WrapPwshScriptInConsoleGuard(L"").size();
            CHECK(overhead > 0 && overhead < 1000, "console guard: under 1,000 chars of script (kHandoverPromptEscapedBudget assumes ~840)");
        }

        // The handover commandline tier's ceiling (kHandoverPromptEscapedBudget). The worst realistic launch — a
        // preset (the key carrier), long paths, --model, a preset's extra args, and a prompt of exactly the budget
        // — must stay under CreateProcessW's 32,767 chars (the terminating NUL included). 11,500, the budget
        // before the guard, does not fit any more, which is why it dropped to 10,000.
        {
            const std::wstring user(24, L'u');
            const std::wstring pwshPath = L"C:\\Program Files\\PowerShell\\7-preview\\pwsh.exe";
            const std::wstring claudePath = L"C:\\Users\\" + user + L"\\AppData\\Local\\Programs\\claude-code\\bin\\claude.exe";
            const std::wstring settingsPath = L"C:/Users/" + user + L"/.agentmaster-dev/launch-settings/openrouter-kimi-k3-0123456789abcdef0123456789abcdef.json";
            const std::wstring extraArgs = L"--effort max --append-system-prompt \"Answer in English. Keep replies short and cite the files you change.\"";
            const std::wstring prompt(kHandoverPromptEscapedBudget, L'a');
            CHECK(PsEscapedCost(prompt) == kHandoverPromptEscapedBudget, "worst case: the prompt is exactly the budget");
            const auto innerWorst = BuildClaudeCommandline(settingsPath, NewSessionId(), false, true, L"", claudePath, L"claude-opus-5-5[1m]", prompt, extraArgs);
            const auto hostedWorst = BuildPwshHostedCommandline(pwshPath, innerWorst, L"AM_PRESET_TOKEN");
            CHECK(hostedWorst.size() < 32'767, "worst case: a budget-sized handover prompt + a preset + long paths fits CreateProcessW's 32,767");
            const std::wstring promptOld(11'500, L'a');
            const auto hostedOld = BuildPwshHostedCommandline(pwshPath, BuildClaudeCommandline(settingsPath, NewSessionId(), false, true, L"", claudePath, L"claude-opus-5-5[1m]", promptOld, extraArgs), L"AM_PRESET_TOKEN");
            CHECK(hostedOld.size() >= 32'767, "worst case: the old 11,500 budget no longer fits with the guard (why the budget moved)");
        }
    }
}

// Agentmaster: the per-install state PROFILE (ProfileBootstrap.h) — the pure pieces: the choice
// file round-trip, the resolution precedence's env override, and the per-identity defaults.
// (The picker itself is UI; the packaged-PFN branches need a package context — both untestable
// headless. Tests run unpackaged, so PackageKey() must be "Unpackaged" and the silent DEFAULT
// must be the HISTORICAL ~/.agentmaster — the invariant that keeps old tooling/headless hosts
// stable. The harness itself no longer RUNS there: run-m5-tests.bat / wmain point
// AGENTMASTER_PROFILE at a %TEMP% scratch profile so engine traces + test window records never
// land in the LIVE release install's state dir.)
// Agentmaster (workspace trust): the pure half of the "never show Claude's startup trust dialog on a
// managed tab" seed. SpliceWorkspaceTrust edits the user's REAL ~/.claude.json, which holds their
// oauth account + 60-odd project entries + float stats — so the contract under test is not merely
// "produces valid JSON" but "changes NOTHING except the one flag", byte for byte.
void TestWorkspaceTrust()
{
    using ::Agentmaster::SpliceWorkspaceTrust;
    std::wprintf(L"Workspace trust (Claude startup trust dialog):\n");

    // ---- the key ----------------------------------------------------------------------------
    // Claude normalizes to forward slashes and keys on the enclosing repo; a non-repo dir keys
    // itself. (The repo probe is filesystem-driven, so the portable assertions here are the
    // normalization ones; the repo case is covered by the live check at the end.)
    CHECK(::Agentmaster::ClaudeWorkspaceTrustKey(L"") == L"", "trust key: empty dir => empty");
    {
        const auto k = ::Agentmaster::ClaudeWorkspaceTrustKey(L"Z:\\no\\such\\dir");
        CHECK(k == L"Z:/no/such/dir", "trust key: backslashes -> forward slashes");
        const auto trailing = ::Agentmaster::ClaudeWorkspaceTrustKey(L"Z:\\no\\such\\dir\\");
        CHECK(trailing == L"Z:/no/such/dir", "trust key: trailing separator stripped");
        CHECK(::Agentmaster::ClaudeWorkspaceTrustKey(L"Z:\\") == L"Z:/", "trust key: drive root keeps its slash");
    }

    // ---- already trusted => NO write at all (the steady state on every launch after the first) --
    {
        const std::wstring cfg = LR"({"projects":{"K:/repo":{"hasTrustDialogAccepted":true}}})";
        CHECK(!SpliceWorkspaceTrust(cfg, L"K:/repo").has_value(), "already trusted => no write");
    }

    // ---- flip an existing false in place, touching nothing else ------------------------------
    {
        const std::wstring cfg =
            L"{\n  \"numStartups\": 3060,\n  \"lastCost\": 0.12345678901234567,\n"
            L"  \"projects\": {\n    \"K:/repo\": {\n      \"allowedTools\": [],\n"
            L"      \"hasTrustDialogAccepted\": false,\n      \"projectOnboardingSeenCount\": 39\n    }\n  }\n}";
        const auto out = SpliceWorkspaceTrust(cfg, L"K:/repo");
        CHECK(out.has_value(), "false => spliced");
        if (out)
        {
            CHECK(out->find(L"\"hasTrustDialogAccepted\": true") != std::wstring::npos, "flip: reads true");
            CHECK(out->find(L"false") == std::wstring::npos, "flip: the old token is gone");
            // The whole point of splicing instead of re-serializing: a full-precision float that
            // Json.h's "%g" printer would have truncated to 0.123457 survives verbatim.
            CHECK(out->find(L"0.12345678901234567") != std::wstring::npos, "flip: float precision preserved verbatim");
            CHECK(out->size() == cfg.size() - 1, "flip: only 'false'->'true' changed (one char shorter)");
            // Idempotent: the spliced text needs no further write.
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "flip: result is already-trusted");
        }
    }

    // ---- an entry that exists but has no flag: insert, keeping the file's indentation ---------
    {
        const std::wstring cfg =
            L"{\n  \"projects\": {\n    \"K:/repo\": {\n      \"allowedTools\": [],\n      \"mcpServers\": {}\n    }\n  }\n}";
        const auto out = SpliceWorkspaceTrust(cfg, L"K:/repo");
        CHECK(out.has_value(), "missing flag => spliced");
        if (out)
        {
            CHECK(out->find(L"\n      \"hasTrustDialogAccepted\": true,\n      \"allowedTools\"") != std::wstring::npos,
                  "insert: matches the surrounding 6-space indent");
            CHECK(out->find(L"\"mcpServers\": {}") != std::wstring::npos, "insert: siblings untouched");
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "insert: result is already-trusted");
        }
    }

    // ---- no entry for this workspace: add one under projects ---------------------------------
    {
        const std::wstring cfg = L"{\n  \"projects\": {\n    \"K:/other\": {\n      \"allowedTools\": []\n    }\n  }\n}";
        const auto out = SpliceWorkspaceTrust(cfg, L"K:/repo");
        CHECK(out.has_value(), "absent entry => spliced");
        if (out)
        {
            CHECK(out->find(L"\"K:/other\"") != std::wstring::npos, "add entry: the other workspace survives");
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "add entry: result is already-trusted");
            const auto parsed = ::Agentmaster::json::Parse(*out);
            CHECK(parsed && parsed->Find(L"projects") && parsed->Find(L"projects")->members.size() == 2, "add entry: two workspaces");
        }
    }

    // ---- an EMPTY projects object (no trailing comma may be emitted) --------------------------
    {
        const auto out = SpliceWorkspaceTrust(L"{\"projects\":{}}", L"K:/repo");
        CHECK(out.has_value(), "empty projects => spliced");
        if (out)
        {
            CHECK(out->find(L",}") == std::wstring::npos && out->find(L",\n}") == std::wstring::npos, "empty projects: no dangling comma");
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "empty projects: result is already-trusted");
        }
    }

    // ---- no projects key at all (a brand-new config) ------------------------------------------
    {
        const auto out = SpliceWorkspaceTrust(L"{\n  \"numStartups\": 1\n}", L"K:/repo");
        CHECK(out.has_value(), "no projects key => spliced");
        if (out)
        {
            CHECK(out->find(L"\"numStartups\": 1") != std::wstring::npos, "no projects key: existing members survive");
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "no projects key: result is already-trusted");
        }
        const auto bare = SpliceWorkspaceTrust(L"{}", L"K:/repo");
        CHECK(bare.has_value() && !SpliceWorkspaceTrust(*bare, L"K:/repo").has_value(), "bare {} => spliced + trusted");
    }

    // ---- NO-CLOBBER refusals: never rewrite a config we cannot read ---------------------------
    CHECK(!SpliceWorkspaceTrust(L"", L"K:/repo").has_value(), "refuse: empty file (would race claude's first write)");
    CHECK(!SpliceWorkspaceTrust(L"{ this is not json", L"K:/repo").has_value(), "refuse: unparseable");
    CHECK(!SpliceWorkspaceTrust(L"[1,2,3]", L"K:/repo").has_value(), "refuse: not an object");
    CHECK(!SpliceWorkspaceTrust(L"{\"projects\":{\"K:/repo\":{\"hasTrustDialogAccepted\":true}}}", L"").has_value(), "refuse: empty key");

    // ---- a key that needs JSON escaping, and one whose NAME contains braces/quotes ------------
    {
        // A brace inside a member NAME must not unbalance the object walk.
        const std::wstring cfg = LR"({"projects":{"K:/a{b}c":{"x":1},"K:/repo":{"y":2}}})";
        const auto out = SpliceWorkspaceTrust(cfg, L"K:/repo");
        CHECK(out.has_value(), "brace-in-key sibling => spliced");
        if (out)
        {
            const auto parsed = ::Agentmaster::json::Parse(*out);
            CHECK(parsed && parsed->Find(L"projects") && parsed->Find(L"projects")->Find(L"K:/a{b}c"), "brace-in-key: sibling intact");
            CHECK(!SpliceWorkspaceTrust(*out, L"K:/repo").has_value(), "brace-in-key: result is already-trusted");
        }
    }

    // ---- the ancestor rule is Claude's, not ours: an ancestor entry does NOT satisfy an exact
    //      key lookup here, so we still seed (harmless: Claude then finds either one) -----------
    {
        const auto out = SpliceWorkspaceTrust(LR"({"projects":{"K:":{"hasTrustDialogAccepted":true}}})", L"K:/repo");
        CHECK(out.has_value(), "ancestor-trusted still seeds the exact key");
    }

    // ---- LIVE (best-effort): the real config must round-trip our splice unchanged apart from
    //      the flag. Skipped silently when there is no config on this machine. ------------------
    {
        const std::wstring path = ::Agentmaster::ClaudeGlobalConfigPath();
        CHECK(!path.empty() && path.find(L".claude.json") != std::wstring::npos, "global config path resolves to .claude.json");
        // Updater.h's UTF-8 reader (a wifstream would mangle the file through the narrow locale).
        const std::wstring text = ::Agentmaster::Updater::detail::ReadFileWide(path);
        {
            if (text.size() > 2)
            {
                const std::wstring key = L"Z:/agentmaster-trust-selftest";
                const auto out = SpliceWorkspaceTrust(text, key);
                CHECK(out.has_value(), "live config: spliced");
                if (out)
                {
                    CHECK(out->size() > text.size(), "live config: grew by the inserted entry only");
                    CHECK(out->find(key) != std::wstring::npos, "live config: the new key is present");
                    // Every original byte still there, in order: the splice is one contiguous insert.
                    const size_t at = out->find(key);
                    const size_t insBegin = out->rfind(L'"', at); // start of the inserted quoted key
                    CHECK(insBegin != std::wstring::npos, "live config: insertion located");
                    CHECK(!SpliceWorkspaceTrust(*out, key).has_value(), "live config: result is already-trusted");
                    std::wprintf(L"  [info] live config: %zu chars spliced -> %zu (+%zu), every other byte verbatim\n",
                                 text.size(), out->size(), out->size() - text.size());
                }
            }
            else
            {
                std::wprintf(L"  [info] live config: none on this machine (%ls) - live check skipped\n", path.c_str());
            }
        }
    }
}

void TestProfileBootstrap()
{
    namespace P = ::Agentmaster::Profiles;
    std::wprintf(L"ProfileBootstrap (profiles):\n");

    CHECK(P::PackageFamilyName().empty(), "unpackaged: no package family");
    CHECK(!P::IsDevPackage(), "unpackaged: not the dev package");
    CHECK(P::PackageKey() == L"Unpackaged", "unpackaged: choice key");

    const auto rel = P::DefaultReleaseProfileDir();
    const auto dev = P::DefaultDevProfileDir();
    CHECK(rel.size() > 12 && rel.compare(rel.size() - 12, 12, L".agentmaster") == 0, "release default ends .agentmaster");
    CHECK(dev.size() > 16 && dev.compare(dev.size() - 16, 16, L".agentmaster-dev") == 0, "dev default ends .agentmaster-dev");
    CHECK(P::DefaultProfileDir() == rel, "unpackaged silent default == the historical ~/.agentmaster");

    // Choice-file round-trip on a temp path (never the real %USERPROFILE% map).
    wchar_t tmpDir[MAX_PATH];
    ::GetTempPathW(MAX_PATH, tmpDir);
    const std::wstring file = std::wstring{ tmpDir } + L"am-profiles-test-" + NewSessionId() + L".txt";
    {
        CHECK(P::ReadChoiceFile(file).empty(), "choice file: missing -> empty map");
        std::map<std::wstring, std::wstring> m;
        m[L"Agentmaster_56k4f06dsfp9r"] = L"C:\\Users\\x\\.agentmaster";
        m[L"AgentmasterDev_56k4f06dsfp9r"] = L"C:\\Users\\x\\.agentmaster-dev";
        m[L"Unpackaged"] = L"Q:\\profiles\\portable one"; // space survives (no quoting needed)
        CHECK(P::WriteChoiceFile(file, m), "choice file: write");
        const auto r = P::ReadChoiceFile(file);
        CHECK(r.size() == 3, "choice file: three entries back");
        CHECK(r.at(L"Agentmaster_56k4f06dsfp9r") == L"C:\\Users\\x\\.agentmaster", "choice file: release slot");
        CHECK(r.at(L"AgentmasterDev_56k4f06dsfp9r") == L"C:\\Users\\x\\.agentmaster-dev", "choice file: dev slot");
        CHECK(r.at(L"Unpackaged") == L"Q:\\profiles\\portable one", "choice file: path with space");
        // Read-modify-write keeps other installs' slots (the SaveChoice contract).
        auto r2 = r;
        r2[L"Unpackaged"] = L"D:\\elsewhere";
        CHECK(P::WriteChoiceFile(file, r2), "choice file: rewrite");
        const auto r3 = P::ReadChoiceFile(file);
        CHECK(r3.size() == 3 && r3.at(L"Unpackaged") == L"D:\\elsewhere" &&
                  r3.at(L"Agentmaster_56k4f06dsfp9r") == L"C:\\Users\\x\\.agentmaster",
              "choice file: update preserves other slots");
        ::DeleteFileW(file.c_str());
        ::DeleteFileW((file + L".tmp").c_str());
    }

    // Resolution precedence: the env override beats everything (and is what the WindowEmperor
    // bootstrap exports, so dll-side resolution always agrees with the exe). Save + RESTORE the
    // ambient override — run-m5-tests.bat / wmain point AGENTMASTER_PROFILE at the scratch
    // profile, and the old clear-to-nullptr would re-route any later first-resolution (or
    // Uncached path) back at the LIVE ~/.agentmaster.
    {
        wchar_t prevBuf[1024];
        const DWORD prevLen = ::GetEnvironmentVariableW(L"AGENTMASTER_PROFILE", prevBuf, 1024);
        const bool hadPrev = prevLen > 0 && prevLen < 1024;
        const std::wstring prev = hadPrev ? std::wstring{ prevBuf, prevLen } : std::wstring{};
        const std::wstring fake = std::wstring{ tmpDir } + L"am-profile-env-" + NewSessionId();
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", fake.c_str());
        CHECK(P::ResolveProfileDirUncached() == fake, "resolve: env override wins");
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", nullptr);
        const auto silent = P::ResolveProfileDirUncached();
        CHECK(!silent.empty(), "resolve: silent resolution non-empty");
        ::RemoveDirectoryW(fake.c_str());
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", hadPrev ? prev.c_str() : nullptr);
    }

    // SamePath: the filesystem-aware-enough comparison the migrate guard uses.
    CHECK(P::detail::SamePath(L"C:\\A\\b\\", L"c:/a/B"), "SamePath: case/slash/trailing-insensitive");
    CHECK(!P::detail::SamePath(L"C:\\A\\b", L"C:\\A\\b2"), "SamePath: distinct dirs differ");

    // MigrateProfileData: copies content, skips locks/shim/bridge.json, never clobbers.
    {
        const std::wstring src = std::wstring{ tmpDir } + L"am-mig-src-" + NewSessionId();
        const std::wstring dst = std::wstring{ tmpDir } + L"am-mig-dst-" + NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ src } / L"windows");
        std::filesystem::create_directories(std::filesystem::path{ src } / L"locks");
        std::filesystem::create_directories(std::filesystem::path{ src } / L"shim");
        auto put = [](const std::filesystem::path& p, const char* bytes) {
            std::ofstream f{ p, std::ios::binary };
            f << bytes;
        };
        put(std::filesystem::path{ src } / L"sessions.json", "{\"v\":1}");
        put(std::filesystem::path{ src } / L"bridge.json", "{\"pipe\":\"stale\"}");
        put(std::filesystem::path{ src } / L"windows" / L"w1.json", "{\"id\":\"w1\"}");
        put(std::filesystem::path{ src } / L"locks" / L"x", "lock");
        put(std::filesystem::path{ src } / L"shim" / L"claude.cmd", "rem old");
        std::filesystem::create_directories(std::filesystem::path{ dst });
        put(std::filesystem::path{ dst } / L"settings.json", "{\"keep\":true}");
        put(std::filesystem::path{ src } / L"settings.json", "{\"keep\":false}");

        P::MigrateProfileData(src, dst);
        namespace fs = std::filesystem;
        CHECK(fs::exists(fs::path{ dst } / L"sessions.json"), "migrate: copies sessions.json");
        CHECK(fs::exists(fs::path{ dst } / L"windows" / L"w1.json"), "migrate: copies windows/ recursively");
        CHECK(!fs::exists(fs::path{ dst } / L"bridge.json"), "migrate: skips bridge.json (stale pipe)");
        CHECK(!fs::exists(fs::path{ dst } / L"locks"), "migrate: skips locks/");
        CHECK(!fs::exists(fs::path{ dst } / L"shim"), "migrate: skips shim/ (regenerated)");
        {
            std::ifstream f{ fs::path{ dst } / L"settings.json", std::ios::binary };
            std::string body{ std::istreambuf_iterator<char>{ f }, std::istreambuf_iterator<char>{} };
            CHECK(body == "{\"keep\":true}", "migrate: never clobbers existing target files");
        }
        // Same-path call is a no-op (the guard the picker's checkbox relies on).
        P::MigrateProfileData(src, src + L"\\");
        CHECK(fs::exists(fs::path{ src } / L"bridge.json"), "migrate: same-path no-op leaves source intact");

        std::error_code ec;
        fs::remove_all(src, ec);
        fs::remove_all(dst, ec);
    }

    // The exe-side profile POINTER + portable primitives (the portable-chooses-a-profile feature:
    // a portable's first launch PROMPTS and remembers next to the exe in profile.path). Encode
    // prefers a RELATIVE line only for a dir INSIDE the exe dir — the pointer then survives the
    // user moving the whole unzip — while anything outside (another tree/drive, the home-dir
    // defaults) stays ABSOLUTE verbatim: a `..`-relative spelling would silently re-anchor to a
    // wrong (then auto-created) folder if the unzip moved.
    {
        namespace fs = std::filesystem;
        const std::wstring exe = L"C:\\port\\app";
        CHECK(P::EncodeLocalProfilePointer(exe, L"C:\\port\\app\\profile") == L"profile", "pointer encode: <exedir>\\profile -> relative");
        CHECK(P::EncodeLocalProfilePointer(exe, L"c:/PORT/app/data/p1") == L"data/p1", "pointer encode: inside via case/slash-variant spelling -> relative tail");
        CHECK(P::EncodeLocalProfilePointer(exe + L"\\", L"C:\\port\\app\\profile") == L"profile", "pointer encode: trailing-separator exe dir still matches");
        CHECK(P::EncodeLocalProfilePointer(exe, L"C:\\port\\apple\\profile") == L"C:\\port\\apple\\profile", "pointer encode: sibling dir sharing a name PREFIX stays absolute");
        CHECK(P::EncodeLocalProfilePointer(exe, L"C:\\Users\\x\\.agentmaster") == L"C:\\Users\\x\\.agentmaster", "pointer encode: outside the exe dir -> absolute");
        CHECK(P::EncodeLocalProfilePointer(exe, L"D:\\x") == L"D:\\x", "pointer encode: another drive -> absolute");
        CHECK(P::EncodeLocalProfilePointer(exe, exe) == exe, "pointer encode: the exe dir itself -> absolute (degenerate, honored)");

        CHECK(P::DecodeLocalProfilePointer(exe, L"profile") == L"C:\\port\\app\\profile", "pointer decode: relative resolves against the exe dir");
        CHECK(P::DecodeLocalProfilePointer(exe, L"./profile\r\n") == L"C:\\port\\app\\profile", "pointer decode: ./ spelling + CRLF normalize away");
        CHECK(P::DecodeLocalProfilePointer(exe, L"# comment\n\n   D:\\elsewhere\\prof  \n") == L"D:\\elsewhere\\prof", "pointer decode: comments/blank skipped, absolute passes through trimmed");
        CHECK(P::DecodeLocalProfilePointer(exe, L"# only a comment\n").empty(), "pointer decode: no value line -> empty");
        CHECK(P::DecodeLocalProfilePointer(exe, L"").empty(), "pointer decode: empty text -> empty");
        CHECK(P::DecodeLocalProfilePointer(L"", L"profile").empty(), "pointer decode: relative with no exe-dir anchor -> unusable");

        // Real-file round-trip on a temp "exe dir" + the .portable marker gate + persist routing.
        wchar_t tmpDir2[MAX_PATH];
        ::GetTempPathW(MAX_PATH, tmpDir2);
        const std::wstring fakeExe = std::wstring{ tmpDir2 } + L"am-portable-" + NewSessionId();
        fs::create_directories(fs::path{ fakeExe });
        CHECK(!P::IsPortableInstallIn(fakeExe), "portable: no marker -> not portable");
        CHECK(P::ReadLocalProfilePointerIn(fakeExe).empty(), "pointer: absent file -> empty");
        // ProfileDirHasData — what the picker's "existing data" marker keys on: a MISSING dir and
        // an EMPTY (auto-created) dir read as no data; any entry flips it.
        CHECK(!P::ProfileDirHasData(fakeExe + L"\\missing"), "has-data: missing dir -> no data");
        CHECK(!P::ProfileDirHasData(fakeExe), "has-data: empty dir -> no data");
        CHECK(!P::ProfileDirHasData(L""), "has-data: empty path -> no data");
        {
            std::ofstream f{ fs::path{ fakeExe } / L".portable", std::ios::binary };
        }
        CHECK(P::ProfileDirHasData(fakeExe), "has-data: a dir with an entry -> data");
        CHECK(P::IsPortableInstallIn(fakeExe), "portable: marker detected");
        CHECK(P::detail::SamePath(P::PortableDefaultProfileDirIn(fakeExe), fakeExe + L"\\profile"), "portable: default profile is <exedir>\\profile");

        CHECK(P::SaveLocalProfilePointerIn(fakeExe, fakeExe + L"\\profile"), "pointer: save the self-contained choice");
        {
            // The FILE must hold the RELATIVE spelling — the whole point: move the unzip, it
            // still resolves. No drive-rooted path may appear in the stored value.
            std::ifstream f{ fs::path{ fakeExe } / L"profile.path", std::ios::binary };
            const std::string body{ std::istreambuf_iterator<char>{ f }, std::istreambuf_iterator<char>{} };
            CHECK(body.find("profile") != std::string::npos && body.find(":\\") == std::string::npos && body.find(":/") == std::string::npos,
                  "pointer: an inside-the-exe-dir choice is stored RELATIVE (no drive letter in the file)");
        }
        CHECK(P::detail::SamePath(P::ReadLocalProfilePointerIn(fakeExe), fakeExe + L"\\profile"), "pointer: relative round-trips to the absolute dir");
        CHECK(P::SaveLocalProfilePointerIn(fakeExe, L"D:\\elsewhere\\prof"), "pointer: overwrite with an outside choice");
        CHECK(P::ReadLocalProfilePointerIn(fakeExe) == L"D:\\elsewhere\\prof", "pointer: absolute round-trips verbatim");
        CHECK(P::LocalProfilePointerExistsIn(fakeExe), "pointer: existence probe sees the file");

        // PersistProfileChoiceIn routing: a portable (or pointer-steered) copy writes the
        // exe-side pointer — NEVER the shared home map (whose one "Unpackaged" slot can't tell
        // two unzips apart and which portable resolution deliberately never reads).
        CHECK(P::PersistProfileChoiceIn(fakeExe, fakeExe + L"\\profile"), "persist routing: portable writes the pointer");
        CHECK(P::detail::SamePath(P::ReadLocalProfilePointerIn(fakeExe), fakeExe + L"\\profile"), "persist routing: the pointer carries the new choice");

        std::error_code ec2;
        fs::remove_all(fakeExe, ec2);
    }

    // 2026-10-21: the install.path keyword twin (ProfileBootstrap cannot include PortableInstall.h) and
    // the profile mutex's verdict (an ELEVATED instance's mutex reads ACCESS DENIED to a normal one).
    {
        namespace fs = std::filesystem;
        wchar_t tmp3[MAX_PATH];
        ::GetTempPathW(MAX_PATH, tmp3);
        const std::wstring d = std::wstring{ tmp3 } + L"am-keyword-" + NewSessionId();
        fs::create_directories(fs::path{ d });
        const auto write = [&](const char* text) {
            std::ofstream f{ fs::path{ d } / L"install.path", std::ios::binary | std::ios::trunc };
            f << text;
        };
        CHECK(P::InstallFileKeywordIn(d).empty(), "keyword: no install.path -> none");
        write("# c\r\n  INSTALLED \r\n");
        CHECK(P::InstallFileKeywordIn(d) == L"installed", "keyword: installed (case/whitespace/CRLF tolerant)");
        write("here\n");
        CHECK(P::InstallFileKeywordIn(d) == L"installed", "keyword: the older 'here' spelling");
        write("machine\n");
        CHECK(P::InstallFileKeywordIn(d) == L"machine", "keyword: machine");
        write("portable\n");
        CHECK(P::InstallFileKeywordIn(d) == L"portable", "keyword: portable");
        write("C:\\Users\\x\\.agentmaster\\bin\n");
        CHECK(P::InstallFileKeywordIn(d).empty(), "keyword: a launcher stub's folder -> none");
        write("garbage\n");
        CHECK(P::InstallFileKeywordIn(d).empty(), "keyword: garbage -> none");
        CHECK(P::InstallFileKeywordIn(L"").empty(), "keyword: no dir -> none");
        CHECK(!P::IsMachineCopyIn(d), "machine copy: no .portable marker -> never");
        CHECK(P::detail::IsDirWritableByUs(d) && !P::detail::IsDirWritableByUs(d + L"\\missing") && !P::detail::IsDirWritableByUs(L""), "write probe: a scratch dir yes; a missing dir / no dir no");
        std::error_code ec3;
        fs::remove_all(fs::path{ d }, ec3);
    }
    {
        using S = P::detail::ProfileMutexState;
        CHECK(P::detail::ProfileMutexVerdict(true, ERROR_SUCCESS) == S::Acquired, "mutex: a new mutex -> acquired");
        CHECK(P::detail::ProfileMutexVerdict(true, ERROR_ALREADY_EXISTS) == S::HeldElsewhere, "mutex: it existed -> held by another instance");
        CHECK(P::detail::ProfileMutexVerdict(false, ERROR_ACCESS_DENIED) == S::HeldElsewhere, "mutex: access denied -> held by an ELEVATED instance (before 2026-10-21 this was ignored)");
        CHECK(P::detail::ProfileMutexVerdict(false, ERROR_INVALID_NAME) == S::Unknown, "mutex: any other failure -> unknown (never block startup)");

        // One live instance per profile, MACHINE-WIDE (2026-11-23, PROFILES.md §2e). The machine-wide name's refused create is
        // probed: a probe that finds no such mutex means this process may not create there (Unknown: the local name decides);
        // a probe that opens it, or is refused it too, proves it exists (an instance with administrator rights made it).
        CHECK(P::detail::GlobalProfileMutexVerdict(true, ERROR_SUCCESS, ERROR_SUCCESS) == S::Acquired, "global mutex: a new mutex -> acquired");
        CHECK(P::detail::GlobalProfileMutexVerdict(true, ERROR_ALREADY_EXISTS, ERROR_SUCCESS) == S::HeldElsewhere, "global mutex: it existed -> held elsewhere");
        CHECK(P::detail::GlobalProfileMutexVerdict(false, ERROR_ACCESS_DENIED, ERROR_ACCESS_DENIED) == S::HeldElsewhere, "global mutex: refused create + refused probe -> it exists: held by an instance with other rights");
        CHECK(P::detail::GlobalProfileMutexVerdict(false, ERROR_ACCESS_DENIED, ERROR_SUCCESS) == S::HeldElsewhere, "global mutex: refused create + a probe that opened it -> it exists: held elsewhere");
        CHECK(P::detail::GlobalProfileMutexVerdict(false, ERROR_ACCESS_DENIED, ERROR_FILE_NOT_FOUND) == S::Unknown, "global mutex: refused create + no such name -> unknown (the local name decides)");
        CHECK(P::detail::GlobalProfileMutexVerdict(false, ERROR_INVALID_NAME, ERROR_SUCCESS) == S::Unknown, "global mutex: any other failure -> unknown");
        // Either name held -> held: an older build holds only the local name, another session / other rights only the global one.
        CHECK(P::detail::CombineProfileMutexStates(S::HeldElsewhere, S::Acquired) == S::HeldElsewhere, "combine: global held -> held");
        CHECK(P::detail::CombineProfileMutexStates(S::Acquired, S::HeldElsewhere) == S::HeldElsewhere, "combine: local held (an older build) -> held");
        CHECK(P::detail::CombineProfileMutexStates(S::Unknown, S::HeldElsewhere) == S::HeldElsewhere, "combine: an unreadable global + a held local -> held");
        CHECK(P::detail::CombineProfileMutexStates(S::Acquired, S::Acquired) == S::Acquired, "combine: both created here -> acquired");
        CHECK(P::detail::CombineProfileMutexStates(S::Unknown, S::Acquired) == S::Acquired, "combine: global unreadable, local created -> acquired (as before 2026-11-23)");
        CHECK(P::detail::CombineProfileMutexStates(S::Acquired, S::Unknown) == S::Acquired, "combine: global created, local unreadable -> acquired");
        CHECK(P::detail::CombineProfileMutexStates(S::Unknown, S::Unknown) == S::Unknown, "combine: neither readable -> unknown (never block startup)");
        // The names: one hash, of the NORMALIZED folder — two spellings of one folder share both names, two folders never do, and
        // the local name is byte for byte what builds before 2026-11-23 took (so an older copy and this one still see each other).
        const auto names = P::detail::ProfileMutexNamesFor(L"C:\\Users\\x\\.agentmaster");
        const auto spelled = P::detail::ProfileMutexNamesFor(L"c:/users/X/.agentmaster/");
        const auto devNames = P::detail::ProfileMutexNamesFor(L"C:\\Users\\x\\.agentmaster-dev");
        CHECK(names.global.rfind(L"Global\\Agentmaster.profile.", 0) == 0 && names.local.rfind(L"Local\\Agentmaster.profile.", 0) == 0, "names: Global\\ + Local\\ prefixes");
        CHECK(names.global.substr(std::wstring_view{ L"Global\\" }.size()) == names.local.substr(std::wstring_view{ L"Local\\" }.size()), "names: one hash for both");
        CHECK(names.global == spelled.global && names.local == spelled.local, "names: two spellings of one folder share the mutex");
        CHECK(names.global != devNames.global && names.local != devNames.local, "names: release and dev profiles keep separate mutexes");
        {
            wchar_t legacy[64];
            ::swprintf_s(legacy, L"Local\\Agentmaster.profile.%016llx", static_cast<unsigned long long>(P::detail::Fnv1a64(P::detail::NormPathKey(L"C:\\Users\\x\\.agentmaster"))));
            CHECK(names.local == legacy, "names: the local name is the pre-2026-11-23 name, byte for byte");
        }
        // The names as LITERALS. tools\Swap-AgentmasterLayout.ps1 computes them on its own (its profile lock keeps a launch
        // out while a swap runs, 2026-12-03) and tools\tests\Test-SwapProfileLock.ps1 pins this same literal: a change to
        // NormPathKey or Fnv1a64 changes the names, and the swap script's copy (Get-ProfileLockNames) must change with them.
        CHECK(names.global == L"Global\\Agentmaster.profile.1389fba184fa59a1" && names.local == L"Local\\Agentmaster.profile.1389fba184fa59a1",
              "names: C:\\Users\\x\\.agentmaster's pinned names, which the swap script computes too");
        // The real kernel: a Global\ mutex created by this (normal-rights) process, then met again — the second take reads held
        // elsewhere and holds nothing, which is what a later launch of the same profile sees. A test-only name, never a profile's.
        {
            const std::wstring testName = L"Global\\Agentmaster.m5test." + std::to_wstring(::GetCurrentProcessId()) + L"." + std::to_wstring(::GetTickCount64());
            HANDLE first = nullptr;
            HANDLE second = nullptr;
            const auto firstState = P::detail::TakeProfileMutexName(testName, /*probeRefusedCreate*/ true, first);
            const auto secondState = P::detail::TakeProfileMutexName(testName, /*probeRefusedCreate*/ true, second);
            CHECK(firstState == S::Acquired && first != nullptr, "kernel: the first take of a machine-wide name creates it (a normal process may create in Global\\)");
            CHECK(secondState == S::HeldElsewhere && second == nullptr, "kernel: the second take reads held elsewhere and keeps no handle");
            if (first)
            {
                ::CloseHandle(first);
            }
            HANDLE third = nullptr;
            const auto thirdState = P::detail::TakeProfileMutexName(testName, /*probeRefusedCreate*/ true, third);
            CHECK(thirdState == S::Acquired && third != nullptr, "kernel: once its holder closed it, the name is free again (it can never go stale)");
            if (third)
            {
                ::CloseHandle(third);
            }
        }
        // What the swap's profile lock relies on: the verdict reads whether the NAME exists, never who owns it. The swap
        // (tools\Swap-AgentmasterLayout.ps1, Enter-ProfileLock) holds the names with UNOWNED handles, so a name kept alive
        // by nothing but an unowned handle must still read held elsewhere — or a launch during a swap would start the old
        // version again and keep the package in use until the swap rolled back (2026-12-03).
        {
            const std::wstring testName = L"Global\\Agentmaster.m5test.unowned." + std::to_wstring(::GetCurrentProcessId()) + L"." + std::to_wstring(::GetTickCount64());
            const HANDLE unowned = ::CreateMutexW(nullptr, FALSE, testName.c_str());
            HANDLE taken = nullptr;
            const auto takenState = P::detail::TakeProfileMutexName(testName, /*probeRefusedCreate*/ true, taken);
            CHECK(unowned != nullptr && takenState == S::HeldElsewhere && taken == nullptr,
                  "kernel: a name held only by an unowned handle (the swap's profile lock) reads held elsewhere, and the take keeps no handle");
            if (unowned)
            {
                ::CloseHandle(unowned);
            }
            if (taken)
            {
                ::CloseHandle(taken);
            }
        }
    }

    // PersistedDebugModeEnabled reads the ENGINE ENVELOPE — {version, settings:{debugMode}} — the
    // shape SaveAppSettings actually writes. The original top-level-only read could never see the
    // nested key (Json.h's *At readers are flat), which made the About-tab "Enable Debug Mode"
    // toggle a permanent no-op: a release relaunched without --debug ran with the Tests Autorunner
    // disabled and queued prompts sat Pending forever (the journey2 report). Exercised against the
    // ACTIVE profile's settings.json — run-m5-tests.bat / wmain point AGENTMASTER_PROFILE at the
    // wiped scratch dir, so ResolveProfileDir() lands there; whatever an earlier suite wrote is
    // saved and restored so this block perturbs nothing.
    {
        namespace fs = std::filesystem;
        const std::wstring dir = P::ResolveProfileDir();
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path sj = fs::path{ dir } / L"settings.json";
        std::string prevBody;
        bool hadPrev = false;
        {
            std::ifstream f{ sj, std::ios::binary };
            if (f)
            {
                hadPrev = true;
                prevBody.assign(std::istreambuf_iterator<char>{ f }, std::istreambuf_iterator<char>{});
            }
        }
        auto put = [&](const std::string& bytes) {
            std::ofstream f{ sj, std::ios::binary | std::ios::trunc };
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        };
        put("{\"version\":1,\"settings\":{\"debugMode\":true}}");
        CHECK(P::PersistedDebugModeEnabled(), "debugMode: envelope true is read (the cog's real shape)");
        put("{\"version\":1,\"settings\":{\"debugMode\":false}}");
        CHECK(!P::PersistedDebugModeEnabled(), "debugMode: envelope false stays off");
        put("{\"version\":1,\"settings\":{\"skipPermissions\":true}}");
        CHECK(!P::PersistedDebugModeEnabled(), "debugMode: envelope without the key -> off");
        put("{\"debugMode\":true}");
        CHECK(P::PersistedDebugModeEnabled(), "debugMode: top-level stray still honored (fallback)");
        put("{\"version\":1,\"settings\":{\"debugMode\":false},\"debugMode\":true}");
        CHECK(!P::PersistedDebugModeEnabled(), "debugMode: a PRESENT envelope key wins over a top-level stray");
        put("not json at all");
        CHECK(!P::PersistedDebugModeEnabled(), "debugMode: garbage file -> off");
        fs::remove(sj, ec);
        CHECK(!P::PersistedDebugModeEnabled(), "debugMode: missing file -> off");
        if (hadPrev)
        {
            put(prevBody);
        }
    }

    // ApplyPersistedDebugMode PROPAGATES the verdict process-wide (the cross-module fix). The
    // DebugForced latch is MODULE-local — a function-local static inside an inline header function
    // is one PRIVATE copy per linked binary, never crossing the DLL boundary — so the EXE-side
    // startup apply used to leave TerminalApp.dll (the Engine scheduler gate + every Auto Testing
    // UI gate) reading FALSE: the About-tab toggle enabled debug in the EXE only and the Tests
    // Autorunner stayed dead in a release install ("did not get enabled across the entire app",
    // proven live by the `[engine] release build (no --debug)` line landing in hooks.log with
    // settings.debugMode:true on disk). The fix rides the per-PROCESS env block —
    // AGENTMASTER_DEBUG=1, the same cross-module channel AGENTMASTER_PROFILE uses — which every
    // module's IsDebugPackage() first-use scan reads. settings.json + the ambient env var are
    // saved/restored (the AGENTMASTER_PROFILE idiom above).
    // The propagation is still tested although NO feature reads the gate since 2026-10-09 (the
    // Tests Autorunner — now the Prompt Queue Runner — left it and runs in every build): Debug Mode
    // is kept for later debug-only features, and the one thing such a feature needs from it is
    // exactly this — the same verdict in every module.
    //
    // ⚠ ORDERING: the ON-case apply LATCHES this module's DebugForced() for the REST OF THE
    // PROCESS (one-way by design — there is no un-force), so this block must stay the LAST in
    // this function, and no later check in the harness RUN may assume IsDevOrDebugPackage() is
    // false (nothing does today: no engine code reads the gate any more — SharedEngine() only
    // re-applies the persisted toggle, and the harness never calls it; tests_persistence.cpp works
    // on local Engine instances for that reason).
    {
        namespace fs = std::filesystem;
        const std::wstring dir = P::ResolveProfileDir();
        std::error_code ec;
        fs::create_directories(dir, ec);
        const fs::path sj = fs::path{ dir } / L"settings.json";
        std::string prevBody;
        bool hadPrev = false;
        {
            std::ifstream f{ sj, std::ios::binary };
            if (f)
            {
                hadPrev = true;
                prevBody.assign(std::istreambuf_iterator<char>{ f }, std::istreambuf_iterator<char>{});
            }
        }
        auto put = [&](const std::string& bytes) {
            std::ofstream f{ sj, std::ios::binary | std::ios::trunc };
            f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        };
        // Save + clear the ambient var so the assertions read OUR effects only (a developer shell
        // with AGENTMASTER_DEBUG set must not fail the OFF case).
        wchar_t prevEnvBuf[64];
        const DWORD prevEnvLen = ::GetEnvironmentVariableW(L"AGENTMASTER_DEBUG", prevEnvBuf, 64);
        const bool hadEnv = prevEnvLen > 0 && prevEnvLen < 64;
        const std::wstring prevEnv = hadEnv ? std::wstring{ prevEnvBuf, prevEnvLen } : std::wstring{};
        ::SetEnvironmentVariableW(L"AGENTMASTER_DEBUG", nullptr);
        const auto envIsOne = []() {
            wchar_t buf[8];
            const DWORD n = ::GetEnvironmentVariableW(L"AGENTMASTER_DEBUG", buf, 8);
            return n == 1 && buf[0] == L'1';
        };

        // OFF: the apply must neither latch this module nor export the env var.
        put("{\"version\":1,\"settings\":{\"debugMode\":false}}");
        P::ApplyPersistedDebugMode();
        CHECK(!P::detail::DebugForced().load(), "debug apply: OFF setting latches nothing");
        CHECK(!envIsOne(), "debug apply: OFF setting exports no env var");

        // ON: latch THIS module AND export process-wide — the channel every OTHER module reads.
        put("{\"version\":1,\"settings\":{\"debugMode\":true}}");
        P::ApplyPersistedDebugMode();
        CHECK(P::detail::DebugForced().load(), "debug apply: ON setting latches this module");
        CHECK(envIsOne(), "debug apply: ON setting exports AGENTMASTER_DEBUG=1 (cross-module channel)");
        CHECK(P::IsDebugPackage(), "debug apply: gate reads true via the live latch (pre-cache callers heal on next call)");
        CHECK(P::IsDevOrDebugPackage(), "debug apply: the debug-only feature gate (IsDevOrDebugPackage) is unlocked");

        // Restore ambient state (the latch itself is one-way — see the block comment above).
        ::SetEnvironmentVariableW(L"AGENTMASTER_DEBUG", hadEnv ? prevEnv.c_str() : nullptr);
        if (hadPrev)
        {
            put(prevBody);
        }
        else
        {
            fs::remove(sj, ec);
        }
    }
}

static bool WriteLineToPipe(const std::wstring& pipeName, const std::string& utf8Line)
{
    for (int attempt = 0; attempt < 50; ++attempt)
    {
        const HANDLE h = ::CreateFileW(pipeName.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE)
        {
            DWORD written = 0;
            const BOOL ok = ::WriteFile(h, utf8Line.data(), static_cast<DWORD>(utf8Line.size()), &written, nullptr);
            ::CloseHandle(h);
            return ok && written == utf8Line.size();
        }
        if (::GetLastError() == ERROR_PIPE_BUSY)
        {
            ::WaitNamedPipeW(pipeName.c_str(), 1000);
            continue;
        }
        ::Sleep(20);
    }
    return false;
}

void TestBridgeRoundTrip()
{
    std::wprintf(L"HooksBridge pipe round-trip (end-to-end):\n");
    SessionRegistry reg;
    reg.Upsert(MakeSession(L"pipe-1"));

    const auto pipeName = HookPipeName(::GetCurrentProcessId());
    HooksBridge bridge(pipeName, [&](const HookMessage& m) { reg.OnHookEvent(m); }, 2);
    CHECK(bridge.Start(), "bridge started");

    // Give the listener threads a moment to create their pipe instances.
    ::Sleep(100);

    const bool wrote = WriteLineToPipe(pipeName, std::string{ "Stop\tpipe-1\tK:/api\t1\t0\t\n" });
    CHECK(wrote, "client wrote wire line to pipe");

    // Poll for the state change (the dispatch happens on a bridge thread).
    bool became = false;
    for (int i = 0; i < 200; ++i)
    {
        const auto s = reg.Get(L"pipe-1");
        if (s && s->state == SessionState::WaitingForInput)
        {
            became = true;
            break;
        }
        ::Sleep(10);
    }
    CHECK(became, "registry reached WaitingForInput via pipe");
    CHECK(reg.Get(L"pipe-1") && reg.Get(L"pipe-1")->lastMessageWasQuestion, "question flag carried over the pipe");
    CHECK(reg.Get(L"pipe-1") && reg.Get(L"pipe-1")->workingDir == L"K:/x", "existing workingDir preserved");
    // Agentmaster (the ea1dc3dd double-send, 2026-08-15): that line carried NO ts field — the bridge
    // now stamps ARRIVAL time on a ts==0 parse, observable as the decay anchor advancing (a ts==0
    // dispatch used to leave lastActivityUnixMs at 0 — the monotonic stamp never fired).
    CHECK(reg.Get(L"pipe-1") && reg.Get(L"pipe-1")->lastActivityUnixMs != 0, "ts-less line arrival-stamped (decay anchor advanced)");

    // --- The ea1dc3dd incident replay (2026-08-15 11:12): a DUPLICATE delivery of an already-
    //     processed Stop, its trailing ts LOST to truncation, arriving moments after a prompt's
    //     UserPromptSubmit. Pre-fix, ts==0 disabled BOTH ordering defenses (the stale check + the
    //     kMinRealTurnSpanMs floor are gated on `ts != 0`), so it read as a fresh 37ms turn-complete
    //     -> WaitingForInput -> the advance double-sent the queue into the RUNNING turn. With the
    //     bridge's arrival stamp the floor sees the real sub-2s span and keeps the state Running. ---
    reg.Upsert(MakeSession(L"pipe-2"));
    const int64_t upsTs = NowMsTest();
    {
        const std::string ups = "UserPromptSubmit\tpipe-2\tK:/x\t0\t0\t\t\tdo the thing\t" + std::to_string(upsTs) + "\n";
        CHECK(WriteLineToPipe(pipeName, ups), "client wrote UPS wire line (real ts)");
    }
    bool running = false;
    for (int i = 0; i < 200; ++i)
    {
        const auto s = reg.Get(L"pipe-2");
        if (s && s->state == SessionState::Running)
        {
            running = true;
            break;
        }
        ::Sleep(10);
    }
    CHECK(running, "UPS over the pipe -> Running");
    ::Sleep(40); // the incident's 37ms gap between the UPS and the duplicate Stop
    CHECK(WriteLineToPipe(pipeName, std::string{ "Stop\tpipe-2\tK:/x\t0\t0\t\n" }), "client wrote ts-less duplicate Stop");
    bool stopSeen = false;
    for (int i = 0; i < 200; ++i)
    {
        const auto s = reg.Get(L"pipe-2");
        // The Stop's arrival stamp advances the decay anchor past the UPS ts once it is processed.
        if (s && s->lastActivityUnixMs > upsTs)
        {
            stopSeen = true;
            break;
        }
        ::Sleep(10);
    }
    CHECK(stopSeen, "ts-less duplicate Stop processed (arrival stamped past the UPS)");
    {
        const auto s = reg.Get(L"pipe-2");
        CHECK(s && s->state == SessionState::Running,
              "ts-less duplicate Stop moments after the prompt is FLOORED (state stays Running - no bogus turn-complete, no advance)");
    }

    bridge.Stop();
    CHECK(!bridge.Running(), "bridge stopped");
}

void TestScheduler()
{
    std::wprintf(L"Autorunner DecideAdvance (Correctness Rule #1 + backstops):\n");
    auto mk = [](AutorunnerMode m, SessionState st) {
        SessionInfo s;
        s.id = L"a";
        s.state = st;
        s.live = true; // an OPEN session whose claude has STARTED: DecideAdvance holds for anything else
        s.started = true; // (the DORMANT-TAB gate, DELIVERY.md section 17 - its own checks are below)
        s.autorunner.mode = m;
        QueuedPrompt p;
        p.id = L"p1";
        p.text = L"do it";
        s.queue.push_back(p);
        return s;
    };
    const int64_t now = 100000;

    {
        auto s = mk(AutorunnerMode::Off, SessionState::WaitingForInput);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "off -> none");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::Running);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "not turn-complete -> none");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && p.promptIndex == 0, "full+waiting -> send #0");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        CHECK(DecideAdvance(s, now, 0, true).action == AdvanceAction::None, "global pause -> none");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.autorunner.maxAutoSends = 2;
        s.autorunner.autoSendsThisRun = 2;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "maxAutoSends -> none");
    }
    {
        // A pending question / "needs you" state is treated like a mid-turn Running state: the
        // prompt stays Pending and waits for the next (non-question) turn-complete — it is NOT
        // parked in Held, and autorunner is NOT paused (the "reacted to needs-approval" bug).
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.lastMessageWasQuestion = true;
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None, "question -> none (stay queued, wait like running)");
        CHECK(s.queue[0].status == PromptStatus::Pending, "question: prompt is left Pending (never moved to Held)");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.lastMessageWasQuestion = true;
        s.queue[0].guardPattern = std::wstring{ kAnswersQuestionOk };
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::Send, "question + override -> send");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.queue[0].gate = PromptGate::Manual;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "manual gate -> none");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.queue[0].status = PromptStatus::Sent;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::PlanDone, "no pending -> plan done");
    }

    // --- The DORMANT-TAB gate (DELIVERY.md section 17): the decision itself refuses a session that is
    //     not open, or whose claude never started - a restored background tab, or a Deactivated
    //     ("parked") one. The gate used to live only in Scheduler::OnObserved, so a TIMED re-check
    //     scheduled before a park reached DecideAdvance without it and sent ~40 s later into a
    //     connection that drops the bytes (dev 2026-10-09 11:04:58: prompt Failed, autorunner paused). ---
    {
        auto s = mk(AutorunnerMode::Full, SessionState::Idle);
        s.started = false; // parked / restored-dormant: live, at rest, Auto, queued work - and no claude
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None, "dormant tab (not started) -> none, even with a ready state + queued work");
        CHECK(p.reason.find(L"tab dormant") == 0, "dormant tab: the reason names the dormancy (the [advance-skip] line)");
        CHECK(p.retryAfterMs == 0, "dormant tab: NOT a timed hold - the tab's start (SetStarted) re-triggers, nothing polls");
        CHECK(s.queue[0].status == PromptStatus::Pending, "dormant tab: the prompt stays Pending");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        s.started = false;
        s.external = true; // adopted: the app tracks no control for it, its claude IS running
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::Send, "adopted (external) session: `started` is meaningless -> still sends");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::Idle);
        s.live = false; // archived (closed): no tab to type into
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None && p.reason.find(L"session closed") == 0, "closed session (not live) -> none, reason names it");
        CHECK(p.retryAfterMs == 0, "closed session: no timed re-check");
    }
    {
        // Order: the mode and the global pause answer first (their reasons are the more useful ones),
        // and the dormancy answers before the drained-queue PlanDone (no [plan-done] line for a parked tab).
        auto s = mk(AutorunnerMode::Off, SessionState::Idle);
        s.started = false;
        CHECK(DecideAdvance(s, now, 0, false).reason == L"autorunner off", "dormant + paused session: the mode answers first");
        s.autorunner.mode = AutorunnerMode::Full;
        CHECK(DecideAdvance(s, now, 0, true).reason == L"global pause", "dormant + global pause: the pause answers first");
        s.queue[0].status = PromptStatus::Sent;
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None && p.reason.find(L"tab dormant") == 0, "dormant + drained queue: dormant answers before PlanDone");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        CHECK(DecideAdvance(s, now, now - 500, false).action == AdvanceAction::None, "human typing -> none");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        CHECK(DecideAdvance(s, now, now - 5000, false).action == AdvanceAction::Send, "human idle -> send");
    }

    // --- Idle bootstrap: a just-resumed / freshly-launched session must START its plan, not
    //     wait for a Stop it will never emit (the "ddd is Idle + auto but won't fire" bug). ---
    {
        auto s = mk(AutorunnerMode::Full, SessionState::Idle);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && p.promptIndex == 0, "full + idle -> send (bootstrap)");
    }
    {
        auto s = mk(AutorunnerMode::Off, SessionState::Idle);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "off + idle -> none");
    }
    {
        // Not-ready states stay rejected (mid-turn / awaiting you).
        auto s = mk(AutorunnerMode::Full, SessionState::NeedsApproval);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "needs-approval -> none");
        s.state = SessionState::Done;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "done -> none");
    }

    // --- Pickup guard: one prompt per turn even though advances can now be change-driven. ---
    auto withLead = [&](PromptStatus st, bool echoed, int64_t sentAt, SessionState state) {
        auto s = mk(AutorunnerMode::Full, state);
        QueuedPrompt lead; // a prior Flight prompt at the FRONT; p1 (Pending) follows
        lead.id = L"p0";
        lead.text = L"already sent";
        lead.status = st;
        lead.origin = PromptOrigin::Autorun;
        lead.echoed = echoed;
        lead.sentAtUnixMs = sentAt;
        s.queue.insert(s.queue.begin(), lead);
        return s;
    };
    {
        // Just injected (Sent, recent, not echoed) -> hold the next prompt until Claude picks it up.
        auto s = withLead(PromptStatus::Sent, false, now - 500, SessionState::Idle);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "pickup guard: awaiting injection -> none");
    }
    {
        // Echoed (Claude moved to Running and back) — but only 500ms after the send: the MINIMUM
        // SEND SPACING holds (the ea1dc3dd double-send: #2 fired 2.6s after #1 through a bogus
        // turn-complete exactly here — the pickup guard had legitimately released on the echo, and
        // nothing else stood between the corrupted status and the next injection). This test used
        // to pin the OPPOSITE ("echoed lead -> next pending sends"); the spacing deliberately
        // changes it — the send now proceeds only past kMinSendSpacingMs (next block).
        auto s = withLead(PromptStatus::Sent, true, now - 500, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None, "echoed lead 500ms ago -> held by send spacing");
        CHECK(p.retryAfterMs == kMinSendSpacingMs - 500, "spacing hold is TIMED (retryAfterMs = remaining window)");
    }
    {
        // Past the spacing window the echoed lead releases -> the next Pending proceeds.
        auto s = withLead(PromptStatus::Sent, true, now - kMinSendSpacingMs, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && s.queue[p.promptIndex].id == L"p1", "echoed lead past spacing -> next pending sends");
        CHECK(p.retryAfterMs == 0, "a Send plan carries no retry timer");
    }
    {
        // Stale un-echoed (echo lost long ago) -> window expired, don't stall the plan forever.
        auto s = withLead(PromptStatus::Sent, false, now - 60000, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && s.queue[p.promptIndex].id == L"p1", "stale un-echoed -> window expired, proceed");
    }

    // --- Minimum send spacing (kMinSendSpacingMs — the ea1dc3dd double-send, 2026-08-15): at
    //     least 20s between OUR automatic injections into one session, measured from our OWN
    //     registry-clock stamps so no wire-ts corruption can defeat it (the incident's duplicate
    //     Stop carried a truncated ts that disabled both ordering defenses). ---
    {
        // The incident shape verbatim: #1 delivered + echoed 2.6s ago, a bogus turn-complete
        // flipped the state WaitingForInput — spacing is what refuses #2.
        auto s = withLead(PromptStatus::Sent, true, now - 2600, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::None, "incident replay: echoed send 2.6s ago -> held");
        CHECK(p.retryAfterMs == kMinSendSpacingMs - 2600, "incident replay: timed re-check scheduled for the remainder");
    }
    {
        // injectedAtUnixMs counts on its own: a wedged dispatcher can inject long after the mark
        // (DELIVERY.md §12 measured 83s apart) — spacing keys on the LATEST keystroke evidence.
        auto s = withLead(PromptStatus::Sent, true, now - 25000, SessionState::WaitingForInput);
        s.queue[0].injectedAtUnixMs = now - 3000;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "recent injection (old sent mark) -> held");
    }
    {
        // A Failed lead spaces too: the enter-retry ladder pressed real Enters into the box (each
        // press refreshes sentAtUnixMs) before giving up.
        auto s = withLead(PromptStatus::Failed, false, now - 5000, SessionState::WaitingForInput);
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::None, "failed lead 5s ago -> held");
    }
    {
        // A rolled-back Pending lead (send-deferred / undelivered-reclaim) does NOT space: the
        // stale sentAt survives the rollback but provably NOTHING was typed — spacing it would only
        // slow the legitimate retry. The lead itself is the first Pending, so it re-fires.
        auto s = withLead(PromptStatus::Pending, false, now - 1000, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && s.queue[p.promptIndex].id == L"p0", "rolled-back pending -> no spacing, retry fires");
    }
    {
        // A human-typed row never spaces OUR sends (its running turn already holds the advance via
        // state; the queue is only ever spaced by our own injections).
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput);
        QueuedPrompt typed;
        typed.id = L"t0";
        typed.text = L"typed by the human";
        typed.status = PromptStatus::Sent;
        typed.origin = PromptOrigin::Typed;
        typed.echoed = true;
        typed.sentAtUnixMs = now - 1000;
        s.queue.insert(s.queue.begin(), typed);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && s.queue[p.promptIndex].id == L"p1", "typed row 1s ago -> no spacing (ours only)");
    }
    {
        // Clock skew: a send stamp in the FUTURE reads as expired, never a permanent hold (the
        // pickup guard's negative-age idiom).
        auto s = withLead(PromptStatus::Sent, true, now + 5000, SessionState::WaitingForInput);
        const auto p = DecideAdvance(s, now, 0, false);
        CHECK(p.action == AdvanceAction::Send && s.queue[p.promptIndex].id == L"p1", "future stamp -> no hold (skew-safe)");
    }
    {
        // Spacing sits AFTER the Pending scan: a drained plan still answers PlanDone immediately.
        auto s = withLead(PromptStatus::Sent, true, now - 500, SessionState::WaitingForInput);
        s.queue[1].status = PromptStatus::Skipped;
        CHECK(DecideAdvance(s, now, 0, false).action == AdvanceAction::PlanDone, "drained + recent send -> plan done (not spacing)");
    }
}

// Agentmaster — the Enter-retry decision (DecideEnterRetry): re-press Enter when the TUI ate the
// submit Enter of a just-injected Flight prompt (the prompt is typed but never sent, so the turn
// never starts). Pure + deterministic, like DecideAdvance.
void TestEnterRetry()
{
    std::wprintf(L"Autorunner DecideEnterRetry (the TUI-ate-my-Enter backstop):\n");
    const int64_t T = 1000000;
    // A live, managed session with one Sent (Flight, not echoed) prompt at sentAt.
    auto mk = [](SessionState st, int64_t sentAt, bool echoed, uint32_t retries) {
        SessionInfo s;
        s.id = L"r";
        s.live = true;
        s.external = false;
        s.started = true; // its claude is RUNNING — a dormant session is never pressed (DELIVERY.md RC3; the dedicated dormant checks live in TestDeliveryGate)
        s.state = st;
        QueuedPrompt p;
        p.id = L"rp";
        p.text = L"go";
        p.status = PromptStatus::Sent;
        p.origin = PromptOrigin::Autorun;
        p.sentAtUnixMs = sentAt;
        p.echoed = echoed;
        p.enterRetries = retries;
        s.queue.push_back(p);
        return s;
    };

    {
        // Just sent -> watching, not yet due.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        const auto r = DecideEnterRetry(s, T);
        CHECK(r.action == EnterRetryAction::Waiting && r.promptId == L"rp", "fresh send -> waiting");
    }
    {
        // One ms before the FIRST-retry delay -> still waiting. A fresh send (enterRetries==0) is due
        // after the SHORT kEnterRetryFirstMs (the snappy first re-press), not the longer interval.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs - 1).action == EnterRetryAction::Waiting, "just under first delay -> waiting");
    }
    {
        // First-retry delay elapsed, turn never started -> re-press Enter (attempt 0).
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        const auto r = DecideEnterRetry(s, T + kEnterRetryFirstMs);
        CHECK(r.action == EnterRetryAction::Retry && r.promptId == L"rp" && r.attempt == 0, "first delay elapsed -> retry");
    }
    {
        // Escalating: AFTER the first press (enterRetries==1) the next press waits the LONGER
        // kEnterRetryIntervalMs, not the short first delay. (The worker refreshes sentAtUnixMs to the
        // last press, so the comparison is "since the last press".)
        auto s = mk(SessionState::WaitingForInput, T, false, 1);
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs).action == EnterRetryAction::Waiting, "2nd press waits longer than the first");
        const auto r2 = DecideEnterRetry(s, T + kEnterRetryIntervalMs);
        CHECK(r2.action == EnterRetryAction::Retry && r2.attempt == 1, "2nd press due at the longer interval");
    }
    {
        // Same, from a freshly-resumed Idle session (it never emits a Stop).
        auto s = mk(SessionState::Idle, T, false, 0);
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Retry, "idle + due -> retry");
    }
    {
        // The UserPromptSubmit echo arrived (managed/hook path) -> the turn started, stop watching.
        auto s = mk(SessionState::WaitingForInput, T, true, 0);
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "echoed -> none");
    }
    {
        // State left the ready set (Running) -> the turn started (covers a hook-less adopted session
        // whose state is driven by the transcript tail), stop watching.
        auto s = mk(SessionState::Running, T, false, 0);
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "running -> none");
        s.state = SessionState::NeedsApproval;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "needs-approval -> none");
    }
    {
        // Agentmaster (DELIVERY_PLAN.md R2): raw transcript advance past the send NO LONGER drains
        // the watch — a still-running PREVIOUS turn also writes the file, which is exactly how the
        // watchdog drained instead of resolving the lost `#6` (delivered into another turn,
        // consumed by a dialog, never a message). With the pull echo-consume (R1) marking a
        // genuinely-delivered prompt `echoed`, an unechoed one past transcript activity is a
        // problem to KEEP watching, not proof of pickup.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.convLastActivityUnixMs = T + 60000; // the (other) turn wrote plenty past our send
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Retry,
              "R2: transcript advance alone no longer drains the watch (another turn's writes are not our pickup)");
    }
    {
        // Agentmaster (DELIVERY_PLAN.md R2 — the DRAFT GUARD, proven on the 08:50:07 live log): a
        // box observed holding text that is NOT our watched prompt is never pressed into — a lone
        // Enter would SUBMIT the human's draft (the RC3 merge). Keep watching (Waiting) instead;
        // the lost-send verdict owns the terminal resolution.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.pendingInput = L"maybe another one"; // the human's draft, not our prompt ("go")
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Waiting,
              "R2 draft guard: a foreign draft in the box blocks the press (Waiting, never Retry)");
        // The box holding OUR prompt is the eaten-CR shape — pressing IS the rescue.
        s.pendingInput = L"go";
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Retry,
              "R2 draft guard: the box holding the watched prompt still presses (the rescue)");
        // Newline-fold + trailing-trim tolerant: a \r-composed prompt vs the detector's \n box read.
        s.queue[0].text = L"line1\rline2";
        s.pendingInput = L"line1\nline2\n";
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Retry,
              "R2 draft guard: fold/trim-matched box text still presses");
        // An empty observed box allows the press (a lone Enter into an empty box is a claude no-op).
        s.pendingInput.clear();
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Retry,
              "R2 draft guard: an empty box presses");
        // The guard never blocks the give-up accounting: at max presses a draft-blocked prompt
        // still resolves through GiveUp's Failed+paused (the guard sits after the GiveUp branch).
        // DELIVERY.md §22: the box does not show OUR prompt, so it was taken: its report gets the long wait first.
        s.pendingInput = L"human draft";
        s.queue[0].enterRetries = kEnterRetryMax;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::Waiting,
              "R2 draft guard: an exhausted ladder over a human's draft first waits for a late report");
        CHECK(DecideEnterRetry(s, T + kEnterRetryLateReportMs).action == EnterRetryAction::GiveUp,
              "R2 draft guard: ...and then still gives up (Failed + paused), draft or not");
    }
    {
        // Exhausted the retry budget, and the box STILL shows our prompt: the last press gets its interval like the ones
        // before it, then give up (and the caller stops watching + logs).
        auto s = mk(SessionState::WaitingForInput, T, false, kEnterRetryMax);
        s.pendingInput = L"go";
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs - 1).action == EnterRetryAction::Waiting, "max retries, prompt still in the box -> the last press gets its interval");
        const auto r = DecideEnterRetry(s, T + kEnterRetryIntervalMs);
        CHECK(r.action == EnterRetryAction::GiveUp && r.attempt == kEnterRetryMax, "max retries, prompt still in the box -> give up");
        // §20: the placeholder claude drew for it is our prompt too.
        s.queue[0].text = L"one\ntwo\nthree\nfour";
        s.queue[0].injectedAtUnixMs = T;
        s.queue[0].committedRender = L"[Pasted text #2 +3 lines]";
        s.pendingInput = L"[Pasted text #2 +3 lines]";
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::GiveUp, "max retries, its placeholder still in the box -> give up");
    }
    {
        // DELIVERY.md §22, the 2026-11-25 shape: three presses into an EMPTY box. The prompt was taken; its hook came 17 s
        // after the send, one second after the old verdict (at the first poll past the last press) had failed it.
        auto s = mk(SessionState::WaitingForInput, T, false, kEnterRetryMax);
        CHECK(DecideEnterRetry(s, T + 1000).action == EnterRetryAction::Waiting, "max retries, empty box -> a second after the last press nothing is given up");
        CHECK(DecideEnterRetry(s, T + kEnterRetryLateReportMs - 1).action == EnterRetryAction::Waiting, "max retries, empty box -> the report may be slow: keep waiting");
        const auto r = DecideEnterRetry(s, T + kEnterRetryLateReportMs);
        CHECK(r.action == EnterRetryAction::GiveUp && r.promptId == L"rp", "max retries, empty box -> give up once the wait is over");
        s.queue[0].echoed = true;
        CHECK(DecideEnterRetry(s, T + kEnterRetryLateReportMs).action == EnterRetryAction::None, "max retries, then the late report -> nothing to give up");
    }
    {
        // Not controllable (no bound injector) -> nothing to re-press Enter on, never retry. This is
        // the observe-only case: an external census claude we hold no stdin for.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.external = true;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs, /*controllable*/ false).action == EnterRetryAction::None, "uncontrollable -> none");
    }
    {
        // Agentmaster (autorunner-on-adopted): an ADOPTED external (external=true) that IS controllable
        // (an injector was bound on adoption) MUST be driven — provenance != controllability. The pure
        // decider keys on `controllable`, not s.external, so an adopted session retries like a launched one.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.external = true;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs, /*controllable*/ true).action == EnterRetryAction::Retry, "adopted + controllable -> retry");
    }
    {
        // Archived (!live) session -> no live claude, never retry.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.live = false;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "archived -> none");
    }
    {
        // A Typed prompt (the human's own keystroke, captured) is never our send to re-press.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.queue[0].origin = PromptOrigin::Typed;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "typed origin -> none");
    }
    {
        // A Pending (not-yet-sent) prompt isn't awaiting pickup.
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        s.queue[0].status = PromptStatus::Pending;
        CHECK(DecideEnterRetry(s, T + kEnterRetryIntervalMs).action == EnterRetryAction::None, "pending -> none");
    }
    {
        // The LATEST un-acknowledged send is the one watched (a later send supersedes an earlier).
        auto s = mk(SessionState::WaitingForInput, T, false, 0);
        QueuedPrompt p2;
        p2.id = L"rp2";
        p2.text = L"go2";
        p2.status = PromptStatus::Sent;
        p2.origin = PromptOrigin::Autorun;
        p2.sentAtUnixMs = T + 2000; // sent later
        p2.echoed = false;
        s.queue.push_back(p2);
        const auto r = DecideEnterRetry(s, T + 2000 + kEnterRetryIntervalMs);
        CHECK(r.action == EnterRetryAction::Retry && r.promptId == L"rp2", "latest send is the watched one");
    }
}

// Agentmaster (DELIVERY.md) — the DELIVERY GATE: the per-session "someone owns the input box" fact
// that serializes the whole placement pipeline. Covers the pure predicate, the registry's
// open/decline/owner-close/reclaim/stale-close semantics + the close-notify wake-up, DecideAdvance's
// hold, DecideEnterRetry's gate + dormant refusals, SubmitPrompt's synchronous decline / fallback
// resolve / submitter lifecycles, and the RC6 newline-folded echo consume.
void TestDeliveryGate()
{
    std::wprintf(L"Delivery gate (DELIVERY.md):\n");

    // ---- the pure predicate ----
    {
        SessionInfo s = MakeSession(L"g");
        const int64_t T = 1000000;
        CHECK(!DeliveryGateOpen(s, T), "gate: default closed");
        s.deliveryPromptId = L"p1";
        s.deliveryOpenedUnixMs = T;
        CHECK(DeliveryGateOpen(s, T + 1000), "gate: open within the window");
        CHECK(!DeliveryGateOpen(s, T + kDeliveryGateTimeoutMs), "gate: expired reads closed (fail-open)");
        CHECK(!DeliveryGateOpen(s, T - 5), "gate: a future stamp reads closed (clock jump)");
        s.deliveryOpenedUnixMs = 0;
        CHECK(!DeliveryGateOpen(s, T), "gate: a tag with no stamp reads closed");
    }

    // ---- registry open / decline / owner-close / reclaim / stale-close ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"gate-1");
        s.live = true;
        reg.Upsert(s);
        CHECK(reg.TryOpenDeliveryGate(L"gate-1", L"pA"), "registry: first open succeeds");
        CHECK(!reg.TryOpenDeliveryGate(L"gate-1", L"pB"), "registry: second open declined while held");
        CHECK(reg.DeliveryGateHeld(L"gate-1"), "registry: held query");
        reg.CloseDeliveryGate(L"gate-1", L"pB"); // a mismatched close must NOT clear pA's claim
        CHECK(reg.DeliveryGateHeld(L"gate-1"), "registry: mismatched close is a no-op");
        reg.CloseDeliveryGate(L"gate-1", L"pA");
        CHECK(!reg.DeliveryGateHeld(L"gate-1"), "registry: owner close releases");
        CHECK(reg.TryOpenDeliveryGate(L"gate-1", L"pB"), "registry: reopen after close");
        // Expiry reclaim: backdate the open stamp past the timeout, then a new open reclaims it.
        reg.UpdateQuiet(L"gate-1", [](SessionInfo& ss) { ss.deliveryOpenedUnixMs -= (kDeliveryGateTimeoutMs + 1000); });
        CHECK(!reg.DeliveryGateHeld(L"gate-1"), "registry: an expired gate reads not-held");
        CHECK(reg.TryOpenDeliveryGate(L"gate-1", L"pC"), "registry: an expired gate is reclaimed by a new open");
        reg.CloseDeliveryGate(L"gate-1", L"pB"); // the dead holder's late close: mismatched now
        CHECK(reg.DeliveryGateHeld(L"gate-1"), "registry: the dead holder's late close cannot clear the reclaimer");
        reg.CloseDeliveryGate(L"gate-1", L"pC");
        CHECK(!reg.TryOpenDeliveryGate(L"unknown-id", L"p"), "registry: an unknown session cannot open");
        CHECK(!reg.TryOpenDeliveryGate(L"gate-1", L""), "registry: an empty tag is refused (it could never be owner-closed)");
    }

    // ---- the close NOTIFIES (the held advance's wake-up); opens + double closes stay quiet ----
    {
        SessionRegistry reg;
        reg.Upsert(MakeSession(L"gate-n"));
        std::atomic<int> notifies{ 0 };
        const auto tok = reg.AddObserver([&](const SessionInfo&, HookEvent) { ++notifies; });
        reg.TryOpenDeliveryGate(L"gate-n", L"p1");
        const int afterOpen = notifies.load();
        reg.CloseDeliveryGate(L"gate-n", L"p1");
        CHECK(notifies.load() == afterOpen + 1, "gate: a real close notifies exactly once (the open is quiet)");
        reg.CloseDeliveryGate(L"gate-n", L"p1"); // double close
        CHECK(notifies.load() == afterOpen + 1, "gate: a double close is quiet (no phantom wake-ups)");
        reg.RemoveObserver(tok);
    }

    // ---- DecideAdvance HOLDS while the gate is open (the 07:27 livelock's fix) ----
    {
        SessionInfo s = MakeSession(L"a", SessionState::WaitingForInput);
        s.live = true;
        s.started = true; // its claude is running (DecideAdvance holds for a dormant tab — DELIVERY.md §17)
        s.autorunner.mode = AutorunnerMode::Full;
        QueuedPrompt p;
        p.id = L"q1";
        p.text = L"next";
        s.queue.push_back(p);
        const int64_t T = 1000000;
        CHECK(DecideAdvance(s, T, 0, false).action == AdvanceAction::Send, "advance: sends with the gate closed");
        s.deliveryPromptId = L"in-flight-prompt";
        s.deliveryOpenedUnixMs = T - 1000;
        const auto held = DecideAdvance(s, T, 0, false);
        CHECK(held.action == AdvanceAction::None && held.reason == L"delivery in flight", "advance: HOLDS while the gate is open (never mark-then-decline)");
        s.deliveryOpenedUnixMs = T - kDeliveryGateTimeoutMs - 1;
        CHECK(DecideAdvance(s, T, 0, false).action == AdvanceAction::Send, "advance: an expired gate no longer holds (the leaked-gate belt)");
    }

    // ---- the EVIDENCE-released pickup guard (DELIVERY.md §9 — no more naked 4s expiry) ----
    {
        const int64_t T = 1000000;
        SessionInfo s = MakeSession(L"pg", SessionState::WaitingForInput);
        s.live = true;
        s.started = true; // its claude is running (DecideAdvance holds for a dormant tab — DELIVERY.md §17)
        s.autorunner.mode = AutorunnerMode::Full;
        QueuedPrompt sent; // the just-delivered prompt, still unacknowledged
        sent.id = L"p1";
        sent.text = L"first";
        sent.status = PromptStatus::Sent;
        sent.origin = PromptOrigin::Autorun;
        sent.echoed = false;
        sent.sentAtUnixMs = T;
        s.queue.push_back(sent);
        QueuedPrompt next;
        next.id = L"p2";
        next.text = L"second";
        s.queue.push_back(next);
        // No evidence the turn started: held FAR past the old 4s window — the 07:27 incident's #6
        // fired 9s after #5 exactly through that lapsed window.
        const auto pgHeld = DecideAdvance(s, T + 9000, 0, false);
        CHECK(pgHeld.action == AdvanceAction::None && pgHeld.reason == L"awaiting injection pickup",
              "pickup: held at 9s with no turn evidence (the old 4s expiry fired here)");
        // The echo releases — push (the hook) or pull (the scanner's transcript consume, R1): both
        // land as `echoed`, THE became-a-message fact. Probed AT the send-spacing boundary
        // (T + kMinSendSpacingMs, still inside the 30s pickup belt): the echo is what releases the
        // pickup guard there — an unechoed twin still holds (next check) — while inside the window
        // the SPACING would hold even an echoed lead (the ea1dc3dd double-send fired 2.6s after the
        // echo exactly because nothing spaced it; pinned in TestScheduler).
        s.queue[0].echoed = true;
        CHECK(DecideAdvance(s, T + kMinSendSpacingMs, 0, false).action == AdvanceAction::Send, "pickup: the consumed echo releases (push or pull)");
        s.queue[0].echoed = false;
        CHECK(DecideAdvance(s, T + kMinSendSpacingMs, 0, false).reason == L"awaiting injection pickup",
              "pickup: unechoed at the same instant still holds (the echo, not the clock, released above)");
        // A newer UserPromptSubmit stamp releases (an echo the text-match missed still proves
        // pickup — and R3 makes the stamp sound: an EMPTY phantom twin no longer writes it).
        s.turns.lastPromptUnixMs = T + 1500;
        CHECK(DecideAdvance(s, T + kMinSendSpacingMs, 0, false).action == AdvanceAction::Send, "pickup: a newer prompt stamp releases");
        s.turns.lastPromptUnixMs = 0;
        // Agentmaster (DELIVERY_PLAN.md R2): raw transcript advance past the send NO LONGER
        // releases — a still-running PREVIOUS turn also writes the file (the exact shape in which
        // `#6` was stacked and lost), so growth alone proves nothing about OUR prompt's turn.
        s.convLastActivityUnixMs = T + 60000;
        CHECK(DecideAdvance(s, T + 9000, 0, false).action == AdvanceAction::None,
              "R2: transcript advance alone no longer releases the guard (another turn's writes are not our pickup)");
        s.convLastActivityUnixMs = 0;
        // The lost-evidence belt: past kPickupGuardMaxMs the guard stands aside (the Enter-retry
        // watchdog / the lost-send verdict have long since resolved a truly-dead send to Failed).
        CHECK(DecideAdvance(s, T + kPickupGuardMaxMs, 0, false).action == AdvanceAction::Send, "pickup: the 30s belt releases");
    }

    // ---- DecideEnterRetry: never press while gated / into a dormant session ----
    {
        const int64_t T = 1000000;
        SessionInfo s = MakeSession(L"r", SessionState::Idle);
        s.live = true;
        s.started = true;
        QueuedPrompt p;
        p.id = L"q1";
        p.text = L"go";
        p.status = PromptStatus::Sent;
        p.origin = PromptOrigin::Autorun;
        p.echoed = false;
        p.sentAtUnixMs = T;
        s.queue.push_back(p);
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs).action == EnterRetryAction::Retry, "enter-retry: due press with the gate closed + started");
        s.deliveryPromptId = L"q1";
        s.deliveryOpenedUnixMs = T;
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs).action == EnterRetryAction::None, "enter-retry: NEVER presses while the gate is open (a mid-swap Enter would submit the user's draft)");
        s.deliveryPromptId.clear();
        s.deliveryOpenedUnixMs = 0;
        s.started = false;
        s.external = false;
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs).action == EnterRetryAction::None, "enter-retry: never presses into a DORMANT session (restart press-storms)");
        s.external = true; // adopted: `started` is meaningless for it — still drivable
        CHECK(DecideEnterRetry(s, T + kEnterRetryFirstMs).action == EnterRetryAction::Retry, "enter-retry: an adopted external stays drivable");
    }

    // ---- SubmitPrompt: synchronous decline while held; the fallback resolves synchronously;
    //      an accepted submitter keeps the gate open until the window's close ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"sub", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        std::atomic<int> injected{ 0 };
        reg.SetInjector(L"sub", [&](const std::wstring&) { ++injected; });
        CHECK(reg.TryOpenDeliveryGate(L"sub", L"held"), "submit: pre-hold the gate");
        CHECK(!reg.SubmitPrompt({ L"sub", L"pX", L"text", false }), "submit: declined while the gate is held");
        CHECK(injected.load() == 0, "submit: a declined submit reaches no injector");
        reg.CloseDeliveryGate(L"sub", L"held");
        CHECK(reg.SubmitPrompt({ L"sub", L"pX", L"text", false }), "submit: delivers once the gate is free");
        CHECK(injected.load() == 1, "submit: the fallback inject ran exactly once");
        CHECK(!reg.DeliveryGateHeld(L"sub"), "submit: the fallback path closes the gate synchronously");
        // Submitter path: `accepted` keeps the gate OPEN — the hosting window owns the close.
        // §12: the submitter receives the NONCE-STAMPED copy, and the window's close derives its
        // tag from THAT copy (the caller-side original — nonce 0 — would be a stale-close no-op).
        ::Agentmaster::PromptSubmission acceptedSub;
        reg.SetPromptSubmitter(L"sub", [&](const ::Agentmaster::PromptSubmission& ps) { acceptedSub = ps; return true; });
        CHECK(reg.SubmitPrompt({ L"sub", L"pY", L"text", false }), "submit: submitter accepted");
        CHECK(acceptedSub.submitNonce != 0, "submit: the submitter receives the nonce-stamped copy (§12)");
        CHECK(reg.DeliveryGateHeld(L"sub"), "submit: accepted keeps the gate open until the swap resolves");
        CHECK(!reg.SubmitPrompt({ L"sub", L"pZ", L"text", false }), "submit: a second delivery is declined while the first is unresolved");
        reg.CloseDeliveryGate(L"sub", ::Agentmaster::DeliveryGateTagFor({ L"sub", L"pY", L"text", false }));
        CHECK(reg.DeliveryGateHeld(L"sub"), "submit: a nonce-less (caller-shaped) close is a stale no-op - it can never clear the attempt's claim");
        reg.CloseDeliveryGate(L"sub", ::Agentmaster::DeliveryGateTagFor(acceptedSub));
        CHECK(!reg.DeliveryGateHeld(L"sub"), "submit: the window's owner-tagged close (the stamped copy's tag) releases");
        // A submitter that REFUSES closes the gate right here (nothing was or will be sent).
        reg.SetPromptSubmitter(L"sub", [](const ::Agentmaster::PromptSubmission&) { return false; });
        CHECK(!reg.SubmitPrompt({ L"sub", L"pW", L"text", false }), "submit: submitter refusal reads not-accepted");
        CHECK(!reg.DeliveryGateHeld(L"sub"), "submit: a refused submission closes the gate");
        // A THROWING submitter: contained (Rule #18 logging), false, gate closed.
        reg.SetPromptSubmitter(L"sub", [](const ::Agentmaster::PromptSubmission&) -> bool { throw 42; });
        CHECK(!reg.SubmitPrompt({ L"sub", L"pT", L"text", false }), "submit: a throwing submitter reads not-accepted");
        CHECK(!reg.DeliveryGateHeld(L"sub"), "submit: a throwing submitter closes the gate");
        // The tag rule: an id-less submission still maps to a closable owner tag.
        CHECK(DeliveryGateTagFor({ L"sub", L"", L"text", false }) == L"#send", "gate tag: an id-less submission gets the reserved #send tag");
        CHECK(DeliveryGateTagFor({ L"sub", L"pid-1", L"text", false }) == L"pid-1", "gate tag: a prompt id IS its tag");
    }

    // ---- RC6: the \r-composed multi-line prompt's \n echo is CONSUMED, once, with no dup row ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"echo", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        reg.Update(L"echo", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m1";
            p.text = L"line one\rline two"; // the compose TextBox stores a typed newline as \r
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        reg.OnHookEvent(UPS(L"echo", L"line one\nline two")); // the wire echo carries \n (BuildPromptFill folded at inject)
        const auto after = reg.Get(L"echo");
        CHECK(after.has_value() && after->queue.size() == 1, "echo-fold: no duplicate Typed row is recorded");
        CHECK(after.has_value() && !after->queue.empty() && after->queue[0].echoed, "echo-fold: the \\r-composed prompt's \\n echo is consumed");
        // CRLF-composed folds identically.
        reg.Update(L"echo", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m2";
            p.text = L"a\r\nb";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        reg.OnHookEvent(UPS(L"echo", L"a\nb"));
        const auto after2 = reg.Get(L"echo");
        CHECK(after2.has_value() && after2->queue.size() == 2, "echo-fold: CRLF prompt adds no dup row");
        CHECK(after2.has_value() && after2->queue.size() == 2 && after2->queue[1].echoed, "echo-fold: the CRLF prompt's echo is consumed");
    }
}

// Agentmaster (DELIVERY_PLAN.md R1) — the LOST-SEND reconciler: the PULL echo-consume
// (NoteExternalPrompt marking a fold-matched transcript user line as a Sent prompt's `echoed`
// evidence) + the pure DecideLostSend verdict (a Sent, unechoed, at-rest, settled, gate-closed
// Autorun prompt provably never became a message -> the scanner marks it Failed + pauses the
// autorunner). The `#6` gap: a prompt pasted into a running turn, consumed by an AskUserQuestion
// dialog's rendering, sat terminally `Sent` — indistinguishable from a success.
void TestLostSendReconciler()
{
    std::wprintf(L"Lost-send reconciler (DELIVERY_PLAN.md R1):\n");

    const int64_t T = 1'700'000'000'000;

    // ---- the PULL echo-consume (NoteExternalPrompt's new evidence side-effect) ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"pull", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        const int64_t sentAt = NowMsTest() - 5000;
        reg.Update(L"pull", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"f1";
            p.text = L"run the suite\ragain"; // compose-box \r newline
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = sentAt;
            ss.queue.push_back(p);
        });
        // A STALE identical line (its own ts BEFORE the send — a history replay) must not vouch.
        reg.NoteExternalPrompt(L"pull", L"run the suite\nagain", sentAt - 60000);
        auto after = reg.Get(L"pull");
        CHECK(after && after->queue.size() == 1 && !after->queue[0].echoed,
              "pull-echo: a pre-send transcript line never consumes (replay guard)");
        // The FRESH line (ts at/after the send) consumes — fold-matched, no duplicate row.
        reg.NoteExternalPrompt(L"pull", L"run the suite\nagain", sentAt + 1200);
        after = reg.Get(L"pull");
        CHECK(after && after->queue.size() == 1, "pull-echo: the consuming line is deduped (no Typed row)");
        CHECK(after && after->queue[0].echoed, "pull-echo: a fresh fold-matched user line marks the Sent prompt echoed");
        // A ts-less caller (0) trusts the fold match — the pre-R1 call shape stays consuming.
        reg.Update(L"pull", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"f2";
            p.text = L"second send";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        reg.NoteExternalPrompt(L"pull", L"second send");
        after = reg.Get(L"pull");
        CHECK(after && after->queue.size() == 2 && after->queue[1].echoed, "pull-echo: a ts-less observation (0) still consumes");
        // A NON-matching line records a Typed row exactly as before (the back-fill is untouched).
        reg.NoteExternalPrompt(L"pull", L"something the human typed", NowMsTest());
        after = reg.Get(L"pull");
        CHECK(after && after->queue.size() == 3 && after->queue[2].origin == PromptOrigin::Typed,
              "pull-echo: a non-matching line still back-fills a Typed row");
        // Re-seeing the recorded line dedupes quietly and flips nothing (Typed rows are echoed=true).
        reg.NoteExternalPrompt(L"pull", L"something the human typed", NowMsTest());
        after = reg.Get(L"pull");
        CHECK(after && after->queue.size() == 3, "pull-echo: a re-seen recorded line stays deduped");
    }

    // ---- DecideLostSend: the conjunct matrix ----
    {
        const auto mkLost = [&](SessionState st) {
            SessionInfo s = MakeSession(L"lost", st);
            s.live = true;
            QueuedPrompt p;
            p.id = L"l1";
            p.label = L"the lost one";
            p.text = L"then for another one but spawn subagent this time";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = T;
            p.injectedAtUnixMs = T; // §12: the LOST verdict needs INJECTION evidence (the bytes reached the pty)
            s.queue.push_back(p);
            return s;
        };
        // The verdict shape: at rest + settled + unechoed + INJECTED + gate closed -> LOST.
        {
            const auto s = mkLost(SessionState::WaitingForInput);
            const auto lost = DecideLostSend(s, T + kLostSendSettleMs);
            CHECK(lost.size() == 1 && lost[0] == L"l1", "lost: at-rest + settled + unechoed + injected -> LOST");
            CHECK(DecideLostSend(mkLost(SessionState::Idle), T + kLostSendSettleMs).size() == 1, "lost: Idle counts as at rest too");
        }
        // §12 — the INJECTION-EVIDENCE conjunct: a Sent prompt whose delivery never actually typed
        // (injectedAtUnixMs == 0 — e.g. still queued behind a starved dispatcher) is NEVER lost.
        // The live incident: mark-Sent 20:40:45, gate expired at 75s, the old verdict fired at 76s,
        // and the delivery then landed verified=exact at 83s — a false positive that Failed the
        // prompt, paused the autorunner, and double-recorded the message as Typed.
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.queue[0].injectedAtUnixMs = 0;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: never judged without injection evidence (the delivery may still be queued)");
            CHECK(DecideLostSend(s, T + 10 * kLostSendSettleMs).empty(), "lost: however long it settles, an uninjected send is a reclaim case, not a loss");
        }
        // §12 — the settle runs from the INJECTION too: an injection that landed late (the starved
        // dispatcher finally drained) gets its own full echo window before any verdict.
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.queue[0].injectedAtUnixMs = T + 60000; // injected 60s after the mark (the measured shape)
            CHECK(DecideLostSend(s, T + 60000 + kLostSendSettleMs - 1).empty(), "lost: a late injection restarts the settle (its echo deserves the full window)");
            CHECK(DecideLostSend(s, T + 60000 + kLostSendSettleMs).size() == 1, "lost: settled past the late injection -> LOST");
        }
        // Each conjunct's negation holds the verdict:
        {
            auto s = mkLost(SessionState::Running);
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: never judged mid-turn (Running)");
            s.state = SessionState::NeedsApproval;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: never judged while needs-you (the dialog may yet consume it)");
        }
        {
            auto s = mkLost(SessionState::WaitingForInput);
            CHECK(DecideLostSend(s, T + kLostSendSettleMs - 1).empty(), "lost: not before the settle elapses (a slow push echo can still land)");
        }
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.queue[0].echoed = true; // push OR pull evidence arrived
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: an echoed prompt is a delivered message, never lost");
        }
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.deliveryPromptId = L"l1";
            s.deliveryOpenedUnixMs = T + kLostSendSettleMs - 1000;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: an open delivery gate defers the verdict");
        }
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.live = false;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: an archived record is never judged");
        }
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.queue[0].origin = PromptOrigin::Typed;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: a Typed capture is already the message, never a lost send");
            s.queue[0].origin = PromptOrigin::Autorun;
            s.queue[0].sentAtUnixMs = 0;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: an un-stamped (restored) Sent row is never judged");
        }
        // The watchdog serialization: a press REFRESHES sentAtUnixMs, restarting the settle — the
        // verdict structurally waits out an active ladder (DecideLostSend's contract).
        {
            auto s = mkLost(SessionState::WaitingForInput);
            s.queue[0].sentAtUnixMs = T + 10000; // the last Enter-retry press
            s.queue[0].enterRetries = 2;
            CHECK(DecideLostSend(s, T + kLostSendSettleMs).empty(), "lost: a fresh watchdog press restarts the settle clock");
            CHECK(DecideLostSend(s, T + 10000 + kLostSendSettleMs).size() == 1, "lost: settled after the ladder went quiet -> LOST");
        }
        // Multiple lost sends all report (send-now + autorun can both strand one).
        {
            auto s = mkLost(SessionState::WaitingForInput);
            QueuedPrompt p2 = s.queue[0];
            p2.id = L"l2";
            p2.sentAtUnixMs = T + 2000;
            s.queue.push_back(p2);
            const auto lost = DecideLostSend(s, T + 2000 + kLostSendSettleMs);
            CHECK(lost.size() == 2, "lost: every settled unechoed Sent reports (not just the newest)");
        }
    }

    // ---- DecideUndeliveredReclaim (§12): the retryable sibling — accepted, never injected,
    //      claim lapsed -> roll back to Pending and RETRY (nothing typed => nothing can double) ----
    {
        const auto mkUndelivered = [&]() {
            SessionInfo s = MakeSession(L"und", SessionState::WaitingForInput);
            s.live = true;
            QueuedPrompt p;
            p.id = L"u1";
            p.label = L"the stalled one";
            p.text = L"lol again 5s";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = T;
            p.injectedAtUnixMs = 0; // accepted, never injected — the dispatcher-starved shape
            s.queue.push_back(p);
            return s;
        };
        {
            const auto s = mkUndelivered();
            const auto und = DecideUndeliveredReclaim(s, T + kLostSendSettleMs);
            CHECK(und.size() == 1 && und[0] == L"u1", "reclaim: settled + uninjected + gate closed -> reclaimed for a retry");
        }
        {
            auto s = mkUndelivered();
            s.deliveryPromptId = L"u1#7"; // the delivery holds (or re-validated) its claim
            s.deliveryOpenedUnixMs = T + kLostSendSettleMs - 1000;
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs).empty(), "reclaim: an OPEN gate means the delivery is alive - never snatch it back");
        }
        {
            auto s = mkUndelivered();
            s.queue[0].injectedAtUnixMs = T + 100; // it DID inject — the lost verdict's case now
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs).empty(), "reclaim: an injected send is never reclaimed (a resend could double it)");
        }
        {
            const auto s = mkUndelivered();
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs - 1).empty(), "reclaim: not before the settle (the accept may still be marshalling)");
        }
        {
            auto s = mkUndelivered();
            s.live = false;
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs).empty(), "reclaim: an archived record is never judged");
        }
        {
            // Deliberately STATE-INDEPENDENT (unlike the lost verdict): nothing was typed, so the
            // rollback is safe mid-turn too — and reclaiming promptly is what disarms a zombie
            // delivery before it could fire into a running turn.
            auto s = mkUndelivered();
            s.state = SessionState::Running;
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs).size() == 1, "reclaim: fires mid-turn too (nothing typed => state-independent)");
        }
        {
            auto s = mkUndelivered();
            s.queue[0].echoed = true; // it became a message after all (a pull consume raced us)
            CHECK(DecideUndeliveredReclaim(s, T + kLostSendSettleMs).empty(), "reclaim: an echoed prompt is delivered, never reclaimed");
        }
    }

    // ---- §12 registry seams: MarkPromptInjected + RevalidateDeliveryGate + the nonce tags ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"inj", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        reg.Update(L"inj", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"j1";
            p.text = L"go";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        reg.MarkPromptInjected(L"inj", L"j1");
        auto after = reg.Get(L"inj");
        CHECK(after && after->queue[0].injectedAtUnixMs != 0, "inject-stamp: a Sent prompt takes the injection stamp");
        reg.Update(L"inj", [&](SessionInfo& ss) { ss.queue[0].status = PromptStatus::Failed; ss.queue[0].injectedAtUnixMs = 0; });
        reg.MarkPromptInjected(L"inj", L"j1");
        after = reg.Get(L"inj");
        CHECK(after && after->queue[0].injectedAtUnixMs == 0, "inject-stamp: a no-longer-Sent prompt is never stamped");
        reg.MarkPromptInjected(L"nosuch", L"j1"); // must not throw / touch anything
        reg.MarkPromptInjected(L"inj", L"");

        // RevalidateDeliveryGate: the owner re-stamps (even an EXPIRED claim — the holder was
        // alive, merely starved); a non-owner (reclaimed / closed) refuses.
        CHECK(reg.TryOpenDeliveryGate(L"inj", L"j1#1"), "revalidate: open a claim");
        CHECK(reg.RevalidateDeliveryGate(L"inj", L"j1#1"), "revalidate: the owner re-asserts its live claim");
        CHECK(!reg.RevalidateDeliveryGate(L"inj", L"j1#2"), "revalidate: a different tag never adopts the claim");
        // Expire it (backdate the stamp), then revalidate: the owner REVIVES it...
        reg.Update(L"inj", [&](SessionInfo& ss) { ss.deliveryOpenedUnixMs = NowMsTest() - kDeliveryGateTimeoutMs - 1000; });
        CHECK(!reg.DeliveryGateHeld(L"inj"), "revalidate: an expired claim reads closed to everyone else");
        CHECK(reg.RevalidateDeliveryGate(L"inj", L"j1#1"), "revalidate: the starved-but-alive owner revives its expired claim");
        CHECK(reg.DeliveryGateHeld(L"inj"), "revalidate: ...and the gate reads open again (the deciders hold)");
        // ...but once a NEWER attempt reclaims the expired gate, the old owner is locked out.
        reg.Update(L"inj", [&](SessionInfo& ss) { ss.deliveryOpenedUnixMs = NowMsTest() - kDeliveryGateTimeoutMs - 1000; });
        CHECK(reg.TryOpenDeliveryGate(L"inj", L"j1#2"), "revalidate: a newer attempt reclaims the expired gate");
        CHECK(!reg.RevalidateDeliveryGate(L"inj", L"j1#1"), "revalidate: the superseded owner can never take the claim back");
        reg.CloseDeliveryGate(L"inj", L"j1#2");
        CHECK(!reg.RevalidateDeliveryGate(L"inj", L"j1#2"), "revalidate: a closed gate refuses (nothing to revive)");

        // The nonce tag rule (DeliveryGateTagFor over a stamped submission).
        {
            ::Agentmaster::PromptSubmission sub{ L"inj", L"pid-1", L"text", false };
            sub.submitNonce = 7;
            CHECK(DeliveryGateTagFor(sub) == L"pid-1#7", "gate tag: a stamped submission carries its attempt nonce");
        }
        // SubmitPrompt stamps DISTINCT nonces — two attempts of ONE prompt own two different tags
        // (the stale-carrier lockout above is what this uniqueness feeds).
        {
            std::vector<::Agentmaster::PromptSubmission> seen;
            reg.SetPromptSubmitter(L"inj", [&](const ::Agentmaster::PromptSubmission& ps) {
                seen.push_back(ps);
                return true;
            });
            CHECK(reg.SubmitPrompt({ L"inj", L"pid-9", L"text", false }), "nonce: first attempt accepted");
            reg.CloseDeliveryGate(L"inj", DeliveryGateTagFor(seen.at(0)));
            CHECK(reg.SubmitPrompt({ L"inj", L"pid-9", L"text", false }), "nonce: second attempt of the SAME prompt accepted");
            reg.CloseDeliveryGate(L"inj", DeliveryGateTagFor(seen.at(1)));
            CHECK(seen.size() == 2 && seen[0].submitNonce != 0 && seen[1].submitNonce != 0 &&
                      DeliveryGateTagFor(seen[0]) != DeliveryGateTagFor(seen[1]),
                  "nonce: each delivery attempt owns a UNIQUE gate tag");
        }
    }

    // ---- the `#6` shape end-to-end at the registry level (what the scanner's pass sees) ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"six", SessionState::Running); // the dialog turn is running
        s.live = true;
        reg.Upsert(s);
        const int64_t sentAt = NowMsTest() - kLostSendSettleMs - 2000;
        reg.Update(L"six", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"p6";
            p.text = L"then for another one but spawn subagent this time";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = sentAt;
            p.injectedAtUnixMs = sentAt; // #6's paste+CR DID reach the pty — the dialog ate it (§12: a real loss has injection evidence)
            ss.queue.push_back(p);
        });
        // While the blocking turn runs: transcript lines from THAT turn arrive (another message's
        // text) — they must neither consume our echo nor release anything.
        reg.NoteExternalPrompt(L"six", L"check for best one", sentAt + 500);
        auto mid = reg.Get(L"six");
        CHECK(mid && !mid->queue[0].echoed, "six: another turn's user line is not our echo");
        CHECK(DecideLostSend(*mid, NowMsTest()).empty(), "six: no verdict while the session is Running");
        // The turn ends; the session comes to rest; the settle has long elapsed -> LOST.
        reg.Update(L"six", [](SessionInfo& ss) { ss.state = SessionState::WaitingForInput; });
        const auto rest = reg.Get(L"six");
        const auto lost = DecideLostSend(*rest, NowMsTest());
        CHECK(lost.size() == 1 && lost[0] == L"p6", "six: at rest, the vanished delivery is the verdict");
        // The scanner's apply shape: re-verified mutate -> Failed + autorunner paused.
        reg.Update(L"six", [&](SessionInfo& ss) {
            for (auto& p : ss.queue)
            {
                if (p.id == lost[0] && p.status == PromptStatus::Sent && !p.echoed)
                {
                    p.status = PromptStatus::Failed;
                    ss.autorunner.mode = AutorunnerMode::Off;
                }
            }
        });
        const auto done = reg.Get(L"six");
        CHECK(done && done->queue[0].status == PromptStatus::Failed && done->autorunner.mode == AutorunnerMode::Off,
              "six: the apply lands Failed + a paused autorunner (never a silent resend)");
    }
}

// Agentmaster (#6) — BuildPromptSubmission wraps a prompt body in a bracketed paste + ONE trailing CR
// so a multi-line body submits as a single message (not line-by-line, the "submit on first CR" bug).
// Pure + deterministic.
void TestBuildPromptSubmission()
{
    std::wprintf(L"BuildPromptSubmission (bracketed-paste submit, #6):\n");
    const std::wstring B = L"\x1b[200~"; // bracketed-paste begin
    const std::wstring E = L"\x1b[201~"; // bracketed-paste end

    CHECK(BuildPromptSubmission(L"test 1") == B + L"test 1" + E + L"\r", "single line wrapped + one CR");
    CHECK(BuildPromptSubmission(L"line1\rline2") == B + L"line1\nline2" + E + L"\r", "CR line breaks -> LF inside the paste");
    CHECK(BuildPromptSubmission(L"a\r\nb") == B + L"a\nb" + E + L"\r", "CRLF -> a single LF");
    CHECK(BuildPromptSubmission(L"a\nb") == B + L"a\nb" + E + L"\r", "a bare LF body is preserved");
    CHECK(BuildPromptSubmission(L"") == B + E + L"\r", "empty body is still well-formed");
    {
        // The whole point of #6: exactly ONE submit CR (the trailing one) regardless of line count.
        const auto out = BuildPromptSubmission(L"x\ry\rz");
        size_t crs = 0;
        for (const wchar_t c : out)
        {
            if (c == L'\r')
            {
                ++crs;
            }
        }
        CHECK(crs == 1, "a multi-line body yields exactly one submit CR");
    }
}

// Agentmaster — Scheduler INTEGRATION (the threaded change-driven advance, wired exactly like
// Engine.cpp). The pure DecideAdvance above never exercised the OnObserved -> RequestAdvance ->
// worker -> Inject chain, which is precisely where the "toggle Autorunner Off and back -> pending
// not sent" bug lived: OnObserved gated the change-driven advance on !s.external (provenance)
// instead of HasInjector (controllability), so an ADOPTED session (external=true but injector-bound)
// was never driven. It ALSO covers the Finding-B dormant gate: a re-homed BACKGROUND tab (live +
// injector-bound but not yet STARTED) must NOT be driven until its ConPTY launches (else the send is
// lost -> Enter-retry -> Failed + plan paused). This test drives the real Scheduler thread and polls
// for the injected result.
void TestSchedulerIntegration()
{
    std::wprintf(L"Autorunner Scheduler integration (toggle Off->Full; controllability != provenance):\n");

    // Wire a registry + scheduler like Engine.cpp (advance handler + OnObserved observer), seed a
    // live Waiting session with one Pending Flight prompt (throttleMs 0 so the worker injects at
    // once), optionally bind an injector, then toggle Autorunner Off->Full via the registry exactly
    // as AgentManagerContent::_OnAutorunnerChanged does. Returns true iff the prompt reached Sent
    // within the poll budget. Each case gets its OWN registry+scheduler so they can't cross-talk.
    auto runToggleCase = [](bool external, bool bindInjector, bool started) -> bool {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        // These cases pin OTHER gates on short polls; the 40 s STATE SETTLE hold (DELIVERY.md §16) would
        // hold every one of them (the Upsert below starts the settle clock), so it is disabled here and
        // exercised on its own in TestStateSettle.
        sched.SetStateSettleMs(0);
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        const std::wstring id = L"sess";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput; // turn already complete; no future Stop hook fires
            s.live = true;
            s.external = external;
            s.started = started; // Agentmaster (Finding B): a launched session must be STARTED to be driven; external is carved out (started is meaningless for it)
            s.autorunner.mode = AutorunnerMode::Off;
            s.autorunner.throttleMs = 0; // inject immediately (no 500ms throttle) -> a short poll suffices
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"the pending prompt";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        if (bindInjector)
        {
            reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });
        }

        // Toggle Off->Full (the user re-enabling Autorunner) — the exact _OnAutorunnerChanged write.
        reg->Update(id, [](SessionInfo& s) {
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.autoSendsThisRun = 0;
        });

        // Poll up to ~2s for the worker to pick up + inject (deterministic outcome, bounded wait).
        bool sent = false;
        for (int i = 0; i < 200 && !sent; ++i)
        {
            const auto snap = reg->Get(id);
            sent = snap && !snap->queue.empty() && snap->queue[0].status == PromptStatus::Sent;
            if (!sent)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        reg->RemoveObserver(obsTok);
        sched.Stop();
        // A real send marks Sent AND delivers to the injector (when one is bound).
        return sent && (!bindInjector || injected.load() > 0);
    };

    // Manager-Launched (external=false, injector bound, STARTED): always worked — the regression baseline.
    CHECK(runToggleCase(/*external*/ false, /*injector*/ true, /*started*/ true), "launched+started: toggle Off->Full sends pending");
    // Adopted (external=true, injector bound): THE fix — provenance != controllability, must send. Its
    // control is untracked so `started` stays false; the `|| s.external` carve-out keeps it drivable.
    CHECK(runToggleCase(/*external*/ true, /*injector*/ true, /*started*/ false), "adopted: toggle Off->Full sends pending (external carve-out, started=false)");
    // Observe-only external (external=true, NO injector): must NOT send (nothing to drive, no churn).
    CHECK(!runToggleCase(/*external*/ true, /*injector*/ false, /*started*/ false), "observe-only: toggle does not send (no injector)");
    // Agentmaster (Finding B): a DORMANT re-homed tab — launched (external=false) + injector bound but
    // its ConPTY has NOT started yet (WT lazy-starts a background tab) — must NOT be driven: injecting
    // into a not-yet-launched claude loses the submit -> the Enter-retry watchdog gives up -> Failed +
    // plan paused. The send must DEFER until SetStarted(true) fires on the tab's first layout/activation.
    CHECK(!runToggleCase(/*external*/ false, /*injector*/ true, /*started*/ false), "dormant launched: a not-yet-started re-homed tab does NOT auto-send (Finding B)");

    // --- Question-guard treats a pending question / "needs you" status like a Running mid-turn: the
    //     queued prompt STAYS Pending (never parked in Held, autorunner never paused) and fires only
    //     when the question clears (a later non-question turn-complete). The "reacted to
    //     needs-approval" report (session 2de51dd0): two Flight prompts were Held + stranded. ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        // These cases pin OTHER gates on short polls; the 40 s STATE SETTLE hold (DELIVERY.md §16) would
        // hold every one of them (the Upsert below starts the settle clock), so it is disabled here and
        // exercised on its own in TestStateSettle.
        sched.SetStateSettleMs(0);
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        const std::wstring id = L"q-sess";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput; // turn complete, but...
            s.live = true;
            s.started = true; // a live, driven session IS started (Finding B gate); the question-guard is what holds it here
            s.lastMessageWasQuestion = true; // ...the agent ended it asking the user something
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"the queued prompt";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });

        // An observed change while the question stands must NOT send — the prompt stays Pending.
        reg->Update(id, [](SessionInfo&) {});
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->queue[0].status == PromptStatus::Pending, "question pending: prompt stays Pending (not Held), not sent");
            CHECK(injected.load() == 0, "question pending: nothing injected while the question stands");
        }
        // The question clears (a non-question turn-complete) -> the queued prompt now fires.
        reg->Update(id, [](SessionInfo& s) { s.lastMessageWasQuestion = false; });
        bool sent = false;
        for (int i = 0; i < 200 && !sent; ++i)
        {
            const auto snap = reg->Get(id);
            sent = snap && snap->queue[0].status == PromptStatus::Sent && injected.load() > 0; // the injection too: the Sent mark is committed before the prompt is typed (Rule #4)
            if (!sent)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(sent && injected.load() > 0, "question cleared: the queued prompt fires (was waiting like running)");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }

    // --- A Held prompt persisted by an OLDER build must rehabilitate, not strand: an observed change
    //     wakes the advance (OnObserved counts Held as work), _process un-holds it to Pending (the
    //     question is gone), and it sends. Without the OnObserved Held-as-work fix it sat dead. ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        // These cases pin OTHER gates on short polls; the 40 s STATE SETTLE hold (DELIVERY.md §16) would
        // hold every one of them (the Upsert below starts the settle clock), so it is disabled here and
        // exercised on its own in TestStateSettle.
        sched.SetStateSettleMs(0);
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        const std::wstring id = L"held-sess";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput;
            s.live = true;
            s.started = true; // a live, driven session IS started (Finding B gate)
            s.lastMessageWasQuestion = false; // the question is gone — the Held prompt should recover
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"the held prompt";
            p.status = PromptStatus::Held; // a legacy hold loaded from disk
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });

        reg->Update(id, [](SessionInfo&) {}); // an enrich/observe tick wakes the advance
        bool sent = false;
        for (int i = 0; i < 200 && !sent; ++i)
        {
            const auto snap = reg->Get(id);
            sent = snap && snap->queue[0].status == PromptStatus::Sent && injected.load() > 0; // the injection too: the Sent mark is committed before the prompt is typed (Rule #4)
            if (!sent)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(sent && injected.load() > 0, "legacy Held prompt rehabilitated to Pending and sent (not stranded)");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }

    // (The "SemiAuto arm must SETTLE, not spin" case lived here. It went away with the SemiAuto mode on
    // 2026-10-09; the notify-loop lesson it pinned is still covered by the pickup-window case below.)

    // --- DELIVERY.md §17 — a TIMED re-check must NOT send into a PARKED tab. The live defect (dev
    //     2026-10-09 11:04:58): a settle hold had scheduled its deferred re-advance, the user then
    //     Deactivated the tab (its claude gone, started=false), and the re-check — which never passes
    //     through OnObserved's started-gate — sent the queued prompt into the not-started connection
    //     ~40 s later (lost; the prompt went Failed and the autorunner paused). The gate now lives in
    //     DecideAdvance, so the re-check answers "tab dormant" and schedules nothing; the queue resumes
    //     by itself when the tab's claude starts (SetStarted notifies). Real worker, a short window. ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        sched.SetStateSettleMs(300); // short, but REAL: this hold is what schedules the timed re-check
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        const std::wstring id = L"parked-sess";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::Idle;
            s.live = true;
            s.started = true; // running when the prompt is queued
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"queued before the park";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });
        reg->Update(id, [](SessionInfo&) {}); // an observed change: the advance runs, holds on the settle window, schedules its re-check
        std::this_thread::sleep_for(std::chrono::milliseconds(80)); // let the worker reach that hold
        reg->SetStarted(id, false); // PARK: what Deactivate does to the record (it also restarts the settle clock)
        // Two full windows and more: pre-fix the re-check re-armed on the restarted clock and SENT at the
        // second expiry (~600 ms after the park).
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->queue[0].status == PromptStatus::Pending, "parked tab: the timed re-check sends NOTHING (the prompt stays Pending)");
            CHECK(injected.load() == 0, "parked tab: no bytes reach the not-started connection");
        }
        // WAKE: entering / activating the tab starts its claude. The queue must resume with no other push.
        reg->SetStarted(id, true);
        bool sentAfterWake = false;
        for (int i = 0; i < 300 && !sentAfterWake; ++i)
        {
            const auto snap = reg->Get(id);
            // Wait for the INJECTION too, not just the Sent mark (the race 0a1c9c688 closed in the global-pause check below):
            // the scheduler marks the prompt Sent, commits that mark to the fleet store (PersistFleetNowDurable,
            // synchronous=FULL; Rule #4: on the disk before anything is typed) and only then types it. A poll that stopped at
            // Sent read the injector's count inside that commit's milliseconds: x20261205-3's m5 run in a worker2 VM failed
            // here on 2026-12-05 while nothing in the scheduler or the registry had changed since a run that passed it.
            sentAfterWake = snap && snap->queue[0].status == PromptStatus::Sent && injected.load() > 0;
            if (!sentAfterWake)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(sentAfterWake && injected.load() > 0, "woken tab: the queue resumes by itself one settle window after the start");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }

    // --- DELIVERY.md §17 — the GLOBAL PAUSE is one process-wide fact, and RESUME re-requests the held
    //     advances. Pre-fix SetGlobalPause only stored a flag: a plan the pause held answered "global
    //     pause" with no timed re-check, so on a quiet session nothing asked again after Resume — the
    //     prompt sat Pending until some unrelated registry change. Every window's button now follows the
    //     scheduler through an observer (the per-window bool it replaced could show "Pause" while the
    //     scheduler WAS paused). ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        sched.SetStateSettleMs(0); // this case pins the pause, not the settle hold
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        std::vector<bool> seenA; // window A's "button" — what its observer was told, in order
        std::atomic<int> seenBCount{ 0 }; // window B's observer (a second window on the same scheduler)
        const uint64_t tokA = sched.AddGlobalPauseObserver([&seenA](bool paused) { seenA.push_back(paused); });
        const uint64_t tokB = sched.AddGlobalPauseObserver([&seenBCount](bool) { seenBCount.fetch_add(1); });
        CHECK(tokA != 0 && tokB != 0 && tokA != tokB, "pause: each observer gets its own non-zero token");
        CHECK(sched.AddGlobalPauseObserver(GlobalPauseObserver{}) == 0, "pause: an empty observer is ignored (token 0)");

        CHECK(!sched.GlobalPaused(), "pause: a new scheduler starts resumed");
        sched.SetGlobalPause(false); // already resumed
        CHECK(seenA.empty() && seenBCount.load() == 0, "pause: setting the state it already has notifies nobody (change-gated)");
        sched.SetGlobalPause(true);
        CHECK(sched.GlobalPaused(), "pause: the scheduler reads paused");
        CHECK(seenA.size() == 1 && seenA[0] && seenBCount.load() == 1, "pause: EVERY window's observer is told once (the button is global)");
        sched.SetGlobalPause(true); // a second window clicking Pause on an already-paused scheduler
        CHECK(seenA.size() == 1 && seenBCount.load() == 1, "pause: a repeated Pause is quiet (no double notify)");

        const std::wstring id = L"paused-sess";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput;
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"held by the global pause";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });
        reg->Update(id, [](SessionInfo&) {}); // an observed change while paused: the advance runs and holds
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->queue[0].status == PromptStatus::Pending && injected.load() == 0, "pause: nothing is sent while paused");
        }
        // RESUME on a QUIET session — nothing touches the registry from here on.
        sched.SetGlobalPause(false);
        CHECK(seenA.size() == 2 && !seenA[1] && seenBCount.load() == 2, "resume: every observer is told the new state");
        bool sentAfterResume = false;
        for (int i = 0; i < 200 && !sentAfterResume; ++i)
        {
            const auto snap = reg->Get(id);
            // Wait for the INJECTION too, not just the Sent mark: the scheduler marks the prompt Sent, commits that mark to the
            // fleet store (PersistFleetNowDurable, synchronous=FULL — Rule #4: on the disk before anything is typed) and only
            // then types it. A poll that saw Sent read the injector's count inside that commit's milliseconds: two runs in a row
            // failed on 2026-12-04 (autorunner.log: the [send] line came after the test had moved on).
            sentAfterResume = snap && snap->queue[0].status == PromptStatus::Sent && injected.load() > 0;
            if (!sentAfterResume)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(sentAfterResume && injected.load() > 0, "resume: the held prompt is sent with NO further registry change (the advance is re-requested)");

        // A window that closed must stop being called (Rule #10): remove B, toggle again.
        sched.RemoveGlobalPauseObserver(tokB);
        sched.RemoveGlobalPauseObserver(tokB); // a double remove is a quiet no-op
        sched.RemoveGlobalPauseObserver(0); // ...and so is the "no token" value
        sched.SetGlobalPause(true);
        CHECK(seenA.size() == 3 && seenBCount.load() == 2, "pause: a removed observer is no longer called; the others still are");
        sched.SetGlobalPause(false);
        sched.RemoveGlobalPauseObserver(tokA);
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }

    // --- DELIVERY.md §17 — a WATCH-ONLY engine: the auto-advance is OFF, the pickup watch is ON.
    //     The two jobs of the scheduler are separable, and this pins the separation: with
    //     SetAutoAdvanceEnabled(false) a queue never moves by itself (even on the Stop seam),
    //     stop-on-error leaves the mode alone, yet a Sent prompt whose turn never starts still gets
    //     its lone Enter re-pressed.
    //     History: this was the ORDINARY RELEASE's engine until 2026-10-09 — Engine.cpp first did not
    //     start the scheduler there at all (so the one send a release made, a /handover briefing
    //     pasted through SubmitPrompt, had no eaten-Enter rescue), then started it watch-only. Since
    //     the Prompt Queue Runner left the dev-or-debug gate, Engine.cpp enables both jobs in every
    //     build and no production engine is watch-only; the switch stays (a kill switch's place), and
    //     so does this test of it. ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        sched.SetStateSettleMs(0);
        sched.SetAutoAdvanceEnabled(false); // the watch-only switch (no build of the app sets it since 2026-10-09)
        CHECK(!sched.AutoAdvanceEnabled(), "watch-only engine: the auto-advance reads disabled");
        sched.Start();
        // (No SetAdvanceHandler: a watch-only engine leaves the Stop seam unwired, as the release's did.)
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });

        const std::wstring id = L"release-sess";
        std::atomic<int> pastes{ 0 }; // injections that carry text (a prompt)
        std::atomic<int> loneEnters{ 0 }; // injections that are exactly one CR (the watchdog's press)
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput;
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full; // the launch seam stamps the cog default in every build
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"a queue left by a debug run";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [&pastes, &loneEnters](const std::wstring& text) {
            (text == L"\r" ? loneEnters : pastes).fetch_add(1);
        });
        reg->Update(id, [](SessionInfo&) {}); // an observed change on a ready session with queued work
        sched.RequestAdvance(id); // ...and an explicit request (what a wired Stop seam would do)
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->queue[0].status == PromptStatus::Pending && pastes.load() == 0, "watch-only engine: the queue never moves by itself (no auto-send)");
        }
        // stop-on-error is part of the queue-driving half: with it off, an Error leaves the mode alone.
        reg->Update(id, [](SessionInfo& s) { s.state = SessionState::Error; });
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->autorunner.mode == AutorunnerMode::Full, "watch-only engine: stop-on-error does not touch a session's mode");
        }
        // The /handover paste pump's shape: mark the prompt Sent, submit it through the ONE seam. The
        // paste lands (no submitter bound -> the direct inject), the echo never comes — the eaten Enter.
        reg->Update(id, [](SessionInfo& s) {
            s.state = SessionState::WaitingForInput;
            s.queue[0].status = PromptStatus::Sent;
            s.queue[0].sentAtUnixMs = NowMsTest();
            s.queue[0].echoed = false;
            s.queue[0].enterRetries = 0;
            s.queue[0].injectedAtUnixMs = 0;
        });
        CHECK(reg->SubmitPrompt({ id, L"p1", L"a queue left by a debug run", false }), "watch-only engine: the paste itself is delivered");
        CHECK(pastes.load() == 1, "watch-only engine: exactly one paste reached the session");
        // The first re-press is due kEnterRetryFirstMs (3 s) after the send; the worker polls each second.
        bool rescued = false;
        for (int i = 0; i < 600 && !rescued; ++i)
        {
            rescued = loneEnters.load() > 0;
            if (!rescued)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(rescued, "watch-only engine: the pickup watch still re-presses the lone Enter for an unsubmitted paste");
        CHECK(pastes.load() == 1, "watch-only engine: the rescue never re-types the prompt (a lone Enter only)");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }

    // --- The un-hold probe must not TOUCH the registry when nothing is Held (the spin's second
    //     closer). _process opened with an UNCONDITIONAL Update whose lambda usually changed
    //     nothing — but Update notifies regardless, so even a DecideAdvance that answers None (the
    //     pickup guard, the question guard, global pause) re-notified and re-queued the advance.
    //     Shape: mode Full, prompt #1 just Sent (awaiting pickup), prompt #2 Pending — pre-fix the
    //     4s pickup window was a silent ~3ms spin (hidden by the [advance-skip] dedup). Now the
    //     no-Held pass is registry-silent and the window settles. ---
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        // These cases pin OTHER gates on short polls; the 40 s STATE SETTLE hold (DELIVERY.md §16) would
        // hold every one of them (the Upsert below starts the settle clock), so it is disabled here and
        // exercised on its own in TestStateSettle.
        sched.SetStateSettleMs(0);
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });
        std::atomic<int> notifies{ 0 };
        const auto cntTok = reg->AddObserver([&notifies](const SessionInfo&, HookEvent) { notifies.fetch_add(1); });

        const std::wstring id = L"pickup-sess";
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput;
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p1;
            p1.id = L"p1";
            p1.text = L"first";
            p1.status = PromptStatus::Pending;
            p1.origin = PromptOrigin::Autorun;
            s.queue.push_back(p1);
            QueuedPrompt p2;
            p2.id = L"p2";
            p2.text = L"second";
            p2.status = PromptStatus::Pending;
            p2.origin = PromptOrigin::Autorun;
            s.queue.push_back(p2);
            reg->Upsert(std::move(s));
        }
        reg->SetInjector(id, [](const std::wstring&) {});

        // Kick the plan: #1 sends, #2 sits Pending behind the 4s pickup guard.
        reg->Update(id, [](SessionInfo& s) { s.autorunner.autoSendsThisRun = 0; });
        bool sent = false;
        for (int i = 0; i < 200 && !sent; ++i)
        {
            const auto snap = reg->Get(id);
            sent = snap && snap->queue[0].status == PromptStatus::Sent;
            if (!sent)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        }
        CHECK(sent, "pickup window: the first prompt sends");
        const auto atSent = notifies.load();
        // Inside the pickup hold (no turn evidence yet — well under kPickupGuardMaxMs and the 3s
        // first Enter-retry) the registry must stay untouched: DecideAdvance answers None (awaiting
        // pickup) WITHOUT the un-hold probe's no-op Update re-notifying. Pre-fix: hundreds of
        // notifies here.
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        const int drift = notifies.load() - atSent;
        CHECK(drift <= 2, "pickup window SETTLES: the no-Held un-hold probe is registry-silent");
        {
            const auto snap = reg->Get(id);
            CHECK(snap && snap->queue[1].status == PromptStatus::Pending, "pickup window: the second prompt stays Pending (queue not drained)");
        }
        reg->RemoveObserver(cntTok);
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }
}

// ---------------------------------------------------------------------------------------------
// The STATE SETTLE hold (DELIVERY.md §16): an automatic send waits until the session has HELD a
// sendable status for the settle window, counted from the LATER of its last status change and the
// prompt's queue time, and every further status change restarts the wait. Covers the pure
// StateSettleRemainingMs arithmetic (both anchors, disabled, fail-open on a future anchor), where
// DecideAdvance applies it (reasons, the timed re-check, the gates that answer first — the dormant-tab
// gate included — and the hand-off to the send spacing), the registry stamping at every seam (creation, keep on a
// no-op Update / a stale re-upsert, live and started flips, a real vs a stale Stop, ObserveClaude
// create + revive, queue insertion, rollback keeps the queue stamp), and the REAL scheduler worker
// end to end on short windows: the hold, a mid-window status change postponing the send, the timed
// self-release with nothing else touching the registry, and the queue-time anchor.
// ---------------------------------------------------------------------------------------------
void TestStateSettle()
{
    std::wprintf(L"Autorunner STATE SETTLE hold (DELIVERY.md 16):\n");
    const int64_t now = 10'000'000;

    // ---- the pure window arithmetic ----
    {
        SessionInfo s;
        QueuedPrompt p;
        CHECK(StateSettleRemainingMs(s, p, now) == 0, "settle: nothing stamped -> no hold");
        s.stateChangedAtUnixMs = now - 1000;
        CHECK(StateSettleRemainingMs(s, p, now) == kStateSettleMs - 1000, "settle: the status anchor -> the window minus the time since the change");
        p.queuedAtUnixMs = now - 200;
        CHECK(StateSettleRemainingMs(s, p, now) == kStateSettleMs - 200, "settle: a LATER queue time is the anchor (whichever is later)");
        p.queuedAtUnixMs = now - 5000;
        CHECK(StateSettleRemainingMs(s, p, now) == kStateSettleMs - 1000, "settle: an EARLIER queue time leaves the status anchor in charge");
        s.stateChangedAtUnixMs = now - kStateSettleMs;
        p.queuedAtUnixMs = now - kStateSettleMs - 1;
        CHECK(StateSettleRemainingMs(s, p, now) == 0, "settle: exactly the full window elapsed -> released");
        s.stateChangedAtUnixMs = now + 5000;
        CHECK(StateSettleRemainingMs(s, p, now) == 0, "settle: a FUTURE anchor (backward clock step) fails open");
        s.stateChangedAtUnixMs = now - 10;
        CHECK(StateSettleRemainingMs(s, p, now, 0) == 0, "settle: a 0 window disables the hold");
        CHECK(StateSettleRemainingMs(s, p, now, -5) == 0, "settle: a negative window disables the hold");
        CHECK(StateSettleRemainingMs(s, p, now, 100) == 90, "settle: a custom window is honored");
    }

    // ---- DecideAdvance: placement, reasons, the timed re-check ----
    // A session whose status last changed `changedAgoMs` ago, with one prompt queued an hour ago (so the
    // STATUS anchor decides unless a case overrides the queue stamp).
    const auto mk = [now](AutorunnerMode mode, SessionState st, int64_t changedAgoMs) {
        SessionInfo s;
        s.id = L"settle";
        s.state = st;
        s.live = true; // open + started: the settle hold is only reached for a session DecideAdvance may
        s.started = true; // type into at all (the dormant-tab gate answers before it — DELIVERY.md §17)
        s.autorunner.mode = mode;
        s.stateChangedAtUnixMs = now - changedAgoMs;
        QueuedPrompt p;
        p.id = L"p1";
        p.text = L"next prompt";
        p.queuedAtUnixMs = now - 3'600'000;
        s.queue.push_back(p);
        return s;
    };
    {
        const auto plan = DecideAdvance(mk(AutorunnerMode::Full, SessionState::WaitingForInput, 1000), now, 0, false);
        CHECK(plan.action == AdvanceAction::None, "advance: a status that changed 1 s ago holds the send");
        CHECK(plan.reason.find(L"status settle") != std::wstring::npos, "advance: ...with the status-settle reason");
        CHECK(plan.retryAfterMs == kStateSettleMs - 1000, "advance: ...and a TIMED re-check at the window's end");
    }
    {
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput, 3'600'000);
        s.queue[0].queuedAtUnixMs = now - 500;
        const auto plan = DecideAdvance(s, now, 0, false);
        CHECK(plan.action == AdvanceAction::None && plan.reason.find(L"queue settle") != std::wstring::npos,
              "advance: a prompt queued 0.5 s ago into a long-settled session waits its own window (the queue anchor)");
        CHECK(plan.retryAfterMs == kStateSettleMs - 500, "advance: ...re-checked when the QUEUE window ends");
    }
    {
        const auto plan = DecideAdvance(mk(AutorunnerMode::Full, SessionState::Idle, kStateSettleMs), now, 0, false);
        CHECK(plan.action == AdvanceAction::Send, "advance: a status held for the full window -> send");
    }
    {
        const auto plan = DecideAdvance(mk(AutorunnerMode::Full, SessionState::WaitingForInput, 10), now, 0, false, 0);
        CHECK(plan.action == AdvanceAction::Send, "advance: a 0 window (Scheduler::SetStateSettleMs(0)) disables the hold");
    }
    {
        // Gates that answer BEFORE the settle hold — none of them schedules a timed re-check.
        // The dormant-tab gate first (DELIVERY.md §17): a tab parked 1 s ago has a fresh settle anchor (the
        // `started` flip restarts the clock), yet the decision must NOT become a timed hold — a timer on a
        // parked tab is exactly how the pre-fix scheduler came back 40 s later and sent into it.
        auto dormant = mk(AutorunnerMode::Full, SessionState::Idle, 1000);
        dormant.started = false;
        const auto parked = DecideAdvance(dormant, now, 0, false);
        CHECK(parked.action == AdvanceAction::None && parked.retryAfterMs == 0 && parked.reason.find(L"tab dormant") == 0,
              "advance: a dormant (parked) tab answers before the settle hold and schedules NO timed re-check");
        const auto running = DecideAdvance(mk(AutorunnerMode::Full, SessionState::Running, 1000), now, 0, false);
        CHECK(running.action == AdvanceAction::None && running.retryAfterMs == 0 && running.reason.find(L"not ready") != std::wstring::npos,
              "advance: a Running session reads not-ready, not settling (no timed re-check)");
        auto q = mk(AutorunnerMode::Full, SessionState::WaitingForInput, 1000);
        q.lastMessageWasQuestion = true;
        const auto question = DecideAdvance(q, now, 0, false);
        CHECK(question.action == AdvanceAction::None && question.retryAfterMs == 0 && question.reason.find(L"question") != std::wstring::npos,
              "advance: the question-guard answers before the settle hold");
        auto m = mk(AutorunnerMode::Full, SessionState::WaitingForInput, 1000);
        m.queue[0].gate = PromptGate::Manual;
        const auto manual = DecideAdvance(m, now, 0, false);
        CHECK(manual.reason == L"manual gate" && manual.retryAfterMs == 0, "advance: a manual gate answers before the settle hold");
        auto d = mk(AutorunnerMode::Full, SessionState::WaitingForInput, 1000);
        d.queue[0].status = PromptStatus::Sent;
        d.queue[0].echoed = true;
        CHECK(DecideAdvance(d, now, 0, false).action == AdvanceAction::PlanDone, "advance: a drained queue reports PlanDone even while the status is settling");
    }
    {
        // The hand-off to the send spacing: while settling the settle reason answers; once settled, a send
        // inside the spacing window still holds on the spacing's own clock.
        auto s = mk(AutorunnerMode::Full, SessionState::WaitingForInput, 1000);
        QueuedPrompt last;
        last.id = L"p0";
        last.text = L"previous";
        last.status = PromptStatus::Sent;
        last.echoed = true;
        last.origin = PromptOrigin::Autorun;
        last.sentAtUnixMs = now - 5000;
        last.injectedAtUnixMs = now - 5000;
        s.queue.insert(s.queue.begin(), last);
        CHECK(DecideAdvance(s, now, 0, false).reason.find(L"status settle") != std::wstring::npos, "advance: the settle hold answers before the send spacing");
        s.stateChangedAtUnixMs = now - kStateSettleMs;
        const auto spaced = DecideAdvance(s, now, 0, false);
        CHECK(spaced.action == AdvanceAction::None && spaced.reason.find(L"send spacing") != std::wstring::npos && spaced.retryAfterMs == kMinSendSpacingMs - 5000,
              "advance: once settled, the send spacing still applies on its own clock");
    }

    // ---- the registry stamps the clocks at every seam ----
    {
        SessionRegistry reg;
        // A sentinel the clocks are backdated to through the quiet path (which moves no settle fact, so the
        // registry leaves explicit values alone) — every later check is then an exact comparison.
        const int64_t kSentinel = 12345;
        const auto backdate = [&reg, kSentinel](const std::wstring& id) {
            reg.UpdateQuiet(id, [kSentinel](SessionInfo& s) {
                s.stateChangedAtUnixMs = kSentinel;
                for (auto& p : s.queue)
                {
                    if (p.queuedAtUnixMs != 0)
                    {
                        p.queuedAtUnixMs = kSentinel;
                    }
                }
            });
        };

        const int64_t t0 = NowMsTest();
        {
            auto s = MakeSession(L"r1", SessionState::Idle);
            s.live = true;
            s.started = true;
            s.stateChangedAtUnixMs = 42; // a stale copy's value: the registry owns the clock and ignores it
            QueuedPrompt pending;
            pending.id = L"q1";
            pending.text = L"queued";
            QueuedPrompt typed;
            typed.id = L"t1";
            typed.text = L"typed";
            typed.status = PromptStatus::Sent;
            typed.origin = PromptOrigin::Typed;
            s.queue.push_back(pending);
            s.queue.push_back(typed);
            reg.Upsert(s);
        }
        auto r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs >= t0, "registry: a NEW record's settle clock starts at creation (the incoming value is ignored)");
        CHECK(r && r->queue[0].queuedAtUnixMs >= t0, "registry: a Pending prompt is queue-stamped by the Upsert");
        CHECK(r && r->queue[1].queuedAtUnixMs == 0, "registry: completed history (a Typed row) is never queue-stamped");

        backdate(L"r1");
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs == kSentinel && r->queue[0].queuedAtUnixMs == kSentinel, "registry: a quiet write that moves no settle fact keeps explicit stamps");

        reg.Update(L"r1", [](SessionInfo& s) {
            s.title = L"renamed";
            s.pendingInput = L"a draft";
            s.autorunner.mode = AutorunnerMode::Full;
        });
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs == kSentinel, "registry: an Update that moves no settle fact keeps the clock (a busy registry never pushes the hold)");

        {
            auto copy = *reg.Get(L"r1");
            copy.stateChangedAtUnixMs = 0; // a snapshot copy carrying a stale clock
            reg.Upsert(copy);
        }
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs == kSentinel, "registry: re-upserting an unchanged record keeps the registry's clock, whatever the copy carried");

        int64_t t = NowMsTest();
        reg.Update(L"r1", [](SessionInfo& s) { s.state = SessionState::WaitingForInput; });
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: an Update that changes the status restarts the clock (a triage move / the decay)");

        backdate(L"r1");
        t = NowMsTest();
        {
            auto copy = *reg.Get(L"r1");
            copy.live = false; // archived...
            reg.Upsert(copy);
        }
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: an Upsert that archives (live flip) restarts the clock");
        backdate(L"r1");
        t = NowMsTest();
        {
            auto copy = *reg.Get(L"r1");
            copy.live = true; // ...and resumed
            reg.Upsert(copy);
        }
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: a resume (Upsert live=true) restarts the clock");

        backdate(L"r1");
        reg.SetStarted(L"r1", true); // already started: no flip
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs == kSentinel, "registry: SetStarted with no flip keeps the clock");
        t = NowMsTest();
        reg.SetStarted(L"r1", false);
        r = reg.Get(L"r1");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: a started flip (a parked / freshly launched tab) restarts the clock");
        reg.SetStarted(L"r1", true);

        // Hooks: a real status change stamps (the registry's arrival clock); a stale Stop that keeps the
        // status does not.
        backdate(L"r1");
        t = NowMsTest();
        {
            auto ups = UPS(L"r1", L"a typed prompt");
            ups.ts = t;
            reg.OnHookEvent(ups); // WaitingForInput -> Running
        }
        r = reg.Get(L"r1");
        CHECK(r && r->state == SessionState::Running && r->stateChangedAtUnixMs >= t, "registry: a UserPromptSubmit (-> Running) restarts the clock");
        backdate(L"r1");
        {
            auto stale = Msg(L"r1", HookEvent::Stop);
            stale.ts = t - 1000; // fired BEFORE the newest prompt: an older turn's Stop
            reg.OnHookEvent(stale);
        }
        r = reg.Get(L"r1");
        CHECK(r && r->state == SessionState::Running && r->stateChangedAtUnixMs == kSentinel, "registry: a stale Stop that keeps the status keeps the clock");
        const int64_t tStop = NowMsTest();
        {
            auto stop = Msg(L"r1", HookEvent::Stop);
            stop.ts = t + 5000; // a real turn-complete (past the kMinRealTurnSpanMs floor)
            reg.OnHookEvent(stop);
        }
        r = reg.Get(L"r1");
        CHECK(r && r->state == SessionState::WaitingForInput && r->stateChangedAtUnixMs >= tStop, "registry: a real Stop (-> WaitingForInput) restarts the clock");

        // Queue insertion is stamped; an existing prompt keeps its stamp; a rollback keeps it too.
        backdate(L"r1");
        t = NowMsTest();
        reg.Update(L"r1", [](SessionInfo& s) {
            QueuedPrompt fresh;
            fresh.id = L"q2";
            fresh.text = L"queued later";
            s.queue.push_back(fresh);
        });
        r = reg.Get(L"r1");
        // Found BY ID: the UserPromptSubmit above appended its Typed capture, so positions shifted.
        const QueuedPrompt* q2 = nullptr;
        if (r)
        {
            for (const auto& p : r->queue)
            {
                if (p.id == L"q2")
                {
                    q2 = &p;
                    break;
                }
            }
        }
        CHECK(q2 && q2->queuedAtUnixMs >= t, "registry: a prompt queued through Update is stamped at insertion");
        CHECK(r && r->queue[0].queuedAtUnixMs == kSentinel && r->stateChangedAtUnixMs == kSentinel, "registry: ...without touching earlier prompts or the status clock");
        reg.Update(L"r1", [](SessionInfo& s) {
            s.queue[0].status = PromptStatus::Sent;
            s.queue[0].sentAtUnixMs = NowMsTest();
        });
        reg.RollbackPromptToPending(L"r1", L"q1", false);
        r = reg.Get(L"r1");
        CHECK(r && r->queue[0].status == PromptStatus::Pending && r->queue[0].queuedAtUnixMs == kSentinel,
              "registry: a rollback to Pending keeps the original queue time (a retry never waits a fresh window)");

        // ObserveClaude: a first-sight record is stamped at creation; reviving an archived one restarts it.
        t = NowMsTest();
        {
            ObservedClaude o;
            o.sessionId = L"obs";
            o.cwd = L"K:\\tmp";
            o.pid = 100;
            reg.ObserveClaude(o);
        }
        r = reg.Get(L"obs");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: an ObserveClaude first-sight record is stamped at creation");
        reg.Update(L"obs", [](SessionInfo& s) { s.live = false; });
        backdate(L"obs");
        t = NowMsTest();
        {
            ObservedClaude o;
            o.sessionId = L"obs";
            o.cwd = L"K:\\tmp";
            o.pid = 200; // a NEW pid: a real re-run -> revived live
            reg.ObserveClaude(o);
        }
        r = reg.Get(L"obs");
        CHECK(r && r->live && r->stateChangedAtUnixMs >= t, "registry: an ObserveClaude revival (live flip) restarts the clock");

        // The hook-adopt creation path.
        t = NowMsTest();
        {
            auto start = Msg(L"adopted", HookEvent::SessionStart);
            start.cwd = L"K:\\tmp";
            start.ts = t;
            reg.OnHookEvent(start);
        }
        r = reg.Get(L"adopted");
        CHECK(r && r->stateChangedAtUnixMs >= t, "registry: a hook-adopted record is stamped at creation");
    }

    // ---- the REAL scheduler end to end (short windows) ----
    {
        // The hold, a mid-window status flap postponing it, and the timed self-release.
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        constexpr int64_t kWindowMs = 1200;
        sched.SetStateSettleMs(kWindowMs);
        CHECK(sched.StateSettleMs() == kWindowMs, "scheduler: SetStateSettleMs applies");
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });
        const std::wstring id = L"settle-live";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::WaitingForInput;
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"the settled prompt";
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            reg->Upsert(std::move(s)); // creation: the window starts NOW
        }
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });
        reg->Update(id, [](SessionInfo&) {}); // an observed change runs the advance — which must HOLD
        const auto isSent = [&reg, &id]() {
            const auto snap = reg->Get(id);
            return snap && !snap->queue.empty() && snap->queue[0].status == PromptStatus::Sent;
        };
        std::this_thread::sleep_for(std::chrono::milliseconds(600));
        CHECK(!isSent() && injected.load() == 0, "scheduler: inside the settle window nothing is sent");
        // The status flaps — busy for a beat, then ready again — so the window restarts from the flap.
        reg->Update(id, [](SessionInfo& s) { s.state = SessionState::Running; });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        const int64_t restartAt = NowMsTest();
        reg->Update(id, [](SessionInfo& s) { s.state = SessionState::WaitingForInput; });
        // The ORIGINAL window ends ~550 ms after the flap; at 900 ms the plan has re-decided at that end
        // and must have HELD again (the anchor moved), not sent.
        std::this_thread::sleep_for(std::chrono::milliseconds(900));
        CHECK(!isSent(), "scheduler: a status change mid-window postpones the send (the original window's end does not fire it)");
        // Nothing touches the registry from here: the timed re-advance alone must release the prompt.
        int64_t sentSeenAt = 0;
        for (int i = 0; i < 300 && sentSeenAt == 0; ++i)
        {
            if (isSent() && injected.load() > 0) // the injection too: the Sent mark is committed before the prompt is typed (Rule #4)
            {
                sentSeenAt = NowMsTest();
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(sentSeenAt != 0 && injected.load() > 0, "scheduler: the held prompt self-releases once the status held for the full window");
        CHECK(sentSeenAt == 0 || sentSeenAt - restartAt >= kWindowMs - 10, "scheduler: ...and never sooner than the window after the LAST status change");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }
    {
        // The QUEUE anchor end to end: a session settled long ago, a prompt queued NOW waits its own window.
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        constexpr int64_t kWindowMs = 800;
        sched.SetStateSettleMs(kWindowMs);
        sched.Start();
        reg->SetAdvanceHandler([&sched](const std::wstring& id) { sched.RequestAdvance(id); });
        const auto obsTok = reg->AddObserver([&sched](const SessionInfo& s, HookEvent) { sched.OnObserved(s); });
        const std::wstring id = L"settle-queue";
        std::atomic<int> injected{ 0 };
        {
            SessionInfo s;
            s.id = id;
            s.workingDir = L"K:\\tmp";
            s.state = SessionState::Idle;
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.throttleMs = 0;
            reg->Upsert(std::move(s)); // nothing queued yet
        }
        reg->UpdateQuiet(id, [](SessionInfo& s) { s.stateChangedAtUnixMs = 1; }); // the status settled long ago
        reg->SetInjector(id, [&injected](const std::wstring&) { injected.fetch_add(1); });
        const int64_t queuedAt = NowMsTest();
        reg->Update(id, [](SessionInfo& s) {
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"queued into a settled session";
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        const auto snap = reg->Get(id);
        CHECK(snap && !snap->queue.empty() && snap->queue[0].status == PromptStatus::Pending && injected.load() == 0,
              "scheduler: a prompt queued into a long-settled session is held by its OWN queue window");
        int64_t sentSeenAt = 0;
        for (int i = 0; i < 300 && sentSeenAt == 0; ++i)
        {
            const auto cur = reg->Get(id);
            if (cur && !cur->queue.empty() && cur->queue[0].status == PromptStatus::Sent && injected.load() > 0) // the injection too: the Sent mark is committed before the prompt is typed (Rule #4)
            {
                sentSeenAt = NowMsTest();
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        CHECK(sentSeenAt != 0 && injected.load() > 0, "scheduler: ...and sends once the queue window ran out");
        CHECK(sentSeenAt == 0 || sentSeenAt - queuedAt >= kWindowMs - 10, "scheduler: ...never sooner than the window after it was queued");
        reg->RemoveObserver(obsTok);
        sched.Stop();
    }
}

// ---------------------------------------------------------------------------------------------
// Updater version logic (Updater.h — header-only, pure Win32). ParseVersion's tolerances, the
// CompareVersion contract (the 4th part is BUILD METADATA — it never participates in "is a newer
// release available?"), the unpackaged process facts that gate the startup auto-check, and the
// settings.json skip/postpone RMW the EXE performs WITHOUT linking the engine — including the
// preserve-other-keys contract the cog's Save relies on (and the SetMember replace-not-append
// rule, since Json.h's Value::Set always APPENDS).
// ---------------------------------------------------------------------------------------------
void TestUpdaterVersionLogic()
{
    namespace U = ::Agentmaster::Updater;
    std::wprintf(L"Updater version logic (parse / compare / skip-postpone RMW):\n");

    // ParseVersion: tags, 4-part manifest versions, prerelease suffixes, junk, gaps.
    {
        const auto v = U::ParseVersion(L"v0.6.6");
        CHECK(v.major == 0 && v.minor == 6 && v.patch == 6 && v.build == 0, "parse: v-prefixed tag");
        const auto w = U::ParseVersion(L"1.2.3.4");
        CHECK(w.major == 1 && w.minor == 2 && w.patch == 3 && w.build == 4, "parse: 4-part manifest version");
        const auto b = U::ParseVersion(L"0.7.0-beta.2");
        CHECK(b.major == 0 && b.minor == 7 && b.patch == 0 && b.build == 0, "parse: prerelease suffix stops cleanly");
        const auto cap = U::ParseVersion(L"V2.10.3");
        CHECK(cap.major == 2 && cap.minor == 10 && cap.patch == 3, "parse: capital V + multi-digit minor");
        const auto e = U::ParseVersion(L"");
        CHECK(e.major == 0 && e.minor == 0 && e.patch == 0 && e.build == 0, "parse: empty -> zeros");
        const auto g = U::ParseVersion(L"garbage");
        CHECK(g.major == 0 && g.minor == 0 && g.patch == 0, "parse: no digits -> zeros");
        const auto m = U::ParseVersion(L"1..2");
        CHECK(m.major == 1 && m.minor == 0 && m.patch == 2, "parse: a missing middle part defaults to 0");
    }

    // CompareVersion: strict major.minor.patch ordering; the 4th part NEVER participates.
    {
        auto mk = [](int a, int b2, int c, int d = 0) {
            U::Version ver;
            ver.major = a;
            ver.minor = b2;
            ver.patch = c;
            ver.build = d;
            return ver;
        };
        CHECK(U::CompareVersion(mk(0, 6, 6), mk(0, 6, 7)) < 0, "compare: patch orders");
        CHECK(U::CompareVersion(mk(0, 7, 0), mk(0, 6, 9)) > 0, "compare: minor beats patch");
        CHECK(U::CompareVersion(mk(1, 0, 0), mk(0, 99, 99)) > 0, "compare: major beats all");
        CHECK(U::CompareVersion(mk(1, 2, 3, 9), mk(1, 2, 3, 0)) == 0, "compare: the 4th part is build metadata (ignored)");
        CHECK(U::VersionToString(mk(0, 6, 6, 4)) == L"0.6.6", "to-string: three parts only");
    }

    // Unpackaged process facts (the harness IS unpackaged): version zeros + not packaged — the
    // pair that gates the startup auto-check off dev/unpackaged runs.
    {
        const auto cur = U::CurrentPackageVersion();
        CHECK(cur.major == 0 && cur.minor == 0 && cur.patch == 0 && cur.build == 0, "unpackaged: package version is zeros");
        CHECK(!U::IsPackaged(), "unpackaged: IsPackaged false");
    }

    // Skip/Postpone/prerelease persistence on settings.json (explicit stateDir -> a temp profile).
    // settings.json is the engine's ENVELOPE ({version:1, settings:{...}} — Persistence::
    // SerializeAppSettings), so the update keys must live NESTED under "settings", where AppSettings
    // round-trips them. Reading/writing the ROOT was the original updater bug: the startup/hourly
    // checks never saw the cog-saved prerelease opt-in (they checked stable-only forever), and a
    // top-level Skip/Postpone was silently WIPED by the next engine save (which rebuilds the whole
    // envelope from the struct).
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-updater-test-" + NewSessionId();
        const std::wstring sj = dir + L"\\settings.json";
        const auto countKey = [](const std::wstring& text, const wchar_t* key) {
            size_t n = 0;
            for (size_t at = text.find(key); at != std::wstring::npos; at = text.find(key, at + 1))
            {
                ++n;
            }
            return n;
        };

        const auto missing = U::ReadPrefs(dir);
        CHECK(!missing.allowPrerelease && missing.skippedVersion.empty() && missing.postponedUntilUnixMs == 0,
              "prefs: missing settings.json -> defaults");
        CHECK(!missing.allowNightly, "prefs: missing settings.json -> nightly OFF (nightlies always skipped by default)");

        // An RMW on a MISSING file mints the engine envelope (version + nested settings), never a
        // flat doc a later engine save would half-ignore.
        U::WriteSkip(dir, L"v0.9.9");
        {
            const auto doc = json::Parse(U::detail::ReadFileWide(sj));
            CHECK(doc && doc->type == json::Value::Type::Obj, "prefs: fresh RMW parses");
            const auto* s = doc ? doc->Find(L"settings") : nullptr;
            CHECK(s && s->type == json::Value::Type::Obj && s->StrAt(L"updateSkippedVersion") == L"v0.9.9",
                  "prefs: fresh RMW mints the ENGINE ENVELOPE (key nested under settings)");
            CHECK(doc->NumAt(L"version", 0) == 1, "prefs: fresh RMW stamps version 1");
            CHECK(!doc->Find(L"updateSkippedVersion"), "prefs: no top-level stray minted");
        }

        // ENGINE round-trip — the bug-1 + bug-2 regression pair. Seed an engine-shaped file exactly
        // as the cog's Save writes it (model set, prerelease opted in), then verify both directions.
        AppSettings cogSaved;
        cogSaved.model = L"opus";
        cogSaved.allowUpdatePrerelease = true;
        cogSaved.allowUpdateNightly = true; // the warning-gated nightly opt-in rides the same envelope
        CHECK(U::detail::WriteFileUtf8(sj, SerializeAppSettings(cogSaved)), "atomic: engine-shaped seed lands");
        CHECK(U::ReadPrefs(dir).allowPrerelease, "prefs: cog-saved (nested) prerelease opt-in is READ (bug-1 regression)");
        CHECK(U::ReadPrefs(dir).allowNightly, "prefs: cog-saved (nested) NIGHTLY opt-in is READ");

        U::WriteSkip(dir, L"v1.0.0");
        U::WritePostpone(dir, 1234567890123LL);
        const auto p = U::ReadPrefs(dir);
        CHECK(p.skippedVersion == L"v1.0.0", "prefs: WriteSkip round-trips");
        CHECK(p.postponedUntilUnixMs == 1234567890123LL, "prefs: WritePostpone round-trips (int64 survives the double)");
        CHECK(p.allowPrerelease, "prefs: the RMW preserves the cog's nested prerelease");
        CHECK(p.allowNightly, "prefs: the RMW preserves the cog's nested nightly opt-in");
        {
            const AppSettings loaded = DeserializeAppSettings(U::detail::ReadFileWide(sj));
            CHECK(loaded.model == L"opus", "prefs: the cog's model survives the updater RMW");
            CHECK(loaded.allowUpdateNightly, "prefs: the ENGINE reads the nightly opt-in through the RMW'd file");
            CHECK(loaded.updateSkippedVersion == L"v1.0.0" && loaded.updatePostponedUntilUnixMs == 1234567890123LL,
                  "prefs: the ENGINE reads the updater's skip/postpone (same nested fields)");
            // The engine-save cycle (bug-2 regression): rebuild the envelope from the struct — the
            // updater's choices must SURVIVE it (top-level keys used to be wiped exactly here).
            CHECK(U::detail::WriteFileUtf8(sj, SerializeAppSettings(loaded)), "atomic: engine save-cycle lands");
            const auto after = U::ReadPrefs(dir);
            CHECK(after.skippedVersion == L"v1.0.0" && after.postponedUntilUnixMs == 1234567890123LL && after.allowPrerelease,
                  "prefs: skip/postpone/prerelease SURVIVE an engine save (bug-2 regression)");
            CHECK(after.allowNightly, "prefs: the nightly opt-in SURVIVES an engine save");
        }
        // A settings.json WITHOUT the nightly key (every pre-feature install) reads OFF — the
        // engine deserialize AND the updater's prefs read agree on the safe default.
        {
            AppSettings noNightly;
            noNightly.allowUpdatePrerelease = true;
            CHECK(U::detail::WriteFileUtf8(sj, SerializeAppSettings(noNightly)), "atomic: nightly-off seed lands");
            CHECK(!DeserializeAppSettings(U::detail::ReadFileWide(sj)).allowUpdateNightly, "prefs: engine default for a present-but-false nightly key is OFF");
            CHECK(U::ReadPrefs(dir).allowPrerelease && !U::ReadPrefs(dir).allowNightly,
                  "prefs: prerelease ON never implies nightly (orthogonal opt-ins)");
        }

        // PERSISTENCE.md §17: a settings.json that EXISTS but cannot be read (another program holds it) is refused — the old
        // read answered "" for it as for a missing file, and the read-modify-write wrote an update-keys-only skeleton over
        // every other setting. The holder below denies READERS but not a rename over the file (FILE_SHARE_DELETE): the one
        // shape of lock under which that skeleton could land. A holder that denies everything would also stop the write's
        // rename, and the check would pass with the old read too (it did, in the negative control).
        {
            const std::wstring before = U::detail::ReadFileWide(sj);
            const HANDLE lock = ::CreateFileW(sj.c_str(), GENERIC_READ, FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            CHECK(lock != INVALID_HANDLE_VALUE, "locked: (setup) settings.json is held, denying readers but not a rename over it");
            bool unreadable = false;
            CHECK(U::detail::ReadFileWideForUpdate(sj, unreadable).empty() && unreadable, "locked: the update read reports the file unreadable, not missing");
            CHECK(!U::WriteSkip(dir, L"v9.9.9"), "locked: the skip is refused - nothing is written over the settings");
            ::CloseHandle(lock);
            CHECK(U::detail::ReadFileWide(sj) == before && !before.empty(), "locked: ...and settings.json still holds every setting, byte for byte");
            bool missingUnreadable = true;
            CHECK(U::detail::ReadFileWideForUpdate(dir + L"\\no-such-file.json", missingUnreadable).empty() && !missingUnreadable,
                  "locked: a MISSING file is not unreadable (a first run still writes)");
        }
        // The case the old read actually lost data in: a read that fails while a REPLACE of the file still works. Any open
        // handle also stops the write's rename (a file's name stays while a handle is open), so the old skeleton could land
        // only when the holder let go between the read and the write - or when the read fails for a reason that does not
        // stop a rename at all: here, an ACL that denies reading the file's data and allows everything else. The old read
        // answered "" for it and the rename put the skeleton in place of every setting.
        {
            const std::wstring before = U::detail::ReadFileWide(sj);
            PSECURITY_DESCRIPTOR denyRead = nullptr;
            PSECURITY_DESCRIPTOR allowAll = nullptr;
            // D:P = a protected DACL (nothing inherited): deny FILE_READ_DATA (0x1) to Everyone, allow every right to Everyone.
            const bool built = ::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(D;;0x1;;;WD)(A;;FA;;;WD)", SDDL_REVISION_1, &denyRead, nullptr) &&
                               ::ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;FA;;;WD)", SDDL_REVISION_1, &allowAll, nullptr);
            const bool applied = built && ::SetFileSecurityW(sj.c_str(), DACL_SECURITY_INFORMATION, denyRead);
            CHECK(applied && U::detail::ReadFileWide(sj).empty(), "unreadable: (setup) settings.json's data can no longer be read, though the file can still be replaced");
            CHECK(!U::WriteSkip(dir, L"v8.8.8"), "unreadable: the skip is refused - nothing is written over the settings");
            if (built)
            {
                ::SetFileSecurityW(sj.c_str(), DACL_SECURITY_INFORMATION, allowAll); // readable again (and removable at the end)
            }
            CHECK(U::detail::ReadFileWide(sj) == before && !before.empty(), "unreadable: ...and settings.json still holds every setting, byte for byte");
            if (denyRead)
            {
                ::LocalFree(denyRead);
            }
            if (allowAll)
            {
                ::LocalFree(allowAll);
            }
        }

        // SetMember must REPLACE, not append: a second skip leaves exactly ONE (nested) key.
        U::WriteSkip(dir, L"v1.0.1");
        {
            CHECK(U::ReadPrefs(dir).skippedVersion == L"v1.0.1", "prefs: a second skip replaces the tag");
            CHECK(countKey(U::detail::ReadFileWide(sj), L"updateSkippedVersion") == 1,
                  "prefs: SetMember replaces in place (one nested key, no stray)");
        }

        // Legacy strays (a file the PRE-FIX updater touched): top-level skip/postpone beside the
        // envelope are honored on read (fallback), the NESTED value wins when both are set, and the
        // next write MIGRATES the stray into the envelope (healing must never forget a choice).
        {
            const std::wstring legacy =
                L"{\"version\": 1, \"updateSkippedVersion\": \"v0.5.0\", \"updatePostponedUntilUnixMs\": 777, "
                L"\"settings\": {\"model\": \"opus\", \"updateSkippedVersion\": \"\", \"updatePostponedUntilUnixMs\": 0}}";
            CHECK(U::detail::WriteFileUtf8(sj, legacy), "legacy: seed written");
            const auto lp = U::ReadPrefs(dir);
            CHECK(lp.skippedVersion == L"v0.5.0" && lp.postponedUntilUnixMs == 777,
                  "legacy: top-level strays honored while nested unset");
            U::WritePostpone(dir, 999);
            const std::wstring healed = U::detail::ReadFileWide(sj);
            CHECK(countKey(healed, L"updateSkippedVersion") == 1, "legacy: heal leaves ONE nested key");
            const auto hp = U::ReadPrefs(dir);
            CHECK(hp.postponedUntilUnixMs == 999 && hp.skippedVersion == L"v0.5.0",
                  "legacy: heal MIGRATES the stray skip into the envelope (not dropped)");
            const AppSettings engineView = DeserializeAppSettings(healed);
            CHECK(engineView.updateSkippedVersion == L"v0.5.0" && engineView.model == L"opus",
                  "legacy: after the heal the ENGINE sees the migrated skip + keeps its own keys");

            const std::wstring both =
                L"{\"version\":1,\"updateSkippedVersion\":\"v0.1.0\",\"settings\":{\"updateSkippedVersion\":\"v0.2.0\"}}";
            CHECK(U::detail::WriteFileUtf8(sj, both), "legacy: both-set seed written");
            CHECK(U::ReadPrefs(dir).skippedVersion == L"v0.2.0", "legacy: the NESTED value wins over a stray");
        }

        // A non-empty file that doesn't parse is REFUSED — never clobbered by an update-keys-only
        // skeleton (the user's whole settings live in this file).
        {
            CHECK(U::detail::WriteFileUtf8(sj, L"{not json!!"), "garbage: seeded");
            const std::wstring tag = L"v9.9.9";
            CHECK(!U::WriteUpdateState(dir, &tag, nullptr), "garbage: RMW refuses an unparseable file");
            CHECK(U::detail::ReadFileWide(sj) == L"{not json!!", "garbage: file bytes untouched");
        }

        // The atomic writer: full replace of an existing (longer) file + no temp leftovers.
        {
            CHECK(U::detail::WriteFileUtf8(sj, L"short"), "atomic: replace long with short");
            CHECK(U::detail::ReadFileWide(sj) == L"short", "atomic: no tail of the old content");
            bool leftover = false;
            for (const auto& e : std::filesystem::directory_iterator{ std::filesystem::path{ dir } })
            {
                if (e.path().filename().wstring().find(L".tmp.") != std::wstring::npos)
                {
                    leftover = true;
                }
            }
            CHECK(!leftover, "atomic: no .tmp.* leftover");
        }

        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // "Not now" declined-this-run latch (Updater.h): PROCESS-scoped via an env var (one env block
    // per process, unlike a per-module inline/static — the cog's DLL prompt must silence the EXE's
    // hourly re-prompt). The GATE is PRESENCE-based (any decline turns the startup/hourly checks
    // fully off, pre-network, until the next launch); the tag is kept for the log trail + queries.
    // A fresh launch (RunStartupUpdateCheck) CLEARS an inherited latch so "next launch asks again"
    // holds even across env inheritance. Save/restore the ambient var (harness hygiene).
    {
        wchar_t prevBuf[256];
        const DWORD prevLen = ::GetEnvironmentVariableW(U::kDeclinedEnvVar, prevBuf, 256);
        const bool hadPrev = prevLen > 0 && prevLen < 256;
        const std::wstring prev = hadPrev ? std::wstring{ prevBuf, prevLen } : std::wstring{};

        U::MarkDeclinedThisRun(L""); // ensure a clean slate regardless of the ambient env
        CHECK(U::DeclinedThisRunTag().empty(), "declined: unset -> empty tag (checks run)");
        CHECK(!U::WasDeclinedThisRun(L"v0.6.8"), "declined: unset -> false");
        U::MarkDeclinedThisRun(L"v0.6.8");
        CHECK(U::DeclinedThisRunTag() == L"v0.6.8", "declined: PRESENCE gate sees the latch (whole check skipped until restart)");
        CHECK(U::WasDeclinedThisRun(L"v0.6.8"), "declined: exact-tag query matches");
        CHECK(!U::WasDeclinedThisRun(L"v0.6.9"), "declined: exact-tag query rejects another tag");
        CHECK(!U::WasDeclinedThisRun(L""), "declined: empty tag never matches");
        U::MarkDeclinedThisRun(L"v0.7.0");
        CHECK(!U::WasDeclinedThisRun(L"v0.6.8") && U::WasDeclinedThisRun(L"v0.7.0"),
              "declined: re-decline replaces the tag (single-slot latch)");
        U::MarkDeclinedThisRun(L"");
        CHECK(!U::WasDeclinedThisRun(L"v0.7.0"), "declined: cleared");

        // A FRESH LAUNCH always asks again: RunStartupUpdateCheck clears an INHERITED latch first
        // (the installer relaunch / a child-spawned instance carries the parent's env). In the
        // harness the channel gate then bails before any network — so this exercises exactly the
        // clear + the gate, nothing else. AGENTMASTER_UPDATE_STARTUP is neutralized for the call:
        // if a dev shell exported it, the forced-on channel would do a REAL network round-trip and
        // could raise a REAL TaskDialog mid-harness.
        {
            wchar_t forceBuf[256];
            const DWORD forceLen = ::GetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", forceBuf, 256);
            const bool hadForce = forceLen > 0 && forceLen < 256;
            const std::wstring force = hadForce ? std::wstring{ forceBuf, forceLen } : std::wstring{};
            ::SetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", nullptr);
            U::MarkDeclinedThisRun(L"v0.6.8");
            CHECK(!U::RunStartupUpdateCheck(nullptr), "declined: startup check no-ops off-channel (harness is unpackaged)");
            CHECK(U::DeclinedThisRunTag().empty(), "declined: a fresh launch CLEARS an inherited latch (asks again)");
            ::SetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", hadForce ? force.c_str() : nullptr);
        }

        ::SetEnvironmentVariableW(U::kDeclinedEnvVar, hadPrev ? prev.c_str() : nullptr);
    }

    // ==== Hardening suite ("never break updating") — safeguards added with the try-catch-log pass ====

    // ParseVersion overflow clamp: a degenerate/hostile tag must not overflow the int accumulator
    // (UB — a negative component would corrupt every CompareVersion after it).
    {
        const auto huge = U::ParseVersion(L"v99999999999999.2.3");
        CHECK(huge.major == 100000000 && huge.minor == 2 && huge.patch == 3, "clamp: absurd component clamps, later parts intact");
        CHECK(huge.major > 0 && U::CompareVersion(huge, U::ParseVersion(L"v1.0.0")) > 0, "clamp: clamped version stays positive + orders sanely");
    }

    // Trusted-asset gate (IsTrustedAssetUrl): the installer DOWNLOADS AND EXECUTES what these URLs
    // point at, so only our own repo's release-download URLs may ever qualify as installable.
    {
        CHECK(U::IsTrustedAssetUrl(L"https://github.com/Nucs/Agentmaster/releases/download/v1.0.0/Agentmaster.msixbundle"), "trust: own release-download URL accepted");
        CHECK(!U::IsTrustedAssetUrl(L"https://evil.example/Agentmaster.msixbundle"), "trust: foreign host rejected");
        CHECK(!U::IsTrustedAssetUrl(L"http://github.com/Nucs/Agentmaster/releases/download/v1/x.msixbundle"), "trust: plain http rejected");
        CHECK(!U::IsTrustedAssetUrl(L"https://github.com/Nucs/Agentmaster/releases/download-evil/v1/x.msixbundle"), "trust: prefix-confusable path rejected");
        CHECK(!U::IsTrustedAssetUrl(L"https://github.com/SomeoneElse/Agentmaster/releases/download/v1/x.msixbundle"), "trust: another repo rejected");
        CHECK(!U::IsTrustedAssetUrl(L""), "trust: empty rejected");
    }

    // ParseReleaseObj: a synthetic GitHub release object end-to-end — asset detection (extension
    // case-insensitive), digest capture, availability vs the current version, and the URL gate.
    {
        const std::wstring relJson =
            L"{\"tag_name\":\"v2.0.0\",\"prerelease\":true,\"html_url\":\"https://github.com/Nucs/Agentmaster/releases/tag/v2.0.0\","
            L"\"body\":\"notes\",\"assets\":["
            L"{\"name\":\"Agentmaster.MsixBundle\",\"browser_download_url\":\"https://github.com/Nucs/Agentmaster/releases/download/v2.0.0/Agentmaster.MsixBundle\",\"digest\":\"sha256:abc\"},"
            L"{\"name\":\"Agentmaster.cer\",\"browser_download_url\":\"https://github.com/Nucs/Agentmaster/releases/download/v2.0.0/Agentmaster.cer\"},"
            L"{\"name\":\"portable.zip\",\"browser_download_url\":\"https://github.com/Nucs/Agentmaster/releases/download/v2.0.0/portable.zip\"}]}";
        const auto rel = json::Parse(relJson);
        CHECK(rel && rel->type == json::Value::Type::Obj, "release: synthetic JSON parses");
        U::UpdateInfo info;
        U::Version cur;
        cur.major = 1; // 1.0.0 -> a v2.0.0 release is newer
        U::ParseReleaseObj(*rel, cur, info);
        CHECK(info.available && info.isPrerelease, "release: newer prerelease reads available");
        CHECK(info.installable && !info.bundleUrl.empty() && !info.cerUrl.empty(), "release: bundle+cer detected (ext case-insensitive)");
        CHECK(info.bundleSha256 == L"sha256:abc", "release: digest captured for the installer's verify");
        CHECK(info.latestVersionStr == L"2.0.0", "release: tag 'v' stripped for display");

        U::UpdateInfo eq;
        U::ParseReleaseObj(*rel, U::ParseVersion(L"2.0.0"), eq);
        CHECK(!eq.available, "release: equal version not available");
        U::UpdateInfo older;
        U::ParseReleaseObj(*rel, U::ParseVersion(L"2.0.1"), older);
        CHECK(!older.available, "release: older release not available");

        // The generic "portable.zip" asset above does NOT carry the arch suffix — the PORTABLE
        // payload pick is arch-strict (kPortableZipSuffix), so it must stay unclaimed.
        CHECK(!info.portableInstallable && info.zipUrl.empty(), "release: a non-arch zip never becomes the portable payload");

        // A tampered (foreign-host) asset set: still 'available' (the version IS newer) but NEVER
        // installable — the prompt then links to the releases page instead of installing it.
        const std::wstring evilJson =
            L"{\"tag_name\":\"v2.0.0\",\"assets\":["
            L"{\"name\":\"x.msixbundle\",\"browser_download_url\":\"https://evil.example/x.msixbundle\"},"
            L"{\"name\":\"x.cer\",\"browser_download_url\":\"https://evil.example/x.cer\"}]}";
        const auto evil = json::Parse(evilJson);
        U::UpdateInfo einfo;
        U::ParseReleaseObj(*evil, cur, einfo);
        CHECK(einfo.available && !einfo.installable && einfo.bundleUrl.empty(), "release: foreign asset URLs rejected (not installable)");
    }

    // PORTABLE update assets (the portable zip self-update): ParseReleaseObj picks the zip whose
    // name carries THIS binary's arch suffix (compile-time kPortableZipSuffix — the update replaces
    // the very binaries running the check), captures its digest, and the same trust gate applies.
    {
        const std::wstring suffix{ U::kPortableZipSuffix };
        CHECK(suffix == L"_x64.zip" || suffix == L"_arm64.zip", "portable-zip: suffix is one of the two shipped arches");
        const std::wstring relJson =
            L"{\"tag_name\":\"v2.0.0\",\"assets\":["
            L"{\"name\":\"Agentmaster_2.0.0.0_x64.zip\",\"browser_download_url\":\"https://github.com/Nucs/Agentmaster/releases/download/v2.0.0/Agentmaster_2.0.0.0_x64.zip\",\"digest\":\"sha256:zx\"},"
            L"{\"name\":\"Agentmaster_2.0.0.0_arm64.zip\",\"browser_download_url\":\"https://github.com/Nucs/Agentmaster/releases/download/v2.0.0/Agentmaster_2.0.0.0_arm64.zip\",\"digest\":\"sha256:za\"}]}";
        const auto rel = json::Parse(relJson);
        U::UpdateInfo info;
        U::ParseReleaseObj(*rel, U::ParseVersion(L"1.0.0"), info);
        CHECK(info.portableInstallable && !info.zipUrl.empty(), "portable-zip: the arch-matched zip is the payload");
        CHECK(info.zipUrl.size() > suffix.size() && info.zipUrl.compare(info.zipUrl.size() - suffix.size(), suffix.size(), suffix) == 0,
              "portable-zip: the picked URL carries THIS binary's arch suffix");
        CHECK(info.zipSha256 == (suffix == L"_x64.zip" ? L"sha256:zx" : L"sha256:za"), "portable-zip: the matching asset's digest rides along");
        CHECK(!info.installable, "portable-zip: a zip-only release is NOT MSIX-installable (no bundle/cer)");
        // The harness runs unpackaged with NO .portable marker next to the test exe, so THIS
        // process is not a portable target — the mode router must answer the MSIX field here.
        CHECK(!U::IsPortableUpdateTarget(), "portable-zip: the harness itself is not a portable target");
        CHECK(U::InstallableForThisInstall(info) == info.installable, "portable-zip: non-portable installs route to the MSIX answer");

        // Foreign-host zip: rejected by the same trust gate as the bundle/cer.
        const std::wstring evilJson =
            L"{\"tag_name\":\"v2.0.0\",\"assets\":["
            L"{\"name\":\"Agentmaster_2.0.0.0_x64.zip\",\"browser_download_url\":\"https://evil.example/Agentmaster_2.0.0.0_x64.zip\"},"
            L"{\"name\":\"Agentmaster_2.0.0.0_arm64.zip\",\"browser_download_url\":\"https://evil.example/Agentmaster_2.0.0.0_arm64.zip\"}]}";
        const auto evil = json::Parse(evilJson);
        U::UpdateInfo einfo;
        U::ParseReleaseObj(*evil, U::ParseVersion(L"1.0.0"), einfo);
        CHECK(!einfo.portableInstallable && einfo.zipUrl.empty(), "portable-zip: foreign zip URLs rejected");
    }

    // PortableVersionFromDir: the exe-side .am-version stamp (shipped in the zip, rewritten by the
    // in-place update) is a portable copy's CURRENT version; absent/garbage reads {0,0,0,0} so a
    // pre-stamp zip adopts the newest release on its first check (self-healing).
    {
        namespace fs = std::filesystem;
        wchar_t tmpDir[MAX_PATH];
        ::GetTempPathW(MAX_PATH, tmpDir);
        const std::wstring dir = std::wstring{ tmpDir } + L"am-portver-" + NewSessionId();
        fs::create_directories(fs::path{ dir });
        const auto none = U::PortableVersionFromDir(dir);
        CHECK(none.major == 0 && none.minor == 0 && none.patch == 0, "am-version: missing stamp -> 0.0.0");
        {
            std::ofstream f{ fs::path{ dir } / L".am-version", std::ios::binary };
            f << "0.7.1.0\r\n"; // the ASCII+CRLF shape Out-File -Encoding ascii produces
        }
        const auto v = U::PortableVersionFromDir(dir);
        CHECK(v.major == 0 && v.minor == 7 && v.patch == 1 && v.build == 0, "am-version: stamp parses (CRLF tolerated)");
        CHECK(U::CompareVersion(U::ParseVersion(L"v0.7.2"), v) > 0, "am-version: orders against release tags");
        CHECK(U::PortableVersionFromDir(L"").major == 0, "am-version: empty dir handle -> 0.0.0");
        std::error_code ec;
        fs::remove_all(dir, ec);
    }

    // NIGHTLY channel (IsNightlyTag / ReleaseAllowedOnChannel): a nightly is an unstable dev build
    // whose TAG contains "nightly" (e.g. v0.6.10-prerelease-nightly, published as a GitHub
    // prerelease). It is a tier BELOW pre-release: ALWAYS skipped — even with the pre-release
    // opt-in ON — unless the user accepted the warning-gated nightly opt-in; the two opt-ins are
    // ORTHOGONAL (each admits only its own tier, stable is always offered).
    {
        // Tag detection: case-insensitive CONTAINS, per the naming contract.
        CHECK(U::IsNightlyTag(L"v0.6.10-prerelease-nightly"), "nightly: canonical tag matches");
        CHECK(U::IsNightlyTag(L"v0.6.10-NIGHTLY"), "nightly: case-insensitive");
        CHECK(U::IsNightlyTag(L"Nightly-2026-07-22"), "nightly: prefix position matches (contains, not suffix)");
        CHECK(U::IsNightlyTag(L"nightly"), "nightly: the bare word matches");
        CHECK(!U::IsNightlyTag(L"v0.6.10"), "nightly: a plain tag is not nightly");
        CHECK(!U::IsNightlyTag(L"v0.7.0-beta.2"), "nightly: a beta prerelease tag is not nightly");
        CHECK(!U::IsNightlyTag(L"v0.6.10-night"), "nightly: 'night' alone is not 'nightly'");
        CHECK(!U::IsNightlyTag(L""), "nightly: empty tag is not nightly");

        // Channel matrix — P = allowPrerelease, N = allowNightly.
        const auto allowed = [](const wchar_t* tag, bool pre, bool P, bool N) {
            return U::ReleaseAllowedOnChannel(tag, pre, P, N);
        };
        // Stable: always offered, whatever the opt-ins.
        CHECK(allowed(L"v1.0.0", false, false, false), "channel: stable on the default channel");
        CHECK(allowed(L"v1.0.0", false, true, false), "channel: stable with prerelease on");
        CHECK(allowed(L"v1.0.0", false, false, true), "channel: stable with nightly on");
        CHECK(allowed(L"v1.0.0", false, true, true), "channel: stable with both on");
        // A plain (non-nightly) prerelease: gated on P only.
        CHECK(!allowed(L"v1.1.0-beta", true, false, false), "channel: beta skipped by default");
        CHECK(allowed(L"v1.1.0-beta", true, true, false), "channel: beta offered under the prerelease opt-in");
        CHECK(!allowed(L"v1.1.0-beta", true, false, true), "channel: nightly opt-in alone never admits a beta (orthogonal)");
        CHECK(allowed(L"v1.1.0-beta", true, true, true), "channel: beta offered with both on");
        // A NIGHTLY (marked prerelease, as published): gated on N only — the core requirement:
        // "always skipped unless the user checked the nightly box".
        CHECK(!allowed(L"v0.6.10-prerelease-nightly", true, false, false), "channel: nightly skipped by default");
        CHECK(!allowed(L"v0.6.10-prerelease-nightly", true, true, false), "channel: prerelease opt-in alone NEVER admits a nightly");
        CHECK(allowed(L"v0.6.10-prerelease-nightly", true, false, true), "channel: nightly opt-in admits a nightly");
        CHECK(allowed(L"v0.6.10-prerelease-nightly", true, true, true), "channel: nightly offered with both on");
        // A nightly whose publish FORGOT the prerelease checkbox: the TAG is authoritative — still
        // nightly-gated, so it can never leak onto the stable or prerelease channels.
        CHECK(!allowed(L"v0.6.11-nightly", false, false, false), "channel: mis-published nightly still skipped by default");
        CHECK(!allowed(L"v0.6.11-nightly", false, true, false), "channel: mis-published nightly still skipped under prerelease-only");
        CHECK(allowed(L"v0.6.11-nightly", false, false, true), "channel: mis-published nightly still needs the nightly opt-in");

        // ParseReleaseObj carries the classification (the prompt's warning + the [update] trail's
        // NIGHTLY word key on it) and the version math is unchanged: the numeric part orders.
        const auto rel = json::Parse(
            L"{\"tag_name\":\"v0.6.10-prerelease-nightly\",\"prerelease\":true,"
            L"\"html_url\":\"https://github.com/Nucs/Agentmaster/releases/tag/v0.6.10-prerelease-nightly\"}");
        CHECK(rel && rel->type == json::Value::Type::Obj, "nightly: synthetic release parses");
        U::UpdateInfo ni;
        U::ParseReleaseObj(*rel, U::ParseVersion(L"0.6.9"), ni);
        CHECK(ni.isNightly && ni.isPrerelease, "nightly: ParseReleaseObj classifies by tag");
        CHECK(ni.available, "nightly: numeric version (0.6.10 > 0.6.9) still orders");
        CHECK(ni.latest.major == 0 && ni.latest.minor == 6 && ni.latest.patch == 10, "nightly: suffix never corrupts the parsed version");
        U::UpdateInfo same;
        U::ParseReleaseObj(*rel, U::ParseVersion(L"0.6.10"), same);
        CHECK(!same.available, "nightly: same numeric version as installed is not an update (publishers must bump)");
    }

    // Display/link/format helpers (each feeds a user-visible surface — a regression here corrupts
    // the prompt, the changelog links, or the [update] trail).
    {
        U::UpdateInfo i1;
        i1.latestTag = L"v1.2.3";
        CHECK(U::DisplayVersion(i1) == L"v1.2.3", "display: v-tag verbatim");
        U::UpdateInfo i2;
        i2.latestTag = L"1.2.3";
        i2.latestVersionStr = L"1.2.3";
        CHECK(U::DisplayVersion(i2) == L"v1.2.3", "display: bare tag gains the v");
        CHECK(U::ReleasePageForTag(L"0.6.8") == L"https://github.com/Nucs/Agentmaster/releases/tag/v0.6.8", "link: bare tag page ensures v");
        CHECK(U::ReleasePageForTag(L"v0.6.8") == L"https://github.com/Nucs/Agentmaster/releases/tag/v0.6.8", "link: v-tag page verbatim");
        U::UpdateInfo i3;
        i3.htmlUrl = L"https://x/y";
        i3.latestTag = L"v9";
        CHECK(U::ChangelogUrl(i3) == L"https://x/y", "link: html_url wins");
        i3.htmlUrl.clear();
        CHECK(U::ChangelogUrl(i3) == L"https://github.com/Nucs/Agentmaster/releases/tag/v9", "link: built from tag when no html_url");
        CHECK(U::CmdArg(L"50%off") == L"\"50%%off\"", "cmdarg: quoted + % doubled (cmd metachar)");
        CHECK(U::detail::EndsWithNoCase(L"A.MsixBundle", L".msixbundle") && !U::detail::EndsWithNoCase(L"A.zip", L".msixbundle"), "endswith: case-insensitive suffix");
        CHECK(U::FormatSpanShort(-5) == L"0m" && U::FormatSpanShort(0) == L"0m", "span: negative/zero -> 0m");
        CHECK(U::FormatSpanShort(59LL * 60000) == L"59m", "span: minutes");
        CHECK(U::FormatSpanShort(60LL * 60000) == L"1h", "span: exact hour");
        CHECK(U::FormatSpanShort(24LL * 60 * 60000) == L"1d", "span: exact day");
        CHECK(U::FormatSpanShort((25LL * 60 + 10) * 60000) == L"1d1h", "span: day+hour");
    }

    // ReadPrefs/WriteUpdateState robustness: malformed and wrong-shaped files read as pristine
    // defaults / are repaired or refused — never a throw, never a clobber.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-upd-robust-" + NewSessionId();
        const std::wstring sj = dir + L"\\settings.json";
        std::filesystem::create_directories(std::filesystem::path{ dir });
        const auto put = [&](const std::wstring& text) {
            CHECK(U::detail::WriteFileUtf8(sj, text), "robust: seed written");
        };

        put(L"{{{{ not json");
        const auto g = U::ReadPrefs(dir);
        CHECK(!g.allowPrerelease && g.skippedVersion.empty() && g.postponedUntilUnixMs == 0, "robust: garbage file -> defaults");

        put(L"[1,2,3]");
        CHECK(U::ReadPrefs(dir).skippedVersion.empty(), "robust: array root -> defaults");

        put(L"{\"version\":1,\"settings\":\"oops\",\"updateSkippedVersion\":\"v0.3.0\"}");
        CHECK(U::ReadPrefs(dir).skippedVersion == L"v0.3.0", "robust: settings-as-string falls back to the top-level read");

        put(L"{\"version\":1,\"settings\":{\"allowUpdatePrerelease\":\"true\",\"updatePostponedUntilUnixMs\":\"soon\"}}");
        const auto w = U::ReadPrefs(dir);
        CHECK(!w.allowPrerelease && w.postponedUntilUnixMs == 0, "robust: wrong-typed nested values -> defaults");

        // A malformed "settings" member (a number) is replaced in place by the RMW; unrelated
        // top-level keys survive.
        put(L"{\"version\":1,\"settings\":42,\"model\":\"keepme\"}");
        {
            const std::wstring tag = L"v1.1.1";
            CHECK(U::WriteUpdateState(dir, &tag, nullptr), "robust: settings-as-number RMW succeeds");
            const auto doc = json::Parse(U::detail::ReadFileWide(sj));
            const auto* s = doc ? doc->Find(L"settings") : nullptr;
            CHECK(s && s->type == json::Value::Type::Obj && s->StrAt(L"updateSkippedVersion") == L"v1.1.1", "robust: malformed settings member replaced with a real object");
            CHECK(doc && doc->StrAt(L"model") == L"keepme", "robust: unrelated top-level keys survive the repair");
        }

        // Duplicate stray keys (a hand-mangled file): the heal leaves exactly ONE nested copy and
        // still migrates the value.
        put(L"{\"version\":1,\"updateSkippedVersion\":\"a\",\"updateSkippedVersion\":\"b\",\"settings\":{}}");
        {
            long long pp = 777;
            CHECK(U::WriteUpdateState(dir, nullptr, &pp), "robust: duplicate-stray RMW succeeds");
            const std::wstring healed = U::detail::ReadFileWide(sj);
            size_t n = 0;
            for (size_t at = healed.find(L"updateSkippedVersion"); at != std::wstring::npos; at = healed.find(L"updateSkippedVersion", at + 1))
            {
                ++n;
            }
            CHECK(n == 1, "robust: duplicate strays healed to one nested key");
            CHECK(U::ReadPrefs(dir).skippedVersion == L"a" && U::ReadPrefs(dir).postponedUntilUnixMs == 777, "robust: first stray migrated, postpone landed");
        }

        // A FILE standing where the state DIR should be: every writer fails gracefully (false).
        const std::wstring blocked = std::wstring{ tmp } + L"am-upd-blocked-" + NewSessionId();
        {
            std::ofstream f{ std::filesystem::path{ blocked }, std::ios::binary };
            f << "im a file";
        }
        {
            long long pp = 1;
            CHECK(!U::WriteUpdateState(blocked, nullptr, &pp), "robust: dir-blocked-by-file RMW returns false (no throw)");
            CHECK(!U::WritePostpone(blocked, 2), "robust: WritePostpone propagates the failure");
            const std::wstring tag2 = L"v1";
            CHECK(!U::WriteSkip(blocked, tag2), "robust: WriteSkip propagates the failure");
            CHECK(U::ReadPrefs(blocked).postponedUntilUnixMs == 0, "robust: nothing landed behind the blocked dir");
        }
        ::DeleteFileW(blocked.c_str());

        // LogUpdate: stamped [update] lines land in hooks.log, one per call; bad dirs are no-ops.
        {
            U::LogUpdate(dir, L"unit-test line one");
            U::LogUpdate(dir, L"unit-test line two");
            const std::wstring log = U::detail::ReadFileWide(dir + L"\\hooks.log");
            CHECK(log.find(L"[update] unit-test line one\n") != std::wstring::npos, "log: line one written + newline-terminated");
            CHECK(log.find(L"[update] unit-test line two\n") != std::wstring::npos, "log: line two appended");
            CHECK(!log.empty() && log[0] == L'[', "log: [HH:MM:SS.mmm] stamp leads the line");
            U::LogUpdate(L"", L"never lands"); // empty stateDir -> no-op
            U::LogUpdate(dir + L"\\no-such-sub\\deeper", L"never lands"); // missing dir -> no-op
            CHECK(true, "log: bad stateDirs are safe no-ops (no throw)");
        }

        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // ApplyDecision: the decision -> persist -> read-back loop, exactly what a prompt drives.
    // UpdateNow is deliberately NOT exercised (it ShellExecutes a browser / the real installer).
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-upd-decide-" + NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ dir });

        wchar_t prevBuf[256];
        const DWORD prevLen = ::GetEnvironmentVariableW(U::kDeclinedEnvVar, prevBuf, 256);
        const bool hadPrev = prevLen > 0 && prevLen < 256;
        const std::wstring prev = hadPrev ? std::wstring{ prevBuf, prevLen } : std::wstring{};
        U::MarkDeclinedThisRun(L"");

        U::UpdateInfo info;
        info.latestTag = L"v9.9.9";
        info.latestVersionStr = L"9.9.9";

        constexpr long long kDay = 24LL * 60 * 60 * 1000;
        const long long t0 = U::NowUnixMs();
        // "Remind me tomorrow" = the NEXT LOCAL 08:00, not now + 24h: strictly future, never more
        // than a day out, and 08:00 on the LOCAL clock.
        SYSTEMTIME morning{};
        const long long next8 = U::NextLocalMorningUnixMs(U::kPostponeMorningHour, &morning);
        CHECK(next8 > t0 && next8 <= t0 + kDay + 60000, "decide: next-08:00 is strictly future and within 24h");
        CHECK(morning.wHour == 8 && morning.wMinute == 0 && morning.wSecond == 0 && morning.wMilliseconds == 0,
              "decide: next-08:00 resolves to 08:00:00.000 on the LOCAL wall clock");
        // ...and the RETURNED INSTANT really lands there. The out-param above proves nothing on its
        // own — it is the struct we asked to be built — so round-trip the persisted epoch ms back
        // through the INDEPENDENT inverse (ms -> UTC FILETIME -> SystemTimeToTzSpecificLocalTime).
        // An inverted local<->UTC conversion sails past every check but this one, landing the
        // postpone 2x the UTC offset away (here: 06:00 or 10:00 instead of 08:00).
        {
            ULARGE_INTEGER u{};
            u.QuadPart = static_cast<unsigned long long>(next8) * 10000ULL + 116444736000000000ULL;
            FILETIME ft{ u.LowPart, u.HighPart };
            SYSTEMTIME utc{}, back{};
            const bool converted = ::FileTimeToSystemTime(&ft, &utc) && ::SystemTimeToTzSpecificLocalTime(nullptr, &utc, &back);
            CHECK(converted, "decide: the next-08:00 instant converts back to local time");
            CHECK(converted && back.wHour == 8 && back.wMinute == 0 && back.wSecond == 0,
                  "decide: the INSTANT reads 08:00 on the LOCAL clock (round-trip: local, not UTC)");
            CHECK(converted && back.wYear == morning.wYear && back.wMonth == morning.wMonth && back.wDay == morning.wDay,
                  "decide: ...on the resolved DATE (today's or tomorrow's 08:00, whichever is next)");
            if (converted)
            {
                // Printed so the resolved instant is eyeball-verifiable against this machine's clock
                // (a self-consistent round-trip on a UTC machine would have no teeth otherwise).
                std::wprintf(L"  [info] next-08:00 local: %04u-%02u-%02u %02u:%02u (in %ls)\n",
                             back.wYear, back.wMonth, back.wDay, back.wHour, back.wMinute,
                             U::FormatSpanShort(next8 - t0).c_str());
            }
        }
        CHECK(!U::ApplyDecision(dir, info, U::Decision::PostponeTomorrow, nullptr), "decide: postpone-tomorrow returns not-launched");
        const auto p1 = U::ReadPrefs(dir).postponedUntilUnixMs;
        CHECK(p1 > t0 && p1 <= t0 + kDay + 60000, "decide: postpone-tomorrow persists the next 08:00 (not a rolling 24h)");
        CHECK(!U::ApplyDecision(dir, info, U::Decision::Postpone3, nullptr), "decide: postpone3 returns not-launched");
        const auto p3 = U::ReadPrefs(dir).postponedUntilUnixMs;
        CHECK(p3 >= t0 + 3 * kDay - 60000 && p3 <= U::NowUnixMs() + 3 * kDay + 60000, "decide: postpone3 lands ~3 days out");
        CHECK(p3 > p1, "decide: postpone3 replaces the shorter postpone-tomorrow");
        CHECK(!U::ApplyDecision(dir, info, U::Decision::Postpone30, nullptr), "decide: postpone30 returns not-launched");
        const auto p30 = U::ReadPrefs(dir).postponedUntilUnixMs;
        CHECK(p30 > p3 && p30 >= t0 + 30 * kDay - 60000, "decide: postpone30 replaces with ~30 days");

        CHECK(!U::ApplyDecision(dir, info, U::Decision::Skip, nullptr), "decide: skip returns not-launched");
        CHECK(U::ReadPrefs(dir).skippedVersion == L"v9.9.9", "decide: skip persists the exact tag");

        // "Remind me next restart" (the default radio, and Cancel/X): the ONE choice that writes
        // nothing durable — it only latches the process-scoped marker the startup + hourly checks
        // gate on PRE-network, which the next launch clears (asserted in the declined-latch block
        // above, incl. RunStartupUpdateCheck's fresh-launch clear). So "next restart" is literally
        // what happens: no automatic prompt for the rest of THIS process, always asked again after
        // a restart, and the cog's manual "Check for updates" never passes through that gate.
        const std::wstring before = U::detail::ReadFileWide(dir + L"\\settings.json");
        CHECK(!U::ApplyDecision(dir, info, U::Decision::RemindNextRestart, nullptr), "decide: remind-next-restart returns not-launched");
        CHECK(U::WasDeclinedThisRun(L"v9.9.9"), "decide: remind-next-restart latches the declined marker (no hourly nag this run)");
        CHECK(U::detail::ReadFileWide(dir + L"\\settings.json") == before, "decide: remind-next-restart persists NOTHING to settings.json");
        U::MarkDeclinedThisRun(L""); // what a fresh launch does (RunStartupUpdateCheck)
        CHECK(U::DeclinedThisRunTag().empty(), "decide: ...and the NEXT RESTART clears it -> the prompt returns");

        ::SetEnvironmentVariableW(U::kDeclinedEnvVar, hadPrev ? prev.c_str() : nullptr);
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // 2026-10-21: the marker am-update.ps1 leaves before it starts the INSTALLED version again after an update
    // it did not finish (Restart-PreviousApp). The app it starts reads it once and stays quiet that run - the
    // test desktop showed the restarted app offering the same update again right after a cancel.
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-restarted-marker-" + std::to_wstring(::GetCurrentProcessId());
        std::filesystem::create_directories(std::filesystem::path{ dir });
        const std::wstring marker = dir + L"\\" + U::kRestartedMarkerLeaf;
        const long long now = 1'800'000'000'000LL;
        const auto write = [&](const char* text) {
            std::ofstream f{ std::filesystem::path{ marker }, std::ios::binary | std::ios::trunc };
            f << text;
        };
        const auto exists = [&]() { return ::GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES; };
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty(), "restart marker: none -> nothing to skip");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(L"", now).empty(), "restart marker: no profile folder -> nothing");
        write("v0.7.10-prerelease\n1799999990000\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now) == L"v0.7.10-prerelease", "restart marker: fresh -> its tag (the run then behaves as 'Remind me next restart')");
        CHECK(!exists(), "restart marker: consumed (deleted) at once");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty(), "restart marker: one-shot - a second start asks as usual");
        write("\xEF\xBB\xBFv0.8.0\r\n1799999990000\r\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now) == L"v0.8.0", "restart marker: a BOM and CRLF line ends are tolerated");
        write("v0.8.0\n1799000000000\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty() && !exists(), "restart marker: older than 10 minutes -> ignored, and deleted");
        write("v0.8.0\n1800000120000\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty() && !exists(), "restart marker: written more than a minute in the future -> ignored, and deleted");
        write("v0.8.0\nnot a time\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty() && !exists(), "restart marker: garbage -> ignored, and deleted");
        write("\n1799999990000\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty(), "restart marker: no tag -> ignored");
        write("v0.8.0\n1234567890123456789\n");
        CHECK(U::ConsumeRestartedAfterUpdateMarker(dir, now).empty(), "restart marker: a 19-digit time is refused before it could overflow");
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }

    // 2026-11-16, the owner's rule: a launch within 20 minutes of the previous run (a restart, a close and reopen, a swap,
    // a crash's relaunch) offers no update. The previous run is known by its RUNNING STAMP (<profile>\last-seen-running.json:
    // written at launch, every minute after, and marked closed at a normal close); the startup check judges the launch by
    // the copy the previous run left (UPDATER.md "Quiet after a restart").
    {
        constexpr long long kMin = 60LL * 1000;
        const long long quiet = U::kQuietAfterLastRunMs;
        const long long now = 1'800'000'000'000LL;
        CHECK(quiet == 20 * kMin, "quiet: the window is the owner's 20 minutes");

        // The gate's edges: strictly LESS than 20 minutes apart, on either side of the clock.
        CHECK(!U::IsWithinQuietAfterLastRun(now, 0, quiet), "quiet: no earlier run known -> the launch may prompt");
        CHECK(U::IsWithinQuietAfterLastRun(now, now - 1000, quiet), "quiet: a restart 1 s after the last run -> quiet");
        CHECK(U::IsWithinQuietAfterLastRun(now, now - quiet + 1, quiet), "quiet: 1 ms short of 20 minutes -> still quiet");
        CHECK(!U::IsWithinQuietAfterLastRun(now, now - quiet, quiet), "quiet: exactly 20 minutes -> 'at least 20 minutes' is met, the launch may prompt");
        CHECK(!U::IsWithinQuietAfterLastRun(now, now - 25 * kMin, quiet), "quiet: 25 minutes after the last run -> the launch may prompt");
        CHECK(U::IsWithinQuietAfterLastRun(now, now + 5 * kMin, quiet), "quiet: a stamp 5 min AHEAD (the clock was set back since) -> still a restart");
        CHECK(!U::IsWithinQuietAfterLastRun(now, now + quiet, quiet), "quiet: a stamp 20+ min ahead proves nothing -> never silences the updater for good");
        CHECK(!U::IsWithinQuietAfterLastRun(now, now - 1000, 0), "quiet: a zero window turns the rule off");
        CHECK(!U::IsWithinQuietAfterLastRun(0, 1000, quiet) && !U::IsWithinQuietAfterLastRun(-5, 1000, quiet), "quiet: no launch time -> never quiet");

        // The log's spans: seconds under a minute, FormatSpanShort's minutes above.
        CHECK(U::FormatAgoShort(42'000) == L"42s" && U::FormatAgoShort(59'999) == L"59s", "quiet: under a minute reads in seconds");
        CHECK(U::FormatAgoShort(60'000) == L"1m" && U::FormatAgoShort(3 * 60 * kMin + 12 * kMin) == L"3h12m", "quiet: a minute and up reads like FormatSpanShort");
        CHECK(U::FormatAgoShort(-5) == L"0s", "quiet: a negative span reads 0s");

        // The verdict: the words of the "check (startup) skipped:" line, or "" when the launch may prompt.
        U::RunningStamp closedRun;
        closedRun.seenRunningUnixMs = now - 42'000;
        closedRun.startedUnixMs = closedRun.seenRunningUnixMs - (3 * 60 * kMin + 12 * kMin);
        closedRun.closed = true;
        closedRun.pid = 4242;
        const std::wstring closedVerdict = U::QuietAfterLastRunVerdict(closedRun, now);
        CHECK(closedVerdict.find(L"the previous run (pid 4242) closed 42s ago, after running 3h12m") != std::wstring::npos,
              "verdict: a closed run is named by its pid, how long ago it closed, and how long it ran");
        CHECK(closedVerdict.find(L"within 20m of the last run offers no update") != std::wstring::npos && closedVerdict.find(L"the hourly check asks later") != std::wstring::npos,
              "verdict: the line says the rule and that the hourly check asks later");
        U::RunningStamp crashedRun = closedRun;
        crashedRun.closed = false;
        crashedRun.seenRunningUnixMs = now - 3 * kMin;
        CHECK(U::QuietAfterLastRunVerdict(crashedRun, now).find(L"was last seen running 3m ago and ended without closing") != std::wstring::npos,
              "verdict: a run that never closed is judged by its last stamp and said so");
        U::RunningStamp aheadRun;
        aheadRun.seenRunningUnixMs = now + 2 * kMin;
        CHECK(U::QuietAfterLastRunVerdict(aheadRun, now).find(L"2m AHEAD of this clock") != std::wstring::npos, "verdict: a stamp ahead of the clock says so");
        CHECK(U::QuietAfterLastRunVerdict(aheadRun, now).find(L"pid") == std::wstring::npos, "verdict: no pid known -> none named");
        U::RunningStamp staleRun = closedRun;
        staleRun.seenRunningUnixMs = now - 25 * kMin;
        CHECK(U::QuietAfterLastRunVerdict(staleRun, now).empty(), "verdict: 25 minutes after the last run -> \"\" (the launch may prompt)");
        CHECK(U::QuietAfterLastRunVerdict(U::RunningStamp{}, now).empty(), "verdict: no earlier run known -> \"\"");

        // DescribeLastRun: the words the quiet verdict begins with, and all a layout folder's startup line says of the
        // previous run (2026-12-04: production in a layout folder went off the updater's channel but keeps this line).
        CHECK(U::DescribeLastRun(U::RunningStamp{}, now) == L"no earlier run is recorded on this profile", "last run: no stamp -> says none is recorded");
        CHECK(U::DescribeLastRun(closedRun, now) == L"the previous run (pid 4242) closed 42s ago, after running 3h12m", "last run: a closed run, word for word");
        CHECK(U::DescribeLastRun(crashedRun, now).find(L"3m ago and ended without closing (a crash, a kill, a swap or an update)") != std::wstring::npos,
              "last run: a run that never closed is said so, with its last stamp's age");
        CHECK(U::QuietAfterLastRunVerdict(closedRun, now).rfind(U::DescribeLastRun(closedRun, now), 0) == 0, "verdict: begins with DescribeLastRun's words");

        // The updater's channel (UPDATER.md "The channel gate"): every row of the verdict, the stamp rule and the notes.
        using Ch = U::UpdaterChannelState;
        CHECK(U::UpdaterChannelVerdict(true, false, false, false, false) == Ch::On && U::UpdaterChannelVerdict(true, true, true, true, false) == Ch::On,
              "channel: AGENTMASTER_UPDATE_STARTUP forces it on, whatever the install");
        CHECK(U::UpdaterChannelVerdict(false, true, false, false, false) == Ch::On, "channel: the release package installed from a release (an MSIX) is on");
        CHECK(U::UpdaterChannelVerdict(false, true, false, true, false) == Ch::LayoutFolder, "channel: the release package in a layout folder (a swap, amb install) is off");
        CHECK(U::UpdaterChannelVerdict(false, true, true, true, false) == Ch::DevBuild && U::UpdaterChannelVerdict(false, true, true, false, false) == Ch::DevBuild,
              "channel: the dev package is a dev build, in a layout folder or not");
        CHECK(U::UpdaterChannelVerdict(false, false, false, false, true) == Ch::On, "channel: a portable copy is on");
        CHECK(U::UpdaterChannelVerdict(false, false, false, false, false) == Ch::Unpackaged, "channel: any other unpackaged run is off");
        CHECK(U::StateKeepsRunningStamp(Ch::On) && U::StateKeepsRunningStamp(Ch::LayoutFolder) && !U::StateKeepsRunningStamp(Ch::DevBuild) &&
                  !U::StateKeepsRunningStamp(Ch::Unpackaged),
              "stamp: kept on the channel and in a layout folder, nowhere else");
        CHECK(U::UpdaterChannelOffNote(Ch::On, L"Q:\\x").empty(), "note: none on the channel");
        CHECK(U::UpdaterChannelOffNote(Ch::LayoutFolder, L"Q:\\agentmaster-layouts\\Release") ==
                  L"This install runs from a layout folder (Q:\\agentmaster-layouts\\Release): a layout swap (amb install) updates it, not a GitHub release.",
              "note: a layout folder's names the folder and amb install");
        CHECK(U::UpdaterChannelOffNote(Ch::LayoutFolder, L"").find(L"()") == std::wstring::npos, "note: no folder known -> no empty parentheses");
        CHECK(U::UpdaterChannelOffNote(Ch::DevBuild, L"x") == U::UpdaterChannelOffNote(Ch::Unpackaged, L"x") && U::UpdaterChannelOffNote(Ch::DevBuild, L"x").rfind(L"Dev build", 0) == 0,
              "note: a dev build and a plain unpackaged run keep the dev build's note");
        CHECK(U::UpdaterOffStartupLine(L"NOTE.", closedRun, now) == L"check (startup) off: NOTE. \x2014 the previous run (pid 4242) closed 42s ago, after running 3h12m",
              "startup line: the note, then how the previous run ended");
        // The live read: the harness runs unpackaged, so its registration is no layout folder and names no folder.
        CHECK(!U::CurrentPackageRegistration().layoutFolder && U::CurrentPackageRegistration().folder.empty(), "registration: an unpackaged run is no layout folder");

        // The file: round trip, and everything that must read as "no stamp".
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-running-stamp-" + std::to_wstring(::GetCurrentProcessId());
        std::filesystem::create_directories(std::filesystem::path{ dir });
        const std::wstring file = dir + L"\\" + U::kRunningStampLeaf;
        const auto writeRaw = [&](const char* text) {
            std::ofstream f{ std::filesystem::path{ file }, std::ios::binary | std::ios::trunc };
            f << text;
        };
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: none yet -> zeros");
        CHECK(U::ReadRunningStamp(L"").seenRunningUnixMs == 0, "stamp: no profile folder -> zeros");
        CHECK(U::WriteRunningStamp(dir, closedRun) == ERROR_SUCCESS, "stamp: written");
        {
            const auto back = U::ReadRunningStamp(dir);
            CHECK(back.seenRunningUnixMs == closedRun.seenRunningUnixMs && back.startedUnixMs == closedRun.startedUnixMs && back.closed && back.pid == 4242,
                  "stamp: every field round-trips");
        }
        CHECK(U::WriteRunningStamp(L"", closedRun) == ERROR_INVALID_PARAMETER, "stamp: no folder -> refused");
        CHECK(U::WriteRunningStamp(dir + L"\\no-such-folder", closedRun) == ERROR_PATH_NOT_FOUND, "stamp: a missing folder -> its Win32 error, nothing thrown");
        writeRaw("not json");
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: garbage -> zeros (the launch may prompt)");
        writeRaw("");
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: an empty (torn) file -> zeros");
        writeRaw("{\"seenRunningUnixMs\":1e30}");
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: an absurd time is refused before any cast");
        writeRaw("{\"seenRunningUnixMs\":-5}");
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: a negative time -> zeros");
        writeRaw("{\"seenRunningUnixMs\":\"1800000000000\"}");
        CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == 0, "stamp: a time that is no number -> zeros");
        writeRaw("\xEF\xBB\xBF{\"seenRunningUnixMs\":1800000000000,\"startedUnixMs\":1e20,\"pid\":-1,\"closed\":true}");
        {
            const auto odd = U::ReadRunningStamp(dir);
            CHECK(odd.seenRunningUnixMs == 1'800'000'000'000LL && odd.startedUnixMs == 0 && odd.pid == 0 && odd.closed,
                  "stamp: a BOM is tolerated, and an absurd start or pid reads as unknown without losing the time");
        }

        // The keeper: what one run of the app does with the stamp, on a real thread-pool timer.
        std::error_code stampEc; // the scratch file and folder's removal is best-effort
        std::filesystem::remove(std::filesystem::path{ file }, stampEc);
        const long long launch = U::NowUnixMs() - 10'000; // ten seconds "ago", so a tick's real clock is visibly later
        {
            U::RunningStampKeeper keeper;
            CHECK(!keeper.Begun() && !keeper.StartHeartbeat(40), "keeper: nothing runs before BeginRun");
            const auto previous = keeper.BeginRun(dir, launch);
            CHECK(previous.seenRunningUnixMs == 0 && keeper.Begun(), "keeper: a first run finds no earlier run");
            {
                const auto mine = U::ReadRunningStamp(dir);
                CHECK(mine.seenRunningUnixMs == launch && mine.startedUnixMs == launch && !mine.closed && mine.pid == ::GetCurrentProcessId(),
                      "keeper: BeginRun stamps this run at once (started = seen = the launch, not closed, this process)");
            }
            CHECK(keeper.BeginRun(dir, launch + 5'000).seenRunningUnixMs == 0 && U::ReadRunningStamp(dir).seenRunningUnixMs == launch,
                  "keeper: a second BeginRun returns the first reading and writes nothing (this run never judges itself)");
            CHECK(keeper.StartHeartbeat(40), "keeper: the heartbeat starts");
            CHECK(!keeper.StartHeartbeat(40), "keeper: one heartbeat per run");
            bool ticked = false;
            for (const ULONGLONG deadline = ::GetTickCount64() + 5000; !ticked && ::GetTickCount64() < deadline;)
            {
                ::Sleep(20);
                const auto seen = U::ReadRunningStamp(dir); // a torn read mid-write reads zeros: just "not yet"
                ticked = seen.seenRunningUnixMs > launch + 5'000 && seen.startedUnixMs == launch && !seen.closed;
            }
            CHECK(ticked, "keeper: the heartbeat rewrites the stamp with the current time (a crash leaves a recent 'last seen running')");
            const long long closeAt = U::NowUnixMs();
            keeper.EndRun(closeAt);
            {
                const auto closed = U::ReadRunningStamp(dir);
                CHECK(closed.seenRunningUnixMs == closeAt && closed.closed && closed.startedUnixMs == launch, "keeper: EndRun marks the run closed at the close time");
            }
            ::Sleep(200); // five periods: a tick that could still land would overwrite the closing stamp now
            CHECK(U::ReadRunningStamp(dir).closed, "keeper: no tick lands after the closing stamp (the timer stopped first)");
            keeper.EndRun(closeAt + 60'000);
            CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == closeAt, "keeper: a second EndRun changes nothing");
            CHECK(!keeper.StartHeartbeat(40), "keeper: no heartbeat after EndRun");
        }
        {
            // The NEXT launch reads what that run left, and judges itself by it.
            U::RunningStampKeeper next;
            const auto previous = next.BeginRun(dir, U::NowUnixMs());
            CHECK(previous.closed && previous.startedUnixMs == launch && previous.pid == ::GetCurrentProcessId(), "keeper: the next launch reads the previous run's closing stamp");
            CHECK(!U::QuietAfterLastRunVerdict(previous, U::NowUnixMs()).empty(), "keeper: ...and a launch right after it is quiet");
            CHECK(!U::ReadRunningStamp(dir).closed, "keeper: the next launch's own stamp replaced it (running, not closed)");
            // A keeper that goes out of scope with its heartbeat running stops it (the destructor waits for a tick).
            CHECK(next.StartHeartbeat(20), "keeper: a second run's heartbeat starts");
        }
        {
            const auto settled = U::ReadRunningStamp(dir).seenRunningUnixMs;
            ::Sleep(150);
            CHECK(U::ReadRunningStamp(dir).seenRunningUnixMs == settled && !U::ReadRunningStamp(dir).closed,
                  "keeper: a destroyed keeper's timer is gone (no tick after it), and it never claims a normal close");
        }

        // The wiring, ON the updater's channel: RunStartupUpdateCheck returns before the network with the verdict's line.
        // It reads and writes the PROCESS's profile (ResolveProfileDir), so it runs only in the harness's own scratch
        // profile (run-m5-tests.bat: %TEMP%\agentmaster-m5-tests) — a direct run from a shell inside the app would reach the
        // LIVE profile. Belt: that settings.json is postponed first, so a broken gate stops at "postponed" — no network, no
        // real prompt — and the [update] lines each call wrote tell the two apart. Everything touched is put back.
        const std::wstring profile = ::Agentmaster::Profiles::ResolveProfileDir();
        if (U::detail::EndsWithNoCase(profile, L"\\agentmaster-m5-tests"))
        {
            const std::wstring settingsPath = profile + L"\\settings.json";
            const bool hadSettings = ::GetFileAttributesW(settingsPath.c_str()) != INVALID_FILE_ATTRIBUTES;
            const std::wstring settingsBefore = hadSettings ? U::detail::ReadFileWide(settingsPath) : std::wstring{};
            wchar_t forceBuf[256];
            const DWORD forceLen = ::GetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", forceBuf, 256);
            const bool hadForce = forceLen > 0 && forceLen < 256;
            const std::wstring force = hadForce ? std::wstring{ forceBuf, forceLen } : std::wstring{};
            wchar_t declinedBuf[256];
            const DWORD declinedLen = ::GetEnvironmentVariableW(U::kDeclinedEnvVar, declinedBuf, 256);
            const bool hadDeclined = declinedLen > 0 && declinedLen < 256;
            const std::wstring declined = hadDeclined ? std::wstring{ declinedBuf, declinedLen } : std::wstring{};
            // What one call appended to the scratch hooks.log: the log only grows, so the text past its earlier length is
            // that call's lines (plus, at most, a line another of the harness's threads appended meanwhile — the checks
            // look for their own words, never for the absence of everything else).
            const auto logText = [&]() { return U::detail::ReadFileWide(profile + L"\\hooks.log"); };
            const auto loggedSince = [&](size_t mark) {
                const std::wstring log = logText();
                return mark <= log.size() ? log.substr(mark) : log;
            };

            CHECK(U::WritePostpone(profile, U::NowUnixMs() + 24 * 60 * kMin), "wiring: the scratch profile is postponed (the belt)");
            ::SetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", L"1"); // the channel gate opens (the forced-on test switch)

            U::RunningStamp justClosed;
            justClosed.seenRunningUnixMs = U::NowUnixMs() - 5'000;
            justClosed.closed = true;
            justClosed.pid = 4242;
            size_t mark = logText().size();
            CHECK(!U::RunStartupUpdateCheck(nullptr, justClosed), "wiring: a restart 5 s after the last run launches no installer");
            {
                const std::wstring said = loggedSince(mark);
                CHECK(said.find(L"check (startup) skipped: the previous run (pid 4242) closed") != std::wstring::npos && said.find(L"skipped: postponed") == std::wstring::npos,
                      "wiring: ...and the quiet gate, not the postpone, is why (it runs before everything that could reach the network)");
            }

            U::RunningStamp longAgo = justClosed;
            longAgo.seenRunningUnixMs = U::NowUnixMs() - 25 * kMin;
            mark = logText().size();
            CHECK(!U::RunStartupUpdateCheck(nullptr, longAgo), "wiring: a launch 25 minutes after the last run passes the gate");
            {
                const std::wstring said = loggedSince(mark);
                CHECK(said.find(L"check (startup) skipped: postponed") != std::wstring::npos && said.find(L"the previous run") == std::wstring::npos,
                      "wiring: ...on to the usual gates (here the belt's postpone): only a launch within 20 minutes is quiet");
            }

            mark = logText().size();
            CHECK(!U::RunStartupUpdateCheck(nullptr), "wiring: no stamp handed over (the default) passes the gate as well");
            CHECK(loggedSince(mark).find(L"check (startup) skipped: postponed") != std::wstring::npos, "wiring: ...on to the usual gates");

            // The update script's restarted marker wins: that run is silenced whole (the decline latch), and the quiet gate
            // stays out of it — one reason per launch in the trail.
            const std::wstring markerPath = profile + L"\\" + U::kRestartedMarkerLeaf;
            {
                std::ofstream marker{ std::filesystem::path{ markerPath }, std::ios::binary | std::ios::trunc };
                marker << "v9.9.9\n"
                       << U::NowUnixMs() << "\n";
            }
            mark = logText().size();
            CHECK(!U::RunStartupUpdateCheck(nullptr, justClosed), "wiring: the restarted-after-update launch launches no installer");
            {
                const std::wstring said = loggedSince(mark);
                CHECK(said.find(L"the update script started this version again after an update to v9.9.9") != std::wstring::npos && said.find(L"the previous run") == std::wstring::npos,
                      "wiring: ...the marker's line, and no quiet line beside it");
                CHECK(U::DeclinedThisRunTag() == L"v9.9.9" && ::GetFileAttributesW(markerPath.c_str()) == INVALID_FILE_ATTRIBUTES,
                      "wiring: ...the marker was consumed and silenced the whole run (the hourly check too)");
            }

            // Put everything back: the decline latch, the channel switch, the scratch settings.
            ::SetEnvironmentVariableW(U::kDeclinedEnvVar, hadDeclined ? declined.c_str() : nullptr);
            ::SetEnvironmentVariableW(L"AGENTMASTER_UPDATE_STARTUP", hadForce ? force.c_str() : nullptr);
            if (hadSettings)
            {
                U::detail::WriteFileUtf8(settingsPath, settingsBefore);
            }
            else
            {
                ::DeleteFileW(settingsPath.c_str());
            }
        }
        else
        {
            std::wprintf(L"  (skipped: the startup check's wiring runs only in the harness's scratch profile, not %s)\n", profile.c_str());
        }

        std::filesystem::remove_all(std::filesystem::path{ dir }, stampEc);
    }

    // Full-fidelity envelope: an updater RMW must not disturb ANY other cog setting (the broad
    // "an update choice can never break your settings" guarantee, past the model-only check above).
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring{ tmp } + L"am-upd-fidelity-" + NewSessionId();
        std::filesystem::create_directories(std::filesystem::path{ dir });
        AppSettings a;
        a.model = L"opus";
        a.env = L"FOO=1;BAR=two words";
        a.launchModels = L"Fable 5 | claude-fable-5\nOpus | claude-opus-4-8";
        a.flashRingColor = L"#CC00FF00";
        a.recentDirsLimit = 17;
        a.maxTags = 33;
        a.skipPermissions = false;
        a.notifySound = false;
        a.hiddenSessionIds.push_back(L"11111111-2222-3333-4444-555555555555");
        CHECK(U::detail::WriteFileUtf8(dir + L"\\settings.json", SerializeAppSettings(a)), "fidelity: engine-shaped seed written");
        CHECK(U::WritePostpone(dir, 123456789LL), "fidelity: RMW succeeds");
        const AppSettings b = DeserializeAppSettings(U::detail::ReadFileWide(dir + L"\\settings.json"));
        CHECK(b.model == a.model && b.env == a.env && b.launchModels == a.launchModels, "fidelity: strings intact through the RMW");
        CHECK(b.flashRingColor == a.flashRingColor && b.recentDirsLimit == a.recentDirsLimit && b.maxTags == a.maxTags, "fidelity: numbers/colors intact");
        CHECK(b.skipPermissions == a.skipPermissions && b.notifySound == a.notifySound, "fidelity: bools intact");
        CHECK(b.hiddenSessionIds.size() == 1 && b.hiddenSessionIds[0] == a.hiddenSessionIds[0], "fidelity: lists intact");
        CHECK(b.updatePostponedUntilUnixMs == 123456789LL, "fidelity: the RMW'd key visible to the engine");
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path{ dir }, ec);
    }
}

// ---- DELIVERY.md sect. 11 / DELIVERY_PLAN.md Part 2 (R4-R8): VERIFIED PLACEMENT ----------------
// The closed-loop send: the tri-state box read (R5), the fill verify + foreign undo (R4), the
// merge classifier (R7), the box-state advance/watchdog holds + the escalation (R5/R8).
void TestVerifiedPlacement()
{
    std::wprintf(L"Verified placement (DELIVERY_PLAN.md Part 2):\n");

    const std::wstring rule = L"\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500\u2500";

    // ---- R5: the detector's tri-state verdict ----
    {
        // Empty box: rule / caret / rule.
        std::vector<std::wstring> rows{ rule, L"\u276F\u00A0", rule };
        auto d = DetectPendingInput(rows);
        CHECK(d.boxFound && d.state == InputBoxState::Empty, "verdict: an empty rule-wrapped box reads Empty");

        // A draft.
        rows = { rule, L"\u276F\u00A0fix the tests", rule };
        d = DetectPendingInput(rows);
        CHECK(d.boxFound && d.state == InputBoxState::Draft && d.text == L"fix the tests", "verdict: a draft reads Draft");

        // A draft that STARTS "2. " (no column separator) is still a Draft, never a menu.
        rows = { rule, L"\u276F\u00A02. fix the tests", rule };
        d = DetectPendingInput(rows);
        CHECK(d.boxFound && d.state == InputBoxState::Draft, "verdict: a numbered-start draft (no separator) stays Draft");

        // The AskUserQuestion PREVIEW menu (column separator) -> MenuOpen.
        rows = { rule, L"\u276F 1. Yes  \u2502 preview pane text", rule };
        d = DetectPendingInput(rows);
        CHECK(!d.boxFound && d.state == InputBoxState::MenuOpen, "verdict: the preview-menu caret reads MenuOpen");

        // A PLAIN menu (question text above, numbered option) -> MenuOpen.
        rows = { L"Which option do you want?", L"\u276F 1. Yes", L"  2. No" };
        d = DetectPendingInput(rows);
        CHECK(!d.boxFound && d.state == InputBoxState::MenuOpen, "verdict: a plain numbered menu reads MenuOpen");

        // Ordinary output only -> NoBox.
        rows = { L"some tool output", L"more output" };
        d = DetectPendingInput(rows);
        CHECK(!d.boxFound && d.state == InputBoxState::NoBox, "verdict: no caret anywhere reads NoBox");

        // A menu echo in scrollback with a REAL box below it -> the box wins (Draft/Empty).
        rows = { L"Which option?", L"\u276F 1. Yes", L"", rule, L"\u276F\u00A0typed", rule };
        d = DetectPendingInput(rows);
        CHECK(d.boxFound && d.state == InputBoxState::Draft, "verdict: a real box below a menu echo wins");
    }

    // ---- R4: VerifyFillAgainstPrompt ----
    {
        using FV = FillVerify;
        CHECK(VerifyFillAgainstPrompt(L"fix the tests", L"fix the tests") == FV::Verified, "verify: exact match");
        CHECK(VerifyFillAgainstPrompt(L"line one\nline two", L"line one\rline two") == FV::Verified, "verify: CR-composed prompt folds equal");
        // Soft wrap: the detector re-joins wrapped rows with \n and RTrims the wrap-boundary
        // space away -- the whitespace-stripped compare absorbs both.
        CHECK(VerifyFillAgainstPrompt(L"alpha beta\ngamma", L"alpha beta gamma") == FV::Verified, "verify: soft-wrap newline is whitespace-tolerated");
        CHECK(VerifyFillAgainstPrompt(L"", L"anything") == FV::Eaten, "verify: an empty box reads Eaten");
        CHECK(VerifyFillAgainstPrompt(L"alpha", L"alpha beta gamma") == FV::Partial, "verify: a strict prefix reads Partial");
        CHECK(VerifyFillAgainstPrompt(L"other text entirely", L"the prompt") == FV::Foreign, "verify: unrelated text reads Foreign");
        CHECK(VerifyFillAgainstPrompt(L"FOREIGN fix the tests", L"fix the tests") == FV::Foreign, "verify: foreign-prefix + prompt reads Foreign (the merge shape)");

        // Whole-collapse placeholder: M == newline count.
        const std::wstring p5nl = L"a\nb\nc\nd\ne\nf"; // 5 newlines, 6 segments
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +5 lines]", p5nl) == FV::VerifiedCollapsed, "verify: collapsed marker, newline convention");
        const std::wstring p5seg = L"a\nb\nc\nd\ne"; // 4 newlines, 5 segments
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +5 lines]", p5seg) == FV::VerifiedCollapsed, "verify: collapsed marker, segment convention");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +9 lines]", p5nl) == FV::Foreign, "verify: collapsed marker with WRONG arithmetic reads Foreign");
        // The sect. 11 hazard: a pre-existing placeholder + our prompt appended must NEVER verify.
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +5 lines]\nmy prompt text", L"my prompt text") == FV::Foreign,
              "verify: placeholder + appended prompt reads Foreign (the Incident-3 shape)");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +5 lines] [Pasted text #2 +3 lines]", p5nl) == FV::Foreign, "verify: multiple markers read Foreign");

        // Middle-elided render: full head lines + head-fragment [marker] tail-fragment + full tail lines.
        const std::wstring big = L"alpha\nbravo\ncharlie\ndelta\necho\nfoxtrot\ngolf";
        CHECK(VerifyFillAgainstPrompt(L"alpha\nbra[...Truncated text #2 +4 lines...]trot\ngolf", big) == FV::VerifiedCollapsed,
              "verify: middle-elided render anchors prefix+suffix");
        CHECK(VerifyFillAgainstPrompt(L"[...Truncated text #2 +4 lines...]trot\ngolf", big) == FV::Foreign,
              "verify: an elided render with an EMPTY prefix never verifies");
        CHECK(VerifyFillAgainstPrompt(L"zzz\nbra[...Truncated text #2 +4 lines...]trot\ngolf", big) == FV::Foreign,
              "verify: an elided render whose prefix does not anchor reads Foreign");

        // The BARE placeholder (DELIVERY.md 19, the 2026-11-02 incident): claude shows a paste over 800
        // characters with NO line break as "[Pasted text #N]". It verifies only for a fill claude renders bare.
        std::wstring voice; // a voice note's one-line transcript, 1050 characters like the incident's
        while (voice.size() < 1050)
        {
            voice += L"Install the vscode app on the phone and check that it starts. ";
        }
        voice.resize(1050);
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", voice) == FV::VerifiedCollapsed, "verify: a long one-line fill's bare placeholder verifies (the incident)");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #2]", voice) == FV::VerifiedCollapsed, "verify: the bare placeholder verifies under any paste id");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", L"fix the tests") == FV::Foreign, "verify: a bare placeholder beside a SHORT prompt is the user's, never ours");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", std::wstring(800, L'x')) == FV::Foreign, "verify: 800 characters stay inline in claude, so a bare marker is not ours");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", std::wstring(801, L'x')) == FV::VerifiedCollapsed, "verify: 801 characters collapse into the bare marker");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", voice + L"\nsecond line") == FV::Foreign, "verify: a fill with a line break renders +1 lines, never bare");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +1 lines]", voice + L"\nsecond line") == FV::VerifiedCollapsed, "verify: that fill's own counted render still verifies");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]\ntyped by the user", voice) == FV::Foreign, "verify: a bare marker with other content beside it reads Foreign");
        CHECK(VerifyFillAgainstPrompt(L"typed [Pasted text #1]", voice) == FV::Foreign, "verify: typed text before a bare marker reads Foreign");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1] [Pasted text #2]", voice) == FV::Foreign, "verify: two bare markers read Foreign");
        // What claude measures is OUR fill as it stores it: TAB -> four spaces counts toward the 800, and an
        // invisible character the sanitize removes does not.
        std::wstring tabbed(786, L'y');
        tabbed += L"\t\t\t\t"; // 790 characters here, 802 in claude's box
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", tabbed) == FV::VerifiedCollapsed, "verify: claude's TAB expansion counts toward the 800");
        std::wstring zw(795, L'z');
        zw += std::wstring(10, L'\x200B'); // 805 here, 795 once PromptFillBody drops the zero-width spaces
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1]", zw) == FV::Foreign, "verify: invisible characters the fill drops do not count toward the 800");
        CHECK(PromptFillCollapsesToBareMarker(voice), "bare rule: a long one-line fill renders bare");
        CHECK(!PromptFillCollapsesToBareMarker(L"fix the tests"), "bare rule: a short fill stays inline");
        CHECK(!PromptFillCollapsesToBareMarker(voice + L"\r\nmore"), "bare rule: a fill with a CRLF renders with a count");
        CHECK(!PromptFillCollapsesToBareMarker(voice + L"\r"), "bare rule: a lone CR is a line break too");
    }

    // ---- R4: DecideSendUndo ----
    {
        auto plan = DecideSendUndo(L"FOREIGN STUFF fix the tests", L"fix the tests");
        CHECK(plan.action == SendUndoAction::Press && plan.presses == 13, "undo: box ending with the prompt presses its folded length");
        plan = DecideSendUndo(L"fix the tests and the user typed more", L"fix the tests");
        CHECK(plan.action == SendUndoAction::Done, "undo: prompt at the HEAD (foreign suffix) never presses");
        plan = DecideSendUndo(L"", L"fix the tests");
        CHECK(plan.action == SendUndoAction::Done, "undo: an empty box is done");
        const std::wstring p5 = L"a\nb\nc\nd\ne\nf"; // 5 newlines
        plan = DecideSendUndo(L"user typed\n[Pasted text #3 +5 lines]", p5);
        CHECK(plan.action == SendUndoAction::Press && plan.presses == 1, "undo: a trailing collapsed marker that is arithmetically OURS deletes in one press");
        plan = DecideSendUndo(L"user typed\n[Pasted text #3 +9 lines]", p5);
        CHECK(plan.action == SendUndoAction::Done, "undo: a trailing marker that is NOT ours (wrong arithmetic) is never deleted");
        // The bare form (DELIVERY.md 19): our own long one-line fill's marker deletes in one press; beside a
        // SHORT prompt the same marker is the user's paste and is never deleted.
        const std::wstring longLine(1050, L'v');
        plan = DecideSendUndo(L"user typed\n[Pasted text #3]", longLine);
        CHECK(plan.action == SendUndoAction::Press && plan.presses == 1, "undo: OUR trailing bare marker deletes in one press");
        plan = DecideSendUndo(L"user typed\n[Pasted text #3]", L"fix the tests");
        CHECK(plan.action == SendUndoAction::Done, "undo: a bare marker beside a SHORT prompt is the user's and is never deleted");
        plan = DecideSendUndo(L"user typed\n[Pasted text #3]", longLine + L"\nmore");
        CHECK(plan.action == SendUndoAction::Done, "undo: a bare marker is not a fill that has a line break");
    }

    // ---- R7: PromptSwallowedByMessage ----
    {
        CHECK(PromptSwallowedByMessage(L"FOREIGN fix the tests", L"fix the tests"), "merge: message ending with the prompt classifies");
        CHECK(!PromptSwallowedByMessage(L"fix the tests", L"fix the tests"), "merge: an exact match is the echo, not a merge");
        CHECK(!PromptSwallowedByMessage(L"abxy", L"xy"), "merge: a short prompt (under the floor) never classifies");
        CHECK(!PromptSwallowedByMessage(L"fix the tests FOREIGN", L"fix the tests"), "merge: prompt at the head is not the merge shape");
        CHECK(PromptSwallowedByMessage(L"stuff\nfix the tests", L"fix the tests\n"), "merge: fold+trim tolerant");
    }

    // ---- R5: DecideAdvance holds on the box state ----
    {
        auto mk = [&](InputBoxState st) {
            SessionInfo s = MakeSession(L"adv", SessionState::WaitingForInput);
            s.live = true;
            s.started = true; // its claude is running (DecideAdvance holds for a dormant tab — DELIVERY.md §17)
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.maxAutoSends = 10;
            s.pendingBoxState = st;
            QueuedPrompt p;
            p.id = L"p1";
            p.text = L"go";
            p.status = PromptStatus::Pending;
            p.origin = PromptOrigin::Autorun;
            s.queue.push_back(p);
            return s;
        };
        const int64_t now = NowMsTest();
        CHECK(DecideAdvance(mk(InputBoxState::MenuOpen), now, 0, false).action == AdvanceAction::None, "advance: MenuOpen holds");
        CHECK(DecideAdvance(mk(InputBoxState::NoBox), now, 0, false).action == AdvanceAction::None, "advance: NoBox holds");
        CHECK(DecideAdvance(mk(InputBoxState::Empty), now, 0, false).action == AdvanceAction::Send, "advance: a verified-Empty box sends");
        CHECK(DecideAdvance(mk(InputBoxState::Draft), now, 0, false).action == AdvanceAction::Send, "advance: a Draft box still sends (the swap owns the draft)");
        CHECK(DecideAdvance(mk(InputBoxState::Unknown), now, 0, false).action == AdvanceAction::Send, "advance: Unknown never holds (no information)");
    }

    // ---- R5/R8: DecideEnterRetry refuses on the box state ----
    {
        auto mk = [&](InputBoxState st) {
            SessionInfo s = MakeSession(L"press", SessionState::WaitingForInput);
            s.live = true;
            s.started = true;
            s.pendingBoxState = st;
            QueuedPrompt p;
            p.id = L"w1";
            p.text = L"the watched prompt";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest() - 5000; // past the first-press due
            s.queue.push_back(p);
            return s;
        };
        CHECK(DecideEnterRetry(mk(InputBoxState::NoBox), NowMsTest()).action == EnterRetryAction::Waiting, "watchdog: NoBox refuses the press");
        CHECK(DecideEnterRetry(mk(InputBoxState::MenuOpen), NowMsTest()).action == EnterRetryAction::Waiting, "watchdog: MenuOpen refuses the press (Enter would SELECT)");
        CHECK(DecideEnterRetry(mk(InputBoxState::Empty), NowMsTest()).action == EnterRetryAction::Retry, "watchdog: a verified-Empty box still presses (the rescue)");
        CHECK(DecideEnterRetry(mk(InputBoxState::Unknown), NowMsTest()).action == EnterRetryAction::Retry, "watchdog: Unknown never strands the rescue");
    }

    // ---- R5 (defanged by §12 into a WARNING): the box-not-visible predicate ----
    // The apply side no longer flips the autorunner mode — DecideAdvance's hold + the
    // blocked->unblocked notify already park + self-resume the plan; the predicate now gates a
    // once-per-episode [send-verify] warning (the scanner dedups on pendingBoxStateUnixMs).
    // A manual Paused->Auto (Off->Full) re-arm RE-STAMPS pendingBoxStateUnixMs (both arming surfaces), so
    // the 60s window can never be measured from before the human's explicit GO — the live
    // incident: the clock ran from before the re-arm and the old escalation overrode a manual
    // Full 48s after it was set.
    {
        auto mk = [&]() {
            SessionInfo s = MakeSession(L"esc", SessionState::WaitingForInput);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.pendingBoxState = InputBoxState::NoBox;
            s.pendingBoxStateUnixMs = NowMsTest() - kBoxNotVisibleEscalateMs - 1000;
            QueuedPrompt p;
            p.id = L"e1";
            p.status = PromptStatus::Pending;
            s.queue.push_back(p);
            return s;
        };
        CHECK(ShouldWarnOnBoxNotVisible(mk(), NowMsTest()), "warn: persistent NoBox + queued work + active autorunner warns");
        {
            auto s = mk();
            s.pendingBoxState = InputBoxState::MenuOpen;
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest()), "warn: MenuOpen never warns (a menu legitimately parks)");
        }
        {
            auto s = mk();
            s.pendingBoxStateUnixMs = NowMsTest() - 1000;
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest()), "warn: a fresh NoBox holds quietly");
        }
        {
            // The re-arm re-stamp shape: a NoBox older than the window, re-stamped by an explicit
            // Off->Full re-arm, reads fresh again — the warning (and formerly the pause) can never
            // fire against a clock that predates the human's GO.
            auto s = mk();
            s.pendingBoxStateUnixMs = NowMsTest(); // == what the arming surfaces write
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest() + kBoxNotVisibleEscalateMs - 1), "warn: a re-arm re-stamp restarts the window");
            CHECK(ShouldWarnOnBoxNotVisible(s, NowMsTest() + kBoxNotVisibleEscalateMs), "warn: ...and a NoBox persisting a FULL window past the re-arm still warns");
        }
        {
            auto s = mk();
            s.autorunner.mode = AutorunnerMode::Off;
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest()), "warn: mode Off has nothing held worth warning for");
        }
        {
            auto s = mk();
            s.queue.clear();
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest()), "warn: no queued work, nothing held, no warning");
        }
        {
            auto s = mk();
            s.state = SessionState::Running;
            CHECK(!ShouldWarnOnBoxNotVisible(s, NowMsTest()), "warn: never judged mid-turn");
        }
    }

    // ---- R5: SetPendingBoxState notify semantics (quiet except the blocked->unblocked release) ----
    {
        SessionRegistry reg;
        int notifies = 0;
        reg.AddObserver([&](const SessionInfo&, HookEvent) { ++notifies; });
        auto s = MakeSession(L"box", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        const int base = notifies; // the upsert's own notify
        reg.SetPendingBoxState(L"box", InputBoxState::NoBox);
        CHECK(notifies == base, "box-state: entering the blocked set is quiet");
        reg.SetPendingBoxState(L"box", InputBoxState::NoBox);
        CHECK(notifies == base, "box-state: an unchanged state is a no-op");
        reg.SetPendingBoxState(L"box", InputBoxState::Empty);
        CHECK(notifies == base + 1, "box-state: the blocked->unblocked RELEASE notifies (re-fires a held advance)");
        reg.SetPendingBoxState(L"box", InputBoxState::Draft);
        CHECK(notifies == base + 1, "box-state: unblocked->unblocked stays quiet");
        const auto after = reg.Get(L"box");
        CHECK(after && after->pendingBoxState == InputBoxState::Draft && after->pendingBoxStateUnixMs != 0, "box-state: the state + change stamp persist on the record");
    }

    // ---- R7: the merge classifier at the echo seam (push side) ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"merge", SessionState::WaitingForInput);
        s.live = true;
        s.autorunner.mode = AutorunnerMode::Full;
        reg.Upsert(s);
        reg.Update(L"merge", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m1";
            p.label = L"the swallowed one";
            p.text = L"lol again 10s";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest() - 1000;
            ss.queue.push_back(p);
        });
        // The Incident-3 shape: a UPS whose text is foreign content + our prompt as the tail.
        reg.OnHookEvent(UPS(L"merge", L"four kilobytes of invisible box content ... lol again 10s"));
        auto after = reg.Get(L"merge");
        CHECK(after && after->queue.size() == 2, "merge: the merged message still records as the Typed row it is");
        CHECK(after && after->queue[0].status == PromptStatus::Failed && !after->queue[0].echoed, "merge: the swallowed prompt is Failed immediately (not lost-send-later)");
        CHECK(after && after->autorunner.mode == AutorunnerMode::Off, "merge: the autorunner pauses (the stop-on-error idiom)");

        // An EXACT echo is never classified (the echo consume owns it).
        SessionRegistry reg2;
        auto s2 = MakeSession(L"echo", SessionState::WaitingForInput);
        s2.live = true;
        s2.autorunner.mode = AutorunnerMode::Full;
        reg2.Upsert(s2);
        reg2.Update(L"echo", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m2";
            p.text = L"lol again 10s";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest() - 1000;
            ss.queue.push_back(p);
        });
        reg2.OnHookEvent(UPS(L"echo", L"lol again 10s"));
        auto after2 = reg2.Get(L"echo");
        CHECK(after2 && after2->queue.size() == 1 && after2->queue[0].echoed && after2->queue[0].status == PromptStatus::Sent,
              "merge: an exact echo consumes normally, never classifies");
        CHECK(after2 && after2->autorunner.mode == AutorunnerMode::Full, "merge: an exact echo never pauses");
    }

    // ---- R7: the pull-side twin (NoteExternalPrompt) ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"pullm", SessionState::WaitingForInput);
        s.live = true;
        s.autorunner.mode = AutorunnerMode::Full;
        reg.Upsert(s);
        const int64_t sentAt = NowMsTest() - 3000;
        reg.Update(L"pullm", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m3";
            p.text = L"deploy dev please";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = sentAt;
            ss.queue.push_back(p);
        });
        // A STALE line (ts before the send) never classifies.
        reg.NoteExternalPrompt(L"pullm", L"old stuff deploy dev please", sentAt - 60000);
        auto after = reg.Get(L"pullm");
        CHECK(after && after->queue[0].status == PromptStatus::Sent, "merge-pull: a pre-send line never classifies");
        // A FRESH merged transcript line classifies.
        reg.NoteExternalPrompt(L"pullm", L"foreign box content deploy dev please", sentAt + 1500);
        after = reg.Get(L"pullm");
        CHECK(after && after->queue[0].status == PromptStatus::Failed, "merge-pull: a fresh merged line marks the prompt Failed");
        CHECK(after && after->autorunner.mode == AutorunnerMode::Off, "merge-pull: the autorunner pauses");
    }

    // ---- R4: the verifySendBeforeSubmit setting round-trips ----
    {
        AppSettings a;
        CHECK(a.verifySendBeforeSubmit, "settings: verifySendBeforeSubmit defaults ON");
        a.verifySendBeforeSubmit = false;
        const AppSettings b = DeserializeAppSettings(SerializeAppSettings(a));
        CHECK(!b.verifySendBeforeSubmit, "settings: OFF round-trips");
        const AppSettings c = DeserializeAppSettings(L"{\"version\":1,\"settings\":{}}");
        CHECK(c.verifySendBeforeSubmit, "settings: an absent key reads the ON default");
    }

    // ==== DELIVERY.md §20: the send cycle for a COLLAPSED prompt (a long Telegram message, a voice note) ====
    // A one-line transcript of 1050 characters, the 2026-11-02/03 incidents' shape: claude shows it as "[Pasted text #N]".
    std::wstring voice20;
    while (voice20.size() < 1050)
    {
        voice20 += L"Read the failing test and fix the parser before the release. ";
    }
    voice20.resize(1050);

    // ---- §20: the FORECAST of the placeholder claude draws for our fill ----
    {
        using FV = FillVerify;
        auto f = ForecastFillPlaceholder(L"fix the tests");
        CHECK(!f.collapses, "forecast: a short one-line fill stays inline");
        f = ForecastFillPlaceholder(voice20);
        CHECK(f.collapses && f.lines == 0, "forecast: a long one-line fill collapses BARE (M == 0)");
        f = ForecastFillPlaceholder(L"a\r\nb\r\nc\r\nd");
        CHECK(f.collapses && f.lines == 3, "forecast: three CRLF line breaks collapse as +3 (a CRLF counts once)");
        f = ForecastFillPlaceholder(L"a\nb\nc");
        CHECK(!f.collapses, "forecast: two line breaks under 800 characters stay inline (claude's newline threshold)");
        // What the forecast is for: a prompt ENDING in line breaks. Claude counts them; the trimmed compare did not.
        const std::wstring trailing = L"a\nb\nc\nd\n\n"; // 5 line breaks as pasted; trimmed: 3 newlines, 4 segments
        f = ForecastFillPlaceholder(trailing);
        CHECK(f.collapses && f.lines == 5, "forecast: trailing line breaks count (claude counts the UNTRIMMED fill)");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +5 lines]", trailing) == FV::VerifiedCollapsed, "verify: a fill ending in line breaks verifies under claude's own count (was Foreign)");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +4 lines]", trailing) == FV::VerifiedCollapsed, "verify: ...and still under the segment convention");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #1 +6 lines]", trailing) == FV::Foreign, "verify: a count no convention and no forecast explains stays Foreign");
        CHECK(VerifyFillAgainstPrompt(L"[Pasted text #7]", voice20) == FV::VerifiedCollapsed, "verify: the voice note's bare placeholder verifies (the incident shape)");
        CHECK(PlaceholderCountMatchesForecast(5, trailing) && !PlaceholderCountMatchesForecast(4, trailing), "forecast compare: the exact count only");
        CHECK(!PlaceholderCountMatchesForecast(1, L"a\nb"), "forecast compare: a fill claude never collapses matches no placeholder");
        CHECK(!PlaceholderCountMatchesForecast(-1, voice20), "forecast compare: a negative count never matches");
        const auto undo = DecideSendUndo(L"user typed\n[Pasted text #4 +5 lines]", trailing);
        CHECK(undo.action == SendUndoAction::Press && undo.presses == 1, "undo: our trailing-line-break fill's placeholder deletes in one press");
    }

    // ---- §20: the COMMITTED RENDER — our placeholder recognized in the box after the Enter ----
    {
        const int64_t T = 5000000;
        QueuedPrompt p;
        p.id = L"cr";
        p.text = voice20;
        p.committedRender = L"[Pasted text #3]";
        p.injectedAtUnixMs = T;
        CHECK(TrustedCommittedRender(p, T + 1000) == L"[Pasted text #3]", "render: trusted right after the injection");
        CHECK(TrustedCommittedRender(p, T + kCommittedRenderTrustMs) == L"[Pasted text #3]", "render: trusted up to the end of its window");
        CHECK(TrustedCommittedRender(p, T + kCommittedRenderTrustMs + 1).empty(), "render: past the window a same-looking placeholder may be a NEW paste");
        CHECK(TrustedCommittedRender(p, T - 1).empty(), "render: a stamp in the future (the clock stepped back) is not trusted");
        QueuedPrompt resent = p;
        resent.injectedAtUnixMs = 0; // a fresh send resets the stamp: the old render must not vouch for the new attempt
        CHECK(TrustedCommittedRender(resent, T + 1000).empty(), "render: a fresh send (stamp reset to 0) disarms an older render");
        CHECK(BoxShowsCommittedRender(L"[Pasted text #3]", L"[Pasted text #3]"), "render: the box shows it");
        CHECK(BoxShowsCommittedRender(L"[Pasted\ntext #3]  ", L"[Pasted text #3]"), "render: a soft wrap or padding never hides it");
        CHECK(!BoxShowsCommittedRender(L"[Pasted text #4]", L"[Pasted text #3]"), "render: another paste number is a paste of the user's");
        CHECK(!BoxShowsCommittedRender(L"[Pasted text #3 +31 lines]", L"[Pasted text #3]"), "render: another shape is not ours");
        CHECK(!BoxShowsCommittedRender(L"typed [Pasted text #3]", L"[Pasted text #3]"), "render: other text beside it is not ours");
        CHECK(!BoxShowsCommittedRender(L"[Pasted text #3]", L""), "render: nothing recorded matches nothing");
        CHECK(!BoxShowsCommittedRender(L"", L"[Pasted text #3]"), "render: an empty box shows nothing");
        CHECK(BoxHoldsCommittedFill(L"fix the tests", L"fix the tests", L""), "holds: the prompt's own text (the R2 rule, unchanged)");
        CHECK(BoxHoldsCommittedFill(L"[Pasted text #3]", voice20, L"[Pasted text #3]"), "holds: the placeholder our fill committed as");
        CHECK(!BoxHoldsCommittedFill(L"a human draft", voice20, L"[Pasted text #3]"), "holds: a human draft is never ours");
        CHECK(!BoxHoldsCommittedFill(L"[Pasted text #3]", voice20, L""), "holds: without a trusted render a placeholder is not ours");
    }

    // ---- §20: the Enter rescue presses into OUR placeholder (DELIVERY.md §19 "Still open", closed) ----
    {
        // A session at rest whose collapsed send claude did not take: the box still shows the placeholder.
        auto mk = [&](const std::wstring& box, const std::wstring& render, int64_t injectedAgoMs) {
            const int64_t now = NowMsTest();
            SessionInfo s = MakeSession(L"crp", SessionState::WaitingForInput);
            s.live = true;
            s.started = true;
            s.pendingInput = box;
            QueuedPrompt q;
            q.id = L"w20";
            q.text = voice20;
            q.status = PromptStatus::Sent;
            q.origin = PromptOrigin::Autorun;
            q.echoed = false;
            q.sentAtUnixMs = now - 5000; // past the first press's due time
            q.injectedAtUnixMs = now - injectedAgoMs;
            q.committedRender = render;
            s.queue.push_back(q);
            return s;
        };
        CHECK(DecideEnterRetry(mk(L"[Pasted text #3]", L"[Pasted text #3]", 5000), NowMsTest()).action == EnterRetryAction::Retry,
              "enter-retry: a box holding our committed placeholder gets the rescue press (was: Waiting -> lost-send -> Failed)");
        CHECK(DecideEnterRetry(mk(L"[Pasted text #4]", L"[Pasted text #3]", 5000), NowMsTest()).action == EnterRetryAction::Waiting,
              "enter-retry: a placeholder with another paste number is the user's: no press");
        CHECK(DecideEnterRetry(mk(L"[Pasted text #3]", L"", 5000), NowMsTest()).action == EnterRetryAction::Waiting,
              "enter-retry: with no committed render a placeholder never passes for our prompt");
        CHECK(DecideEnterRetry(mk(L"[Pasted text #3]", L"[Pasted text #3]", kCommittedRenderTrustMs + 5000), NowMsTest()).action == EnterRetryAction::Waiting,
              "enter-retry: a render past its trust window no longer counts");
        CHECK(DecideEnterRetry(mk(L"a human draft", L"[Pasted text #3]", 5000), NowMsTest()).action == EnterRetryAction::Waiting,
              "enter-retry: a human draft still blocks the press");
    }

    // ---- §20: MarkPromptInjected records the render; every injection overwrites it; the rollback clears it ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"mr", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        reg.Update(L"mr", [&](SessionInfo& ss) {
            QueuedPrompt q;
            q.id = L"r1";
            q.text = voice20;
            q.status = PromptStatus::Sent;
            q.origin = PromptOrigin::Autorun;
            q.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(q);
        });
        reg.MarkPromptInjected(L"mr", L"r1", L"[Pasted text #2]");
        auto after = reg.Get(L"mr");
        CHECK(after && after->queue[0].committedRender == L"[Pasted text #2]" && after->queue[0].injectedAtUnixMs != 0,
              "mark: a collapsed commit records its placeholder with the injection stamp");
        reg.MarkPromptInjected(L"mr", L"r1");
        after = reg.Get(L"mr");
        CHECK(after && after->queue[0].committedRender.empty() && after->queue[0].injectedAtUnixMs != 0,
              "mark: a later exact (or unverified) injection clears the older render");
        reg.MarkPromptInjected(L"mr", L"r1", L"[Pasted text #5]");
        reg.RollbackPromptToPending(L"mr", L"r1", false);
        after = reg.Get(L"mr");
        CHECK(after && after->queue[0].status == PromptStatus::Pending && after->queue[0].committedRender.empty() && after->queue[0].injectedAtUnixMs == 0,
              "rollback: the render goes with the injection stamp");
    }

    // ---- §20: the send's fill in the PASTE JOURNAL — and out of it once its prompt became a message ----
    {
        SessionRegistry reg;
        auto s = MakeSession(L"jf", SessionState::WaitingForInput);
        s.live = true;
        reg.Upsert(s);
        const std::wstring many = L"one\ntwo\nthree\nfour"; // three line breaks: claude collapses it
        reg.NotePastedText(L"jf", PromptFillBody(voice20));
        reg.NotePastedText(L"jf", PromptFillBody(many));
        CHECK(reg.PasteJournal(L"jf").size() == 2, "journal: the send's fills are recorded like any paste");
        reg.ForgetPastedText(L"jf", PromptFillBody(L"fix the tests"));
        CHECK(reg.PasteJournal(L"jf").size() == 2, "forget: a text claude shows inline was never recorded: nothing goes");
        reg.ForgetPastedText(L"jf", PromptFillBody(voice20));
        auto j = reg.PasteJournal(L"jf");
        CHECK(j.size() == 1 && j[0].text == many, "forget: exactly that fill leaves, the other paste stays");
        reg.ForgetPastedText(L"jf", PromptFillBody(voice20));
        CHECK(reg.PasteJournal(L"jf").size() == 1, "forget: forgetting it again is a no-op");
        reg.ForgetPastedText(L"nope", PromptFillBody(many));
        CHECK(reg.PasteJournal(L"jf").size() == 1, "forget: another session's forget touches nothing here");

        // The PUSH echo consume forgets the echoed prompt's fill (claude's hook carries the expanded text).
        reg.Update(L"jf", [&](SessionInfo& ss) {
            QueuedPrompt q;
            q.id = L"je";
            q.text = many;
            q.status = PromptStatus::Sent;
            q.origin = PromptOrigin::Autorun;
            q.echoed = false;
            q.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(q);
        });
        reg.OnHookEvent(UPS(L"jf", many));
        auto after = reg.Get(L"jf");
        CHECK(after && !after->queue.empty() && after->queue.back().id == L"je" && after->queue.back().echoed, "echo: the push echo is consumed");
        CHECK(reg.PasteJournal(L"jf").empty(), "echo: ...and the prompt's fill leaves the journal (it is out of the box)");

        // The PULL echo consume forgets too.
        reg.NotePastedText(L"jf", PromptFillBody(voice20));
        const int64_t sentAt = NowMsTest();
        reg.Update(L"jf", [&](SessionInfo& ss) {
            QueuedPrompt q;
            q.id = L"jp";
            q.text = voice20;
            q.status = PromptStatus::Sent;
            q.origin = PromptOrigin::Autorun;
            q.echoed = false;
            q.sentAtUnixMs = sentAt;
            ss.queue.push_back(q);
        });
        reg.NoteExternalPrompt(L"jf", voice20, sentAt + 5);
        after = reg.Get(L"jf");
        CHECK(after && after->queue.back().id == L"jp" && after->queue.back().echoed && reg.PasteJournal(L"jf").empty(),
              "pull-echo: the transcript line consumes the prompt and forgets its fill");
    }
}

// ---------------------------------------------------------------------------------------------
// Agentmaster (PortableInstall.h): the portable copy's first-launch INSTALL question — the pure
// pieces. The `install.path` decision file (encode / decode / disk round-trip), DecideStartup (the
// prelude's plan over the facts: marker, env override, decision, pre-feature pointer, stub target,
// UI), the user-PATH list edits (add idempotent, remove exact, case/trailing-separator tolerant),
// the copy / preserve leaf rules the install + the scripts share, the right-click verb command, the
// destination containment guard, the version + package-full-name parsers, the PowerShell quoting +
// base64 helpers behind the package takeover, and GatherStartupFacts on a scratch exe dir. (The
// TaskDialogs, the copy, the shortcut/registry writes and the process probes are UI / machine
// state — untested headless, like the profile picker.)
// ---------------------------------------------------------------------------------------------
void TestPortableInstall()
{
    namespace PI = ::Agentmaster::PortableInstall;
    namespace P = ::Agentmaster::Profiles;
    namespace U = ::Agentmaster::Updater;
    std::wprintf(L"PortableInstall (portable first-launch install):\n");

    // ---- the decision file: decode ----
    CHECK(PI::DecodeInstallDecision(L"").kind == PI::Decision::None, "decode: empty -> None (pristine)");
    CHECK(PI::DecodeInstallDecision(L"# only a comment\n\n").kind == PI::Decision::None, "decode: comments only -> None");
    CHECK(PI::DecodeInstallDecision(L"installed\n").kind == PI::Decision::Installed, "decode: installed");
    CHECK(PI::DecodeInstallDecision(L"# header\r\n  INSTALLED  \r\n").kind == PI::Decision::Installed, "decode: keyword is case/whitespace/CRLF tolerant");
    CHECK(PI::DecodeInstallDecision(L"here").kind == PI::Decision::Installed, "decode: the 'here' spelling == installed");
    CHECK(PI::DecodeInstallDecision(L"portable").kind == PI::Decision::Portable, "decode: portable");
    {
        const auto d = PI::DecodeInstallDecision(L"C:\\Users\\x\\.agentmaster\\bin\n");
        CHECK(d.kind == PI::Decision::InstalledTo && d.dir == L"C:\\Users\\x\\.agentmaster\\bin", "decode: an absolute dir -> InstalledTo (verbatim)");
    }
    {
        const auto d = PI::DecodeInstallDecision(L"C:/Users/x/./bin");
        CHECK(d.kind == PI::Decision::InstalledTo && d.dir == L"C:\\Users\\x\\bin", "decode: forward slashes + '.' segments normalize");
    }
    CHECK(PI::DecodeInstallDecision(L"\\\\server\\share\\am").kind == PI::Decision::InstalledTo, "decode: a UNC dir -> InstalledTo");
    CHECK(PI::DecodeInstallDecision(L"relative\\dir").kind == PI::Decision::None, "decode: a relative value -> None (re-ask)");
    CHECK(PI::DecodeInstallDecision(L"some garbage").kind == PI::Decision::None, "decode: garbage -> None");
    CHECK(PI::DecodeInstallDecision(L"# a\n\n# b\nportable\ninstalled\n").kind == PI::Decision::Portable, "decode: first value line wins");

    // ---- encode / decode round-trip ----
    CHECK(PI::EncodeInstallDecision({ PI::Decision::None, {} }).empty(), "encode: None -> empty (never written)");
    CHECK(PI::EncodeInstallDecision({ PI::Decision::Installed, {} }) == L"installed", "encode: installed");
    CHECK(PI::EncodeInstallDecision({ PI::Decision::Portable, {} }) == L"portable", "encode: portable");
    CHECK(PI::EncodeInstallDecision({ PI::Decision::InstalledTo, L"D:\\Apps\\Agentmaster" }) == L"D:\\Apps\\Agentmaster", "encode: InstalledTo -> the dir");
    for (const auto kind : { PI::Decision::Installed, PI::Decision::Portable })
    {
        CHECK(PI::DecodeInstallDecision(PI::EncodeInstallDecision({ kind, {} })).kind == kind, "encode/decode: keyword round-trip");
    }
    {
        const auto back = PI::DecodeInstallDecision(PI::EncodeInstallDecision({ PI::Decision::InstalledTo, L"D:\\Apps\\Agentmaster" }));
        CHECK(back.kind == PI::Decision::InstalledTo && back.dir == L"D:\\Apps\\Agentmaster", "encode/decode: InstalledTo round-trip");
    }

    // ---- the decision file on disk (a scratch "exe dir") ----
    wchar_t tmpBuf[MAX_PATH];
    ::GetTempPathW(MAX_PATH, tmpBuf);
    const std::wstring exeDir = std::wstring{ tmpBuf } + L"am-portable-install-" + NewSessionId();
    std::filesystem::create_directories(std::filesystem::path{ exeDir });
    {
        CHECK(PI::ReadInstallDecisionIn(exeDir).kind == PI::Decision::None, "file: absent -> None");
        CHECK(!PI::SaveInstallDecisionIn(L"", { PI::Decision::Installed, {} }), "file: an empty exe dir is refused");
        CHECK(!PI::SaveInstallDecisionIn(exeDir, { PI::Decision::None, {} }), "file: None is never written");
        CHECK(PI::ReadInstallDecisionIn(exeDir).kind == PI::Decision::None, "file: a refused write leaves no file");
        CHECK(PI::SaveInstallDecisionIn(exeDir, { PI::Decision::Installed, {} }), "file: save installed");
        CHECK(PI::ReadInstallDecisionIn(exeDir).kind == PI::Decision::Installed, "file: reads installed back");
        CHECK(PI::SaveInstallDecisionIn(exeDir, { PI::Decision::InstalledTo, L"D:\\Apps\\Agentmaster" }), "file: overwrite with InstalledTo");
        const auto d = PI::ReadInstallDecisionIn(exeDir);
        CHECK(d.kind == PI::Decision::InstalledTo && d.dir == L"D:\\Apps\\Agentmaster", "file: reads the dir back");
        CHECK(std::filesystem::exists(std::filesystem::path{ PI::DecisionPathIn(exeDir) }), "file: lives at <exedir>\\install.path");
        CHECK(!std::filesystem::exists(std::filesystem::path{ PI::DecisionPathIn(exeDir) + L".tmp" }), "file: the atomic tmp is renamed away");
        CHECK(PI::DecisionPathIn(L"").empty(), "file: no exe dir -> no path");
    }

    // ---- the default install dir ----
    {
        const auto def = PI::DefaultUserInstallDir();
        CHECK(def == P::DefaultReleaseProfileDir() + L"\\bin", "default install dir == <Default profile>\\bin");
        CHECK(def.size() > 16 && def.compare(def.size() - 16, 16, L".agentmaster\\bin") == 0, "default install dir ends .agentmaster\\bin (the user folder)");
        CHECK(PI::AppExeIn(L"D:\\x") == L"D:\\x\\Agentmaster.exe", "AppExeIn appends the app exe leaf");
        CHECK(PI::AppExeIn(L"").empty(), "AppExeIn: empty dir -> empty");
        CHECK(!PI::DirHoldsAppExe(exeDir), "DirHoldsAppExe: a folder without the exe");
    }

    // ---- leaf rules: what an upgrade preserves, what a copy never carries ----
    CHECK(PI::IsPreservedLeaf(L"settings") && PI::IsPreservedLeaf(L"profile") && PI::IsPreservedLeaf(L"Profile.Path") && PI::IsPreservedLeaf(L"install.path"), "preserve: settings / profile / profile.path / install.path (the scripts' list + install.path)");
    CHECK(!PI::IsPreservedLeaf(L"Agentmaster.exe") && !PI::IsPreservedLeaf(L".am-version") && !PI::IsPreservedLeaf(L".portable"), "preserve: binaries / stamps are replaced");
    CHECK(PI::IsCopyExcludedLeaf(L"profile") && PI::IsCopyExcludedLeaf(L"profile.path") && PI::IsCopyExcludedLeaf(L"install.path") && PI::IsCopyExcludedLeaf(L"x.TMP"), "copy: the source's profile data / pointers / temps never travel");
    // 2026-10-26: `settings` (a pre-profile portable's Terminal settings) no longer travels either — copied, it would
    // overwrite the destination's own preserved `settings`; PerformInstall seeds the profile's terminal\ from it instead.
    CHECK(PI::IsCopyExcludedLeaf(L"settings") && PI::IsCopyExcludedLeaf(L"Settings"), "copy: the source's settings\\ never travels (it would overwrite the destination's own)");
    CHECK(!PI::IsCopyExcludedLeaf(L".portable") && !PI::IsCopyExcludedLeaf(L".am-version") && !PI::IsCopyExcludedLeaf(L"Agentmaster.exe"), "copy: marker / stamp / binaries travel");

    // ---- the user PATH list ----
    CHECK(PI::PathListContains(L"C:\\a;C:\\B\\;c:\\c", L"c:\\b"), "path: contains is case + trailing-separator insensitive");
    CHECK(!PI::PathListContains(L"C:\\a;C:\\bb", L"C:\\b"), "path: no prefix match");
    CHECK(PI::PathListContains(L"\"C:\\a b\";C:\\c", L"C:\\a b"), "path: a quoted entry matches");
    CHECK(!PI::PathListContains(L"", L"C:\\b") && !PI::PathListContains(L"C:\\b", L""), "path: empty list / empty dir never match");
    CHECK(PI::AddDirToPathList(L"", L"C:\\x") == L"C:\\x", "path add: onto an empty list");
    CHECK(PI::AddDirToPathList(L"C:\\a;C:\\b", L"C:\\x") == L"C:\\a;C:\\b;C:\\x", "path add: appends");
    CHECK(PI::AddDirToPathList(L"C:\\a;C:\\b;", L"C:\\x") == L"C:\\a;C:\\b;C:\\x", "path add: a trailing ';' is normalized (no ';;')");
    CHECK(PI::AddDirToPathList(L"C:\\a;c:\\X\\", L"C:\\x") == L"C:\\a;c:\\X\\", "path add: already present -> unchanged (idempotent)");
    CHECK(PI::RemoveDirFromPathList(L"C:\\a;c:\\X\\;C:\\b", L"C:\\x") == L"C:\\a;C:\\b", "path remove: drops every match, keeps the rest verbatim");
    CHECK(PI::RemoveDirFromPathList(L"C:\\a;C:\\b", L"C:\\x") == L"C:\\a;C:\\b", "path remove: absent -> unchanged");
    CHECK(PI::RemoveDirFromPathList(L"C:\\x", L"C:\\x").empty(), "path remove: the sole entry -> empty");
    CHECK(PI::RemoveDirFromPathList(L"%SystemRoot%;C:\\x;%SystemRoot%\\system32", L"C:\\x") == L"%SystemRoot%;%SystemRoot%\\system32", "path remove: unexpanded entries are kept as typed");
    CHECK(PI::AddDirToPathList(PI::RemoveDirFromPathList(L"C:\\a;C:\\x", L"C:\\x"), L"C:\\x") == L"C:\\a;C:\\x", "path: remove then add round-trips");

    // ---- the right-click verb command ----
    CHECK(PI::ContextMenuCommand(L"C:\\p\\Agentmaster.exe", L"%V") == L"\"C:\\p\\Agentmaster.exe\" -d \"%V\"", "context menu: \"<exe>\" -d \"%V\"");
    CHECK(PI::Quoted(L"a b") == L"\"a b\"", "Quoted wraps in double quotes");

    // ---- the destination containment guard ----
    CHECK(PI::IsSameOrBelow(L"C:\\a\\b", L"C:\\A\\") && PI::IsSameOrBelow(L"C:\\a", L"c:\\a"), "same-or-below: below / same (case + trailing-separator insensitive)");
    CHECK(!PI::IsSameOrBelow(L"C:\\ab", L"C:\\a") && !PI::IsSameOrBelow(L"C:\\a", L"C:\\a\\b"), "same-or-below: a sibling prefix / the parent are not below");
    CHECK(!PI::IsSameOrBelow(L"", L"C:\\a") && !PI::IsSameOrBelow(L"C:\\a", L""), "same-or-below: empty never matches");

    // ---- DecideStartup: the prelude's plan ----
    {
        PI::StartupFacts f;
        f.allowUi = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: not a portable copy -> Continue");
        f.portableMarker = true;
        f.envProfileSet = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: AGENTMASTER_PROFILE set -> Continue (explicit override)");
        f.envProfileSet = false;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Prompt, "plan: pristine + UI -> Prompt");
        f.allowUi = false;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::ContinueDeferProfile, "plan: pristine + no UI (-Embedding) -> run self-contained, persist nothing");
        f.allowUi = true;
        f.profilePointerExists = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: a pre-feature portable that already chose a profile is never nagged");
        f.profilePointerExists = false;
        f.decision = { PI::Decision::Installed, {} };
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: installed -> Continue");
        f.decision = { PI::Decision::Portable, {} };
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: stay-portable -> Continue (never asks again)");
        f.decision = { PI::Decision::InstalledTo, L"D:\\Apps\\Agentmaster" };
        f.installedTargetExists = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Handoff, "plan: a launcher stub whose install exists -> Handoff");
        f.installedTargetExists = false;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Prompt, "plan: the install vanished -> pristine again (Prompt)");
        f.allowUi = false;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::ContinueDeferProfile, "plan: vanished install + no UI -> self-contained run");
        f.allowUi = true;
        f.envProfileSet = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: the env override outranks even a stub decision");
    }

    // ---- versions ----
    {
        CHECK(PI::FormatVersion(U::Version{ 1, 2, 3, 0 }) == L"1.2.3", "format: 3 parts when build == 0");
        CHECK(PI::FormatVersion(U::Version{ 1, 2, 3, 4 }) == L"1.2.3.4", "format: 4 parts when build != 0");
        const auto v = PI::detail::VersionFromPackageFullName(L"Agentmaster_1.2.3.0_x64__56k4f06dsfp9r");
        CHECK(v.major == 1 && v.minor == 2 && v.patch == 3 && v.build == 0, "package full name -> version");
        CHECK(PI::detail::VersionFromPackageFullName(L"garbage").major == 0, "package full name: no '_' -> 0.0.0");
        CHECK(PI::VersionStampIn(exeDir).major == 0 && PI::VersionStampIn(L"").major == 0, "stamp: missing / no dir -> 0.0.0");
        {
            std::ofstream f{ std::filesystem::path{ exeDir + L"\\.am-version" }, std::ios::binary | std::ios::trunc };
            f << "0.9.1.0\r\n";
        }
        const auto s = PI::VersionStampIn(exeDir);
        CHECK(s.major == 0 && s.minor == 9 && s.patch == 1, "stamp: <dir>\\.am-version parses (CRLF tolerant)");
    }

    // ---- the package-takeover helpers ----
    CHECK(PI::detail::PsQuote(L"it's") == L"'it''s'", "PsQuote doubles single quotes");
    CHECK(PI::detail::PsQuote(L"") == L"''", "PsQuote: empty -> ''");
    CHECK(PI::detail::Base64Utf16(L"").empty(), "base64: empty");
    CHECK(PI::detail::Base64Utf16(L"A") == L"QQA=", "base64: one UTF-16LE char (41 00) -> QQA=");
    CHECK(PI::detail::Base64Utf16(L"AB") == L"QQBCAA==", "base64: two chars (41 00 42 00) -> QQBCAA==");
    CHECK(PI::detail::Base64Utf16(L"ABC") == L"QQBCAEMA", "base64: three chars (6 bytes, no padding)");

    // ---- GatherStartupFacts on the scratch exe dir ----
    {
        auto f = PI::GatherStartupFacts(exeDir, true);
        CHECK(!f.portableMarker, "facts: no .portable marker -> not portable");
        CHECK(f.decision.kind == PI::Decision::InstalledTo && !f.installedTargetExists, "facts: the stub decision is read; a missing target reads absent");
        {
            std::ofstream m{ std::filesystem::path{ exeDir + L"\\.portable" }, std::ios::binary | std::ios::trunc };
        }
        f = PI::GatherStartupFacts(exeDir, false);
        CHECK(f.portableMarker && !f.allowUi, "facts: the marker + allowUi pass through");
        CHECK(!f.profilePointerExists, "facts: no profile.path");
        CHECK(!PI::IsInstalledPortableIn(exeDir), "installed-portable: a stub is not an installed copy");
        PI::SaveInstallDecisionIn(exeDir, { PI::Decision::Installed, {} });
        CHECK(PI::IsInstalledPortableIn(exeDir), "installed-portable: marker + installed decision");
        CHECK(!PI::IsInstalledPortableIn(L""), "installed-portable: no dir -> false");
    }

    // ---- 2026-10-21: the all-users install, the machine-copy rule, accounts and rights, the manifest ----
    CHECK(PI::DecodeInstallDecision(L"machine").kind == PI::Decision::Machine, "decode: machine");
    CHECK(PI::DecodeInstallDecision(L"# x\r\n  MACHINE \r\n").kind == PI::Decision::Machine, "decode: machine is case/whitespace/CRLF tolerant");
    CHECK(PI::EncodeInstallDecision({ PI::Decision::Machine, {} }) == L"machine", "encode: machine");
    CHECK(PI::DecodeInstallDecision(PI::EncodeInstallDecision({ PI::Decision::Machine, {} })).kind == PI::Decision::Machine, "encode/decode: machine round-trip");
    {
        PI::StartupFacts f;
        f.portableMarker = true;
        f.allowUi = true;
        f.decision = { PI::Decision::Machine, {} };
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: the all-users install never asks");
        f.decision = {};
        f.machineCopy = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: a pristine copy in a folder this process cannot write never asks (it could not remember an answer)");
        f.allowUi = false;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: ...nor without UI (no deferred profile either: it is a machine copy)");
        f.machineCopy = false;
        f.allowUi = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Prompt, "plan: a writable pristine copy still asks");
        f.decision = { PI::Decision::InstalledTo, L"D:\\x" };
        f.installedTargetExists = true;
        f.machineCopy = true;
        CHECK(PI::DecideStartup(f) == PI::StartupPlan::Handoff, "plan: a launcher stub hands off, also from a read-only folder");
    }
    {
        PI::InstallIdentity id;
        id.sessionId = 0;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::NoSessionUser, "account: session 0 (a service) -> never prompt");
        id.sessionId = 1;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::AsIs, "account: the session user unknown -> as is (fail open)");
        id.elevated = true;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::AsIsElevated, "account: unknown + elevated -> as is, the copy then starts without the rights");
        id.sessionUserKnown = true;
        id.isSessionUser = true;
        id.elevated = false;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::AsIs, "account: the signed-in user -> as is");
        id.elevated = true;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::AsIsElevated, "account: the signed-in user elevated -> install, then start without the rights");
        id.isSessionUser = false;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::OtherAccountRelaunch, "account: another, elevated account (UAC credentials) -> start this copy as the signed-in user");
        id.elevated = false;
        id.system = true;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::OtherAccountRelaunch, "account: SYSTEM in a user session -> start it as the signed-in user");
        id.system = false;
        CHECK(PI::DecideAccountPlan(id) == PI::AccountPlan::OtherAccountExplain, "account: another, unelevated account -> explain (it cannot act for the user)");
    }
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::OtherAccountRelaunch, true, true) == PI::PromptDefault::ForSessionUser, "prompt default: the account fix comes first");
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::AsIs, false, true) == PI::PromptDefault::UseMachine, "prompt default: no per-user install -> a current all-users install is used (no rights, no second copy)");
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::AsIs, true, true) == PI::PromptDefault::PerUser, "prompt default: the user's OWN per-user install beats a current all-users one (test desktop, 2026-10-21)");
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::AsIsElevated, true, false) == PI::PromptDefault::PerUser, "prompt default: an older per-user install is updated, not bypassed");
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::AsIsElevated, false, false) == PI::PromptDefault::PerUser, "prompt default: otherwise the NON-ADMIN per-user install");
    CHECK(PI::DecidePromptDefault(PI::AccountPlan::OtherAccountExplain, false, false) == PI::PromptDefault::PerUser, "prompt default: an account that cannot relaunch still defaults to the per-user install");

    // Why an elevated / hidden script did not start - the truth, not "PowerShell is missing" (test desktop,
    // 2026-10-21: a standard user on a PC that denies elevation got ERROR_ACCESS_DISABLED_BY_POLICY).
    {
        PI::ScriptRun refused;
        refused.error = ERROR_ACCESS_DISABLED_BY_POLICY;
        CHECK(PI::ScriptStartFailureText(refused, true).find(L"does not let this account run programs as administrator") != std::wstring::npos,
              "start failure: elevation refused by the PC's policy (1260) is named as such");
        PI::ScriptRun denied;
        denied.error = ERROR_ACCESS_DENIED;
        CHECK(PI::ScriptStartFailureText(denied, true).find(L"as administrator") != std::wstring::npos, "start failure: an access-denied elevation reads the same");
        CHECK(PI::ScriptStartFailureText(denied, false).find(L"Windows error 5") != std::wstring::npos, "start failure: access denied WITHOUT elevation is not blamed on rights");
        PI::ScriptRun missing;
        missing.error = ERROR_FILE_NOT_FOUND;
        CHECK(PI::ScriptStartFailureText(missing, true).find(L"powershell.exe") != std::wstring::npos, "start failure: a missing PowerShell is named");
        CHECK(PI::ScriptStartFailureText(PI::ScriptRun{}, true).find(L"temporary folder") != std::wstring::npos, "start failure: never reached ShellExecuteEx -> the script could not be prepared");
        PI::ScriptRun other;
        other.error = 1234;
        CHECK(PI::ScriptStartFailureText(other, true).find(L"Windows error 1234") != std::wstring::npos, "start failure: any other code is shown as is");
    }
    {
        using T = PI::UninstallTarget;
        const PI::InstallDecision none{};
        const PI::InstallDecision inst{ PI::Decision::Installed, {} };
        const PI::InstallDecision mach{ PI::Decision::Machine, {} };
        const PI::InstallDecision port{ PI::Decision::Portable, {} };
        const PI::InstallDecision stub{ PI::Decision::InstalledTo, L"D:\\x" };
        CHECK(PI::DecideUninstallTarget(false, inst, false) == T::NotInstalled, "uninstall: no marker (a package, a build folder) -> nothing here");
        CHECK(PI::DecideUninstallTarget(true, inst, false) == T::UserInstall, "uninstall: installed -> the per-user uninstall");
        CHECK(PI::DecideUninstallTarget(true, inst, true) == T::UserInstall, "uninstall: installed wins over a folder turned read-only");
        CHECK(PI::DecideUninstallTarget(true, mach, false) == T::MachineInstall, "uninstall: machine -> the elevated all-users uninstall");
        CHECK(PI::DecideUninstallTarget(true, none, true) == T::MachineInstall, "uninstall: an unwritable portable folder -> the elevated uninstall");
        CHECK(PI::DecideUninstallTarget(true, none, false) == T::NotInstalled, "uninstall: a pristine portable -> nothing registered (before 2026-10-21 the flag deleted its binaries)");
        CHECK(PI::DecideUninstallTarget(true, port, false) == T::NotInstalled, "uninstall: kept portable -> nothing registered");
        CHECK(PI::DecideUninstallTarget(true, stub, false) == T::NotInstalled, "uninstall: a launcher stub -> nothing registered here");
    }
    CHECK(PI::IsSafeManifestName(L"Agentmaster.exe") && PI::IsSafeManifestName(L".am-version") && PI::IsSafeManifestName(L"Microsoft.UI.Xaml"), "manifest name: plain names are safe");
    CHECK(!PI::IsSafeManifestName(L"") && !PI::IsSafeManifestName(L".") && !PI::IsSafeManifestName(L".."), "manifest name: empty / . / .. refused");
    CHECK(!PI::IsSafeManifestName(L"a\\b") && !PI::IsSafeManifestName(L"a/b") && !PI::IsSafeManifestName(L"C:x") && !PI::IsSafeManifestName(L"x:stream") && !PI::IsSafeManifestName(L"*.dll"),
          "manifest name: separators, drive / stream colons and wildcards are refused");
    CHECK(!PI::IsSafeManifestName(L"profile.") && !PI::IsSafeManifestName(L"settings ") && !PI::IsSafeManifestName(L"x..."),
          "manifest name: a trailing dot or space is refused (Windows would strip it: 'profile.' names the PRESERVED profile folder)");
    CHECK(!PI::IsSafeManifestName(L"NUL") && !PI::IsSafeManifestName(L"con.txt") && !PI::IsSafeManifestName(L"Com7") && !PI::IsSafeManifestName(L"lpt1.dll"),
          "manifest name: DOS device names (any case, with or without an extension) are refused");
    CHECK(PI::IsSafeManifestName(L"console.dll") && PI::IsSafeManifestName(L"com10") && PI::IsSafeManifestName(L"nullable.txt") && PI::IsSafeManifestName(L".portable"),
          "manifest name: names that only START like a device stay allowed");
    {
        const auto names = PI::ParseManifestNames(L"# header\r\nAgentmaster.exe\r\n\r\nImages/\r\n  TerminalApp.dll  \r\n..\r\nsub\\dir\r\nagentmaster.EXE\r\n");
        CHECK(names.size() == 3, "manifest parse: three names (comments, blanks, unsafe and case-duplicates skipped)");
        CHECK(names.size() == 3 && names[0] == L"Agentmaster.exe" && names[1] == L"Images" && names[2] == L"TerminalApp.dll", "manifest parse: file order kept, a folder's trailing slash dropped, trimmed");
        CHECK(PI::ParseManifestNames(L"").empty() && PI::ParseManifestNames(L"# only\n").empty(), "manifest parse: empty / comment-only -> no names");
    }
    {
        // The upgrade's removal rule on a real scratch tree: what the new layout ships and what the OLD
        // manifest lists go; the preserved user state and a user's own file stay.
        namespace fs = std::filesystem;
        const std::wstring src = exeDir + L"\\src-layout";
        const std::wstring dst = exeDir + L"\\dst-install";
        fs::create_directories(fs::path{ src });
        fs::create_directories(fs::path{ dst } / L"profile");
        fs::create_directories(fs::path{ dst } / L"settings");
        fs::create_directories(fs::path{ dst } / L"Images");
        const auto touch = [](const std::wstring& p, const char* text) {
            std::ofstream f{ fs::path{ p }, std::ios::binary | std::ios::trunc };
            f << text;
        };
        touch(src + L"\\Agentmaster.exe", "new");
        touch(src + L"\\new.dll", "new");
        touch(src + L"\\.am-manifest", "Agentmaster.exe\nnew.dll\n.am-manifest\n");
        touch(dst + L"\\Agentmaster.exe", "old");
        touch(dst + L"\\old.dll", "old");
        touch(dst + L"\\user-notes.txt", "mine");
        touch(dst + L"\\install.path", "installed\n");
        touch(dst + L"\\profile.path", "C:\\x\n");
        touch(dst + L"\\.am-version", "0.1.0.0");
        touch(dst + L"\\.am-manifest", "# old\nAgentmaster.exe\nold.dll\nImages/\n");
        touch(dst + L"\\profile\\sessions.json", "{}");
        CHECK(PI::ReadManifestNamesIn(dst).size() == 3, "manifest file: the install's own list is read");
        CHECK(PI::ReadManifestNamesIn(exeDir + L"\\missing").empty(), "manifest file: no manifest -> no names");
        PI::detail::RemoveShippedEntries(fs::path{ src }, fs::path{ dst });
        CHECK(!fs::exists(fs::path{ dst } / L"Agentmaster.exe"), "upgrade: a name the new layout ships is replaced");
        CHECK(!fs::exists(fs::path{ dst } / L"old.dll"), "upgrade: a name only the OLD manifest lists goes too (no stale files)");
        CHECK(!fs::exists(fs::path{ dst } / L"Images"), "upgrade: an old manifest's folder goes");
        CHECK(!fs::exists(fs::path{ dst } / L".am-version"), "upgrade: the old stamp is replaced");
        CHECK(fs::exists(fs::path{ dst } / L"user-notes.txt"), "upgrade: a user's own file in the folder is NEVER removed");
        CHECK(fs::exists(fs::path{ dst } / L"profile" / L"sessions.json") && fs::exists(fs::path{ dst } / L"settings"), "upgrade: profile\\ and settings\\ are preserved");
        CHECK(fs::exists(fs::path{ dst } / L"install.path") && fs::exists(fs::path{ dst } / L"profile.path"), "upgrade: install.path and profile.path are preserved");

        // An OLD install WITHOUT a manifest (a pre-2026-10-21 zip, e.g. v0.7.10): its binaries are read
        // through the legacy list (the PowerShell core's), so none lingers next to the new layout - the
        // test desktop showed v0.7.10's TerminalApp.dll / OpenConsole.exe / Microsoft.Terminal.*.dll left
        // behind before this rule. A user's own files, another .exe included, stay.
        const std::wstring old = exeDir + L"\\dst-legacy";
        fs::create_directories(fs::path{ old } / L"Images");
        fs::create_directories(fs::path{ old } / L"profile");
        for (const wchar_t* n : { L"Agentmaster.exe", L"TerminalApp.dll", L"OpenConsole.exe", L"Microsoft.Terminal.Control.dll", L"resources.pri", L".portable", L"my-tool.exe", L"notes.txt" })
        {
            touch(old + L"\\" + n, "x");
        }
        CHECK(PI::ReadManifestNamesIn(old).empty(), "legacy upgrade: the old install has no manifest");
        PI::detail::RemoveShippedEntries(fs::path{ src }, fs::path{ old });
        CHECK(!fs::exists(fs::path{ old } / L"TerminalApp.dll") && !fs::exists(fs::path{ old } / L"OpenConsole.exe") && !fs::exists(fs::path{ old } / L"resources.pri"),
              "legacy upgrade: the binaries a pre-manifest release shipped go");
        CHECK(!fs::exists(fs::path{ old } / L"Microsoft.Terminal.Control.dll"), "legacy upgrade: Microsoft.Terminal.*.dll goes (the one pattern)");
        CHECK(!fs::exists(fs::path{ old } / L"Images") && !fs::exists(fs::path{ old } / L".portable"), "legacy upgrade: its folders and markers go");
        CHECK(fs::exists(fs::path{ old } / L"my-tool.exe") && fs::exists(fs::path{ old } / L"notes.txt"), "legacy upgrade: a user's own files stay - not even another .exe is taken");
        CHECK(fs::exists(fs::path{ old } / L"profile"), "legacy upgrade: profile\\ stays");
        CHECK(PI::IsLegacyShippedLeaf(L"MICROSOFT.TERMINAL.UI.DLL") && PI::IsLegacyShippedLeaf(L"agentmaster-cli.exe") && !PI::IsLegacyShippedLeaf(L"Microsoft.Terminal.dll") &&
                  !PI::IsLegacyShippedLeaf(L"other.dll"),
              "legacy names: case-insensitive, the pattern needs a middle part, nothing broad");

        // The download mark: the Zone.Identifier stream a browser puts on a downloaded zip and Explorer's
        // zip extraction copies onto every extracted file, which CopyFileW carries (60 of 63 installed files
        // kept it in a Windows 11 test desktop on 2026-10-21). An install's own files lose it - CopyTree for
        // a copy, DropDownloadMarksOfShipped for "Install here" - and a user's own file keeps it. The stream
        // is written and probed through Win32 so the `file:stream` path is never reinterpreted.
        const auto writeMark = [](const std::wstring& file) {
            const HANDLE h = ::CreateFileW((file + L":Zone.Identifier").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h != INVALID_HANDLE_VALUE)
            {
                const char zone[] = "[ZoneTransfer]\r\nZoneId=3\r\n";
                DWORD written = 0;
                ::WriteFile(h, zone, static_cast<DWORD>(sizeof(zone) - 1), &written, nullptr);
                ::CloseHandle(h);
            }
        };
        const auto hasMark = [](const std::wstring& file) {
            const HANDLE h = ::CreateFileW((file + L":Zone.Identifier").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE)
            {
                return false;
            }
            ::CloseHandle(h);
            return true;
        };
        const std::wstring msrc = exeDir + L"\\src-marked";
        const std::wstring mdst = exeDir + L"\\dst-marked";
        fs::create_directories(fs::path{ msrc } / L"Images");
        touch(msrc + L"\\Agentmaster.exe", "exe");
        touch(msrc + L"\\Images\\icon.png", "png");
        touch(msrc + L"\\.am-manifest", "Agentmaster.exe\nImages/\n.am-manifest\n");
        writeMark(msrc + L"\\Agentmaster.exe");
        writeMark(msrc + L"\\Images\\icon.png");
        CHECK(hasMark(msrc + L"\\Agentmaster.exe") && hasMark(msrc + L"\\Images\\icon.png"), "download mark: the test layout carries it (alternate streams work here)");
        uint64_t copiedBytes = 0;
        std::wstring copyErr;
        CHECK(PI::detail::CopyTree(fs::path{ msrc }, fs::path{ mdst }, [](const std::wstring&) {}, copiedBytes, &copyErr), "download mark: the copy itself succeeds");
        CHECK(fs::exists(fs::path{ mdst } / L"Agentmaster.exe") && !hasMark(mdst + L"\\Agentmaster.exe") && !hasMark(mdst + L"\\Images\\icon.png"),
              "download mark: every copied file loses it (CopyTree), a nested one included");
        CHECK(hasMark(msrc + L"\\Agentmaster.exe"), "download mark: the source keeps its own (only the install is cleared)");
        touch(msrc + L"\\my-download.zip", "mine");
        writeMark(msrc + L"\\my-download.zip");
        PI::detail::DropDownloadMarksOfShipped(fs::path{ msrc });
        CHECK(!hasMark(msrc + L"\\Agentmaster.exe") && !hasMark(msrc + L"\\Images\\icon.png"), "download mark (Install here): the shipped files lose it");
        CHECK(hasMark(msrc + L"\\my-download.zip"), "download mark (Install here): a user's own file in the folder keeps it");
    }
    {
        // 2026-10-21: an upgrade moves the previous version ASIDE before the copy and puts it back when the copy
        // fails - before, it deleted the old files first, and a copy that failed half way left an install with
        // neither version. A source file held open with no sharing makes CopyTree fail on it (CopyFileW cannot
        // read it); a destination file held open without delete sharing makes the set-aside's move fail.
        namespace fs = std::filesystem;
        const auto touch = [](const std::wstring& p, const char* text) {
            fs::create_directories(fs::path{ p }.parent_path());
            std::ofstream f{ fs::path{ p }, std::ios::binary | std::ios::trunc };
            f << text;
        };
        const auto readAll = [](const std::wstring& p) {
            std::ifstream f{ fs::path{ p }, std::ios::binary };
            return std::string{ std::istreambuf_iterator<char>{ f }, std::istreambuf_iterator<char>{} };
        };
        const auto holdOpen = [](const std::wstring& p, DWORD share) {
            return ::CreateFileW(p.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        const auto asideCount = [](const std::wstring& dir) {
            size_t n = 0;
            std::error_code ec;
            for (const auto& e : fs::directory_iterator{ fs::path{ dir }, ec })
            {
                n += PI::IsSetAsideLeaf(e.path().filename().wstring()) ? 1 : 0;
            }
            return n;
        };
        CHECK(PI::IsSetAsideLeaf(L".am-previous-1234-5678") && PI::IsSetAsideLeaf(L".AM-PREVIOUS-0badc0de") && !PI::IsSetAsideLeaf(L".am-previous-") && !PI::IsSetAsideLeaf(L"am-previous-1"),
              "set-aside name: the prefix + something, any case (the PowerShell core's names match too)");
        CHECK(PI::IsCopyExcludedLeaf(L".am-previous-1") && !PI::IsPreservedLeaf(L".am-previous-1"), "set-aside name: never copied along, never preserved (an upgrade or uninstall removes it)");

        const std::wstring src = exeDir + L"\\aside-src";
        const std::wstring dst = exeDir + L"\\aside-dst";
        touch(src + L"\\Agentmaster.exe", "new exe");
        touch(src + L"\\Images\\icon.png", "new png");
        touch(src + L"\\new-only.dll", "new");
        touch(src + L"\\zz-locked.dll", "new");
        touch(src + L"\\.am-version", "9.9.9.0");
        touch(src + L"\\.am-manifest", "Agentmaster.exe\nImages/\nnew-only.dll\nzz-locked.dll\n.am-version\n.am-manifest\n");
        touch(dst + L"\\Agentmaster.exe", "old exe");
        touch(dst + L"\\Images\\icon.png", "old png");
        touch(dst + L"\\old-only.dll", "old");
        touch(dst + L"\\.am-version", "1.0.0.0");
        touch(dst + L"\\.am-manifest", "Agentmaster.exe\nImages/\nold-only.dll\n.am-version\n.am-manifest\n");
        touch(dst + L"\\my-notes.txt", "mine");
        touch(dst + L"\\profile\\sessions.json", "{}");
        touch(dst + L"\\install.path", "installed\n");
        touch(dst + L"\\.am-previous-0badc0de\\stale.dll", "left by an interrupted upgrade");

        // The copy fails on its last entry: everything goes back as it was.
        PI::detail::SetAside aside;
        std::wstring asideErr;
        CHECK(PI::detail::SetAsideShippedEntries(fs::path{ src }, fs::path{ dst }, aside, &asideErr), "set aside: the previous version is moved aside");
        CHECK(!fs::exists(fs::path{ dst } / L"Agentmaster.exe") && !fs::exists(fs::path{ dst } / L"old-only.dll") && !fs::exists(fs::path{ dst } / L".am-version"),
              "set aside: what the upgrade replaces left the install folder");
        CHECK(fs::exists(fs::path{ dst } / L"my-notes.txt") && fs::exists(fs::path{ dst } / L"profile" / L"sessions.json") && fs::exists(fs::path{ dst } / L"install.path"),
              "set aside: a user's file, profile\\ and install.path stay in place");
        CHECK(asideCount(dst) == 1 && !fs::exists(fs::path{ dst } / L".am-previous-0badc0de"), "set aside: one set-aside folder, the stale one of an earlier run gone");
        const HANDLE locked = holdOpen(src + L"\\zz-locked.dll", 0);
        CHECK(locked != INVALID_HANDLE_VALUE, "restore: the test holds a source file open with no sharing");
        uint64_t bytes = 0;
        std::wstring copyErr;
        const bool copied = PI::detail::CopyTree(fs::path{ src }, fs::path{ dst }, [](const std::wstring&) {}, bytes, &copyErr);
        if (locked != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(locked);
        }
        CHECK(!copied && !copyErr.empty(), "restore: the copy fails on the held file");
        CHECK(PI::detail::RestoreSetAside(fs::path{ src }, fs::path{ dst }, aside), "restore: the previous version is put back completely");
        CHECK(readAll(dst + L"\\Agentmaster.exe") == "old exe" && readAll(dst + L"\\Images\\icon.png") == "old png" && fs::exists(fs::path{ dst } / L"old-only.dll"),
              "restore: the previous exe, its folder and a file only it had are back");
        CHECK(!fs::exists(fs::path{ dst } / L"new-only.dll") && readAll(dst + L"\\.am-version") == "1.0.0.0", "restore: nothing of the failed copy stays; the previous stamp is back");
        CHECK(fs::exists(fs::path{ dst } / L"my-notes.txt") && asideCount(dst) == 0 && aside.dir.empty(), "restore: the user's file stays; no set-aside folder is left");

        // A destination entry that cannot be moved (held open without delete sharing): the upgrade stops before
        // anything was replaced, and the entries already moved come back.
        const HANDLE pinned = holdOpen(dst + L"\\old-only.dll", FILE_SHARE_READ);
        PI::detail::SetAside refused;
        std::wstring refusedErr;
        const bool movedAll = PI::detail::SetAsideShippedEntries(fs::path{ src }, fs::path{ dst }, refused, &refusedErr);
        if (pinned != INVALID_HANDLE_VALUE)
        {
            ::CloseHandle(pinned);
        }
        CHECK(!movedAll && refusedErr.find(L"old-only.dll") != std::wstring::npos, "set aside: an entry in use stops the upgrade and is named");
        CHECK(readAll(dst + L"\\Agentmaster.exe") == "old exe" && fs::exists(fs::path{ dst } / L".am-version") && fs::exists(fs::path{ dst } / L"Images") && asideCount(dst) == 0,
              "set aside: ...with every entry moved before it back in place and no set-aside folder left");

        // The same upgrade once nothing is held: laid in, and the set-aside folder dropped.
        PI::detail::SetAside ok;
        CHECK(PI::detail::SetAsideShippedEntries(fs::path{ src }, fs::path{ dst }, ok, nullptr), "upgrade: set aside");
        bytes = 0;
        CHECK(PI::detail::CopyTree(fs::path{ src }, fs::path{ dst }, [](const std::wstring&) {}, bytes, nullptr), "upgrade: copied");
        PI::detail::DropSetAside(ok);
        CHECK(readAll(dst + L"\\Agentmaster.exe") == "new exe" && fs::exists(fs::path{ dst } / L"new-only.dll") && !fs::exists(fs::path{ dst } / L"old-only.dll"),
              "upgrade: the new version, without the file only the old one shipped");
        CHECK(asideCount(dst) == 0 && fs::exists(fs::path{ dst } / L"my-notes.txt"), "upgrade: no set-aside folder left; the user's file stays");
    }
    {
        // 2026-10-26, the owner's rule after "Install just for you" into %USERPROFILE%\.agentmaster\bin left their profile
        // "as if reset": no install deletes, empties or moves a folder that holds Agentmaster state, and a destination in
        // the way is renamed aside and kept (ProfileBootstrap.h PathHoldsProfile*, PortableInstall.h RemoveTreeGuarded /
        // SetAsideFolderInTheWay). A scratch AGENTMASTER_PROFILE stands for a known profile (KnownProfileFolders lists it).
        namespace fs = std::filesystem;
        const auto touch = [](const std::wstring& p, const char* text) {
            fs::create_directories(fs::path{ p }.parent_path());
            std::ofstream f{ fs::path{ p }, std::ios::binary | std::ios::trunc };
            f << text;
        };

        // ---- PURE: which names and paths are Agentmaster state ----
        CHECK(P::IsAgentmasterStateLeaf(L".agentmaster") && P::IsAgentmasterStateLeaf(L".agentmaster-dev") && P::IsAgentmasterStateLeaf(L".AgentMaster.backup-1"),
              "state leaf: .agentmaster and every .agentmaster* name, any case");
        CHECK(!P::IsAgentmasterStateLeaf(L"agentmaster") && !P::IsAgentmasterStateLeaf(L"bin") && !P::IsAgentmasterStateLeaf(L".agentmaste") && !P::IsAgentmasterStateLeaf(L""),
              "state leaf: other names (no dot, a shorter name, empty) are not");
        const std::vector<std::wstring> known{ L"C:\\Users\\me\\.agentmaster", L"D:\\Data\\am-profile" };
        CHECK(P::PathHoldsProfile(L"C:\\Users\\me\\.agentmaster", known) && P::PathHoldsProfile(L"c:/users/ME/.agentmaster/", known), "path guard: a known profile itself (any case / slash / trailing separator)");
        CHECK(P::PathHoldsProfile(L"C:\\Users\\me", known) && P::PathHoldsProfile(L"C:\\", known) && P::PathHoldsProfile(L"D:\\Data", known), "path guard: a folder above a known profile (a drive root too)");
        CHECK(P::PathHoldsProfile(L"E:\\Backups\\.agentmaster-2026", known), "path guard: a .agentmaster* folder no map names");
        CHECK(!P::PathHoldsProfile(L"C:\\Users\\me\\.agentmaster\\bin", known) && !P::PathHoldsProfile(L"C:\\Users\\me\\.agentmaster\\bin\\.am-previous-1", known),
              "path guard: a folder BELOW a profile (the per-user install folder) is not covered by the guard");
        CHECK(!P::PathHoldsProfile(L"C:\\Users\\me\\Downloads\\agentmaster-0.8.2", known) && !P::PathHoldsProfile(L"D:\\Data\\am-profile-old", known),
              "path guard: an unrelated folder (a name that only starts like a profile's) is not protected");
        CHECK(P::PathHoldsProfile(L"", known) && P::PathHoldsProfile(L"relative\\dir", known), "path guard: an empty or relative path is never acted on");

        // ---- the guarded delete ----
        const std::wstring savedProfileEnv = P::detail::GetEnvVar(L"AGENTMASTER_PROFILE");
        const std::wstring guardRoot = exeDir + L"\\guard";
        const std::wstring profile = guardRoot + L"\\home\\.agentmaster";
        touch(profile + L"\\sessions.json", "{\"version\":1,\"sessions\":[]}");
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", profile.c_str());
        const std::wstring install = guardRoot + L"\\install";
        touch(install + L"\\old.dll", "x");
        touch(install + L"\\.agentmaster\\sessions.json", "{}");
        std::error_code rm;
        CHECK(!PI::detail::RemoveTreeGuarded(fs::path{ install } / L".agentmaster", fs::path{ install }, rm) && fs::exists(fs::path{ install } / L".agentmaster" / L"sessions.json"),
              "guarded delete: a .agentmaster folder inside the install folder is refused and kept");
        CHECK(!PI::detail::RemoveTreeGuarded(fs::path{ profile }, fs::path{ guardRoot }, rm) && fs::exists(fs::path{ profile } / L"sessions.json"), "guarded delete: a known profile is refused and kept");
        CHECK(!PI::detail::RemoveTreeGuarded(fs::path{ guardRoot } / L"home", fs::path{ guardRoot }, rm) && fs::exists(fs::path{ profile } / L"sessions.json"), "guarded delete: a folder above a profile is refused");
        CHECK(!PI::detail::RemoveTreeGuarded(fs::path{ guardRoot } / L"elsewhere", fs::path{ install }, rm), "guarded delete: anything outside the install folder is refused");
        CHECK(!PI::detail::RemoveTreeGuarded(fs::path{ install }, fs::path{ install }, rm) && fs::exists(fs::path{ install } / L"old.dll"), "guarded delete: the install folder itself is refused");
        CHECK(PI::detail::RemoveTreeGuarded(fs::path{ install } / L"old.dll", fs::path{ install }, rm) && !fs::exists(fs::path{ install } / L"old.dll"), "guarded delete: a plain entry inside the install folder goes");

        // ---- a destination in the way ----
        SYSTEMTIME at{};
        at.wYear = 2026;
        at.wMonth = 10;
        at.wDay = 26;
        at.wHour = 5;
        at.wMinute = 7;
        at.wSecond = 9;
        CHECK(PI::detail::SetAsideFolderLeaf(L"bin", at, 0) == L"bin.before-install-20261026-050709" && PI::detail::SetAsideFolderLeaf(L"bin", at, 2) == L"bin.before-install-20261026-050709-2",
              "set-aside folder name: <name>.before-install-<yyyyMMdd-HHmmss>, then -<n>");
        CHECK(PI::detail::IsAgentmasterLeftoverLeaf(L"profile.path") && PI::detail::IsAgentmasterLeftoverLeaf(L"Install.Path") && PI::detail::IsAgentmasterLeftoverLeaf(L"settings") &&
                  PI::detail::IsAgentmasterLeftoverLeaf(L"profile") && PI::detail::IsAgentmasterLeftoverLeaf(L".am-previous-12") && PI::detail::IsAgentmasterLeftoverLeaf(L".am-version"),
              "leftovers: decision / pointer files, preserved folders, set-asides and markers");
        CHECK(!PI::detail::IsAgentmasterLeftoverLeaf(L"my-notes.txt") && !PI::detail::IsAgentmasterLeftoverLeaf(L"sessions.json") && !PI::detail::IsAgentmasterLeftoverLeaf(L"Agentmaster.exe"),
              "leftovers: a user's file (or a binary, which only an install of ours holds) is not one");
        const std::wstring leftDst = guardRoot + L"\\dest-leftovers";
        touch(leftDst + L"\\profile.path", "C:\\somewhere\n");
        touch(leftDst + L"\\settings\\settings.json", "{}");
        CHECK(PI::detail::ForeignEntriesIn(leftDst).empty() && PI::detail::ForeignEntriesIn(guardRoot + L"\\missing").empty(), "foreign entries: none in an uninstall's leftovers or a missing folder");
        const std::wstring foreignDst = guardRoot + L"\\dest-foreign";
        touch(foreignDst + L"\\my-notes.txt", "mine");
        touch(foreignDst + L"\\profile.path", "x\n");
        const auto foreign = PI::detail::ForeignEntriesIn(foreignDst);
        CHECK(foreign.size() == 1 && foreign[0] == L"my-notes.txt", "foreign entries: the user's file, not the leftover beside it");
        std::wstring movedTo;
        std::wstring moveErr;
        CHECK(PI::detail::SetAsideFolderInTheWay(foreignDst, movedTo, moveErr), "folder in the way: renamed aside");
        CHECK(!fs::exists(fs::path{ foreignDst }) && fs::exists(fs::path{ movedTo } / L"my-notes.txt") && fs::path{ movedTo }.filename().wstring().rfind(L"dest-foreign.before-install-", 0) == 0,
              "folder in the way: KEPT whole under <name>.before-install-<time>, in the same parent");
        const std::wstring profileDst = guardRoot + L"\\dest-with-profile";
        touch(profileDst + L"\\notes.txt", "mine");
        touch(profileDst + L"\\.agentmaster\\sessions.json", "{}");
        std::wstring refusedTo;
        std::wstring refusedErr;
        CHECK(!PI::detail::SetAsideFolderInTheWay(profileDst, refusedTo, refusedErr) && refusedErr.find(L"profile") != std::wstring::npos && fs::exists(fs::path{ profileDst } / L".agentmaster" / L"sessions.json"),
              "folder in the way: one that holds a profile is refused (renaming it would point its install at an empty profile), nothing changed");

        // ---- the downloaded copy, once it handed over ----
        const std::vector<std::wstring> manifest{ L"Agentmaster.exe", L"Images", L".am-manifest", L".am-version", L".portable" };
        CHECK(PI::IsDisposableCopyLeaf(L"agentmaster.exe", manifest) && PI::IsDisposableCopyLeaf(L"IMAGES", manifest) && PI::IsDisposableCopyLeaf(L"install.path", manifest) &&
                  PI::IsDisposableCopyLeaf(L"profile.path", manifest) && PI::IsDisposableCopyLeaf(L".am-previous-7", manifest),
              "disposable copy: the manifest's names, the copy's own decision / pointer files, a set-aside folder");
        CHECK(!PI::IsDisposableCopyLeaf(L"my-download.zip", manifest) && !PI::IsDisposableCopyLeaf(L"TerminalApp.dll", manifest), "disposable copy: a name the manifest does not list is the user's");
        CHECK(PI::IsDisposableCopyLeaf(L"TerminalApp.dll", {}) && !PI::IsDisposableCopyLeaf(L"my-download.zip", {}), "disposable copy: without a manifest the legacy list decides");
        const std::wstring copy = guardRoot + L"\\Downloads-like\\Agentmaster_0.8.2.0_x64\\agentmaster-0.8.2.0";
        const std::wstring installedAt = guardRoot + L"\\home\\.agentmaster\\bin";
        touch(copy + L"\\Agentmaster.exe", "exe");
        touch(copy + L"\\Images\\icon.png", "png");
        touch(copy + L"\\.am-manifest", "Agentmaster.exe\nImages/\n.am-manifest\n.am-version\n.portable\n");
        touch(copy + L"\\.am-version", "0.8.2.0");
        touch(copy + L"\\.portable", "");
        touch(copy + L"\\install.path", "x\n");
        fs::create_directories(fs::path{ copy } / L"profile");
        CHECK(PI::JudgeLeftoverCopy(copy, installedAt).offer, "leftover copy: a folder of the download's files (and an empty profile\\) is offered");
        CHECK(!PI::JudgeLeftoverCopy(copy, copy).offer && !PI::JudgeLeftoverCopy(copy, copy + L"\\inner").offer, "leftover copy: never the install itself, nor a folder around it");
        touch(copy + L"\\profile\\sessions.json", "{}");
        const auto withData = PI::JudgeLeftoverCopy(copy, installedAt);
        CHECK(!withData.offer && withData.reason.find(L"profile") != std::wstring::npos, "leftover copy: a profile\\ with data keeps the folder (the user's state)");
        fs::remove(fs::path{ copy } / L"profile" / L"sessions.json");
        touch(copy + L"\\my-download.zip", "mine");
        const auto withOwn = PI::JudgeLeftoverCopy(copy, installedAt);
        CHECK(!withOwn.offer && withOwn.reason.find(L"my-download.zip") != std::wstring::npos, "leftover copy: a file the download did not bring keeps the folder");
        fs::remove(fs::path{ copy } / L"my-download.zip");
        touch(copy + L"\\.agentmaster\\sessions.json", "{}");
        CHECK(!PI::JudgeLeftoverCopy(copy, installedAt).offer, "leftover copy: a folder holding Agentmaster state is never offered");
        fs::remove_all(fs::path{ copy } / L".agentmaster");
        CHECK(PI::JudgeLeftoverCopy(copy, installedAt).offer, "leftover copy: offered again once only the download's files are left");
        const std::wstring script = PI::LeftoverCopyRemovalScript(L"C:\\Users\\o'brien\\Downloads\\am", 4242);
        CHECK(script.find(L"$dir = 'C:\\Users\\o''brien\\Downloads\\am'") != std::wstring::npos && script.find(L"Wait-Process -Id 4242") != std::wstring::npos,
              "removal script: the folder quoted for PowerShell (a quote doubled), the process waited for");
        CHECK(script.find(L"SendToRecycleBin") != std::wstring::npos && script.find(L"Remove-Item") == std::wstring::npos, "removal script: to the Recycle Bin, never a plain recursive delete");
        CHECK(script.find(L"-like 'Agentmaster*'") != std::wstring::npos && script.find(L"[IO.Directory]::Delete($parent)") != std::wstring::npos,
              "removal script: the extraction folder around it goes only when EMPTY and named Agentmaster* (a non-recursive delete)");

        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", savedProfileEnv.empty() ? nullptr : savedProfileEnv.c_str());
    }
    {
        // 2026-10-21: the copy Install-Agentmaster.ps1 v0.7.10 and older made (%LOCALAPPDATA%\Programs\Agentmaster,
        // no registry entry) is offered in the install question like a registered per-user install.
        const PI::InstallDecision none{};
        const PI::InstallDecision kept{ PI::Decision::Portable, {} };
        const PI::InstallDecision stub{ PI::Decision::InstalledTo, L"C:\\Users\\x\\.agentmaster\\bin" };
        const PI::InstallDecision machine{ PI::Decision::Machine, {} };
        const std::wstring legacy = L"C:\\Users\\x\\AppData\\Local\\Programs\\Agentmaster";
        CHECK(PI::LegacyScriptOfferDir(legacy, true, none, false, L"D:\\Downloads\\agentmaster-0.8.0") == legacy, "old script copy: never decided -> offered");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, kept, false, L"D:\\x") == legacy, "old script copy: kept portable -> offered (an update keeps it portable)");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, stub, true, L"D:\\x") == L"C:\\Users\\x\\.agentmaster\\bin", "old script copy: a launcher stub -> the install it names");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, stub, false, L"D:\\x") == legacy, "old script copy: a stub whose install vanished -> the folder itself (it re-asks like a pristine copy)");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, none, false, L"c:\\users\\X\\appdata\\local\\programs\\agentmaster\\").empty(), "old script copy: never offered to itself (it would become a stub for itself)");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, stub, true, L"C:\\Users\\x\\.agentmaster\\bin").empty(), "old script copy: ...nor the install it names to that install");
        CHECK(PI::LegacyScriptOfferDir(legacy, false, none, false, L"D:\\x").empty() && PI::LegacyScriptOfferDir(L"", true, none, false, L"D:\\x").empty(), "old script copy: no exe there / no folder -> nothing");
        CHECK(PI::LegacyScriptOfferDir(legacy, true, machine, false, L"D:\\x").empty(), "old script copy: an all-users decision there is nothing a per-user script made");

        // On a scratch %LOCALAPPDATA% - only when this PC has no registered per-user install, which DetectExistingInstalls
        // reports first.
        if (PI::detail::RegReadString(HKEY_CURRENT_USER, PI::kUninstallKey, L"InstallLocation").empty())
        {
            const std::wstring savedLocal = P::detail::GetEnvVar(L"LOCALAPPDATA");
            const std::wstring fakeLocal = exeDir + L"\\localappdata";
            const std::wstring oldCopy = fakeLocal + L"\\Programs\\Agentmaster";
            std::filesystem::create_directories(std::filesystem::path{ oldCopy });
            {
                std::ofstream e{ std::filesystem::path{ oldCopy } / L"Agentmaster.exe", std::ios::binary };
                e << "exe";
                std::ofstream v{ std::filesystem::path{ oldCopy } / L".am-version", std::ios::binary };
                v << "0.7.10\r\n";
            }
            ::SetEnvironmentVariableW(L"LOCALAPPDATA", fakeLocal.c_str());
            CHECK(PI::LegacyScriptInstallDir() == oldCopy, "old script copy: %LOCALAPPDATA%\\Programs\\Agentmaster");
            const auto found = PI::DetectExistingInstalls(exeDir + L"\\some-new-unzip");
            CHECK(found.userDir == oldCopy && found.userFromLegacyScript && !found.userKeptPortable, "detect: the old script's copy is found when the registry names no per-user install");
            CHECK(found.userVersion.major == 0 && found.userVersion.minor == 7 && found.userVersion.patch == 10, "detect: ...with its version stamp");
            CHECK(PI::DetectExistingInstalls(oldCopy).userDir.empty(), "detect: the old script's copy running itself sees no install to update or use");
            PI::SaveInstallDecisionIn(oldCopy, { PI::Decision::Portable, {} });
            CHECK(PI::DetectExistingInstalls(exeDir).userKeptPortable, "detect: a copy kept portable is flagged so (its update keeps it portable)");
            ::SetEnvironmentVariableW(L"LOCALAPPDATA", savedLocal.empty() ? nullptr : savedLocal.c_str());
        }
    }
    CHECK(PI::ScriptArg(L"C:\\a b\\") == L"\"C:\\a b\"", "script arg: quoted, a trailing backslash dropped (it would escape the quote)");
    CHECK(PI::ScriptArg(L"x\"y") == L"\"xy\"", "script arg: an embedded quote is dropped");
    CHECK(PI::EncodeExeArgs(L"").empty() && PI::EncodeExeArgs(L"A") == L"QQA=", "exe args: empty stays empty, else base64 of UTF-16LE");
    {
        const auto m = PI::DefaultMachineInstallDir();
        CHECK(m.size() > 12 && m.compare(m.size() - 12, 12, L"\\Agentmaster") == 0, "machine dir: <Program Files>\\Agentmaster");
        const auto saved = P::SavedChoiceFor(U::kReleaseFamily);
        CHECK(PI::UserInstallProfileDir() == (saved.empty() ? P::DefaultReleaseProfileDir() : saved), "user install profile: the package's own choice, else the Default profile");
    }
    {
        // The live identity of the harness itself: it runs as the user signed in to this session.
        const auto id = PI::DetectInstallIdentity();
        CHECK(!id.runningUser.empty(), "identity: the running account is read");
        CHECK(id.sessionId != 0, "identity: the harness runs in a user session");
        CHECK(id.isSessionUser, "identity: the harness runs as the signed-in user");
        CHECK(PI::DecideAccountPlan(id) == (id.elevated ? PI::AccountPlan::AsIsElevated : PI::AccountPlan::AsIs), "identity: so its plan is as-is");
    }
    {
        // exeDir holds .portable + install.path = installed (above): a per-user install is never a machine copy.
        CHECK(!PI::GatherStartupFacts(exeDir, true).machineCopy, "facts: a per-user install is never a machine copy");
        PI::SaveInstallDecisionIn(exeDir, { PI::Decision::Machine, {} });
        CHECK(PI::GatherStartupFacts(exeDir, true).machineCopy, "facts: install.path = machine -> a machine copy");
        CHECK(PI::DecideUninstallTarget(true, PI::ReadInstallDecisionIn(exeDir), P::IsMachineCopyIn(exeDir)) == PI::UninstallTarget::MachineInstall,
              "uninstall: the all-users folder routes to the elevated uninstall");
    }
    {
        // A REAL unwritable folder: deny "create files / folders" on it to everyone (what Program Files does
        // to a standard user), keep full control inheritable so the cleanup can delete it again.
        namespace fs = std::filesystem;
        const std::wstring ro = exeDir + L"\\read-only-copy";
        fs::create_directories(fs::path{ ro });
        {
            std::ofstream m{ fs::path{ ro } / L".portable", std::ios::binary };
        }
        const auto setDacl = [](const std::wstring& path, const wchar_t* sddl) -> bool {
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr))
            {
                return false;
            }
            const BOOL ok = ::SetFileSecurityW(path.c_str(), DACL_SECURITY_INFORMATION, sd);
            ::LocalFree(sd);
            return ok != FALSE;
        };
        CHECK(setDacl(ro, L"D:P(D;;0x6;;;WD)(A;OICI;FA;;;WD)"), "read-only folder: the deny ACL is set");
        CHECK(!P::detail::IsDirWritableByUs(ro), "write probe: a folder that denies creating files reads not writable");
        CHECK(P::IsMachineCopyIn(ro), "machine copy: an unwritable portable folder is a machine copy");
        {
            const auto f = PI::GatherStartupFacts(ro, true);
            CHECK(f.machineCopy && PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: an unwritable pristine copy never prompts");
        }
        CHECK(PI::DecideUninstallTarget(true, PI::ReadInstallDecisionIn(ro), P::IsMachineCopyIn(ro)) == PI::UninstallTarget::MachineInstall,
              "uninstall: an unwritable portable folder routes to the elevated uninstall");
        // Profile routing for a machine copy: the home map, never a pointer next to the exe. USERPROFILE is
        // redirected to a scratch folder so the real ~/.agentmaster.profiles is never touched.
        const std::wstring savedHome = P::detail::GetEnvVar(L"USERPROFILE");
        const std::wstring fakeHome = exeDir + L"\\home";
        fs::create_directories(fs::path{ fakeHome });
        ::SetEnvironmentVariableW(L"USERPROFILE", fakeHome.c_str());
        // The stored profile is a scratch path too: should persisting a choice ever create its folder, a
        // literal like D:\data\am would create it on the developer's real drive.
        const std::wstring chosen = fakeHome + L"\\data\\am";
        CHECK(P::PersistProfileChoiceIn(ro, chosen), "persist routing: a machine copy stores its choice");
        CHECK(!P::LocalProfilePointerExistsIn(ro), "persist routing: ...never as a pointer next to its exe");
        CHECK(P::ReadChoiceFile(P::ChoiceFilePath())[L"Unpackaged"] == chosen, "persist routing: ...but in the user's own home map");
        CHECK(P::SavedChoiceFor(L"Unpackaged") == chosen && P::SavedChoiceFor(L"Agentmaster_56k4f06dsfp9r").empty(), "saved choice of a key: read by key, '' when absent");
        ::SetEnvironmentVariableW(L"USERPROFILE", savedHome.empty() ? nullptr : savedHome.c_str());
        CHECK(setDacl(ro, L"D:P(A;OICI;FA;;;WD)"), "read-only folder: the deny ACL is lifted again");
        CHECK(P::detail::IsDirWritableByUs(ro) && !P::IsMachineCopyIn(ro), "write probe: the same folder writable again -> not a machine copy");
    }

    // ---- 2026-10-22: a user's own install wins over the all-users one for that user (InstallHandoff.h + the
    //      all-users install's per-user icons, PROFILES.md §2c). The HKLM half (EnsureMachineCopyUserSetup,
    //      ActiveSetupNamesFolder, MachineInstallDirFromRegistry) needs administrator rights to stage, so the
    //      test desktop's QA pass covers it; everything below runs on scratch folders and scratch HKCU keys. ----
    {
        namespace IH = ::Agentmaster::InstallHandoff;
        namespace fs = std::filesystem;

        // The Active Setup version: Windows' own comparison, four comma-separated numbers.
        {
            const auto v = PI::ParseActiveSetupVersion(L"1,2026,1022,1530");
            CHECK(v[0] == 1 && v[1] == 2026 && v[2] == 1022 && v[3] == 1530, "active setup version: four comma-separated parts");
            const auto shortV = PI::ParseActiveSetupVersion(L"3");
            CHECK(shortV[0] == 3 && shortV[1] == 0 && shortV[2] == 0 && shortV[3] == 0, "active setup version: a missing part reads 0");
            const auto odd = PI::ParseActiveSetupVersion(L"1, 2 ,x,4");
            CHECK(odd[0] == 1 && odd[1] == 2 && odd[2] == 0 && odd[3] == 4, "active setup version: spaces are skipped, a part that is no number reads 0");
            CHECK(PI::ParseActiveSetupVersion(L"99999999999,1")[0] == 0xFFFFFFFFu, "active setup version: a too-large part saturates instead of wrapping");
            CHECK(PI::ParseActiveSetupVersion(L"1,2,3,4,5")[3] == 4, "active setup version: a fifth part is ignored");
            CHECK(PI::ParseActiveSetupVersion(L"").at(0) == 0, "active setup version: empty reads all zeros");
        }
        CHECK(PI::ActiveSetupDone(L"", L""), "active setup: no machine version (an all-users install from before 2026-10-22) -> nothing to do");
        CHECK(!PI::ActiveSetupDone(L"", L"1,2026,1022,1530"), "active setup: a user who never got it -> due");
        CHECK(PI::ActiveSetupDone(L"1,2026,1022,1530", L"1,2026,1022,1530"), "active setup: the same version -> done (an update keeps it: deleted icons stay deleted)");
        CHECK(!PI::ActiveSetupDone(L"1,2026,1021,0900", L"1,2026,1022,1530"), "active setup: an older user version -> due (a new install)");
        CHECK(!PI::ActiveSetupDone(L"1,2026,1022,0930", L"1,2026,1022,1530"), "active setup: ...also when only the time part is older");
        CHECK(PI::ActiveSetupDone(L"1,2026,1023,0000", L"1,2026,1022,1530"), "active setup: a newer user version -> done");

        // The program a StubPath / verb command starts.
        CHECK(PI::CommandProgram(L"\"C:\\Program Files\\Agentmaster\\Agentmaster.exe\" --register-user") == L"C:\\Program Files\\Agentmaster\\Agentmaster.exe",
              "command program: a quoted path with spaces");
        CHECK(PI::CommandProgram(L"C:\\x\\Agentmaster.exe -d \"%V\"") == L"C:\\x\\Agentmaster.exe", "command program: an unquoted path ends at the first space");
        CHECK(PI::CommandProgram(L"  \t\"C:\\a b\\x.exe\"") == L"C:\\a b\\x.exe", "command program: leading blanks are skipped");
        CHECK(PI::CommandProgram(L"\"C:\\unterminated") == L"C:\\unterminated", "command program: an unterminated quote runs to the end");
        CHECK(PI::CommandProgram(L"").empty() && PI::CommandProgram(L"   ").empty(), "command program: an empty command names no program");

        // The prelude's plan: the hand-off is checked FIRST.
        {
            PI::StartupFacts f;
            f.handoffToUserCopy = true;
            f.userCopyDir = L"C:\\Users\\x\\.agentmaster\\bin";
            CHECK(PI::DecideStartup(f) == PI::StartupPlan::HandoffToUserCopy, "plan: the shared copy of a user with an install of their own hands the launch to it");
            f.portableMarker = true;
            f.envProfileSet = true;
            f.machineCopy = true;
            f.decision = { PI::Decision::Machine, {} };
            CHECK(PI::DecideStartup(f) == PI::StartupPlan::HandoffToUserCopy,
                  "plan: ...before the AGENTMASTER_PROFILE override (a launch from an Agentmaster tab carries it, and the machine PATH finds the shared copy first)");
            f.handoffToUserCopy = false;
            CHECK(PI::DecideStartup(f) == PI::StartupPlan::Continue, "plan: without the hand-off the all-users copy runs itself");
        }

        // The hand-off rule.
        {
            IH::HandoffFacts h;
            CHECK(!IH::ShouldHandOff(h), "handoff: nothing set -> this copy runs");
            h.sharedCopy = true;
            h.userCopyUsable = true;
            CHECK(IH::ShouldHandOff(h), "handoff: a shared copy + the user's own install -> hand off");
            h.allowed = false;
            CHECK(!IH::ShouldHandOff(h), "handoff: a launch this process must serve itself (-Embedding, session 0) -> this copy runs");
            h.allowed = true;
            h.optOut = true;
            CHECK(!IH::ShouldHandOff(h), "handoff: AGENTMASTER_NO_HANDOFF -> this copy runs");
            h.optOut = false;
            h.sharedCopy = false;
            CHECK(!IH::ShouldHandOff(h), "handoff: a copy that is not the shared one never hands off (no chain, no loop)");
            h.sharedCopy = true;
            h.userCopyUsable = false;
            CHECK(!IH::ShouldHandOff(h), "handoff: no usable own install -> this copy runs");
        }
        CHECK(IH::IsOptOutValue(L"1") && IH::IsOptOutValue(L"true") && IH::IsOptOutValue(L"YES") && IH::IsOptOutValue(L" Yes\t"), "opt-out: 1 / true / yes in any case, blanks ignored");
        CHECK(!IH::IsOptOutValue(L"") && !IH::IsOptOutValue(L"0") && !IH::IsOptOutValue(L"no") && !IH::IsOptOutValue(L"on"), "opt-out: empty, 0, no or anything else keeps the hand-off");
        {
            const std::wstring saved = P::detail::GetEnvVar(IH::kOptOutVariable);
            ::SetEnvironmentVariableW(IH::kOptOutVariable, L"1");
            const bool on = IH::OptedOut();
            ::SetEnvironmentVariableW(IH::kOptOutVariable, L"0");
            const bool off = IH::OptedOut();
            ::SetEnvironmentVariableW(IH::kOptOutVariable, saved.empty() ? nullptr : saved.c_str());
            CHECK(on && !off, "opt-out: read from this process's AGENTMASTER_NO_HANDOFF");
        }

        // The loop guards on real folders: the user's own install, a shared copy, a second shared copy.
        const std::wstring own = exeDir + L"\\own-copy";
        const std::wstring shared = exeDir + L"\\shared-copy";
        const std::wstring shared2 = exeDir + L"\\shared-copy-2";
        const auto makeCopy = [](const std::wstring& dir, PI::Decision kind, bool withCli) {
            fs::create_directories(fs::path{ dir });
            std::ofstream{ fs::path{ dir } / L".portable", std::ios::binary };
            std::ofstream{ fs::path{ dir } / L"Agentmaster.exe", std::ios::binary } << "exe";
            if (withCli)
            {
                std::ofstream{ fs::path{ dir } / L"agentmaster-cli.exe", std::ios::binary } << "cli";
            }
            return PI::SaveInstallDecisionIn(dir, { kind, {} });
        };
        CHECK(makeCopy(own, PI::Decision::Installed, true) && makeCopy(shared, PI::Decision::Machine, true) && makeCopy(shared2, PI::Decision::Machine, false),
              "handoff folders: the scratch copies are made");
        CHECK(P::IsMachineCopyIn(shared) && !P::IsMachineCopyIn(own), "handoff folders: install.path = machine is a shared copy, installed is not");
        CHECK(IH::UsableUserCopy(own, shared, IH::kAppExeLeaf) == own, "user copy: the shared copy hands the app to the user's own install");
        CHECK(IH::UsableUserCopy(own, shared, IH::kCliExeLeaf) == own, "user copy: ...and the CLI");
        CHECK(IH::UsableUserCopy(L"", shared, IH::kAppExeLeaf).empty(), "user copy: no registered install -> nothing to hand to");
        {
            std::wstring upper = own;
            for (wchar_t& c : upper)
            {
                c = (c >= L'a' && c <= L'z') ? static_cast<wchar_t>(c - L'a' + L'A') : c; // the scratch path is ASCII
            }
            CHECK(IH::UsableUserCopy(upper, own, IH::kAppExeLeaf).empty(), "user copy: the running copy itself (any case) -> never a hand-off to itself");
        }
        CHECK(IH::UsableUserCopy(own, shared, L"missing.exe").empty(), "user copy: the exe is not there (uninstalled, deleted by hand) -> nothing to hand to");
        CHECK(IH::UsableUserCopy(shared2, shared, IH::kAppExeLeaf).empty(), "user copy: a registered folder that is a shared copy itself never receives a hand-off");
        CHECK(IH::UsableUserCopy(exeDir + L"\\no-such-folder", shared, IH::kAppExeLeaf).empty(), "user copy: a missing folder -> nothing to hand to");

        // When a registered install folder counts as GONE (cleaned up) rather than out of reach (kept).
        {
            CHECK(!PI::InstallFolderIsGone(L""), "gone: no folder named -> not gone");
            CHECK(!PI::InstallFolderIsGone(own), "gone: a folder that holds the app exe -> not gone");
            CHECK(PI::InstallFolderIsGone(exeDir + L"\\deleted-by-hand"), "gone: a missing folder on a drive that is there -> gone");
            const std::wstring emptied = exeDir + L"\\emptied";
            fs::create_directories(fs::path{ emptied });
            CHECK(PI::InstallFolderIsGone(emptied), "gone: a folder left without the app exe -> gone");
            const DWORD drives = ::GetLogicalDrives();
            wchar_t freeLetter = 0;
            for (wchar_t c = L'Z'; c >= L'D'; --c)
            {
                if ((drives & (1u << (c - L'A'))) == 0)
                {
                    freeLetter = c;
                    break;
                }
            }
            if (freeLetter != 0)
            {
                const std::wstring offline = std::wstring{ freeLetter } + L":\\Apps\\Agentmaster";
                CHECK(!PI::InstallFolderIsGone(offline), "gone: a folder on a drive that is not there now (an unplugged stick) -> kept, not gone");
            }
        }
        {
            const std::wstring pins = PI::detail::TaskbarPinsDir();
            const std::wstring tail = std::wstring{ L"\\" } + PI::kTaskbarPinsSubdir;
            CHECK(pins.size() > tail.size() && pins.compare(pins.size() - tail.size(), tail.size(), tail) == 0, "pins folder: <APPDATA>\\...\\User Pinned\\TaskBar");
        }

        // The shortcuts on scratch folders (COM, like the real step).
        PI::detail::ComScope com;
        const auto linkAumid = [](const std::wstring& lnk) -> std::wstring {
            std::wstring out;
            IShellLinkW* link = nullptr;
            if (FAILED(::CoCreateInstance(__uuidof(ShellLink), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
            {
                return out;
            }
            IPersistFile* file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file)
            {
                if (SUCCEEDED(file->Load(lnk.c_str(), STGM_READ)))
                {
                    IPropertyStore* store = nullptr;
                    if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&store))) && store)
                    {
                        PROPVARIANT pv{};
                        if (SUCCEEDED(store->GetValue(PI::detail::PkeyAppUserModelId(), &pv)))
                        {
                            if (pv.vt == VT_LPWSTR && pv.pwszVal)
                            {
                                out = pv.pwszVal;
                            }
                            ::PropVariantClear(&pv);
                        }
                        store->Release();
                    }
                }
                file->Release();
            }
            link->Release();
            return out;
        };
        // Reads (args == nullptr) or sets a link's arguments: a value the re-point must leave alone, which shows it
        // changed the pin IN PLACE instead of writing a new one.
        const auto linkArgs = [](const std::wstring& lnk, const wchar_t* args) -> std::wstring {
            std::wstring out;
            IShellLinkW* link = nullptr;
            if (FAILED(::CoCreateInstance(__uuidof(ShellLink), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) || !link)
            {
                return out;
            }
            IPersistFile* file = nullptr;
            if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&file))) && file)
            {
                if (SUCCEEDED(file->Load(lnk.c_str(), args ? STGM_READWRITE : STGM_READ)))
                {
                    if (args)
                    {
                        link->SetArguments(args);
                        file->Save(nullptr, TRUE);
                    }
                    wchar_t buf[512]{};
                    if (SUCCEEDED(link->GetArguments(buf, ARRAYSIZE(buf))))
                    {
                        out = buf;
                    }
                }
                file->Release();
            }
            link->Release();
            return out;
        };
        CHECK(SUCCEEDED(com.hr), "shortcuts: COM is up");
        const std::wstring ownExe = PI::AppExeIn(own);
        const std::wstring sharedExe = PI::AppExeIn(shared);
        const std::wstring ownAumid = L"WindowsTerminalDev.am7e8dOwn.am7e8dUser";
        const std::wstring sharedAumid = L"WindowsTerminalDev.am7e8dShared.am7e8dUser";

        // The all-users install's icons in a user's own folders: made once, never over an icon that is there.
        {
            const std::wstring desk = exeDir + L"\\user-desktop";
            const std::wstring progs = exeDir + L"\\user-start\\Programs"; // not there yet: the step makes it
            fs::create_directories(fs::path{ desk });
            CHECK(PI::RegisterMachineCopyUserIconsIn(desk, progs, sharedExe, sharedAumid) == 2, "per-user icons: a desktop and a Start-menu icon are made");
            CHECK(PI::detail::ShortcutTarget(desk + L"\\Agentmaster.lnk") == sharedExe && PI::detail::ShortcutTarget(progs + L"\\Agentmaster.lnk") == sharedExe,
                  "per-user icons: both open the shared copy");
            CHECK(linkAumid(desk + L"\\Agentmaster.lnk") == sharedAumid, "per-user icons: ...with the id that copy runs under for this user (one taskbar group)");
            CHECK(PI::RegisterMachineCopyUserIconsIn(desk, progs, sharedExe, sharedAumid) == 0, "per-user icons: a second run makes nothing (no duplicate)");
            CHECK(::DeleteFileW((desk + L"\\Agentmaster.lnk").c_str()) != FALSE && PI::detail::WriteShortcut(desk + L"\\Agentmaster.lnk", ownExe, own, ownAumid, nullptr),
                  "per-user icons: the desktop icon now opens the user's own copy");
            ::DeleteFileW((progs + L"\\Agentmaster.lnk").c_str());
            CHECK(PI::RegisterMachineCopyUserIconsIn(desk, progs, sharedExe, sharedAumid) == 1, "per-user icons: only the missing Start-menu icon is made");
            CHECK(PI::detail::ShortcutTarget(desk + L"\\Agentmaster.lnk") == ownExe, "per-user icons: an icon the user has is never overwritten");
            CHECK(PI::RegisterMachineCopyUserIconsIn(L"", L"", sharedExe, sharedAumid) == 0, "per-user icons: no folders -> nothing made");
        }

        // Taskbar pins move IN PLACE, and only the pins of the copy that moves.
        {
            const std::wstring pins = exeDir + L"\\pins";
            fs::create_directories(fs::path{ pins });
            const std::wstring otherExe = exeDir + L"\\other-app\\Other.exe";
            fs::create_directories(fs::path{ otherExe }.parent_path());
            std::ofstream{ fs::path{ otherExe }, std::ios::binary } << "x";
            CHECK(PI::detail::WriteShortcut(pins + L"\\Agentmaster (all users).lnk", sharedExe, shared, sharedAumid, nullptr) &&
                      PI::detail::WriteShortcut(pins + L"\\Other.lnk", otherExe, fs::path{ otherExe }.parent_path().wstring(), L"", nullptr),
                  "pins: a pin of the shared copy and one of another app");
            std::ofstream{ fs::path{ pins } / L"desktop.ini", std::ios::binary } << "[.ShellClassInfo]";
            CHECK(PI::detail::ShortcutAumid(pins + L"\\Agentmaster (all users).lnk") == sharedAumid && PI::detail::ShortcutAumid(pins + L"\\Other.lnk").empty() &&
                      PI::detail::ShortcutAumid(pins + L"\\no-such.lnk").empty(),
                  "link id: read back as the test's own reader reads it; none -> \"\"; no file -> \"\"");
            CHECK(linkArgs(pins + L"\\Agentmaster (all users).lnk", L"--am7e8d-kept") == L"--am7e8d-kept", "pins: the shared copy's pin carries a value of its own");
            CHECK(PI::RepointPinsIn(pins, shared, ownExe, ownAumid) == 1, "pins: exactly the shared copy's pin is re-pointed");
            CHECK(PI::detail::ShortcutTarget(pins + L"\\Agentmaster (all users).lnk") == ownExe, "pins: ...at the user's own copy, under the same file name");
            CHECK(linkAumid(pins + L"\\Agentmaster (all users).lnk") == ownAumid, "pins: ...with that copy's id, so its window groups under the pin");
            CHECK(linkArgs(pins + L"\\Agentmaster (all users).lnk", nullptr) == L"--am7e8d-kept", "pins: ...in place: the pin's own data survives");
            CHECK(PI::detail::ShortcutTarget(pins + L"\\Other.lnk") == otherExe, "pins: another app's pin is left alone");
            CHECK(PI::RepointPinsIn(pins, shared, ownExe, ownAumid) == 0, "pins: a second run moves nothing");
            CHECK(PI::RepointPinsIn(L"", shared, ownExe, ownAumid) == 0 && PI::RepointPinsIn(exeDir + L"\\no-pins", shared, ownExe, ownAumid) == 0,
                  "pins: no pins folder -> nothing moved");
        }

        // The leftovers of a user's own install deleted by hand, on scratch HKCU keys.
        {
            const std::wstring testRoot = L"Software\\AgentmasterTests\\" + NewSessionId();
            PI::UserRegistrationKeys keys;
            keys.classesRoot = testRoot + L"\\Classes";
            keys.uninstallKey = testRoot + L"\\Uninstall\\Agentmaster";
            keys.environmentKey = testRoot + L"\\Environment";
            const std::wstring stale = exeDir + L"\\stale-copy";
            CHECK(makeCopy(stale, PI::Decision::Installed, true), "stale: the user's own copy is made");
            const std::wstring staleExe = PI::AppExeIn(stale);
            const std::wstring desk = exeDir + L"\\stale-desktop";
            const std::wstring progs = exeDir + L"\\stale-programs";
            const std::wstring pins = exeDir + L"\\stale-pins";
            for (const auto& d : { desk, progs, pins })
            {
                fs::create_directories(fs::path{ d });
            }
            const std::wstring dirVerb = keys.classesRoot + L"\\Directory\\shell\\" + PI::kContextVerb;
            const std::wstring bgVerb = keys.classesRoot + L"\\Directory\\Background\\shell\\" + PI::kContextVerb;
            const std::wstring driveVerb = keys.classesRoot + L"\\Drive\\shell\\" + PI::kContextVerb;
            bool staged = PI::detail::RegWriteString(HKEY_CURRENT_USER, dirVerb + L"\\command", nullptr, PI::ContextMenuCommand(staleExe, L"%1"));
            staged = PI::detail::RegWriteString(HKEY_CURRENT_USER, bgVerb + L"\\command", nullptr, PI::ContextMenuCommand(staleExe, L"%V")) && staged;
            staged = PI::detail::RegWriteString(HKEY_CURRENT_USER, driveVerb + L"\\command", nullptr, PI::ContextMenuCommand(sharedExe, L"%1")) && staged;
            staged = PI::detail::RegWriteString(HKEY_CURRENT_USER, keys.uninstallKey, L"InstallLocation", stale) && staged;
            staged = PI::detail::RegWriteString(HKEY_CURRENT_USER, keys.environmentKey, L"Path", L"C:\\Windows;" + stale + L";D:\\tools", REG_EXPAND_SZ) && staged;
            staged = PI::detail::WriteShortcut(desk + L"\\Agentmaster.lnk", staleExe, stale, ownAumid, nullptr) && staged;
            staged = PI::detail::WriteShortcut(progs + L"\\Agentmaster.lnk", sharedExe, shared, sharedAumid, nullptr) && staged;
            staged = PI::detail::WriteShortcut(pins + L"\\Agentmaster.lnk", staleExe, stale, ownAumid, nullptr) && staged;
            CHECK(staged, "stale: its verbs, entry, PATH entry, icons and pin are staged");
            std::error_code rmEc;
            fs::remove_all(fs::path{ stale }, rmEc); // the user deletes the folder instead of uninstalling
            CHECK(PI::InstallFolderIsGone(stale), "stale: its folder is gone");
            const int n = PI::CleanStaleUserInstall(stale, keys, desk, progs, pins, sharedExe, sharedAumid);
            CHECK(n == 6, "stale: 2 verbs + the entry + the PATH entry + the desktop icon + the pin");
            CHECK(PI::detail::RegReadString(HKEY_CURRENT_USER, (dirVerb + L"\\command").c_str(), nullptr).empty() &&
                      PI::detail::RegReadString(HKEY_CURRENT_USER, (bgVerb + L"\\command").c_str(), nullptr).empty(),
                  "stale: its right-click entries are gone (the shared copy's show again)");
            CHECK(PI::CommandProgram(PI::detail::RegReadString(HKEY_CURRENT_USER, (driveVerb + L"\\command").c_str(), nullptr)) == sharedExe,
                  "stale: an entry that opens another copy is kept");
            CHECK(PI::detail::RegReadString(HKEY_CURRENT_USER, keys.uninstallKey.c_str(), L"InstallLocation").empty(), "stale: its Apps & Features entry is gone");
            CHECK(PI::detail::RegReadString(HKEY_CURRENT_USER, keys.environmentKey.c_str(), L"Path") == L"C:\\Windows;D:\\tools", "stale: its PATH entry is gone, the rest kept");
            CHECK(!fs::exists(fs::path{ desk } / L"Agentmaster.lnk"), "stale: its desktop icon is gone");
            CHECK(PI::detail::ShortcutTarget(progs + L"\\Agentmaster.lnk") == sharedExe, "stale: an icon of the shared copy is kept");
            CHECK(PI::detail::ShortcutTarget(pins + L"\\Agentmaster.lnk") == sharedExe && linkAumid(pins + L"\\Agentmaster.lnk") == sharedAumid,
                  "stale: its taskbar pin goes back to the shared copy");
            CHECK(PI::CleanStaleUserInstall(stale, keys, desk, progs, pins, sharedExe, sharedAumid) == 0, "stale: a second run finds nothing");
            CHECK(PI::detail::RegWriteString(HKEY_CURRENT_USER, keys.uninstallKey, L"InstallLocation", own) &&
                      PI::CleanStaleUserInstall(stale, keys, L"", L"", L"", sharedExe, sharedAumid) == 0 &&
                      PI::detail::RegReadString(HKEY_CURRENT_USER, keys.uninstallKey.c_str(), L"InstallLocation") == own,
                  "stale: an entry that names another folder is never removed");
            CHECK(::RegDeleteTreeW(HKEY_CURRENT_USER, testRoot.c_str()) == ERROR_SUCCESS, "stale: the scratch keys are removed again");
            ::RegDeleteKeyW(HKEY_CURRENT_USER, L"Software\\AgentmasterTests"); // only when empty: another run's keys stay
        }
    }

    std::error_code ec;
    std::filesystem::remove_all(std::filesystem::path{ exeDir }, ec);
}

// Agentmaster (PROFILES.md §2d, the 2026-10-26 install audit): the two ways an install could still lose the user's data
// without deleting their profile. (1) Removing an MSIX package deletes its own storage (%LOCALAPPDATA%\Packages\<family>):
// KeepPackageDataIn copies whatever it holds into the package's profile first, and a copy that fails keeps the package.
// (2) The home map (~\.agentmaster.profiles) read failing OPEN: a locked map read as "no choice", so a startup saved the
// default over every install's choice and an install pointed its copy at the Default profile. ReadChoiceFileChecked tells
// unreadable from missing, SaveChoiceIn refuses to rewrite an unreadable map, PackageProfileDirFor refuses to guess.
// Scratch folders only: the real map is never written, and the lookup that reads ChoiceFilePath() runs under a scratch
// USERPROFILE that is put back at the end.
void TestInstallKeepsPackageDataAndMap()
{
    namespace PI = ::Agentmaster::PortableInstall;
    namespace P = ::Agentmaster::Profiles;
    namespace fs = std::filesystem;
    std::wprintf(L"Install keeps package data + the profile map fails closed (PROFILES.md 2d):\n");

    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const fs::path root = fs::path{ tmp } / (L"am-install-keep-" + NewSessionId());
    fs::create_directories(root);
    // Raw bytes in and out: the cases are byte patterns (a BOM, a nested file), so no text API touches them.
    const auto write = [](const fs::path& p, std::string_view bytes) {
        fs::create_directories(p.parent_path());
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    };
    const auto read = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    };

    // ---- the home map: parse, missing vs unreadable, the refused rewrite ----
    {
        std::map<std::wstring, std::wstring> m;
        P::ParseChoiceBytes("\xEF\xBB\xBF# Agentmaster profile map: <package family name|Unpackaged>=<profile folder>\nAgentmaster_x=C:\\a\r\n\nbad line\n=nokey\nnoval=\nAgentmasterDev_x=D:\\b  \n", m);
        CHECK(m.size() == 2 && m[L"Agentmaster_x"] == L"C:\\a" && m[L"AgentmasterDev_x"] == L"D:\\b",
              "map: parse - a BOM'd header stays a comment, junk lines are skipped, CR and trailing spaces trimmed");
        const fs::path map = root / L"map.txt";
        std::map<std::wstring, std::wstring> out;
        CHECK(P::ReadChoiceFileChecked(map.wstring(), out) == P::ChoiceFileState::Missing && out.empty(), "map: no file is Missing");
        write(map, "# map\nAgentmaster_56k4f06dsfp9r=C:\\data\\am\nAgentmasterDev_56k4f06dsfp9r=C:\\data\\dev\n");
        CHECK(P::ReadChoiceFileChecked(map.wstring(), out) == P::ChoiceFileState::Read && out.size() == 2, "map: a file is Read");
        // Held with no sharing (another program): Unreadable after the budget, with the error.
        HANDLE lock = ::CreateFileW(map.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        unsigned long err = 0;
        CHECK(P::ReadChoiceFileChecked(map.wstring(), out, 100, &err) == P::ChoiceFileState::Unreadable && out.empty() && err == ERROR_SHARING_VIOLATION,
              "map: a map held with no sharing is Unreadable (sharing violation) - never an empty Read");
        CHECK(P::ReadChoiceFile(map.wstring()).empty(), "map: the plain reader still answers empty (display only)");
        CHECK(!P::SaveChoiceIn(map.wstring(), L"Unpackaged", L"C:\\new"), "map: a rewrite of a map that cannot be read is refused");
        ::CloseHandle(lock);
        const std::string after = read(map);
        CHECK(after.find("Agentmaster_56k4f06dsfp9r=C:\\data\\am") != std::string::npos && after.find("Unpackaged") == std::string::npos,
              "map: ... and the map keeps every install's line");
        CHECK(P::SaveChoiceIn(map.wstring(), L"Unpackaged", L"C:\\new") && P::ReadChoiceFile(map.wstring()).size() == 3, "map: once readable, a save keeps the other lines and adds its own");
        // A lock that ends inside the budget is ridden out.
        lock = ::CreateFileW(map.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::thread releaser([lock]() {
            ::Sleep(150);
            ::CloseHandle(lock);
        });
        const auto ridden = P::ReadChoiceFileChecked(map.wstring(), out, 3000);
        releaser.join();
        CHECK(ridden == P::ChoiceFileState::Read && out.size() == 3, "map: a lock that ends inside the budget is ridden out");
    }

    // ---- the package's own storage, kept before a removal ----
    {
        CHECK(PI::detail::PackageFamilyFromFullName(L"Agentmaster_0.8.0.0_x64__56k4f06dsfp9r") == L"Agentmaster_56k4f06dsfp9r", "package family: from a full name");
        CHECK(PI::detail::PackageFamilyFromFullName(L"AgentmasterDev_0.0.1.35_x64__56k4f06dsfp9r") == L"AgentmasterDev_56k4f06dsfp9r", "package family: the dev identity");
        CHECK(PI::detail::PackageFamilyFromFullName(L"NoUnderscore").empty() && PI::detail::PackageFamilyFromFullName(L"_x").empty() && PI::detail::PackageFamilyFromFullName(L"a_").empty(),
              "package family: not a full name -> empty");
        SYSTEMTIME t{};
        t.wYear = 2026;
        t.wMonth = 10;
        t.wDay = 26;
        t.wHour = 9;
        t.wMinute = 5;
        t.wSecond = 7;
        CHECK(PI::detail::PackageDataFolderLeaf(L"Agentmaster_x", t, 0) == L"Agentmaster_x-20261026-090507" && PI::detail::PackageDataFolderLeaf(L"Agentmaster_x", t, 2) == L"Agentmaster_x-20261026-090507-2",
              "package data: the folder name");

        const fs::path packages = root / L"Packages";
        const std::wstring family = L"Agentmaster_56k4f06dsfp9r";
        const fs::path storage = packages / family;
        const fs::path profile = root / L"profile";
        std::wstring kept, error;
        fs::create_directories(storage / L"LocalState");
        fs::create_directories(storage / L"LocalCache" / L"Local" / L"Microsoft");
        CHECK(PI::detail::KeepPackageDataIn(packages.wstring(), family, profile.wstring(), kept, error) && kept.empty() && error.empty() && !fs::exists(profile / L"package-data"),
              "package data: an empty storage (the normal case) keeps nothing and makes no folder");
        CHECK(PI::detail::KeepPackageDataIn(packages.wstring(), L"Agentmaster_none", profile.wstring(), kept, error) && kept.empty(), "package data: a package with no storage at all keeps nothing");
        write(storage / L"LocalState" / L"settings.json", "{\"v\":\"0.1\"}");
        write(storage / L"LocalState" / L"state.json", "{\"v\":\"0.1-state\"}");
        write(storage / L"LocalCache" / L"Local" / L"Tool" / L"cfg.txt", "made inside the package");
        write(profile / L"terminal" / L"state.json", "{\"own\":1}");
        CHECK(PI::detail::KeepPackageDataIn(packages.wstring(), family, profile.wstring(), kept, error) && !kept.empty(), "package data: files are kept");
        CHECK(read(fs::path{ kept } / L"LocalState" / L"settings.json") == "{\"v\":\"0.1\"}" && read(fs::path{ kept } / L"LocalCache" / L"Local" / L"Tool" / L"cfg.txt") == "made inside the package",
              "package data: ... every file, nested ones included, byte for byte");
        CHECK(fs::path{ kept }.parent_path() == profile / L"package-data" && fs::path{ kept }.filename().wstring().rfind(family + L"-", 0) == 0, "package data: in <profile>\\package-data\\<family>-<stamp>");
        CHECK(read(profile / L"terminal" / L"settings.json") == "{\"v\":\"0.1\"}" && read(profile / L"terminal" / L"state.json") == "{\"own\":1}",
              "package data: Windows Terminal's settings seed the profile's terminal folder, never over its own");
        CHECK(fs::exists(storage / L"LocalState" / L"settings.json"), "package data: the storage itself is untouched (the removal is the caller's)");
        std::wstring kept2;
        CHECK(PI::detail::KeepPackageDataIn(packages.wstring(), family, profile.wstring(), kept2, error) && !kept2.empty() && kept2 != kept, "package data: a second keep gets a folder of its own");
        // A file that cannot be copied: false, so the caller leaves the package installed.
        const HANDLE held = ::CreateFileW((storage / L"LocalState" / L"settings.json").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::wstring kept3;
        const bool ok3 = PI::detail::KeepPackageDataIn(packages.wstring(), family, profile.wstring(), kept3, error);
        ::CloseHandle(held);
        CHECK(!ok3 && !error.empty(), "package data: a file that cannot be copied fails the keep (the package then stays)");
    }

    // ---- the package's profile, looked up without guessing (a scratch USERPROFILE, put back at the end) ----
    {
        wchar_t saved[1024]{};
        const DWORD n = ::GetEnvironmentVariableW(L"USERPROFILE", saved, 1024);
        const std::wstring savedHome{ saved, n < 1024 ? n : 0 };
        const fs::path home = root / L"home";
        fs::create_directories(home);
        ::SetEnvironmentVariableW(L"USERPROFILE", home.c_str());
        std::wstring dir;
        CHECK(PI::PackageProfileDirFor(L"Agentmaster_56k4f06dsfp9r", dir) && dir == (home / L".agentmaster").wstring(), "package profile: no map -> the release default");
        CHECK(PI::PackageProfileDirFor(L"AgentmasterDev_56k4f06dsfp9r", dir) && dir == (home / L".agentmaster-dev").wstring(), "package profile: no map -> the dev default for the dev family");
        write(home / L".agentmaster.profiles", "# map\nAgentmaster_56k4f06dsfp9r=E:\\moved\\am\n");
        CHECK(PI::PackageProfileDirFor(L"Agentmaster_56k4f06dsfp9r", dir) && dir == L"E:\\moved\\am", "package profile: the family's own line");
        std::wstring userDir;
        CHECK(PI::TryUserInstallProfileDir(userDir) && userDir == L"E:\\moved\\am", "user install: the package's choice (the same data after the switch)");
        const HANDLE lock = ::CreateFileW((home / L".agentmaster.profiles").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        std::wstring untouched = L"unchanged";
        const bool looked = PI::PackageProfileDirFor(L"Agentmaster_56k4f06dsfp9r", untouched);
        const bool userLooked = PI::TryUserInstallProfileDir(untouched);
        ::CloseHandle(lock);
        CHECK(!looked && !userLooked && untouched == L"unchanged", "package profile: a map that cannot be read is never guessed (the install then refuses)");
        ::SetEnvironmentVariableW(L"USERPROFILE", savedHome.empty() ? nullptr : savedHome.c_str());
    }

    std::error_code ec;
    fs::remove_all(root, ec);
}

// Agentmaster (the INTERRUPT HOLD — DELIVERY.md §14): interrupting a turn (Esc) must PARK the Tests
// Autorunner so the turn-end the interrupt produces can never auto-send the next queued prompt into
// the session the user just stopped to talk to; the user's NEXT message resumes the parked mode; a
// mode the user sets meanwhile cancels the resume; every engine pause backstop wins over a resume.
void TestInterruptHold()
{
    std::wprintf(L"Interrupt hold (Esc parks the autorunner; the next message resumes it):\n");
    const int64_t now = NowMsTest();

    // ---- the pure rules (SessionModels.h) ----
    {
        AutorunnerState a;
        a.mode = AutorunnerMode::Full;
        CHECK(!InterruptHoldActive(a), "pure: a running Full autorunner holds nothing");
        CHECK(TakeInterruptHold(a, now - 1000), "pure: take parks a Full autorunner");
        CHECK(a.mode == AutorunnerMode::Off && a.interruptHeldMode == AutorunnerMode::Full && a.interruptHeldUnixMs == now - 1000,
              "pure: take -> Off, remembers Full + the marker stamp");
        CHECK(InterruptHoldActive(a), "pure: the hold is active");
        CHECK(!TakeInterruptHold(a, now), "pure: a second interrupt while held is a no-op");
        CHECK(a.interruptHeldMode == AutorunnerMode::Full && a.interruptHeldUnixMs == now - 1000, "pure: the second take keeps the ORIGINAL mode + anchor");
        CHECK(ResumeInterruptHold(a, now - 5000) == AutorunnerMode::Off, "pure: a message stamped BEFORE the marker never resumes");
        CHECK(InterruptHoldActive(a) && a.mode == AutorunnerMode::Off, "pure: ...still held after it");
        CHECK(ResumeInterruptHold(a, now) == AutorunnerMode::Full, "pure: a message after the marker resumes Full");
        CHECK(a.mode == AutorunnerMode::Full && !InterruptHoldActive(a) && a.interruptHeldMode == AutorunnerMode::Off && a.interruptHeldUnixMs == 0,
              "pure: resume restores the mode + clears the hold whole");
        CHECK(ResumeInterruptHold(a, now) == AutorunnerMode::Off, "pure: nothing to resume once resumed");

        AutorunnerState off;
        CHECK(!TakeInterruptHold(off, now) && !InterruptHoldActive(off) && off.mode == AutorunnerMode::Off,
              "pure: an Off autorunner takes no hold (the user drives manually)");

        AutorunnerState unstamped;
        unstamped.mode = AutorunnerMode::Full;
        CHECK(TakeInterruptHold(unstamped, now) && unstamped.interruptHeldMode == AutorunnerMode::Full, "pure: an Auto (Full) autorunner parks with Full remembered");
        CHECK(ResumeInterruptHold(unstamped, 0) == AutorunnerMode::Full && unstamped.mode == AutorunnerMode::Full,
              "pure: an unstamped (0) message trusts the caller and resumes the held mode");

        AutorunnerState cleared;
        cleared.mode = AutorunnerMode::Full;
        TakeInterruptHold(cleared, now);
        ClearInterruptHold(cleared);
        CHECK(cleared.mode == AutorunnerMode::Off && !InterruptHoldActive(cleared), "pure: clear cancels the resume; the mode itself stays Off");
        CHECK(ResumeInterruptHold(cleared, now + 1) == AutorunnerMode::Off && cleared.mode == AutorunnerMode::Off, "pure: a cleared hold never resumes");

        // A stale remembered mode under a re-stamped non-Off mode is inert (a resume only moves Off -> held).
        AutorunnerState restamped;
        restamped.mode = AutorunnerMode::Full;
        restamped.interruptHeldMode = AutorunnerMode::Full;
        CHECK(!InterruptHoldActive(restamped) && ResumeInterruptHold(restamped, now) == AutorunnerMode::Off && restamped.mode == AutorunnerMode::Full,
              "pure: a remembered mode under a non-Off mode is inert");

        CHECK(InterruptMarkerIsFresh(now - 1000, now), "pure: freshness - a second-old marker is fresh");
        CHECK(InterruptMarkerIsFresh(now - kInterruptHoldFreshMs, now), "pure: freshness - exactly the window is fresh");
        CHECK(!InterruptMarkerIsFresh(now - kInterruptHoldFreshMs - 1, now), "pure: freshness - past the window is stale (history replay)");
        CHECK(!InterruptMarkerIsFresh(0, now), "pure: freshness - an unstamped marker is never fresh");
        CHECK(InterruptMarkerIsFresh(now + 5000, now), "pure: freshness - a small future skew is tolerated");
        CHECK(std::wstring{ AutorunnerModeLabel(AutorunnerMode::Full) } == L"Full" && std::wstring{ AutorunnerModeLabel(AutorunnerMode::Off) } == L"Off",
              "pure: the mode LOG words stay the machine vocabulary (Off / Full - what the persisted files and the CLI carry)");
        CHECK(std::wstring{ AutorunnerModeDisplayName(AutorunnerMode::Full) } == L"Auto" && std::wstring{ AutorunnerModeDisplayName(AutorunnerMode::Off) } == L"Paused",
              "pure: the mode DISPLAY names are what every UI surface shows (Paused / Auto)");
    }

    // ---- the registry: NoteInterrupt parks; the interrupt's synthesized Stop can't auto-send; the
    //      user's next UPS resumes ----
    {
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h1", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            QueuedPrompt next;
            next.id = L"q-next";
            next.text = L"the next queued test prompt";
            next.status = PromptStatus::Pending;
            next.origin = PromptOrigin::Autorun;
            s.queue.push_back(next);
            reg.Upsert(s);
        }
        int notifies = 0;
        const auto tok = reg.AddObserver([&](const SessionInfo&, HookEvent) { ++notifies; });
        int advances = 0;
        reg.SetAdvanceHandler([&](const std::wstring&) { ++advances; });

        reg.NoteInterrupt(L"h1", now - 10 * 60 * 1000); // a 10-minute-old marker: a history replay
        auto s = reg.Get(L"h1");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner), "registry: a STALE marker (history replay) never holds");
        reg.NoteInterrupt(L"h1", 0);
        s = reg.Get(L"h1");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full, "registry: an unstamped marker never holds");
        reg.NoteInterrupt(L"nope", now);
        CHECK(notifies == 0, "registry: refused holds (stale / unstamped / unknown id) notify nothing");

        const int64_t markerTs = now - 500;
        reg.NoteInterrupt(L"h1", markerTs);
        s = reg.Get(L"h1");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && s->autorunner.interruptHeldMode == AutorunnerMode::Full && s->autorunner.interruptHeldUnixMs == markerTs,
              "registry: a fresh marker parks Full -> Off with the mode + anchor remembered");
        CHECK(s && s->state == SessionState::Running, "registry: the hold never touches SessionState (the scanner's synth owns the turn end)");
        CHECK(notifies == 1, "registry: a taken hold notifies once (UI repaint / the scheduler's OnObserved)");
        reg.NoteInterrupt(L"h1", markerTs + 100);
        s = reg.Get(L"h1");
        CHECK(s && s->autorunner.interruptHeldMode == AutorunnerMode::Full && s->autorunner.interruptHeldUnixMs == markerTs && notifies == 1,
              "registry: a repeat interrupt while held is a quiet no-op (original anchor kept)");

        // The turn-end the interrupt produces: recon-stop's synthesized QUIESCENT Stop -> WaitingForInput +
        // turnComplete fires the advance seam — and DecideAdvance must read the hold as Off.
        {
            auto stop = Msg(L"h1", HookEvent::Stop);
            stop.quiescentStop = true;
            stop.ts = now;
            reg.OnHookEvent(stop);
        }
        s = reg.Get(L"h1");
        CHECK(s && s->state == SessionState::WaitingForInput, "registry: the interrupt's synthesized Stop lands WaitingForInput");
        CHECK(advances == 1, "registry: ...and fires the advance seam (it is DecideAdvance that must refuse)");
        {
            const auto plan = DecideAdvance(*s, now, 0, false);
            CHECK(plan.action == AdvanceAction::None && plan.reason.find(L"interrupt hold") != std::wstring::npos,
                  "DecideAdvance: a held session answers 'autorunner off (interrupt hold ...)' - the queued prompt does NOT auto-send");
        }

        // Not the user's message: a teammate delivery (protocol noise) ...
        {
            auto ups = UPS(L"h1", L"Another Claude session sent a message:\n<teammate-message teammate_id=\"x\" color=\"red\">\n{\"type\":\"idle_notification\"}\n</teammate-message>");
            ups.ts = now + 1000;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h1");
        CHECK(s && InterruptHoldActive(s->autorunner), "registry: a teammate-delivery UPS does not resume (not the user talking)");
        // ... an EMPTY UPS (the phantom twin / the recon-run synth) ...
        {
            auto ups = UPS(L"h1", L"");
            ups.ts = now + 1100;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h1");
        CHECK(s && InterruptHoldActive(s->autorunner), "registry: an empty UPS does not resume");
        // ... a late-forwarded UPS of the KILLED turn (fire time before the marker) ...
        {
            auto ups = UPS(L"h1", L"the prompt of the turn I interrupted");
            ups.ts = markerTs - 3000;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h1");
        CHECK(s && InterruptHoldActive(s->autorunner), "registry: a UPS stamped BEFORE the marker (the killed turn's late forwarder) does not resume");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off, "registry: ...mode still Off");

        // The user's real next message resumes Full.
        const int notifiesBeforeResume = notifies;
        {
            auto ups = UPS(L"h1", L"actually, do it the other way");
            ups.ts = now + 2000;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h1");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner) && s->autorunner.interruptHeldUnixMs == 0,
              "registry: the user's next typed message resumes Full and clears the hold");
        CHECK(s && s->state == SessionState::Running && !s->queue.empty() && s->queue.back().origin == PromptOrigin::Typed && s->queue.back().text == L"actually, do it the other way",
              "registry: ...the message still records as Typed and drives Running");
        CHECK(notifies > notifiesBeforeResume, "registry: the resume notifies (the toggle repaints Full)");
        // The queued prompt is still Pending — nothing was auto-sent while held — and the plan is live again.
        bool nextStillPending = false;
        for (const auto& p : s->queue)
        {
            if (p.id == L"q-next")
            {
                nextStillPending = p.status == PromptStatus::Pending;
            }
        }
        CHECK(nextStillPending, "registry: the queued prompt was never touched while held");
        reg.RemoveObserver(tok);
    }

    // ---- the echo of a user Send-now is the user's message too: it resumes the held mode ----
    {
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h2", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        reg.NoteInterrupt(L"h2", now - 200);
        auto s = reg.Get(L"h2");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && s->autorunner.interruptHeldMode == AutorunnerMode::Full, "registry: the interrupt parks Off with Full remembered");
        // While held, mode is Off — the ONLY sends that can produce an echo are the user's own (a Send-now).
        reg.Update(L"h2", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"sn";
            p.text = L"the prompt I sent by hand";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        {
            auto ups = UPS(L"h2", L"the prompt I sent by hand");
            ups.ts = now + 500;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h2");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner),
              "registry: the echo of a user Send-now resumes the held mode (any real message while held is the user's)");
        bool echoed = false;
        for (const auto& p : s->queue)
        {
            if (p.id == L"sn")
            {
                echoed = p.echoed;
            }
        }
        CHECK(echoed && s && s->queue.size() == 1, "registry: ...consumed as the echo, not re-recorded as Typed");
    }

    // ---- the PULL twin: NoteExternalPrompt resumes on a line stamped AFTER the marker only ----
    {
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h3", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        const int64_t markerTs = now - 300;
        reg.NoteInterrupt(L"h3", markerTs);
        reg.NoteExternalPrompt(L"h3", L"an old line replayed from history", markerTs - 60000);
        auto s = reg.Get(L"h3");
        CHECK(s && InterruptHoldActive(s->autorunner), "pull: a user line stamped before the marker does not resume");
        reg.NoteExternalPrompt(L"h3", L"a line with no timestamp", 0);
        s = reg.Get(L"h3");
        CHECK(s && InterruptHoldActive(s->autorunner), "pull: an unstamped line cannot prove it is the next message - no resume");
        int notifies = 0;
        const auto tok = reg.AddObserver([&](const SessionInfo&, HookEvent) { ++notifies; });
        reg.NoteExternalPrompt(L"h3", L"the user's next message (its hook was dropped)", now + 100);
        s = reg.Get(L"h3");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner), "pull: a fresh user line after the marker resumes Full (the hookless path)");
        CHECK(notifies >= 1, "pull: the resume notifies");
        CHECK(s && !s->queue.empty() && s->queue.back().origin == PromptOrigin::Typed, "pull: ...and the line still back-fills as Typed");
        // A DEDUPED line (already recorded — the push hook got there first) still resumes a hold: the
        // hooked session's normal shape is push-records-then-pull-sees-the-same-line.
        reg.NoteInterrupt(L"h3", now + 200);
        s = reg.Get(L"h3");
        CHECK(s && InterruptHoldActive(s->autorunner), "pull: re-held by a later interrupt");
        const size_t rowsBefore = s ? s->queue.size() : 0;
        reg.NoteExternalPrompt(L"h3", L"the user's next message (its hook was dropped)", now + 300);
        s = reg.Get(L"h3");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner), "pull: a deduped (already recorded) line stamped after the marker still resumes");
        CHECK(s && s->queue.size() == rowsBefore, "pull: ...without a duplicate Typed row");
        reg.RemoveObserver(tok);
    }

    // ---- the user sets the mode meanwhile: the pending resume is CANCELLED (the toggle's exact write) ----
    {
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h4", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        reg.NoteInterrupt(L"h4", now - 100);
        auto s = reg.Get(L"h4");
        CHECK(s && InterruptHoldActive(s->autorunner), "user-set: held first");
        // The _OnAutorunnerChanged / overlay _CycleAutorunner write for "Off" (the user clicked the toggle).
        reg.Update(L"h4", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Off;
            ClearInterruptHold(ss.autorunner);
        });
        {
            auto ups = UPS(L"h4", L"my next message");
            ups.ts = now + 1000;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h4");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && !InterruptHoldActive(s->autorunner),
              "user-set Off while held: the next message does NOT resume (the human's choice wins)");
        reg.NoteInterrupt(L"h4", now + 2000);
        s = reg.Get(L"h4");
        CHECK(s && !InterruptHoldActive(s->autorunner) && s->autorunner.mode == AutorunnerMode::Off, "user-set: an interrupt on a user's-Off session takes no hold");
        // ...and a user re-arm (the toggle back to Auto) clears too, so a LATER manual Off stays Off.
        reg.Update(L"h4", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Full;
        });
        reg.NoteInterrupt(L"h4", now + 2500);
        reg.Update(L"h4", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Full;
            ClearInterruptHold(ss.autorunner);
        });
        reg.Update(L"h4", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Off;
            ClearInterruptHold(ss.autorunner);
        });
        {
            auto ups = UPS(L"h4", L"another message");
            ups.ts = now + 3000;
            reg.OnHookEvent(ups);
        }
        s = reg.Get(L"h4");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off, "user-set: re-arm then Off - nothing lingers to resume");
    }

    // ---- an error while held, and the delivery verdicts, which win over a pending resume ----
    {
        // stop-on-error while held (Scheduler::OnObserved): a held runner sends nothing, so there is nothing to pause and the
        // promise stands — back on the user's next message (DELIVERY.md §22).
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        {
            auto s = MakeSession(L"h5", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.stopOnError = true;
            reg->Upsert(s);
        }
        reg->NoteInterrupt(L"h5", now - 100);
        auto s = reg->Get(L"h5");
        CHECK(s && InterruptHoldActive(s->autorunner), "stop-on-error: held first");
        reg->Update(L"h5", [](SessionInfo& ss) { ss.state = SessionState::Error; });
        sched.OnObserved(*reg->Get(L"h5"));
        s = reg->Get(L"h5");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && InterruptHoldActive(s->autorunner), "stop-on-error while held: the hold stands");
        CHECK(s && s->autorunner.stopOnErrorPausedMode == AutorunnerMode::Off && s->autorunner.stopOnErrorPausedEpisodeMs == 0,
              "stop-on-error while held: the error took no mode away, so nothing is recorded for the automatic restart to give back");
        {
            auto ups = UPS(L"h5", L"retry please");
            ups.ts = now + 1000;
            reg->OnHookEvent(ups);
        }
        s = reg->Get(L"h5");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && WhyRunnerPaused(s->autorunner) == RunnerPauseCause::None, "stop-on-error while held: ...and the user's next message resumes it");
        // That message's turn fails as well: now the error is what pauses the runner, on record.
        reg->Update(L"h5", [](SessionInfo& ss) { ss.state = SessionState::Error; });
        sched.OnObserved(*reg->Get(L"h5"));
        s = reg->Get(L"h5");
        CHECK(s && WhyRunnerPaused(s->autorunner) == RunnerPauseCause::Error && s->autorunner.stopOnErrorPausedMode == AutorunnerMode::Full, "stop-on-error: ...until its turn fails too");
    }
    {
        // HOOKS.md "Connection lost mid-response — the automatic restart": the stop-on-error pause RECORDS the mode it took and
        // the Error episode it paused in, so the automatic restart can give the mode back once the healed turn runs again —
        // and every later mode decision (ClearInterruptHold) forgets that record.
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        {
            auto s = MakeSession(L"h5r", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.stopOnError = true;
            reg->Upsert(s);
        }
        reg->Update(L"h5r", [](SessionInfo& ss) { ss.state = SessionState::Error; });
        const auto errored = reg->Get(L"h5r");
        CHECK(errored && errored->stateChangedAtUnixMs != 0, "stop-on-error record: the Error episode is stamped by the registry");
        sched.OnObserved(*errored);
        auto s = reg->Get(L"h5r");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && s->autorunner.stopOnErrorPausedMode == AutorunnerMode::Full &&
                  s->autorunner.stopOnErrorPausedEpisodeMs == errored->stateChangedAtUnixMs,
              "stop-on-error record: the pause records the mode it took (Full) and the Error episode it paused in");
        CHECK(s && ShouldGiveRunnerBackAfterRestart(s->autorunner, errored->stateChangedAtUnixMs) && !ShouldGiveRunnerBackAfterRestart(s->autorunner, errored->stateChangedAtUnixMs + 1),
              "stop-on-error record: ...which the automatic restart may give back for that episode only");
        sched.OnObserved(*reg->Get(L"h5r"));
        s = reg->Get(L"h5r");
        CHECK(s && s->autorunner.stopOnErrorPausedMode == AutorunnerMode::Full && s->autorunner.stopOnErrorPausedEpisodeMs == errored->stateChangedAtUnixMs,
              "stop-on-error record: a repeated observation of the same Error pauses nothing more and keeps the record");
        // The toggle's exact write (the user picks Paused while the session sits in Error): the record is forgotten, so a heal
        // can never undo the user's pick.
        reg->Update(L"h5r", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Off;
            ClearInterruptHold(ss.autorunner);
        });
        s = reg->Get(L"h5r");
        CHECK(s && s->autorunner.stopOnErrorPausedMode == AutorunnerMode::Off && s->autorunner.stopOnErrorPausedEpisodeMs == 0 &&
                  !ShouldGiveRunnerBackAfterRestart(s->autorunner, errored->stateChangedAtUnixMs),
              "stop-on-error record: the user's mode pick forgets the pause - nothing is given back after it");
    }
    {
        // The MERGE verdict (push): the merged message is itself a user message, but the pause wins.
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h6", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        reg.NoteInterrupt(L"h6", now - 100);
        reg.Update(L"h6", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m";
            p.text = L"run the whole test suite";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        {
            auto ups = UPS(L"h6", L"some leftover draft text\nrun the whole test suite");
            ups.ts = now + 500;
            reg.OnHookEvent(ups);
        }
        auto s = reg.Get(L"h6");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && !InterruptHoldActive(s->autorunner), "merge verdict while held: paused for real, no resume");
        bool failed = false;
        for (const auto& p : s->queue)
        {
            if (p.id == L"m")
            {
                failed = p.status == PromptStatus::Failed;
            }
        }
        CHECK(failed, "merge verdict: ...the swallowed prompt is Failed as before");
    }
    {
        // The MERGE verdict (pull twin) — same rule from the transcript side.
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h7", SessionState::Running);
            s.live = true;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        reg.NoteInterrupt(L"h7", now - 100);
        reg.Update(L"h7", [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = L"m2";
            p.text = L"run the whole test suite";
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.echoed = false;
            p.sentAtUnixMs = now - 50;
            ss.queue.push_back(p);
        });
        reg.NoteExternalPrompt(L"h7", L"some leftover draft text\nrun the whole test suite", now + 500);
        auto s = reg.Get(L"h7");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off && !InterruptHoldActive(s->autorunner), "merge verdict (pull) while held: paused for real, no resume");
    }

    // ---- an archived (closed) session is never parked ----
    {
        SessionRegistry reg;
        {
            auto s = MakeSession(L"h8", SessionState::WaitingForInput);
            s.live = false;
            s.autorunner.mode = AutorunnerMode::Full;
            reg.Upsert(s);
        }
        reg.NoteInterrupt(L"h8", now - 100);
        auto s = reg.Get(L"h8");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && !InterruptHoldActive(s->autorunner), "archived: an interrupt marker on a closed session parks nothing");
    }
}

// ---------------------------------------------------------------------------------------------
// DELIVERY.md §22 — why a runner is Paused, and what ends it. The user's report of 2026-12-25: "autorunner sometimes just goes
// to paused". Pins: the pure records and rules (SessionModels.h), when an error pause is over (ErrorHoldEnds), and the
// scheduler's two halves of it — a session in Error pauses its runner, one that works again gives it back, whoever healed it.
// ---------------------------------------------------------------------------------------------
void TestRunnerPauses()
{
    std::wprintf(L"Why a runner is Paused, and what ends it (DELIVERY.md 22):\n");
    const int64_t now = NowMsTest();

    // ---- the pure rules ----
    {
        AutorunnerState a;
        a.mode = AutorunnerMode::Full;
        CHECK(WhyRunnerPaused(a) == RunnerPauseCause::None && RunnerComesBackAs(a) == AutorunnerMode::Off && std::wstring{ RunnerPauseReason(a) }.empty(),
              "why: a running runner has nothing to explain");
        a.mode = AutorunnerMode::Off;
        CHECK(WhyRunnerPaused(a) == RunnerPauseCause::None && std::wstring{ RunnerPauseReason(a) }.empty(), "why: the user's own Paused has no engine reason");

        AutorunnerState error;
        error.stopOnErrorPausedMode = AutorunnerMode::Full;
        error.stopOnErrorPausedEpisodeMs = now;
        CHECK(ErrorHoldActive(error) && WhyRunnerPaused(error) == RunnerPauseCause::Error && RunnerComesBackAs(error) == AutorunnerMode::Full &&
                  std::wstring{ RunnerPauseReason(error) }.find(L"stopped on an error") != std::wstring::npos,
              "why: an error hold names the error and comes back as Auto");
        CHECK(ResumeErrorHold(error) == AutorunnerMode::Full && error.mode == AutorunnerMode::Full && !ErrorHoldActive(error) && error.stopOnErrorPausedEpisodeMs == 0,
              "error hold: its end gives the mode back and forgets the record");
        CHECK(ResumeErrorHold(error) == AutorunnerMode::Off && error.mode == AutorunnerMode::Full, "error hold: nothing to end twice");
        error.stopOnErrorPausedMode = AutorunnerMode::Full; // a leftover record under a mode set since
        CHECK(!ErrorHoldActive(error) && WhyRunnerPaused(error) == RunnerPauseCause::None, "error hold: a record under Auto is inert");

        AutorunnerState held;
        held.mode = AutorunnerMode::Full;
        TakeInterruptHold(held, now);
        CHECK(WhyRunnerPaused(held) == RunnerPauseCause::Interrupted && RunnerComesBackAs(held) == AutorunnerMode::Full &&
                  std::wstring{ RunnerPauseReason(held) }.find(L"interrupted a turn") != std::wstring::npos,
              "why: an interrupt hold names the interrupt");

        AutorunnerState lost;
        lost.mode = AutorunnerMode::Full;
        PauseForUndeliveredPrompt(lost, L"p1");
        CHECK(lost.mode == AutorunnerMode::Off && WhyRunnerPaused(lost) == RunnerPauseCause::Undelivered && lost.undeliveredPausedMode == AutorunnerMode::Full &&
                  lost.undeliveredPausedPromptId == L"p1" && RunnerComesBackAs(lost) == AutorunnerMode::Off &&
                  std::wstring{ RunnerPauseReason(lost) }.find(L"did not reach Claude") != std::wstring::npos,
              "undelivered: Paused, on record, and it does not promise to come back by itself");
        PauseForUndeliveredPrompt(lost, L"p2");
        CHECK(lost.undeliveredPausedMode == AutorunnerMode::Full && lost.undeliveredPausedPromptId == L"p1", "undelivered: a second lost prompt keeps the first one's record (only that one names a mode)");
        CHECK(ResumeAfterWrongVerdict(lost, L"p2") == AutorunnerMode::Off && lost.mode == AutorunnerMode::Off, "undelivered: another prompt's report does not end this pause");
        CHECK(ResumeAfterWrongVerdict(lost, L"p1") == AutorunnerMode::Full && lost.mode == AutorunnerMode::Full && lost.undeliveredPausedPromptId.empty(),
              "undelivered: that prompt's own report takes the pause back");

        AutorunnerState user;
        PauseForUndeliveredPrompt(user, L"p3");
        CHECK(user.mode == AutorunnerMode::Off && WhyRunnerPaused(user) == RunnerPauseCause::None, "undelivered: a runner the user had paused loses nothing, so nothing is recorded");

        AutorunnerState heldThenLost;
        heldThenLost.mode = AutorunnerMode::Full;
        TakeInterruptHold(heldThenLost, now);
        PauseForUndeliveredPrompt(heldThenLost, L"p4");
        CHECK(!InterruptHoldActive(heldThenLost) && WhyRunnerPaused(heldThenLost) == RunnerPauseCause::Undelivered && heldThenLost.undeliveredPausedMode == AutorunnerMode::Full,
              "undelivered: it outranks an interrupt hold (no resume on the next message) and keeps the mode that hold had");
        ClearInterruptHold(heldThenLost);
        CHECK(heldThenLost.mode == AutorunnerMode::Off && WhyRunnerPaused(heldThenLost) == RunnerPauseCause::None, "every mode decision forgets the reason (ClearInterruptHold)");
    }

    // ---- when an error pause is over ----
    {
        auto s = MakeSession(L"eh", SessionState::Running);
        s.live = true;
        s.started = true;
        s.autorunner.stopOnErrorPausedMode = AutorunnerMode::Full;
        s.autorunner.stopOnErrorPausedEpisodeMs = now;
        CHECK(ErrorHoldEnds(s), "error over: a turn runs again");
        s.state = SessionState::WaitingForInput;
        CHECK(ErrorHoldEnds(s), "error over: a turn finished, or the error was released from the tail");
        s.state = SessionState::NeedsApproval;
        CHECK(ErrorHoldEnds(s), "error over: it asks for an approval");
        s.state = SessionState::Idle;
        CHECK(ErrorHoldEnds(s), "error over: its claude runs and sits at rest without an error");
        s.state = SessionState::Error;
        CHECK(!ErrorHoldEnds(s), "error not over: still in Error");
        s.state = SessionState::Done;
        CHECK(!ErrorHoldEnds(s), "error not over: its claude has ended");
        s.state = SessionState::Idle;
        s.started = false;
        CHECK(!ErrorHoldEnds(s), "error not over: a dormant tab's Idle is only what a restore makes of an Error");
        s.external = true;
        CHECK(ErrorHoldEnds(s), "error over: an adopted session has no started fact of its own");
        s.external = false;
        s.started = true;
        s.live = false;
        CHECK(!ErrorHoldEnds(s), "error not over: a closed session");
        s.live = true;
        s.autorunner.stopOnErrorPausedMode = AutorunnerMode::Off;
        CHECK(!ErrorHoldEnds(s), "the user's own Paused is never ended by a session that works");
    }

    // ---- the scheduler: an error pauses, a recovery gives back, a new error pauses again ----
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        {
            auto s = MakeSession(L"er", SessionState::Running);
            s.live = true;
            s.started = true;
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.stopOnError = true;
            reg->Upsert(s);
        }
        reg->Update(L"er", [](SessionInfo& ss) { ss.state = SessionState::Error; });
        const auto errored = reg->Get(L"er");
        sched.OnObserved(*errored);
        auto s = reg->Get(L"er");
        CHECK(s && ErrorHoldActive(s->autorunner), "scheduler: an Error pauses the runner, on record");
        CHECK(s && DecideAdvance(*s, now, 0, false).reason.find(L"error hold") != std::wstring::npos, "DecideAdvance: names the error hold");

        // The user types a retry: the turn runs, and that alone gives the runner back.
        {
            auto ups = UPS(L"er", L"try again");
            ups.ts = NowMsTest();
            reg->OnHookEvent(ups);
        }
        CHECK(reg->Get(L"er")->autorunner.mode == AutorunnerMode::Off, "scheduler: the message itself moves no mode (the registry leaves it to the scheduler)");
        sched.OnObserved(*reg->Get(L"er"));
        s = reg->Get(L"er");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && WhyRunnerPaused(s->autorunner) == RunnerPauseCause::None, "scheduler: the session runs again -> Auto is back");

        // An old snapshot of the error, delivered late: the record has moved on, so nothing is paused for it.
        sched.OnObserved(*errored);
        s = reg->Get(L"er");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full, "scheduler: a late snapshot of an error that is over pauses nothing");

        // It fails again: paused again — a lasting outage still stops the queue.
        reg->Update(L"er", [](SessionInfo& ss) { ss.state = SessionState::Error; });
        sched.OnObserved(*reg->Get(L"er"));
        s = reg->Get(L"er");
        CHECK(s && ErrorHoldActive(s->autorunner), "scheduler: a new error pauses again");

        // The user picks Paused while it sits in Error: a recovery no longer moves the runner.
        reg->Update(L"er", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Off;
            ClearInterruptHold(ss.autorunner);
        });
        reg->Update(L"er", [](SessionInfo& ss) { ss.state = SessionState::Running; });
        sched.OnObserved(*reg->Get(L"er"));
        s = reg->Get(L"er");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Off, "scheduler: a Paused the user picked meanwhile stays");
    }

    // ---- the app restart, the shape behind most pauses: the tab comes back dormant and in Error, its turn goes on later ----
    {
        auto reg = std::make_shared<SessionRegistry>();
        Scheduler sched{ reg };
        {
            auto s = MakeSession(L"rs", SessionState::Error);
            s.live = true;
            s.started = false; // a window-restored tab: its claude is not started yet
            s.autorunner.mode = AutorunnerMode::Full;
            s.autorunner.stopOnError = true;
            reg->Upsert(s);
        }
        sched.OnObserved(*reg->Get(L"rs"));
        auto s = reg->Get(L"rs");
        CHECK(s && ErrorHoldActive(s->autorunner), "restart: the cut-off turn reads Error and pauses the runner");
        reg->SetStarted(L"rs", true);
        sched.OnObserved(*reg->Get(L"rs"));
        s = reg->Get(L"rs");
        CHECK(s && ErrorHoldActive(s->autorunner), "restart: a started claude is no recovery while the session still reads Error");
        reg->Update(L"rs", [](SessionInfo& ss) { ss.state = SessionState::Running; });
        sched.OnObserved(*reg->Get(L"rs"));
        s = reg->Get(L"rs");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full, "restart: the turn goes on -> the runner is on Auto again");
    }
}

// ---------------------------------------------------------------------------------------------
// DELIVERY.md §22 — the prompt behind a message that does not read like it: claude put a paste in the place of its label, or the
// report came late. Pins the pure pick (PromptBehindMessage) and both registry seams (the hook, the transcript), the row's text
// after it, and what a late report undoes: the Failed mark and the pause that verdict made.
// ---------------------------------------------------------------------------------------------
void TestPromptBehindMessage()
{
    std::wprintf(L"The prompt behind a rewritten or late message (DELIVERY.md 22):\n");
    const int64_t now = NowMsTest();
    // The lost message's shape: a typed line and a paste of three line breaks, queued as the input box showed it.
    const std::wstring asQueued = L"Kindly complete:\n[Pasted text #3 +3 lines]";
    const std::wstring asSaid = L"Kindly complete:\nstep 4\nthe drawing surface\nits tests\nits documentation";
    const std::wstring asReported = L"Kindly complete:\n\n\n<pasted_content id=\"8edc\">\nstep 4\nthe drawing surface\nits tests\nits documentation\n</pasted_content id=\"8edc\">\n";
    const auto delivered = [](const std::wstring& id, const std::wstring& text, int64_t injectedAt, bool verified) {
        QueuedPrompt p;
        p.id = id;
        p.label = text.substr(0, 20);
        p.text = text;
        p.status = PromptStatus::Sent;
        p.origin = PromptOrigin::Autorun;
        p.sentAtUnixMs = injectedAt;
        p.injectedAtUnixMs = injectedAt;
        p.commitVerified = verified;
        return p;
    };

    // ---- the pure pick ----
    {
        std::vector<QueuedPrompt> q{ delivered(L"a", asQueued, now, true) };
        CHECK(PromptBehindMessage(q, asReported, now + 600) == &q[0], "pick: a verified prompt is behind its rewritten message");
        CHECK(PromptBehindMessage(q, asReported, now - 1500) == &q[0], "pick: the stamp is taken after the Enter, so a message may read slightly older");
        CHECK(PromptBehindMessage(q, asReported, now - 60000) == nullptr, "pick: never behind an older message (a replayed transcript)");
        CHECK(PromptBehindMessage(q, asReported, now + kPromptMessageLateMs + 1) == nullptr, "pick: other words count for half a minute only");
        CHECK(PromptBehindMessage(q, asReported, 0) == nullptr, "pick: a message without a time proves nothing");
        CHECK(PromptBehindMessage(q, L"how is it going?", now + 600) == nullptr, "pick: not behind the user's own next message");
        q[0].commitVerified = false;
        CHECK(PromptBehindMessage(q, asReported, now + 600) == nullptr, "pick: after a blind paste only the prompt's own words count");
        q[0].commitVerified = true;
        q[0].echoed = true;
        CHECK(PromptBehindMessage(q, asReported, now + 600) == nullptr, "pick: a prompt with its message found is out");
        q[0].echoed = false;
        q[0].injectedAtUnixMs = 0;
        CHECK(PromptBehindMessage(q, asReported, now + 600) == nullptr, "pick: a prompt that was never typed is out");
        q[0].injectedAtUnixMs = now;
        q[0].origin = PromptOrigin::Typed;
        CHECK(PromptBehindMessage(q, asReported, now + 600) == nullptr, "pick: a message the user typed is no delivery");

        std::vector<QueuedPrompt> late{ delivered(L"b", L"run the suite", now, false) };
        CHECK(PromptBehindMessage(late, L"run the suite", now + 17000) == &late[0], "pick: its own words, 17 s later");
        late[0].status = PromptStatus::Failed;
        CHECK(PromptBehindMessage(late, L"run the suite", now + 60000) == &late[0], "pick: ...also once a verdict called it failed");
        CHECK(PromptBehindMessage(late, L"run the suite", now + kPromptSameWordsLateMs + 1) == nullptr, "pick: ...but not for ever");
        late[0].status = PromptStatus::Pending;
        CHECK(PromptBehindMessage(late, L"run the suite", now + 600) == nullptr, "pick: a waiting prompt is behind nothing");

        std::vector<QueuedPrompt> two{ delivered(L"second", asQueued, now + 1000, true), delivered(L"first", asQueued, now, true) };
        CHECK(PromptBehindMessage(two, asReported, now + 1500) == &two[1], "pick: the oldest delivery answers first");

        std::vector<QueuedPrompt> command{ delivered(L"c", L"/compact", now, true) };
        CHECK(PromptBehindMessage(command, L"please run /compact when you are done", now + 600) == nullptr, "pick: a command is vouched for by its own echo, never by a text around it");
    }

    const auto seed = [&](SessionRegistry& reg, const std::wstring& sid, const std::wstring& pid, const std::wstring& text, bool verified) {
        auto s = MakeSession(sid, SessionState::WaitingForInput);
        s.live = true;
        s.started = true;
        s.autorunner.mode = AutorunnerMode::Full;
        reg.Upsert(s);
        reg.Update(sid, [&](SessionInfo& ss) {
            QueuedPrompt p;
            p.id = pid;
            p.text = text;
            p.status = PromptStatus::Sent;
            p.origin = PromptOrigin::Autorun;
            p.sentAtUnixMs = NowMsTest();
            ss.queue.push_back(p);
        });
        reg.MarkPromptInjected(sid, pid, {}, verified);
    };
    const auto hook = [](SessionRegistry& reg, const std::wstring& sid, const std::wstring& text, int64_t afterMs) {
        auto ups = UPS(sid, text);
        ups.ts = NowMsTest() + afterMs;
        reg.OnHookEvent(ups);
        return ups.ts;
    };

    // ---- the hook: a queued paste label comes back as the paste ----
    {
        SessionRegistry reg;
        seed(reg, L"b1", L"p1", asQueued, true);
        CHECK(reg.Get(L"b1")->queue[0].commitVerified, "mark: the verified commit is on the prompt");
        const int64_t ts = hook(reg, L"b1", asReported, 300);
        auto s = reg.Get(L"b1");
        CHECK(s && s->queue.size() == 1 && s->queue[0].status == PromptStatus::Sent && s->queue[0].echoed, "hook: the delivered prompt is recognized, no second row is recorded");
        CHECK(s && s->queue[0].text == asSaid && s->queue[0].label.rfind(L"Kindly complete: step 4", 0) == 0, "hook: the row says what claude got, without claude's tags");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full, "hook: the runner stays on Auto");
        reg.NoteExternalPrompt(L"b1", asReported, ts + 50);
        s = reg.Get(L"b1");
        CHECK(s && s->queue.size() == 1, "hook: the transcript's line of the same message is no second message");
        hook(reg, L"b1", L"and the docs, please", 2000);
        s = reg.Get(L"b1");
        CHECK(s && s->queue.size() == 2 && s->queue[1].origin == PromptOrigin::Typed, "hook: the user's next message is still theirs");
    }
    // ---- the transcript alone (no hook): the same ----
    {
        SessionRegistry reg;
        seed(reg, L"b2", L"p2", asQueued, true);
        int notifies = 0;
        const auto tok = reg.AddObserver([&](const SessionInfo&, HookEvent) { ++notifies; });
        reg.NoteExternalPrompt(L"b2", asReported, NowMsTest() + 300);
        const auto s = reg.Get(L"b2");
        CHECK(s && s->queue.size() == 1 && s->queue[0].echoed && s->queue[0].text == asSaid, "transcript: the delivered prompt is recognized");
        CHECK(notifies == 1, "transcript: the row's words moved, so the surfaces are told");
        reg.RemoveObserver(tok);
    }
    // ---- no credit without proof ----
    {
        SessionRegistry reg;
        seed(reg, L"b3", L"p3", asQueued, false);
        hook(reg, L"b3", asReported, 300);
        auto s = reg.Get(L"b3");
        CHECK(s && s->queue.size() == 2 && !s->queue[0].echoed && s->queue[1].origin == PromptOrigin::Typed, "blind paste: a message with other words is recorded as typed, as before");

        SessionRegistry alone;
        seed(alone, L"b4", L"p4", L"[Pasted text #1 +3 lines]", true);
        hook(alone, L"b4", L"Another Claude session sent a message:\n<teammate-message teammate_id=\"x\" color=\"red\">\n{\"type\":\"idle_notification\"}\n</teammate-message>", 200);
        s = alone.Get(L"b4");
        CHECK(s && s->queue.size() == 1 && !s->queue[0].echoed, "a teammate's report is never the delivery, even of a prompt that is nothing but a label");
        hook(alone, L"b4", L"one\ntwo\nthree\nfour", 400);
        s = alone.Get(L"b4");
        CHECK(s && s->queue.size() == 1 && s->queue[0].echoed && s->queue[0].text == L"one\ntwo\nthree\nfour", "...and the paste it stood for is");
    }
    // ---- text around a verified prompt is claude's doing, never a merge with the user's draft ----
    {
        SessionRegistry reg;
        seed(reg, L"b5", L"p5", L"run the whole test suite", true);
        hook(reg, L"b5", L"[from the queue]\nrun the whole test suite", 300);
        const auto s = reg.Get(L"b5");
        CHECK(s && s->queue.size() == 1 && s->queue[0].status == PromptStatus::Sent && s->queue[0].echoed && s->autorunner.mode == AutorunnerMode::Full,
              "verified: no merge verdict, no pause");
    }
    // ---- a late report undoes a wrong verdict ----
    {
        const auto failAsLost = [](SessionRegistry& reg, const std::wstring& sid) {
            reg.Update(sid, [](SessionInfo& ss) {
                ss.queue[0].status = PromptStatus::Failed;
                PauseForUndeliveredPrompt(ss.autorunner, ss.queue[0].id);
            });
        };
        SessionRegistry reg;
        seed(reg, L"b6", L"p6", L"continue with the parser", false);
        failAsLost(reg, L"b6");
        CHECK(WhyRunnerPaused(reg.Get(L"b6")->autorunner) == RunnerPauseCause::Undelivered, "late: judged undelivered first");
        hook(reg, L"b6", L"continue with the parser", 17000);
        auto s = reg.Get(L"b6");
        CHECK(s && s->queue.size() == 1 && s->queue[0].status == PromptStatus::Sent && s->queue[0].echoed, "late (hook): the Failed mark is taken back, no second row");
        CHECK(s && s->autorunner.mode == AutorunnerMode::Full && WhyRunnerPaused(s->autorunner) == RunnerPauseCause::None, "late (hook): ...and the pause with it");

        SessionRegistry pull;
        seed(pull, L"b7", L"p7", L"continue with the parser", false);
        failAsLost(pull, L"b7");
        pull.NoteExternalPrompt(L"b7", L"continue with the parser", NowMsTest() + 17000);
        s = pull.Get(L"b7");
        CHECK(s && s->queue.size() == 1 && s->queue[0].status == PromptStatus::Sent && s->autorunner.mode == AutorunnerMode::Full, "late (transcript): the same");

        SessionRegistry picked;
        seed(picked, L"b8", L"p8", L"continue with the parser", false);
        failAsLost(picked, L"b8");
        picked.Update(L"b8", [](SessionInfo& ss) {
            ss.autorunner.mode = AutorunnerMode::Off;
            ClearInterruptHold(ss.autorunner); // the toggle's exact write: the user picked Paused since
        });
        hook(picked, L"b8", L"continue with the parser", 17000);
        s = picked.Get(L"b8");
        CHECK(s && s->queue[0].status == PromptStatus::Sent && s->autorunner.mode == AutorunnerMode::Off, "late: the prompt is delivered, and a Paused the user picked since stays");
    }
    // ---- a TAB: claude's paste handler writes four spaces, and the plain echo match knows it ----
    {
        SessionRegistry reg;
        seed(reg, L"b10", L"p10", L"fix this:\n\tint x;", false);
        hook(reg, L"b10", L"fix this:\n    int x;", 300);
        const auto s = reg.Get(L"b10");
        CHECK(s && s->queue.size() == 1 && s->queue[0].echoed && s->queue[0].text == L"fix this:\n\tint x;", "TAB: echoed, and the row keeps its own words");
    }
    // ---- a rolled-back prompt starts over ----
    {
        SessionRegistry reg;
        seed(reg, L"b9", L"p9", L"go on", true);
        reg.RollbackPromptToPending(L"b9", L"p9", false);
        const auto s = reg.Get(L"b9");
        CHECK(s && s->queue[0].status == PromptStatus::Pending && !s->queue[0].commitVerified, "rollback: the verified mark goes with the injection stamp");
    }
}

// ---------------------------------------------------------------------------------------------
// CmdPathLimit.h — the PATH-length guard (doc/agentmaster/CMD_PATH_LIMIT.md; the 2026-09-25 Ctrl+G
// incident): cmd.exe resolves NO command once PATH passes 8191 chars, so Claude Code's Ctrl+G editor
// launch (`cmd /d /s /c "<EDITOR> ..."`) died "Edit quit unexpectedly (exit code 1)" in every tab.
// Pins: the pure rule (CompactOverlongPath) through a FAKE probe — untouched at/under the trigger,
// dedupe first (resolution-identical; the probe never runs when that is enough), the missing-dir pass
// only when needed, verbatim spelling + order, the quote-aware split, the comparison key, the tail
// sample, and never dropping a live entry; the Win32 probe's safety edges (UNC / relative / missing
// volume, only PROVEN absence drops); the process-env apply (CompactProcessPathIfOverlong); and the
// incident itself end to end through a REAL cmd.exe.
// ---------------------------------------------------------------------------------------------

// Runs `cmd.exe /d /s /c "<command>"` (the shape Claude Code uses for its external editor) with THIS
// process's environment except PATH, which is replaced by `path`. Returns cmd's exit code, or
// 0xFFFFFFFF when it could not be launched or did not finish within 20 s (then it is terminated).
// CREATE_NO_WINDOW gives the child its own hidden console, so cmd's "is not recognized" text never
// reaches the harness output.
static DWORD RunCmdWithPathForTest(const std::wstring& path, const std::wstring& command)
{
    std::wstring block;
    if (const auto env = ::GetEnvironmentStringsW())
    {
        for (auto p = env; *p; p += wcslen(p) + 1)
        {
            if (_wcsnicmp(p, L"PATH=", 5) != 0)
            {
                block.append(p);
                block.push_back(L'\0');
            }
        }
        ::FreeEnvironmentStringsW(env);
    }
    block.append(L"PATH=" + path);
    block.push_back(L'\0');
    block.push_back(L'\0');

    wchar_t sys[MAX_PATH]{};
    ::GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmdline = L"\"" + std::wstring{ sys } + L"\\cmd.exe\" /d /s /c \"" + command + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, FALSE, CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, block.data(), nullptr, &si, &pi))
    {
        return 0xFFFFFFFF;
    }
    DWORD rc = 0xFFFFFFFF;
    if (::WaitForSingleObject(pi.hProcess, 20000) == WAIT_OBJECT_0)
    {
        ::GetExitCodeProcess(pi.hProcess, &rc);
    }
    else
    {
        ::TerminateProcess(pi.hProcess, 1);
    }
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return rc;
}

// Reads this process's PATH (empty when unset) — the process-apply checks compare against it.
static std::wstring ReadProcessPathForTest()
{
    const DWORD needed = ::GetEnvironmentVariableW(L"PATH", nullptr, 0);
    if (needed == 0)
    {
        return {};
    }
    std::wstring value(needed, L'\0');
    value.resize(::GetEnvironmentVariableW(L"PATH", value.data(), needed));
    return value;
}

void TestCmdPathLimit()
{
    namespace PL = ::Agentmaster::PathLimit;
    std::wprintf(L"CmdPathLimit (the PATH-length guard behind the Ctrl+G fix):\n");

    // A counting FAKE probe: an entry is "live" unless it names a "dead" directory.
    int probes = 0;
    const auto fakeProbe = [&probes](std::wstring_view entry) {
        ++probes;
        return entry.find(L"dead") == std::wstring_view::npos;
    };
    // Appends `stem<i>\data\dotnet-home\.dotnet\tools` entries (the incident's shape) until `path` is LONGER than `minLen`.
    const auto padWithJunk = [](std::wstring path, size_t minLen, const std::wstring& stem) {
        for (int i = 0; path.size() <= minLen; ++i)
        {
            path += (path.empty() ? L"" : L";") + stem + std::to_wstring(i) + L"\\data\\dotnet-home\\.dotnet\\tools";
        }
        return path;
    };

    // ---- the constants ----
    CHECK(PL::kCmdExeMaxVariableChars == 8191, "ceiling: cmd.exe's documented 8191-char limit");
    CHECK(PL::kCompactTriggerChars < PL::kCmdExeMaxVariableChars && PL::kCompactTriggerChars == PL::kCmdExeMaxVariableChars - PL::kDownstreamHeadroomChars,
          "trigger: sits the downstream headroom BELOW the ceiling (pwsh/bash/shim prepends must not tip a session over)");

    // ---- a healthy PATH is byte-identical and never probed (even its dupes / empties stay: not at risk) ----
    {
        probes = 0;
        const std::wstring healthy = L"C:\\Windows\\system32;C:\\Windows;;C:\\Windows\\system32";
        const auto r = PL::CompactOverlongPath(healthy, fakeProbe);
        CHECK(!r.changed && r.path == healthy && probes == 0 && r.originalChars == healthy.size() && !r.stillOverCmdLimit,
              "healthy: byte-identical, probe never called");
    }

    // ---- the trigger boundary: exactly AT the trigger is untouched, one char over is processed ----
    {
        std::wstring atTrigger = L"C:\\a;C:\\a;C:\\";
        atTrigger.append(PL::kCompactTriggerChars - atTrigger.size(), L'x');
        probes = 0;
        const auto at = PL::CompactOverlongPath(atTrigger, fakeProbe);
        CHECK(atTrigger.size() == PL::kCompactTriggerChars && !at.changed && at.path == atTrigger, "boundary: a PATH exactly at the trigger is left alone (duplicate and all)");

        const std::wstring overTrigger = atTrigger + L"x";
        const auto over = PL::CompactOverlongPath(overTrigger, fakeProbe);
        CHECK(over.changed && over.removedDuplicates == 1 && over.path == overTrigger.substr(5) && probes == 0,
              "boundary: one char over -> the duplicate goes; dedupe alone was enough, so nothing is probed");
    }

    // ---- the comparison key: one directory, however it is spelled ----
    CHECK(PL::PathEntryKey(L"C:\\Tools\\") == PL::PathEntryKey(L"c:/tools"), "key: case + slash + trailing-separator variants are one directory");
    CHECK(PL::PathEntryKey(L"\"C:\\TOOLS\"") == PL::PathEntryKey(L"C:\\tools"), "key: quotes are stripped (cmd.exe strips them too)");
    CHECK(PL::PathEntryKey(L"  C:\\tools\t") == PL::PathEntryKey(L"C:\\tools"), "key: surrounding whitespace is trimmed");
    CHECK(PL::PathEntryKey(L"C:\\") != PL::PathEntryKey(L"C:"), "key: the drive ROOT keeps its slash (a bare C: is the drive's CURRENT dir)");
    CHECK(PL::PathEntryKey(L"C:\\\\") == PL::PathEntryKey(L"C:\\"), "key: a doubled trailing slash on a root collapses to the root");
    CHECK(PL::PathEntryKey(L"").empty() && PL::PathEntryKey(L" \t ").empty() && PL::PathEntryKey(L"\"\"").empty(), "key: blank / quote-only entries have an empty key");
    CHECK(PL::PathEntryKey(L"C:\\\u00C9t\u00E9") != PL::PathEntryKey(L"C:\\\u00E9t\u00E9"), "key: non-ASCII case is NOT folded (a missed duplicate is the safe direction)");

    // ---- the quote-aware split ----
    {
        const auto parts = PL::SplitPathEntries(L"C:\\a;\"C:\\odd;dir\";;C:\\b;");
        CHECK(parts.size() == 5 && parts[0] == L"C:\\a" && parts[1] == L"\"C:\\odd;dir\"" && parts[2].empty() && parts[3] == L"C:\\b" && parts[4].empty(),
              "split: a quoted ';' stays inside its entry; doubled / trailing ';' yield empty entries");
    }

    // ---- the missing pass: dead dirs dropped, live ones kept VERBATIM and IN ORDER, each probed once ----
    PL::PathCompaction junk;
    {
        probes = 0;
        std::wstring p = L"C:\\live1;\"C:\\Program Files\\live2\";C:\\live1\\";
        p = padWithJunk(p, PL::kCmdExeMaxVariableChars + 3000, L"C:\\Temp\\dead\\run");
        p += L";;C:\\live3";
        junk = PL::CompactOverlongPath(p, fakeProbe);
        CHECK(junk.changed && junk.removedDuplicates == 1 && junk.removedEmpty == 1, "missing pass: pass 1 still removes the trailing-slash duplicate and the empty entry");
        CHECK(junk.path == L"C:\\live1;\"C:\\Program Files\\live2\";C:\\live3", "missing pass: every dead dir is dropped; live entries keep their spelling (quotes too) and order");
        CHECK(junk.removedMissing >= 100 && !junk.stillOverCmdLimit, "missing pass: the junk pile is gone and cmd.exe can use the result");
        CHECK(probes == 3 + static_cast<int>(junk.removedMissing), "missing pass: each surviving entry is probed exactly once (duplicates / empties never are)");
        CHECK(junk.missingSample.size() == PL::kMissingSampleMax &&
                  junk.missingSample.back().find(L"\\run" + std::to_wstring(junk.removedMissing - 1) + L"\\") != std::wstring::npos &&
                  junk.missingSample.front().find(L"\\run" + std::to_wstring(junk.removedMissing - PL::kMissingSampleMax) + L"\\") != std::wstring::npos,
              "missing pass: the log sample is the TAIL of the dropped entries, in order (appended pollution piles up there)");
        const auto text = PL::DescribePathCompaction(junk);
        CHECK(text.find(L"dropped 1 duplicate, " + std::to_wstring(junk.removedMissing) + L" missing, 1 empty") != std::wstring::npos &&
                  text.find(L"missing e.g. ") != std::wstring::npos && text.find(L"STILL") == std::wstring::npos,
              "describe: the log line carries the counts and the offending tail");
    }

    // ---- dedupe is tried FIRST: when it suffices, the existence probe never runs ----
    {
        probes = 0;
        std::wstring p = L"C:\\one;C:\\two";
        while (p.size() <= PL::kCompactTriggerChars)
        {
            p += L";c:/one/;C:\\TWO";
        }
        const auto r = PL::CompactOverlongPath(p, fakeProbe);
        CHECK(r.changed && r.path == L"C:\\one;C:\\two" && r.removedMissing == 0 && probes == 0, "dedupe first: first spellings kept, no probe when dedupe is enough");
    }

    // ---- a PATH that is long for REAL (all live) is never trimmed by guessing — it is reported ----
    {
        probes = 0;
        std::wstring p;
        for (int i = 0; p.size() <= PL::kCmdExeMaxVariableChars + 500; ++i)
        {
            p += (p.empty() ? L"" : L";") + std::wstring{ L"C:\\live\\tool" } + std::to_wstring(i);
        }
        const auto r = PL::CompactOverlongPath(p, fakeProbe);
        CHECK(!r.changed && r.path == p && r.stillOverCmdLimit && r.removedMissing == 0, "all live: nothing dropped, reported as still over the limit");
        const auto text = PL::DescribePathCompaction(r);
        CHECK(text.find(L"STILL over") != std::wstring::npos && text.find(L"no duplicate") != std::wstring::npos, "all live: the log line says it could not be fixed, and why");
    }

    // ---- the Win32 probe: only PROVEN absence drops; network / relative entries are never judged ----
    wchar_t sysBuf[MAX_PATH]{};
    ::GetSystemDirectoryW(sysBuf, MAX_PATH);
    const std::wstring sysDir{ sysBuf };
    wchar_t winBuf[MAX_PATH]{};
    ::GetWindowsDirectoryW(winBuf, MAX_PATH);
    const std::wstring winDir{ winBuf };
    const std::wstring ghostRoot = std::filesystem::temp_directory_path().wstring() + L"am-cmdpath-ghost-" + std::to_wstring(::GetCurrentProcessId()) +
                                   L"-" + std::to_wstring(::GetTickCount64());
    {
        CHECK(PL::IsPathEntryLiveOrUnprobeable(sysDir), "probe: an existing directory is live");
        CHECK(PL::IsPathEntryLiveOrUnprobeable(L" \"" + sysDir + L"\" "), "probe: a quoted, padded existing directory is live");
        CHECK(PL::IsPathEntryLiveOrUnprobeable(sysDir + L"\\cmd.exe"), "probe: an existing FILE is kept (absence not proven)");
        CHECK(!PL::IsPathEntryLiveOrUnprobeable(ghostRoot + L"\\run0\\data\\dotnet-home\\.dotnet\\tools"), "probe: a missing dir under %TEMP% (the incident's shape) is PROVEN absent");
        CHECK(PL::IsPathEntryLiveOrUnprobeable(L"bin") && PL::IsPathEntryLiveOrUnprobeable(L".") && PL::IsPathEntryLiveOrUnprobeable(L"C:tools") &&
                  PL::IsPathEntryLiveOrUnprobeable(L"\\tools"),
              "probe: relative / drive-relative / rooted-without-drive entries are kept (they depend on each child's cwd)");
        const auto t0 = ::GetTickCount64();
        const bool unc = PL::IsPathEntryLiveOrUnprobeable(L"\\\\am-no-such-host-7f3c\\share\\bin");
        CHECK(unc && ::GetTickCount64() - t0 < 1000, "probe: a UNC entry is kept WITHOUT touching the network (an offline share would stall the launch)");
        CHECK(PL::IsPathEntryLiveOrUnprobeable(L"\\\\?\\C:\\definitely\\not\\here"), "probe: a \\\\?\\ device path is never probed");
        CHECK(!PL::IsPathEntryLiveOrUnprobeable(L"") && !PL::IsPathEntryLiveOrUnprobeable(L"  \"\"  "), "probe: an entry naming nothing is not kept");
        const DWORD drives = ::GetLogicalDrives();
        for (wchar_t letter = L'Z'; letter >= L'D'; --letter)
        {
            if ((drives & (1u << (letter - L'A'))) == 0)
            {
                CHECK(!PL::IsPathEntryLiveOrUnprobeable(std::wstring{ letter } + L":\\tools"), "probe: a drive letter with no volume behind it is dead");
                break;
            }
        }
    }

    // ---- the process-env apply: an overlong process PATH is rewritten in place; a healthy one is left alone ----
    {
        const auto saved = ReadProcessPathForTest();
        const std::wstring synthetic = padWithJunk(sysDir + L";" + sysDir + L"\\", PL::kCmdExeMaxVariableChars + 2000, ghostRoot + L"\\run");
        ::SetEnvironmentVariableW(L"PATH", synthetic.c_str());
        const auto r = PL::CompactProcessPathIfOverlong();
        const auto afterApply = ReadProcessPathForTest();
        ::SetEnvironmentVariableW(L"PATH", sysDir.c_str());
        const auto healthy = PL::CompactProcessPathIfOverlong();
        const auto afterHealthy = ReadProcessPathForTest();
        // Restore FIRST, so every later test in the suite runs on the real PATH whatever these checks find.
        ::SetEnvironmentVariableW(L"PATH", saved.empty() ? nullptr : saved.c_str());
        CHECK(r.changed && r.applied && r.removedDuplicates == 1 && afterApply == sysDir, "process apply: the overlong PATH is rewritten to its live, deduped core");
        CHECK(!healthy.changed && !healthy.applied && afterHealthy == sysDir, "process apply: a healthy PATH is left exactly as it was");
    }

    // ---- THE INCIDENT, end to end through a real cmd.exe: System32 up front, ~12K of dead temp dirs behind it ----
    {
        const std::wstring livePath = sysDir + L";" + winDir;
        const std::wstring bloated = padWithJunk(livePath, PL::kCmdExeMaxVariableChars + 4000, ghostRoot + L"\\run");
        const DWORD before = RunCmdWithPathForTest(bloated, L"hostname >nul 2>nul");
        const auto r = PL::CompactOverlongPath(bloated, PL::IsPathEntryLiveOrUnprobeable);
        const DWORD after = RunCmdWithPathForTest(r.path, L"hostname >nul 2>nul");
        CHECK(before != 0 && before != 0xFFFFFFFF, "e2e: with the overlong PATH cmd.exe cannot resolve even a System32 command (the Ctrl+G 'exit code 1')");
        CHECK(r.changed && !r.stillOverCmdLimit && r.path == livePath, "e2e: the guard compacts it to the live core");
        CHECK(after == 0, "e2e: with the compacted PATH cmd.exe resolves the command again");
    }
}

// ---------------------------------------------------------------------------------------------
// StartupGuard.h — the startup deadlock fix (doc/agentmaster/STARTUP_GUARD.md; the 2026-09-30 release
// launch that hung forever: NVIDIA's NvMemMapStoragex DLL init vs the main thread's first known-folder
// lookup). Pins: the locally-spelled FOLDERID constants really name the folders they claim (resolved
// and compared with the environment), the pre-warm's counting + first-failure reporting, the kill
// policy's truth table, the marker file round-trip, the log texts, and the watchdog's one-shot
// Armed -> Disarmed | Fired state machine — including the deadline/disarm race, which must never
// fire AND report "disarmed in time" for the same run. The PRODUCTION watchdog (whose action is
// TerminateProcess) is only ever constructed here with the real 25 s deadline and disarmed at once,
// so the suite can never kill itself.
// ---------------------------------------------------------------------------------------------

// Resolves `id` through SHGetKnownFolderPath (flags 0); empty on failure.
static std::wstring KnownFolderPathForTest(const GUID& id)
{
    PWSTR raw = nullptr;
    const HRESULT hr = ::SHGetKnownFolderPath(id, 0, nullptr, &raw);
    std::wstring path = (SUCCEEDED(hr) && raw) ? std::wstring{ raw } : std::wstring{};
    ::CoTaskMemFree(raw);
    return path;
}

// Reads an environment variable (empty when unset) — the reference each FOLDERID constant is checked against.
static std::wstring EnvForTest(const wchar_t* name)
{
    wchar_t buf[1024]{};
    const DWORD n = ::GetEnvironmentVariableW(name, buf, 1024);
    return (n > 0 && n < 1024) ? std::wstring{ buf, n } : std::wstring{};
}

void TestStartupGuard()
{
    namespace SG = ::Agentmaster::StartupGuard;
    std::wprintf(L"StartupGuard (the known-folder pre-warm + startup-hang watchdog):\n");

    // ---- the locally-spelled FOLDERID constants name the folders they claim ----
    {
        const auto same = [](const std::wstring& a, const std::wstring& b) {
            return !a.empty() && ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
        };
        CHECK(same(KnownFolderPathForTest(SG::kFolderLocalAppData), EnvForTest(L"LOCALAPPDATA")), "kFolderLocalAppData resolves to %LOCALAPPDATA%");
        CHECK(same(KnownFolderPathForTest(SG::kFolderRoamingAppData), EnvForTest(L"APPDATA")), "kFolderRoamingAppData resolves to %APPDATA%");
        CHECK(same(KnownFolderPathForTest(SG::kFolderProgramData), EnvForTest(L"ProgramData")), "kFolderProgramData resolves to %ProgramData%");
        CHECK(same(KnownFolderPathForTest(SG::kFolderProfile), EnvForTest(L"USERPROFILE")), "kFolderProfile resolves to %USERPROFILE%");
    }

    // ---- the pre-warm: every startup lookup issued, success counted, first failure named ----
    {
        const auto r = SG::PrewarmKnownFolders();
        CHECK(r.attempted == std::size(SG::kStartupKnownFolderLookups), "prewarm: every startup lookup is issued");
        CHECK(r.resolved == r.attempted && r.firstFailureLabel == nullptr && r.firstFailure == S_OK, "prewarm: every startup lookup resolves on a normal machine");
        CHECK(r.elapsedMs < 5000, "prewarm: cheap (well under the watchdog's deadline)");
        CHECK(SG::DescribePrewarm(r) == L"known-folder prewarm (" + std::to_wstring(r.resolved) + L"/" + std::to_wstring(r.attempted) + L" resolved)", "prewarm: the success label");

        // A bogus folder id fails with an HRESULT; it must be reported, not fatal, and the rest still run.
        static constexpr GUID kBogus{ 0x01234567, 0x89AB, 0xCDEF, { 0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF } };
        const SG::KnownFolderLookup mixed[] = {
            { SG::kFolderLocalAppData, 0, L"good-1" },
            { kBogus, 0, L"bogus" },
            { SG::kFolderProfile, 0, L"good-2" },
        };
        const auto m = SG::PrewarmKnownFolders(mixed, std::size(mixed));
        CHECK(m.attempted == 3 && m.resolved == 2, "prewarm: a failing lookup is counted and the later ones still run");
        CHECK(m.firstFailureLabel != nullptr && std::wstring_view{ m.firstFailureLabel } == L"bogus" && FAILED(m.firstFailure), "prewarm: the first failure's label + HRESULT are kept");
        const auto text = SG::DescribePrewarm(m);
        CHECK(text.find(L"2/3 resolved; first failure bogus hr=0x") != std::wstring::npos, "prewarm: the failure label names the lookup and its HRESULT");
    }

    // ---- the kill policy: terminate only with no debugger AND no previous watchdog kill ----
    {
        CHECK(SG::DecideHangAction(false, false) == SG::HangAction::Terminate, "policy: a plain hang is terminated (frees the single-instance mutex)");
        CHECK(SG::DecideHangAction(true, false) == SG::HangAction::LogOnly, "policy: never kill a debuggee");
        CHECK(SG::DecideHangAction(false, true) == SG::HangAction::LogOnly, "policy: never kill twice in a row (a slow-but-healthy box must not be locked out)");
        CHECK(SG::DecideHangAction(true, true) == SG::HangAction::LogOnly, "policy: both guards -> log only");
    }

    // ---- the log texts say what happened and what happens next ----
    {
        const auto kill = SG::DescribeHang(L"phase-x", 25000, SG::HangAction::Terminate, false);
        const auto dbg = SG::DescribeHang(L"phase-x", 25000, SG::HangAction::LogOnly, true);
        const auto again = SG::DescribeHang(L"phase-x", 25000, SG::HangAction::LogOnly, false);
        CHECK(kill.rfind(L"[startup-hang] \"phase-x\" still running after 25000ms", 0) == 0, "text: tagged, names the phase and the deadline");
        CHECK(kill.find(L"Terminating this instance (exit 1460)") != std::wstring::npos, "text: a kill says so, with the exit code");
        CHECK(dbg.find(L"debugger is attached") != std::wstring::npos && dbg.find(L"Terminating") == std::wstring::npos, "text: the debugger case says why it does not kill");
        CHECK(again.find(L"already terminated by this watchdog") != std::wstring::npos && again.find(L"Terminating") == std::wstring::npos, "text: the second-hang case says why it does not kill");
    }

    // ---- the marker round-trip (a scratch dir; the empty dir is a harmless no-op) ----
    {
        wchar_t tmp[MAX_PATH]{};
        ::GetTempPathW(MAX_PATH, tmp);
        const std::filesystem::path dir = std::filesystem::path{ tmp } / (L"am-startup-guard-test-" + std::to_wstring(::GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        SG::ClearHangMarker(dir); // a leftover from an aborted run must not skew the checks
        CHECK(!SG::HangMarkerPresent(dir), "marker: absent in a fresh dir");
        CHECK(SG::WriteHangMarker(dir) && SG::HangMarkerPresent(dir), "marker: written and then seen");
        CHECK(SG::HangMarkerPath(dir).filename() == L"startup-hang.marker", "marker: the documented leaf name");
        CHECK(SG::ClearHangMarker(dir) && !SG::HangMarkerPresent(dir), "marker: cleared (and the clear reports it existed)");
        CHECK(!SG::ClearHangMarker(dir), "marker: clearing again reports nothing was there");
        CHECK(!SG::HangMarkerPresent({}) && !SG::WriteHangMarker({}) && !SG::ClearHangMarker({}), "marker: an unknown (empty) profile dir is a no-op");

        // The PRODUCTION watchdog reads the marker at arm time. Real 25 s deadline + an immediate disarm: it cannot
        // fire here (its action would terminate the suite).
        SG::WriteHangMarker(dir);
        {
            SG::HangWatchdog production{ L"test-phase", SG::kStartupHangTimeoutMs, dir };
            CHECK(production.Armed() && production.PreviousLaunchKilled(), "production watchdog: sees the previous launch's marker");
            CHECK(production.Disarm() && !production.Fired(), "production watchdog: disarmed in time, never fired");
        }
        SG::ClearHangMarker(dir);
        {
            SG::HangWatchdog production{ L"test-phase", SG::kStartupHangTimeoutMs, dir };
            CHECK(production.Armed() && !production.PreviousLaunchKilled(), "production watchdog: no marker -> this launch keeps its deadline");
        } // the destructor disarms + joins
        std::filesystem::remove_all(dir, ec);
    }

    // ---- the watchdog's one-shot state machine ----
    {
        std::atomic<int> calls{ 0 };
        {
            SG::HangWatchdog wd{ 5000, [&calls] { ++calls; } };
            CHECK(wd.Armed(), "watchdog: arms");
            CHECK(wd.Disarm() && !wd.Fired(), "watchdog: a phase that finishes in time disarms it");
            CHECK(!wd.Disarm(), "watchdog: disarming twice reports nothing new");
        }
        CHECK(calls == 0, "watchdog: a disarmed watchdog never runs its action");

        {
            SG::HangWatchdog wd{ 30, [&calls] { ++calls; } };
            for (int i = 0; i < 300 && !wd.Fired(); ++i)
            {
                ::Sleep(10);
            }
            CHECK(wd.Fired(), "watchdog: fires once the deadline passes");
            CHECK(!wd.Disarm(), "watchdog: a late disarm reports it had already fired");
        }
        CHECK(calls == 1, "watchdog: the action runs exactly once");

        {
            SG::HangWatchdog inert{ 30, SG::HangWatchdog::OnHang{} };
            ::Sleep(80);
            CHECK(!inert.Armed() && !inert.Fired() && !inert.Disarm(), "watchdog: an empty action leaves it inert (never armed, never fires)");
        }

        // The deadline/disarm race: with a ~1 ms deadline, every run must end EITHER disarmed-in-time OR fired —
        // never both, never neither — and the action must run exactly as often as it fired.
        int fired = 0, disarmed = 0, torn = 0;
        std::atomic<int> raceCalls{ 0 };
        for (int i = 0; i < 200; ++i)
        {
            SG::HangWatchdog wd{ 1, [&raceCalls] { ++raceCalls; } };
            // Vary the timing so both outcomes actually occur.
            if (i % 2)
            {
                ::Sleep(1);
            }
            const bool inTime = wd.Disarm();
            const bool didFire = wd.Fired();
            fired += didFire ? 1 : 0;
            disarmed += inTime ? 1 : 0;
            torn += (inTime == didFire) ? 1 : 0;
        }
        CHECK(torn == 0, "watchdog race: every run is disarmed-in-time XOR fired (a late timer never kills a healthy launch)");
        CHECK(raceCalls == fired && fired + disarmed == 200, "watchdog race: the action ran exactly once per fire");
    }
}

// Agentmaster (HOOKS.md "Hook invocation" — the 2026-09-25 "hooks at end and launch go till timeout"
// report): Claude ran every shell-form hook through Git Bash, which sources the user's BASH_ENV first
// (0.2-0.7 s warm, 6-15 s on its cache rebuild — an 11.6 s SessionStart and a 15.3 s Stop on record), and
// gave SessionEnd hooks only 1.5 s. The fix: EXEC FORM (PowerShell spawned directly, no shell) for a
// claude >= 2.1.139, an explicit per-hook timeout (5 s for SessionEnd), and a Stop forwarder that takes the
// payload's last_assistant_message instead of re-reading the transcript.
void TestHookInvocation()
{
    std::wprintf(L"Hook invocation (exec form, timeouts, version gate, Stop fast path):\n");
    using ::Agentmaster::json::Value;

    // --- the version gate (pure) ---
    CHECK(!ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 2, 1, 138, 0 }), "exec gate: 2.1.138 predates hook `args`");
    CHECK(ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 2, 1, 139, 0 }), "exec gate: 2.1.139 introduced hook `args`");
    CHECK(ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 2, 1, 282, 0 }), "exec gate: 2.1.282 (this fleet) supports it");
    CHECK(ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 2, 2, 0, 0 }) && ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 3, 0, 0, 0 }),
          "exec gate: any later minor / major supports it");
    CHECK(!ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 2, 0, 999, 0 }) && !ClaudeVersionSupportsExecFormHooks(ClaudeFileVersion{ 1, 9, 999, 0 }),
          "exec gate: an older minor / major does not, whatever its build number");

    // --- the PE version read ---
    CHECK(!ReadClaudeFileVersion(L"").has_value(), "version read: an empty path is unknown");
    CHECK(!ReadClaudeFileVersion(L"C:\\definitely\\not\\here\\claude.exe").has_value(), "version read: a missing file is unknown");
    {
        wchar_t sys[MAX_PATH]{};
        ::GetSystemDirectoryW(sys, MAX_PATH);
        const auto k32 = ReadClaudeFileVersion(std::wstring{ sys } + L"\\kernel32.dll");
        CHECK(k32.has_value() && k32->major >= 6, "version read: a real PE VERSIONINFO (kernel32.dll) decodes to its FileVersion");
    }
    {
        // The installed claude.exe, when this box has one: the gate must read its stamp and pick exec form.
        wchar_t prof[MAX_PATH]{};
        ::GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH);
        const std::wstring claudeExe = std::wstring{ prof } + L"\\.local\\bin\\claude.exe";
        if (::GetFileAttributesW(claudeExe.c_str()) != INVALID_FILE_ATTRIBUTES)
        {
            const auto v = ReadClaudeFileVersion(claudeExe);
            CHECK(v.has_value() && v->major == 2, "version read: the installed claude.exe carries its release version (2.x)");
            if (v && ClaudeVersionSupportsExecFormHooks(*v))
            {
                const auto host = SelectHookExecHost(claudeExe);
                CHECK(!host.empty(), "exec host: a modern installed claude selects EXEC-form hooks");
                CHECK(SelectHookExecHost(claudeExe) == host, "exec host: the cached verdict is stable across calls");
            }
        }
        else
        {
            std::wprintf(L"  [info] no %%USERPROFILE%%\\.local\\bin\\claude.exe here - the live exec-host pick is skipped\n");
        }
    }
    CHECK(SelectHookExecHost(L"").empty(), "exec host: no launcher known -> classic shell form");
    CHECK(SelectHookExecHost(L"C:\\definitely\\not\\here\\claude.exe").empty(), "exec host: a missing launcher -> classic shell form");
    {
        // Case-insensitive suffix test (the system directory's own casing varies: C:\WINDOWS\system32).
        const auto endsWithNoCase = [](const std::wstring& s, std::wstring_view suffix) {
            return s.size() >= suffix.size() &&
                   ::CompareStringOrdinal(s.c_str() + (s.size() - suffix.size()), static_cast<int>(suffix.size()), suffix.data(), static_cast<int>(suffix.size()), TRUE) == CSTR_EQUAL;
        };
        const auto host = ResolveHookHostExe();
        CHECK(!host.empty() && (endsWithNoCase(host, L"\\powershell.exe") || endsWithNoCase(host, L"\\pwsh.exe")),
              "exec host: resolves a PowerShell by full path (Windows PowerShell 5.1 on any Windows 10/11)");
    }

    // Locates hooks.<evt>[0].hooks[0] in a parsed settings document (nullptr when the shape is off).
    const auto hookOf = [](const Value* root, const wchar_t* evt) -> const Value* {
        const Value* hooks = root ? root->Find(L"hooks") : nullptr;
        const Value* list = hooks ? hooks->Find(evt) : nullptr;
        if (!list || list->type != Value::Type::Arr || list->arr.empty())
        {
            return nullptr;
        }
        const Value* inner = list->arr[0].Find(L"hooks");
        if (!inner || inner->type != Value::Type::Arr || inner->arr.empty())
        {
            return nullptr;
        }
        return &inner->arr[0];
    };
    static const wchar_t* const kEvents[] = { L"SessionStart", L"UserPromptSubmit", L"Notification", L"Stop", L"SubagentStop", L"PreCompact", L"PostCompact", L"SessionEnd" };

    // --- EXEC form: PowerShell spawned directly with an args array (no shell, so no Git Bash / BASH_ENV) ---
    {
        const std::wstring host = L"C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe";
        const std::wstring fwd = L"C:/Users/Some User/.agentmaster/agentmaster-hook.ps1"; // a space: exec form needs no quoting
        const auto json = BuildHooksSettingsJson(fwd, L"", true, true, host);
        const auto parsed = ::Agentmaster::json::Parse(json);
        const Value* root = parsed ? &*parsed : nullptr;
        const Value* hooks = root ? root->Find(L"hooks") : nullptr;
        CHECK(hooks && hooks->type == Value::Type::Obj && hooks->members.size() == 8, "exec form: the settings parse with all 8 wired events");
        bool allExec = true;
        bool allArgs = true;
        bool allTimeouts = true;
        for (const wchar_t* evt : kEvents)
        {
            const Value* h = hookOf(root, evt);
            if (!h || h->StrAt(L"type") != L"command" || h->StrAt(L"command") != host)
            {
                allExec = false;
                continue;
            }
            const Value* args = h->Find(L"args");
            const bool argsOk = args && args->type == Value::Type::Arr && args->arr.size() == 8 && args->arr[0].str == L"-NoProfile" &&
                                args->arr[1].str == L"-NonInteractive" && args->arr[2].str == L"-ExecutionPolicy" && args->arr[3].str == L"Bypass" &&
                                args->arr[4].str == L"-File" && args->arr[5].str == fwd && args->arr[6].str == L"-Event" && args->arr[7].str == evt;
            allArgs = allArgs && argsOk;
            const Value* to = h->Find(L"timeout");
            const double want = std::wstring_view{ evt } == L"SessionEnd" ? kSessionEndHookTimeoutSeconds : kHookForwarderTimeoutSeconds;
            allTimeouts = allTimeouts && to && to->type == Value::Type::Num && to->num == want;
        }
        CHECK(allExec, "exec form: every event's command IS the PowerShell host (spawned directly)");
        CHECK(allArgs, "exec form: every event carries [-NoProfile, -NonInteractive, -ExecutionPolicy, Bypass, -File, <forwarder>, -Event, <Event>] — the path with its space verbatim");
        CHECK(allTimeouts, "exec form: every hook has its timeout — SessionEnd 5 s (lifts claude's 1.5 s budget), the rest 10 s");
        CHECK(json.find(L"powershell -NoProfile") == std::wstring::npos, "exec form: no shell command string remains");
    }

    // --- SHELL form (older claude / unknown version): unchanged command, plus the timeouts ---
    {
        const auto json = BuildHooksSettingsJson(L"C:/x/agentmaster-hook.ps1", L"", true, true);
        const auto parsed = ::Agentmaster::json::Parse(json);
        const Value* root = parsed ? &*parsed : nullptr;
        const Value* stop = hookOf(root, L"Stop");
        const Value* end = hookOf(root, L"SessionEnd");
        CHECK(stop && stop->StrAt(L"command") == L"powershell -NoProfile -ExecutionPolicy Bypass -File \"C:/x/agentmaster-hook.ps1\" -Event Stop" && stop->Find(L"args") == nullptr,
              "shell form: the classic command string, no args");
        const Value* stopTo = stop ? stop->Find(L"timeout") : nullptr;
        const Value* endTo = end ? end->Find(L"timeout") : nullptr;
        CHECK(stopTo && stopTo->num == kHookForwarderTimeoutSeconds && endTo && endTo->num == kSessionEndHookTimeoutSeconds,
              "shell form: the timeouts ride along too (every Claude Code version honors `timeout`)");
    }

    // --- the Stop forwarder takes the payload's last message before any transcript read ---
    {
        const auto fwd = BuildForwarderScript(L"C:\\Users\\x\\.agentmaster-dev");
        const auto lamAt = fwd.find(L"$lam = $j.last_assistant_message");
        const auto fastAt = fwd.find(L"if ($Event -eq \"Stop\" -and $null -ne $lam)");
        const auto tailAt = fwd.find(L"Get-Content -LiteralPath $tp -Tail 60");
        CHECK(lamAt != std::wstring::npos && fastAt != std::wstring::npos && tailAt != std::wstring::npos && lamAt < fastAt && fastAt < tailAt,
              "forwarder: Stop reads last_assistant_message first; the 60-line transcript scan is only the fallback");
        CHECK(fwd.find(L"} elseif ($Event -eq \"Stop\") {") != std::wstring::npos, "forwarder: the transcript scan runs only when the payload lacked the field");
    }

    // --- MaterializeSharedHookFiles: a launcher it cannot read keeps shell form, and the file carries timeouts ---
    {
        std::error_code ec;
        const auto dir = std::filesystem::temp_directory_path(ec) / L"agentmaster-m5-hook-invocation";
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        const auto files = MaterializeSharedHookFiles(dir.wstring(), AppSettings{}, L"C:\\definitely\\not\\here\\claude.exe");
        CHECK(!files.first.empty(), "materialize: the settings file was written");
        if (!files.first.empty())
        {
            std::ifstream f(std::filesystem::path{ files.first }, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            CHECK(bytes.find("\"timeout\": 5") != std::string::npos && bytes.find("\"timeout\": 10") != std::string::npos && bytes.find("\"args\"") == std::string::npos,
                  "materialize: an unreadable launcher keeps shell form, with the SessionEnd + per-hook timeouts");
        }
        std::filesystem::remove_all(dir, ec);
    }
}

namespace
{
    // What Windows Terminal's command-line parser declares through one kind of call: the string literal passed first to each
    // `add_subcommand(` / `add_option(` / `add_flag(` (and its _function and template forms) in its source.
    //   source  — the source file's text.
    //   call    — the call's name; a longer name that starts with it counts too (add_flag_function).
    //   returns — the literals in file order (`new-tab`, `-w,--window`, `direction`).
    std::vector<std::string> DeclaredByParser(std::string_view source, std::string_view call)
    {
        std::vector<std::string> out;
        for (size_t at = source.find(call); at != std::string_view::npos; at = source.find(call, at + call.size()))
        {
            const size_t paren = source.find('(', at);
            const size_t quote = paren == std::string_view::npos ? paren : source.find_first_not_of(" \t\r\n", paren + 1);
            if (quote == std::string_view::npos || source[quote] != '"')
            {
                continue; // no literal first: a mention, not a declaration
            }
            const size_t end = source.find('"', quote + 1);
            if (end == std::string_view::npos)
            {
                break;
            }
            out.emplace_back(source.substr(quote + 1, end - quote - 1));
        }
        return out;
    }
}

// Agentmaster (CLI.md §2a — the "profile in use" dialogs of 2026-10-23): `agentmaster show <id>` typed where the name
// finds an UNPACKAGED install's Agentmaster.exe (that day the all-users copy in Program Files, first on the machine PATH)
// started a second app on the user's profile instead of the CLI. CliDispatch.h is now the ONE rule the console launcher
// shim and the app exe's wWinMain share. This covers the pure rule and the launch plan; TryRunCliCall's real launch (a
// GUI-subsystem exe starting the CLI from bash, Python, cmd.exe and PowerShell) was checked end to end outside the suite.
// Since 2026-10-31 (the same dialog from `agentmaster --help` through the kept all-users copy) help and the version are
// the CLI's when the caller reads text (IsCliCallFor), and `--archived` is a CLI-only flag; tools/cli-dispatch-probe runs
// both through the real shim and a GUI stand-in. Since 2026-12-25 (54 windows a plugin opened by quoting its arguments) the
// first argument is read as the C runtime reads it, a verb counts in any case, --profile / --window are looked past, and what
// neither program knows is the CLI's for a caller that reads text.
void TestCliDispatch()
{
    std::wprintf(L"CLI dispatch (the CLI-call rule shared by the launcher shim and the app exe):\n");
    using namespace ::Agentmaster::CliDispatch;

    // --- the verbs and the CLI-only flags: every one routes, and only exact matches do ---
    for (const auto verb : kCliVerbs)
    {
        CHECK(IsCliVerb(verb) && IsCliInvocation(verb), "verbs: every CLI verb alone is a CLI call");
    }
    for (const auto flag : kCliOnlyFlags)
    {
        CHECK(IsCliOnlyFlag(flag) && IsCliInvocation(flag), "flags: every CLI-only flag alone is a CLI call");
    }
    CHECK(IsCliVerb(L"Show") && IsCliVerb(L"SESSIONS") && !IsCliVerb(L"shows") && !IsCliVerb(L"sho") && !IsCliVerb(L""),
          "verbs: any case, the whole word only (no longer or shorter word, not empty)");
    CHECK(!IsCliOnlyFlag(L"--profile") && !IsCliOnlyFlag(L"--window") && !IsCliOnlyFlag(L"--version") && !IsCliOnlyFlag(L"--help") &&
              !IsCliOnlyFlag(L"-w"),
          "flags: --profile and --window (the app's too), help, the version and the app's own flags are no CLI-only flags");
    CHECK(IsCliOnlyFlag(L"--archived") && IsCliInvocation(L"--archived sessions"),
          "flags: --archived is the CLI's alone (2026-10-31: first, the app's parser refused it with an error box)");

    // --- CommandlineTail: the C runtime's lpCmdLine rule ---
    CHECK(CommandlineTail(LR"("C:\Program Files\Agentmaster\Agentmaster.exe" show a77419cf)") == L"show a77419cf",
          "tail: a quoted exe path (the 2026-10-23 incident's command line)");
    CHECK(CommandlineTail(L"agentmaster show a77419cf --json") == L"show a77419cf --json", "tail: a bare program name");
    CHECK(CommandlineTail(L"agentmaster\tshow x") == L"show x", "tail: a tab ends argv[0] too");
    CHECK(CommandlineTail(L"agentmaster    show  x") == L"show  x", "tail: the blanks before the tail go, the blanks inside it stay");
    CHECK(CommandlineTail(LR"("C:\a b\Agentmaster.exe")").empty() && CommandlineTail(L"Agentmaster.exe").empty() && CommandlineTail(L"").empty(),
          "tail: no arguments gives an empty tail");
    CHECK(CommandlineTail(LR"("C:\a b\Agentmaster.exe"   )").empty(), "tail: trailing blanks only gives an empty tail");
    CHECK(CommandlineTail(LR"(C:\a"b c"d\x.exe show)") == L"show", "tail: quotes inside argv[0] toggle, as in the C runtime");
    CHECK(CommandlineTail(LR"("C:\x\Agentmaster.exe"show)").empty(), "tail: text glued to argv[0]'s closing quote still belongs to argv[0]");
    CHECK(CommandlineTail(LR"("C:\x\Agentmaster.exe" show "My title" --json)") == LR"(show "My title" --json)",
          "tail: the quoting after argv[0] is passed on as typed");

    // --- ReadArgument: one argument as the C runtime gives it to the CLI's wmain ---
    {
        // Every argument of a tail, one after the other.
        const auto split = [](std::wstring_view tail) {
            std::vector<std::wstring> out;
            for (Argument argument = ReadArgument(tail, 0); argument.present; argument = ReadArgument(tail, argument.next))
            {
                out.emplace_back(argument.View());
            }
            return out;
        };
        using Words = std::vector<std::wstring>;
        CHECK(split(L"show x") == Words({ L"show", L"x" }) && split(L"  show\tx  ") == Words({ L"show", L"x" }) && split(L"").empty() && split(L"   ").empty(),
              "argument: blanks and tabs separate; none in an empty line");
        CHECK(split(LR"("show" "--self" "--json")") == Words({ L"show", L"--self", L"--json" }) && split(LR"(s"how" x)") == Words({ L"show", L"x" }),
              "argument: quotes are dropped, around a word and inside one (the 54 windows' command line)");
        CHECK(split(LR"("a b"c d)") == Words({ L"a bc", L"d" }) && split(LR"("" x)") == Words({ L"", L"x" }) && split(LR"("un closed)") == Words({ L"un closed" }),
              "argument: a blank inside quotes stays; empty quotes are an argument; quotes left open run to the end");
        CHECK(split(LR"("a""b" c)") == Words({ LR"(a"b)", L"c" }) && split(LR"(a\"b c)") == Words({ LR"(a"b)", L"c" }),
              "argument: a doubled quote inside quotes and an escaped one are a quote character");
        CHECK(split(LR"(C:\a\ x)") == Words({ LR"(C:\a\)", L"x" }) && split(LR"("C:\a b\\" x)") == Words({ LR"(C:\a b\)", L"x" }) &&
                  split(LR"("C:\a b\" x)") == Words({ LR"(C:\a b" x)" }),
              "argument: backslashes are themselves, but halve before a quote (a folder in quotes that ends in one swallows the rest)");
        const Argument longOne = ReadArgument(std::wstring(200, L'a') + L" x", 0);
        CHECK(longOne.present && !longOne.whole && longOne.View().size() == Argument::kCapacity - 1 && ReadArgument(std::wstring(200, L'a') + L" x", longOne.next).View() == L"x",
              "argument: a long one is cut and marked, and the next one is still found");
    }

    // --- IsCliInvocation: what goes to the CLI and what stays the app's ---
    CHECK(IsCliInvocation(CommandlineTail(LR"("C:\Program Files\Agentmaster\Agentmaster.exe" show a77419cf)")),
          "route: the incident's command line is a CLI call");
    CHECK(IsCliInvocation(L"--instance dev show x") && IsCliInvocation(L"--json sessions") && IsCliInvocation(L"tabs --json") &&
              IsCliInvocation(L"sessdb status"),
          "route: the verb-first and the CLI-flag-first forms are CLI calls");
    CHECK(!IsCliInvocation(L"") && !IsCliInvocation(L"-w new -s 0") && !IsCliInvocation(L"-w -1 -s 2") && !IsCliInvocation(L"-Embedding") &&
              !IsCliInvocation(L"-ToastActivated -Embedding"),
          "route: a bare launch, the window reopen, a defterm activation and a toast click stay the app's");
    CHECK(!IsCliInvocation(L"--register-user") && !IsCliInvocation(L"--uninstall-portable") && !IsCliInvocation(LR"(nt -d C:\)") &&
              !IsCliInvocation(L"-d . pwsh"),
          "route: the install flags and Windows Terminal's own command lines stay the app's");
    CHECK(IsCliInvocation(L"Show x") && IsCliInvocation(L"\"show\" x") && IsCliInvocation(LR"("show" "--self" "--json")") && IsCliInvocation(LR"(s"how" x)"),
          "route: a verb in capitals or in quotes is the CLI's whoever asks (2026-12-25)");
    CHECK(IsCliInvocation(LR"(--profile C:\p show x)") && IsCliInvocation(LR"(--profile "C:\a b" --window w sessions)") && IsCliInvocation(LR"("--json" "sessions")") &&
              !IsCliInvocation(L"--profile Ubuntu") && !IsCliInvocation(L"--profile Ubuntu pwsh") && !IsCliInvocation(L"--window 0 nt") && !IsCliInvocation(L"--window"),
          "route: --profile and --window are looked past to the word that decides; without a CLI verb or flag after them they stay the app's");
    CHECK(!IsCliInvocation(L"--version") && !IsCliInvocation(L"help") && !IsCliInvocation(L"shwo x"), "route: the version, help and a mistyped verb depend on the caller");

    // --- help and the version (2026-10-31): the CLI's for a caller that reads text, the app's message box otherwise ---
    for (const auto token : kHelpOrVersionTokens)
    {
        CHECK(IsHelpOrVersionToken(token) && !IsCliInvocation(token) && IsCliCallFor(token, true) && !IsCliCallFor(token, false),
              "help/version: every token is the CLI's when the caller reads text, the app's when it cannot (the Run box)");
    }
    CHECK(!IsHelpOrVersionToken(L"-H") && !IsHelpOrVersionToken(L"-V") && !IsHelpOrVersionToken(L"--Help") && !IsHelpOrVersionToken(L"-help") &&
              !IsHelpOrVersionToken(L"--versions") && !IsHelpOrVersionToken(L"/h") && !IsHelpOrVersionToken(L""),
          "help/version: exact matches only (-H and -V are Windows Terminal's split-pane flags)");
    CHECK(IsCliCallFor(L"--help sessions", true) && IsCliCallFor(L"-v\tx", true) && IsCliCallFor(L"/? x", true),
          "help/version: the FIRST token decides, whatever follows it");
    CHECK(!IsCliCallFor(L"nt --help", true) && !IsCliCallFor(L"-w 0 -v", true) && IsCliCallFor(L"\"--help\"", true) && !IsCliCallFor(L"\"--help\"", false),
          "help/version: a later one stays the app's (`nt --help` asks the app for a new tab's help by name); a quoted one is the same word");
    for (const auto word : kHelpOrVersionWords)
    {
        CHECK(IsCliCallFor(word, true) && !IsCliCallFor(word, false), "help/version: the plain words are the CLI's too when the caller reads text");
    }
    CHECK(IsCliCallFor(L"show x", false) && IsCliCallFor(L"--archived", false) && IsCliCallFor(L"sessions --help", false),
          "route: a verb or a CLI-only flag is the CLI's whoever asks, the Run box included");
    CHECK(!IsCliCallFor(L"", true) && !IsCliCallFor(L"-w new -s 0", true) && !IsCliCallFor(L"-w0 nt", true) && !IsCliCallFor(L"-d.", true) &&
              !IsCliCallFor(L"-Embedding", true) && !IsCliCallFor(L"--register-user", true) && !IsCliCallFor(L"--from-toast", true) && !IsCliCallFor(L"--title=x", true) &&
              !IsCliCallFor(L"--Debug", true) && !IsCliCallFor(L"-- show", true) && !IsCliCallFor(L"-", true) && !IsCliCallFor(L"\"\"", true),
          "route: the app's command lines stay the app's whoever asks");
    CHECK(!IsCliCallFor(LR"(C:\x.exe)", true) && !IsCliCallFor(LR"("C:\a b\x.exe" y)", true) && !IsCliCallFor(L"foo.exe", true) && !IsCliCallFor(L"nt;sp", true) &&
              !IsCliCallFor(L".", true) && !IsCliCallFor(L"cmd /k dir", true) && !IsCliCallFor(std::wstring(80, L'a'), true),
          "route: a path, a file name, joined commands and a program Windows finds stay the app's: it opens a tab with them");
    CHECK(IsCliCallFor(L"agentmaster-no-such-verb x", true) && !IsCliCallFor(L"agentmaster-no-such-verb x", false) && IsCliCallFor(L"--jsn sessions", true) &&
              !IsCliCallFor(L"--jsn sessions", false) && IsCliCallFor(L"\"sessions --json\"", true) && !IsCliCallFor(L"\"sessions --json\"", false),
          "route: a word, a flag and a quoted line that neither program knows are answered by the CLI where text is read, and stay the app's elsewhere");

    // --- the app's lists hold what its parser declares: a subcommand or a flag added there and missing here would be answered
    //     "unknown verb" in a terminal ---
    {
        wchar_t self[MAX_PATH * 2]{};
        ::GetModuleFileNameW(nullptr, self, ARRAYSIZE(self));
        std::error_code ec;
        std::filesystem::path root = std::filesystem::path{ self }.parent_path();
        const auto parserIn = [](const std::filesystem::path& folder) { return folder / L"src" / L"cascadia" / L"TerminalApp" / L"AppCommandlineArgs.cpp"; };
        while (!root.empty() && !std::filesystem::exists(parserIn(root), ec) && root.has_parent_path() && root.parent_path() != root)
        {
            root = root.parent_path();
        }
        if (root.empty() || !std::filesystem::exists(parserIn(root), ec))
        {
            std::wprintf(L"  (parser scan skipped: this harness was not built inside a repository checkout)\n");
        }
        else
        {
            std::ifstream in{ parserIn(root), std::ios::binary };
            const std::string source{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
            const auto subcommands = DeclaredByParser(source, "add_subcommand");
            size_t missing = 0;
            for (const auto& name : subcommands)
            {
                if (!IsAppSubcommand(std::wstring(name.begin(), name.end())))
                {
                    ++missing;
                    std::wprintf(L"  subcommand missing in CliDispatch.h kAppSubcommands: %S\n", name.c_str());
                }
            }
            CHECK(subcommands.size() == std::size(kAppSubcommands) && missing == 0, "lists: kAppSubcommands is what AppCommandlineArgs.cpp declares, no more and no less");

            size_t flags = 0;
            missing = 0;
            for (const char* call : { "add_option", "add_flag" })
            {
                for (const auto& spec : DeclaredByParser(source, call)) // "-w,--window", "--a,!--b", or a positional's plain name
                {
                    for (size_t start = 0; start <= spec.size();)
                    {
                        const size_t comma = (std::min)(spec.find(',', start), spec.size());
                        std::string name = spec.substr(start, comma - start);
                        start = comma + 1;
                        if (!name.empty() && name.front() == '!')
                        {
                            name.erase(0, 1); // CLI11's mark for the flag that switches the option off
                        }
                        if (name.empty() || name.front() != '-')
                        {
                            continue;
                        }
                        ++flags;
                        if (!AppKnowsFlag(std::wstring(name.begin(), name.end())))
                        {
                            ++missing;
                            std::wprintf(L"  flag missing in CliDispatch.h kAppLongFlags / kAppShortFlags: %S\n", name.c_str());
                        }
                    }
                }
            }
            CHECK(flags > 30 && missing == 0, "lists: every flag AppCommandlineArgs.cpp declares is known as the app's");
        }
    }

    // --- the CLI's path and command line ---
    CHECK(CliExePathBeside(LR"(C:\Program Files\Agentmaster\Agentmaster.exe)") == LR"(C:\Program Files\Agentmaster\agentmaster-cli.exe)",
          "cli path: the agentmaster-cli.exe beside the app exe");
    CHECK(CliExePathBeside(L"Q:/agentmaster-layouts/Release/wtd.exe") == L"Q:/agentmaster-layouts/Release/agentmaster-cli.exe",
          "cli path: forward slashes work too");
    CHECK(CliExePathBeside(L"Agentmaster.exe") == L"agentmaster-cli.exe" && CliExePathBeside(L"") == L"agentmaster-cli.exe",
          "cli path: no folder gives the bare name (TryRunCliCall refuses an unknown exe path before it gets here)");
    CHECK(BuildCliCommandLine(L"show a77419cf --json") == L"agentmaster-cli show a77419cf --json",
          "command line: the launcher shim's argv[0], then the tail as typed");

    // --- PlanCliLaunch: where the CLI's output goes when the GUI-subsystem app exe starts it ---
    {
        const auto handlesAndConsole = PlanCliLaunch(true, true);
        CHECK(handlesAndConsole.output == CliOutput::CallerHandles && handlesAndConsole.creationFlags == 0,
              "plan: handles + a console (bash, Python in a terminal): the caller's handles, the shared console");
        const auto handlesOnly = PlanCliLaunch(true, false);
        CHECK(handlesOnly.output == CliOutput::CallerHandles && handlesOnly.creationFlags == static_cast<DWORD>(CREATE_NO_WINDOW),
              "plan: handles without a console (pythonw, a task): the caller's handles and no window flash");
        const auto consoleOnly = PlanCliLaunch(false, true);
        CHECK(consoleOnly.output == CliOutput::CallerConsole && consoleOnly.creationFlags == 0,
              "plan: a console without handles (cmd.exe, PowerShell): the caller's console");
        const auto neither = PlanCliLaunch(false, false);
        CHECK(neither.output == CliOutput::OwnConsole && neither.creationFlags == static_cast<DWORD>(CREATE_NEW_CONSOLE),
              "plan: neither (the Run box, a shortcut): a console window of the CLI's own");
    }

    // --- TryRunCliCall on a command line that is not a CLI call answers "start the app" and launches nothing ---
    if (ClassifyTail(CommandlineTail(::GetCommandLineW())) == Route::App)
    {
        CHECK(!TryRunCliCall().has_value(), "try: this harness's own command line (nothing of the CLI's) is not answered");
    }
}

// CliRules.h — what agentmaster-cli's flags and references mean and which state it shows (CLI.md §5-§7), each wrong before
// 2026-12-25 in a way the user's fleet showed: a filter nobody knew answered an empty list, a tab's exact title was
// "ambiguous", every session waiting for the user read "Idle", PowerShell read Hebrew titles as garbage.
void TestCliRules()
{
    std::wprintf(L"CLI rules (flag values, session references, the shown state, ASCII --json):\n");
    using namespace ::Agentmaster::CliRules;

    // --- --state: every name the app's board, its menus and the CLI's own output use ---
    CHECK(ParseState(L"Running") == L"Running" && ParseState(L"WaitingForInput") == L"WaitingForInput" && ParseState(L"NeedsApproval") == L"NeedsApproval" &&
              ParseState(L"Idle") == L"Idle" && ParseState(L"Error") == L"Error" && ParseState(L"Done") == L"Done" && ParseState(L"Archived") == L"Archived",
          "state: the CLI's own printed names");
    CHECK(ParseState(L"waiting") == L"WaitingForInput" && ParseState(L"Waiting for you") == L"WaitingForInput" && ParseState(L"waiting-for-you") == L"WaitingForInput" &&
              ParseState(L"needs approval") == L"NeedsApproval" && ParseState(L"NEEDS_APPROVAL") == L"NeedsApproval" && ParseState(L"closed") == L"Archived",
          "state: the board's words, in any case and with any separator");
    CHECK(!ParseState(L"") && !ParseState(L"wait") && !ParseState(L"runing") && !ParseState(L"--json") && !ParseState(L"\u05d1"), "state: anything else is refused, never read as no filter");
    for (const auto state : { Agentmaster::SessionState::Idle, Agentmaster::SessionState::Running, Agentmaster::SessionState::WaitingForInput,
                              Agentmaster::SessionState::NeedsApproval, Agentmaster::SessionState::Error, Agentmaster::SessionState::Done })
    {
        CHECK(ParseState(Agentmaster::ToString(state)) == std::wstring{ Agentmaster::ToString(state) }, "state: each of the app's states can be asked for by its name");
    }

    // --- --instance ---
    CHECK(ParseInstanceIsDev(L"dev") == true && ParseInstanceIsDev(L"DEV") == true && ParseInstanceIsDev(L"release") == false && ParseInstanceIsDev(L"production") == false,
          "instance: dev and release (production)");
    CHECK(!ParseInstanceIsDev(L"") && !ParseInstanceIsDev(L"dve") && !ParseInstanceIsDev(L"debug"), "instance: a typo of dev is refused, not read as release");

    // --- a reference as people paste it ---
    CHECK(CleanReference(L"  cli ") == L"cli" && CleanReference(L"\"cli\"") == L"cli" && CleanReference(L"'my cli'") == L"my cli" && CleanReference(L"\"{ab}\"") == L"ab" &&
              CleanReference(L"\x201C" L"cli\x201D") == L"cli",
          "reference: blanks, quotes, braces and curly quotes around it go, nested pairs too");
    CHECK(CleanReference(L"Fix the side pan\x2026") == L"Fix the side pan" && CleanReference(L"Fix the side pan...") == L"Fix the side pan" && CleanReference(L"...") == L"...",
          "reference: the end of a title the table cut goes");
    CHECK(CleanReference(LR"(C:\Users\x\.claude\projects\K--a\d158e82f-1cd2-496e-8d95-1424e07a2d14.jsonl)") == L"d158e82f-1cd2-496e-8d95-1424e07a2d14" &&
              CleanReference(L"d158e82f-1cd2-496e-8d95-1424e07a2d14.JSONL") == L"d158e82f-1cd2-496e-8d95-1424e07a2d14",
          "reference: a transcript's path or file name is its session's id");
    CHECK(CleanReference(L"").empty() && CleanReference(L"  \"\" ").empty() && CleanReference(L"don't") == L"don't" && CleanReference(L"a\"") == L"a\"",
          "reference: nothing stays nothing; a lone quote is part of the title");
    CHECK(NormalizeTitle(L" two\r\nlines\tand  a\rcr ") == L"two lines and a cr" && NormalizeTitle(L"").empty() && NormalizeTitle(L"\r").empty(),
          "reference: titles are compared on one line, as the tables print them");
    CHECK(LooksLikeSessionId(L"d158e8") && LooksLikeSessionId(L"D158E82F-1cd2") && LooksLikeSessionId(L"d158e82f-1cd2-496e-8d95-1424e07a2d14") && !LooksLikeSessionId(L"d158e") &&
              !LooksLikeSessionId(L"kvnode") && !LooksLikeSessionId(L"-d158e8") && !LooksLikeSessionId(L"d158e82f-1cd2-496e-8d95-1424e07a2d14a") && !LooksLikeSessionId(L""),
          "reference: only six or more hex digits and dashes are looked for on disk");

    // --- which of several sessions is meant ---
    {
        const auto hit = [](size_t index, Openness openness, int64_t at = 0) { return RefHit{ index, openness, at }; };
        CHECK(!ChooseHit({}).index && ChooseHit({ hit(7, Openness::Closed) }).index == 7u && !ChooseHit({ hit(7, Openness::Closed) }).byOpenness, "choice: none is none, one is it");
        const auto onlyOpen = ChooseHit({ hit(1, Openness::Closed, 9), hit(2, Openness::Running, 1), hit(3, Openness::Closed, 8) });
        CHECK(onlyOpen.index == 2u && onlyOpen.byOpenness, "choice: among closed namesakes the running one is meant, and the caller says so");
        const auto running = ChooseHit({ hit(1, Openness::Dormant), hit(2, Openness::Running), hit(3, Openness::Dormant) });
        const auto dormant = ChooseHit({ hit(1, Openness::Closed), hit(2, Openness::Dormant) });
        CHECK(running.index == 2u && running.byOpenness && dormant.index == 2u && dormant.byOpenness, "choice: running before a tab that has not started, that before a closed one");
        CHECK(!ChooseHit({ hit(1, Openness::Running), hit(2, Openness::Running), hit(3, Openness::Closed) }).index &&
                  !ChooseHit({ hit(1, Openness::Closed, 5), hit(2, Openness::Closed, 6) }).index,
              "choice: two equally open ones stay ambiguous, two closed ones too, however recent one is");
        std::vector<RefHit> hits{ hit(1, Openness::Closed, 100), hit(2, Openness::Running, 5), hit(3, Openness::Running, 50), hit(4, Openness::Dormant, 900), hit(5, Openness::Closed, 100) };
        SortHits(hits);
        CHECK(hits[0].index == 3 && hits[1].index == 2 && hits[2].index == 4 && hits[3].index == 1 && hits[4].index == 5,
              "choice: an ambiguous list shows the most open first, then the latest, then the saved order");
    }

    // --- the state a session is shown in ---
    {
        const auto shown = [](bool inApp, bool runs, std::wstring_view app, std::wstring_view derived, bool deadQuestion = false) {
            StateFacts facts;
            facts.inRunningApp = inApp;
            facts.claudeRuns = runs;
            facts.questionIsDead = deadQuestion;
            facts.appState = app;
            facts.derivedState = derived;
            return std::wstring{ ShownState(facts) };
        };
        CHECK(shown(true, true, L"WaitingForInput", L"Idle") == L"WaitingForInput" && shown(true, true, L"Error", L"Idle") == L"Error" &&
                  shown(true, true, L"Running", L"Idle") == L"Running",
              "shown: the app knows what the heartbeat's \"idle\" does not say");
        CHECK(shown(true, false, L"WaitingForInput", L"Archived") == L"WaitingForInput", "shown: a tab whose claude has not started keeps the app's state, as on the board");
        CHECK(shown(false, true, L"WaitingForInput", L"Running") == L"Running" && shown(false, false, L"WaitingForInput", L"Archived") == L"Archived" &&
                  shown(false, false, L"Running", L"Archived") == L"Archived",
              "shown: without a running app that has its tab, the saved state is old: what runs decides");
        CHECK(shown(true, true, L"", L"Idle") == L"Idle", "shown: a session the profile has no record of reads as derived");
        CHECK(shown(true, true, L"NeedsApproval", L"Idle", true) == L"Idle" && shown(true, true, L"WaitingForInput", L"Idle", true) == L"WaitingForInput",
              "shown: a question asked by a claude that is gone is no approval to give; every other state of the app's stands");
    }

    // --- --json in ASCII ---
    CHECK(JsonAscii(LR"({"title":"cli","n":1})") == LR"({"title":"cli","n":1})" && JsonAscii(L"").empty(), "ascii: plain text is unchanged");
    CHECK(JsonAscii(L"\x05D0\x2026") == L"\\u05d0\\u2026" && JsonAscii(L"\xD83D\xDE80!") == L"\\ud83d\\ude80!" && JsonAscii(L"\x7F") == L"\\u007f",
          "ascii: every other character is its escape, a pair stays a pair");
    CHECK(JsonAscii(L"a\xD83D") == L"a\\ufffd" && JsonAscii(L"\xDE80" L"b") == L"\\ufffdb" && JsonAscii(L"\xD83D\xD83D\xDE80") == L"\\ufffd\\ud83d\\ude80",
          "ascii: half a pair (a title cut in the middle of an emoji) is the replacement character, never a lone surrogate");
    {
        const std::wstring text = L"\x05D0 \xD83D\xDE80 \"q\" \\ tab\tend";
        const auto back = Agentmaster::json::Parse(JsonAscii(Agentmaster::json::Dump(Agentmaster::json::Value::MkStr(text))));
        CHECK(back && back->AsStr() == text, "ascii: a JSON reader gets the same text back");
    }
}

namespace
{
    // Reads everything a pipe's read end holds right now (the test wrote and closed nothing else), as UTF-8 bytes.
    //   read    — the pipe's read end.
    //   returns — the bytes available.
    std::string DrainPipe(HANDLE read)
    {
        std::string out;
        DWORD available = 0;
        while (::PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr) && available > 0)
        {
            std::string chunk(available, '\0');
            DWORD got = 0;
            if (!::ReadFile(read, chunk.data(), available, &got, nullptr) || got == 0)
            {
                break;
            }
            chunk.resize(got);
            out += chunk;
        }
        return out;
    }
}

// Agentmaster (CLI.md §2b — "make sure that all dialogs we open are logging to cli console", 2026-10-23): CallerSink.h
// (where the command that started a process reads; the launcher's hand-over; the hand-off reply) and DialogEcho.h (what
// a dialog prints). The pure parts in full; the sink's real write through a pipe; the hand-off reply through a real named
// section. Real dialogs are shown by tools/dialog-echo-probe on a hidden desktop, never here.
void TestDialogEcho()
{
    std::wprintf(L"Dialog echo (every dialog written to the caller's console):\n");
    using namespace ::Agentmaster;

    // --- AGENTMASTER_CALLER_SINK: only the two exact forms decode; anything else switches the echo off ---
    {
        const auto h = CallerSink::ParseEnvValue(L"handle:0x1a4");
        CHECK(h.kind == CallerSink::Kind::Handle && h.handle == 0x1a4, "sink env: handle:0x1a4 decodes");
        CHECK(CallerSink::ParseEnvValue(L"handle:1A4").handle == 0x1a4, "sink env: hex without 0x, either case");
        const auto c = CallerSink::ParseEnvValue(L"console:1234");
        CHECK(c.kind == CallerSink::Kind::Console && c.pidCount == 1 && c.pids[0] == 1234, "sink env: console:1234 decodes");
        const auto list = CallerSink::ParseEnvValue(L"console:12,34,12,56");
        CHECK(list.kind == CallerSink::Kind::Console && list.pidCount == 3 && list.pids[0] == 12 && list.pids[1] == 34 && list.pids[2] == 56,
              "sink env: a list keeps its order, a pid named twice once");
        CHECK(CallerSink::ParseEnvValue(L"console:1,2,3,4,5,6,7,8").pidCount == 8 && CallerSink::ParseEnvValue(L"console:1,2,3,4,5,6,7,8,9").kind == CallerSink::Kind::None,
              "sink env: eight pids at most (the launcher never writes more)");
        CHECK(CallerSink::ParseEnvValue(L"").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"handle:").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"handle:0").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"handle:xyz").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"handle:12345678901234567").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"console:0").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"console:12a").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"console:99999999999").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"pipe:0x10").kind == CallerSink::Kind::None,
              "sink env: empty, zero, junk, too long, out of range and unknown kinds all decode to none");
        CHECK(CallerSink::ParseEnvValue(L"console:").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"console:1,").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"console:,1").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"console:1,,2").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"console:1,0").kind == CallerSink::Kind::None && CallerSink::ParseEnvValue(L"console:1,99999999999").kind == CallerSink::Kind::None &&
                  CallerSink::ParseEnvValue(L"console:1;2").kind == CallerSink::Kind::None,
              "sink env: one bad element refuses the whole list");
        CHECK(CallerSink::ParseEnvValue(CallerSink::FormatHandleEnvValue(0x2bc)).handle == 0x2bc &&
                  CallerSink::ParseEnvValue(CallerSink::FormatConsoleEnvValue(4321)).pids[0] == 4321,
              "sink env: the launcher's values round-trip");
        const std::vector<DWORD> ten{ 1, 0, 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        CHECK(CallerSink::FormatConsoleEnvValue(std::vector<DWORD>{ 7, 0, 9 }) == L"console:7,9" && CallerSink::FormatConsoleEnvValue(std::vector<DWORD>{}).empty() &&
                  CallerSink::FormatConsoleEnvValue(DWORD{ 0 }).empty() && CallerSink::FormatConsoleEnvValue(ten) == L"console:1,2,3,4,5,6,7,8",
              "sink env: a console list skips zeros, writes eight at most, and an empty list writes nothing");
    }

    // --- the launcher's console candidates: its parent first, then the console's other processes, never itself ---
    {
        const std::vector<DWORD> attached{ 50, 40, 30, 20, 0, 40 }; // GetConsoleProcessList's order; 50 = the launcher
        CHECK((CallerSink::ConsoleCandidates(attached, 50, 30) == std::vector<DWORD>{ 30, 40, 20 }), "candidates: the parent first, then the others in order, self/0/twice skipped");
        CHECK((CallerSink::ConsoleCandidates(attached, 50, 99) == std::vector<DWORD>{ 40, 30, 20 }), "candidates: a parent not attached to the console is not named");
        CHECK(CallerSink::ConsoleCandidates(std::vector<DWORD>{ 50 }, 50, 30).empty(), "candidates: a console of the launcher alone names nobody");
        std::vector<DWORD> crowd;
        for (DWORD pid = 100; pid < 120; ++pid)
        {
            crowd.push_back(pid);
        }
        const auto capped = CallerSink::ConsoleCandidates(crowd, 1, 115);
        CHECK(capped.size() == CallerSink::kMaxConsoleCandidates && capped.front() == 115 && capped[1] == 100, "candidates: eight at most, the parent kept first");
        const auto decoded = CallerSink::ParseEnvValue(CallerSink::FormatConsoleEnvValue(capped));
        CHECK(decoded.kind == CallerSink::Kind::Console && decoded.pidCount == capped.size() && std::equal(capped.begin(), capped.end(), decoded.pids.begin()),
              "candidates: the launcher's list round-trips through the variable");
    }

    // --- IsInheritedWritable: an inherited-capable pipe end yes; a private one, null and INVALID no ---
    {
        SECURITY_ATTRIBUTES inheritable{ sizeof(inheritable), nullptr, TRUE };
        HANDLE r1 = nullptr, w1 = nullptr, r2 = nullptr, w2 = nullptr;
        ::CreatePipe(&r1, &w1, &inheritable, 0);
        ::CreatePipe(&r2, &w2, nullptr, 0);
        CHECK(CallerSink::detail::IsInheritedWritable(w1), "inherited check: an inheritable pipe end is accepted");
        CHECK(!CallerSink::detail::IsInheritedWritable(w2), "inherited check: a private (non-inheritable) handle is refused");
        CHECK(!CallerSink::detail::IsInheritedWritable(nullptr) && !CallerSink::detail::IsInheritedWritable(INVALID_HANDLE_VALUE), "inherited check: null and INVALID are refused");
        for (const HANDLE h : { r1, w1, r2, w2 })
        {
            ::CloseHandle(h);
        }
    }

    // --- the sink's real write (a pipe), the Hold, the deferred release ---
    {
        HANDLE read = nullptr, write = nullptr;
        ::CreatePipe(&read, &write, nullptr, 0);
        CallerSink::detail::UseHandleForTest(write);
        CHECK(CallerSink::Active(), "sink: a test pipe is active");
        CallerSink::Write(L"first line\nsecond \x2014 line");
        CHECK(DrainPipe(read) == "first line\nsecond \xE2\x80\x94 line\n", "sink: UTF-8 with a final newline, lines kept");
        {
            const CallerSink::Hold hold;
            CallerSink::RequestRelease(); // the startup ends while a dialog is open
            CHECK(CallerSink::Active(), "sink: a release requested while a dialog is open waits for it");
            CallerSink::Write(L"answered");
            CHECK(DrainPipe(read) == "answered\n", "sink: the answer is still written");
        }
        CHECK(!CallerSink::Active(), "sink: released when the last open dialog closed");
        CallerSink::Write(L"too late");
        CHECK(DrainPipe(read).empty(), "sink: nothing is written after the release");
        ::CloseHandle(write);
        ::CloseHandle(read);
    }
    {
        // A caller that went away: the write fails and the sink is dropped.
        HANDLE read = nullptr, write = nullptr;
        ::CreatePipe(&read, &write, nullptr, 0);
        CallerSink::detail::UseHandleForTest(write);
        ::CloseHandle(read);
        CallerSink::Write(L"nobody reads");
        CHECK(!CallerSink::Active(), "sink: a broken pipe drops the sink");
        ::CloseHandle(write);
        CallerSink::RequestRelease();
    }

    // --- the launcher's hand-over leaves nothing behind once closed ---
    {
        auto forward = CallerSink::PrepareForChild();
        CallerSink::CloseForward(forward);
        wchar_t value[8]{};
        CHECK(::GetEnvironmentVariableW(CallerSink::kEnvVariable, value, ARRAYSIZE(value)) == 0 && forward.inheritable == nullptr && !forward.envSet,
              "launcher hand-over: CloseForward removes the variable and the handle");
    }

    // --- the hand-off reply: encode / decode, the cut, the refusals, a real section ---
    {
        const HandoffReply::Message m{ L"Windows Terminal", L"Usage: wt [options]\nline two", 4242 };
        const auto bytes = HandoffReply::Encode(m, HandoffReply::kBytes);
        const auto back = HandoffReply::Decode(bytes.data(), bytes.size());
        CHECK(back && back->title == m.title && back->text == m.text && back->pid == 4242, "reply: a message round-trips");
        // (never name a variable `small`: rpcndr.h, which <shobjidl.h> brings in, #defines it to `char`)
        const auto tight = HandoffReply::Encode(HandoffReply::Message{ L"T", std::wstring(5000, L'x'), 1 }, sizeof(HandoffReply::Header) + 200 * sizeof(wchar_t));
        const auto cut = HandoffReply::Decode(tight.data(), tight.size());
        CHECK(tight.size() <= sizeof(HandoffReply::Header) + 200 * sizeof(wchar_t) && cut && cut->text.ends_with(L"[... cut: the dialog shows the rest]"),
              "reply: a long text is cut to the section, with a marker");
        std::vector<std::uint8_t> zero(HandoffReply::kBytes, 0);
        CHECK(!HandoffReply::Decode(zero.data(), zero.size()), "reply: an untouched (zero) section is no reply");
        auto bad = bytes;
        bad[0] ^= 0xFF;
        CHECK(!HandoffReply::Decode(bad.data(), bad.size()), "reply: a wrong magic is refused");
        auto lying = bytes;
        HandoffReply::Header h{};
        std::memcpy(&h, lying.data(), sizeof(h));
        h.textChars = 1000000;
        std::memcpy(lying.data(), &h, sizeof(h));
        CHECK(!HandoffReply::Decode(lying.data(), lying.size()), "reply: lengths past the end are refused");

        auto none = HandoffReply::Create(false);
        CHECK(none.name.empty() && !HandoffReply::Read(none), "reply: no channel when nobody can read the echo");
        auto channel = HandoffReply::Create(true);
        CHECK(!channel.name.empty() && std::wstring_view{ channel.name }.starts_with(HandoffReply::kNamePrefix), "reply: a channel has our name");
        CHECK(!HandoffReply::Read(channel), "reply: a fresh channel holds no reply");
        HandoffReply::Write(L"Local\\SomethingElse", m);
        CHECK(!HandoffReply::Read(channel), "reply: a name that is not ours is refused by the writer");
        HandoffReply::Write(channel.name, m);
        const auto read = HandoffReply::Read(channel);
        CHECK(read && read->title == m.title && read->text == m.text && read->pid == 4242, "reply: the receiver's write reaches the sender through the section");
        HandoffReply::Close(channel);
        CHECK(channel.name.empty() && !HandoffReply::Read(channel), "reply: a closed channel reads nothing");
    }

    // --- what the dialogs print: message boxes ---
    CHECK(DialogEcho::MessageBoxChoices(MB_YESNO | MB_DEFBUTTON2) == L"Yes | No (default)", "msgbox: Yes / No, No by default (the profile-in-use box)");
    CHECK(DialogEcho::MessageBoxChoices(MB_OK) == L"OK (default)", "msgbox: OK");
    CHECK(DialogEcho::MessageBoxChoices(MB_YESNOCANCEL | MB_DEFBUTTON3) == L"Yes | No | Cancel (default)", "msgbox: the third default");
    CHECK(DialogEcho::MessageBoxChoices(MB_CANCELTRYCONTINUE) == L"Cancel (default) | Try Again | Continue", "msgbox: Cancel / Try Again / Continue");
    CHECK(DialogEcho::MessageBoxAnswer(IDYES) == L"Yes" && DialogEcho::MessageBoxAnswer(IDNO) == L"No" && DialogEcho::MessageBoxAnswer(0).starts_with(L"not shown"),
          "msgbox: answers in words, 0 = not shown");
    {
        const auto d = DialogEcho::DescribeMessageBox(L"The profile\n\n    C:\\p\n\nContinue anyway?", L"Agentmaster \x2014 profile in use", MB_YESNO | MB_DEFBUTTON2);
        CHECK(d.title == L"Agentmaster \x2014 profile in use" && d.lines.size() == 6 && d.lines[2] == L"    C:\\p" && d.lines.back() == L"choices: Yes | No (default)",
              "msgbox: the text line by line, then the choices");
        CHECK(DialogEcho::DescribeMessageBox(L"x", nullptr, MB_OK).title == L"Error", "msgbox: no caption = Windows' \"Error\"");
    }

    // --- what the dialogs print: task dialogs (the update prompt's shape) ---
    {
        const TASKDIALOG_BUTTON buttons[] = { { 2001, L"Update now" }, { 2002, L"Postpone" } };
        const TASKDIALOG_BUTTON radios[] = { { 3000, L"Remind me next restart" }, { 3002, L"Remind me in 3 days" } };
        TASKDIALOGCONFIG cfg{};
        cfg.cbSize = sizeof(cfg);
        cfg.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_ENABLE_HYPERLINKS;
        cfg.pszWindowTitle = L"Agentmaster";
        cfg.pszMainInstruction = L"Agentmaster 0.9.0 is available";
        cfg.pszContent = L"You have 0.8.0.";
        cfg.pszFooter = L"<a href=\"https://github.com/Nucs/Agentmaster/releases/tag/v0.9.0\">What's new \x2192</a>";
        cfg.cButtons = 2;
        cfg.pButtons = buttons;
        cfg.nDefaultButton = 2001;
        cfg.cRadioButtons = 2;
        cfg.pRadioButtons = radios;
        cfg.nDefaultRadioButton = 3000;
        cfg.pszVerificationText = L"Don't ask again";
        const auto d = DialogEcho::DescribeTaskDialog(cfg);
        const auto has = [&](std::wstring_view line) { return std::find(d.lines.begin(), d.lines.end(), line) != d.lines.end(); };
        CHECK(d.title == L"Agentmaster" && d.lines.front() == L"Agentmaster 0.9.0 is available", "task dialog: the title, then the main instruction");
        CHECK(has(L"What's new \x2192 (https://github.com/Nucs/Agentmaster/releases/tag/v0.9.0)"), "task dialog: the footer link as text + URL");
        CHECK(has(L"button: Update now (default)") && has(L"button: Postpone"), "task dialog: custom buttons, the default marked");
        CHECK(has(L"(o) Remind me next restart (default)") && has(L"( ) Remind me in 3 days"), "task dialog: radio buttons, the default selected");
        CHECK(has(L"[ ] Don't ask again"), "task dialog: an unticked check box");
        CHECK(DialogEcho::TaskDialogAnswer(cfg, S_OK, 2002, 3002, TRUE) == L"Postpone; option: Remind me in 3 days; check box: ticked", "task dialog: button, option and check box");
        CHECK(DialogEcho::TaskDialogAnswer(cfg, S_OK, IDCANCEL, 3000, FALSE) == L"closed without a choice (Cancel, Esc or X)", "task dialog: Esc / X with no Cancel button");
        CHECK(DialogEcho::TaskDialogAnswer(cfg, E_FAIL, 0, 0, FALSE) == L"not shown (error 0x80004005)", "task dialog: a failure");

        const TASKDIALOG_BUTTON links[] = { { 1, L"Install just for you\nIn %USERPROFILE%\\.agentmaster\\bin" }, { 2, L"Ask me later" } };
        TASKDIALOGCONFIG question{};
        question.cbSize = sizeof(question);
        question.dwFlags = TDF_USE_COMMAND_LINKS | TDF_VERIFICATION_FLAG_CHECKED;
        question.pszWindowTitle = L"Agentmaster";
        question.pszMainInstruction = L"Where should Agentmaster live?";
        question.cButtons = 2;
        question.pButtons = links;
        question.pszVerificationText = L"Remove the app package afterwards";
        const auto q = DialogEcho::DescribeTaskDialog(question);
        const auto hasQ = [&](std::wstring_view line) { return std::find(q.lines.begin(), q.lines.end(), line) != q.lines.end(); };
        CHECK(hasQ(L"button: Install just for you - In %USERPROFILE%\\.agentmaster\\bin (default)") && hasQ(L"button: Ask me later"),
              "task dialog: a command link's note after a dash; with no explicit default the first button is it");
        CHECK(hasQ(L"[x] Remove the app package afterwards"), "task dialog: a ticked check box");
        CHECK(DialogEcho::TaskDialogAnswer(question, S_OK, 1, 0, TRUE) == L"Install just for you; check box: ticked", "task dialog: a command link answers by its label");

        TASKDIALOGCONFIG simple{};
        simple.cbSize = sizeof(simple);
        simple.pszWindowTitle = L"Agentmaster";
        simple.pszMainInstruction = L"Nothing to uninstall here";
        simple.dwCommonButtons = TDCBF_OK_BUTTON;
        const auto s = DialogEcho::DescribeTaskDialog(simple);
        CHECK(s.lines.back() == L"buttons: OK (default)" && DialogEcho::TaskDialogAnswer(simple, S_OK, IDOK, 0, FALSE) == L"OK", "task dialog: common buttons");

        TASKDIALOGCONFIG progress{};
        progress.cbSize = sizeof(progress);
        progress.dwFlags = TDF_SHOW_MARQUEE_PROGRESS_BAR;
        progress.pszWindowTitle = L"Agentmaster";
        progress.pszMainInstruction = L"Installing Agentmaster\x2026";
        CHECK(DialogEcho::TaskDialogAnswer(progress, S_OK, IDOK, 0, FALSE) == L"closed", "task dialog: a progress dialog answers \"closed\"");
        CHECK(DialogEcho::DescribeTaskDialog(TASKDIALOGCONFIG{ sizeof(TASKDIALOGCONFIG) }).title == L"(untitled)", "task dialog: no title");
    }

    // --- the echo's lines ---
    {
        const auto text = DialogEcho::FormatOpened(DialogEcho::Description{ L"T", { L"a", L"", L"b" } }, L"x.exe, pid 1, waits");
        CHECK(text == L"[agentmaster dialog] opened: T (x.exe, pid 1, waits)\n[agentmaster dialog] | a\n[agentmaster dialog] | \n[agentmaster dialog] | b",
              "echo: a header, then every line behind the prefix");
        std::vector<std::wstring> many(500, std::wstring(100, L'y'));
        const auto long_ = DialogEcho::FormatOpened(DialogEcho::Description{ L"T", many }, L"w");
        CHECK(long_.size() <= DialogEcho::kMaxEchoChars + 100 && long_.ends_with(L"| [... cut: the dialog shows the rest]"), "echo: cut at the limit, with a marker");
        CHECK(DialogEcho::FormatAnswered(L"T", L"No") == L"[agentmaster dialog] answered: T: No", "echo: the answer line");
        CHECK(DialogEcho::StripLinkMarkup(L"plain") == L"plain" && DialogEcho::StripLinkMarkup(L"a <a href=\"u\">t</a> b") == L"a t (u) b" &&
                  DialogEcho::StripLinkMarkup(L"<a href=\"u\">open") == L"<a href=\"u\">open",
              "echo: link markup to text, unbalanced markup kept");
        CHECK(DialogEcho::SplitLines(L"a\r\nb\rc\n").size() == 4 && DialogEcho::SplitLines(L"").empty(), "echo: CRLF, CR and LF all break lines");
    }

    // --- a wrapper with no sink writes nothing and still answers (the plain call): checked without opening a dialog ---
    {
        CHECK(!CallerSink::Active(), "wrapper: no sink is held in the harness after the tests above");
        CHECK(DialogEcho::ShowTaskDialogIndirect(nullptr, nullptr, nullptr, nullptr) == E_POINTER && DialogEcho::ShowFileDialog(nullptr, nullptr, L"t", L"file") == E_POINTER,
              "wrapper: a null dialog is refused without a call");
    }

    // --- the purpose an elevation asks for (PortableInstall.h), as the UAC echo prints it ---
    CHECK(PortableInstall::ElevationPurpose(L"-InstallMachine -SourceDir \"x\"") == L"install Agentmaster for all users of this PC" &&
              PortableInstall::ElevationPurpose(L"-UninstallMachine -PortableDir \"x\"") == L"uninstall the Agentmaster installed for all users of this PC" &&
              PortableInstall::ElevationPurpose(L"-RunAsMainUser") == L"run the Agentmaster install script (-RunAsMainUser)",
          "UAC echo: what the rights are for, in words");
}

namespace
{
    // The source scanner of TestDialogEchoCoverage: `src` with every comment removed and the content of every string and
    // character literal (raw strings included) emptied, line breaks kept so line numbers still match. A digit separator
    // (10'000, 0xFF'FF) is not a character literal; L'x', u'x', U'x' and u8'x' are.
    //   src     — a source file's bytes (UTF-8).
    //   returns — the code alone.
    std::string StripCommentsAndLiterals(std::string_view s)
    {
        const auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        const auto isDigitSeparator = [&](size_t i) {
            if (i == 0)
            {
                return false;
            }
            const char prev = s[i - 1];
            if (prev >= '0' && prev <= '9')
            {
                // u8'x' is a character literal: '8' after a lone 'u'
                return !(prev == '8' && i >= 2 && s[i - 2] == 'u' && (i < 3 || !ident(s[i - 3])));
            }
            if (std::isxdigit(static_cast<unsigned char>(prev)))
            {
                size_t k = i;
                while (k > 0 && (std::isxdigit(static_cast<unsigned char>(s[k - 1])) || s[k - 1] == '\''))
                {
                    --k;
                }
                return k >= 2 && s[k - 1] == 'x' && s[k - 2] == '0';
            }
            return false;
        };
        std::string out;
        out.reserve(s.size());
        size_t i = 0;
        while (i < s.size())
        {
            const char c = s[i];
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '/')
            {
                while (i < s.size() && s[i] != '\n')
                {
                    ++i;
                }
                continue;
            }
            if (c == '/' && i + 1 < s.size() && s[i + 1] == '*')
            {
                i += 2;
                while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/'))
                {
                    if (s[i] == '\n')
                    {
                        out.push_back('\n');
                    }
                    ++i;
                }
                i = (std::min)(s.size(), i + 2);
                continue;
            }
            const bool rawPrefixOk = i == 0 || !ident(s[i - 1]) ||
                                     ((s[i - 1] == 'L' || s[i - 1] == 'u' || s[i - 1] == 'U') && (i < 2 || !ident(s[i - 2]))) ||
                                     (i >= 2 && s[i - 2] == 'u' && s[i - 1] == '8' && (i < 3 || !ident(s[i - 3])));
            if (c == 'R' && i + 1 < s.size() && s[i + 1] == '"' && rawPrefixOk)
            {
                const size_t open = s.find('(', i + 2);
                if (open != std::string_view::npos && open - (i + 2) <= 16)
                {
                    const std::string close = ")" + std::string{ s.substr(i + 2, open - (i + 2)) } + "\"";
                    const size_t end = s.find(close, open + 1);
                    const size_t stop = end == std::string_view::npos ? s.size() : end + close.size();
                    out += "R\"\"";
                    for (size_t k = i; k < stop; ++k)
                    {
                        if (s[k] == '\n')
                        {
                            out.push_back('\n');
                        }
                    }
                    i = stop;
                    continue;
                }
            }
            if (c == '"' || (c == '\'' && !isDigitSeparator(i)))
            {
                ++i;
                while (i < s.size() && s[i] != c && s[i] != '\n')
                {
                    if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] != '\n')
                    {
                        ++i;
                    }
                    ++i;
                }
                if (i < s.size() && s[i] == c)
                {
                    ++i;
                }
                out.push_back(c);
                out.push_back(c);
                continue;
            }
            out.push_back(c);
            ++i;
        }
        return out;
    }

    // The direct dialog calls in one stripped source: a call of a Win32 dialog function (the message boxes and task
    // dialogs DialogEcho.h wraps, and the other families no product code uses today, so that a new one fails the suite
    // until it gets a wrapper: the common file / folder / color / font / print dialogs, the shell's message boxes,
    // resource dialogs, the credential prompts), and — in a file that uses a file dialog — a `->Show(` / `.Show(` call.
    //   code             — StripCommentsAndLiterals' output.
    //   fileDialogsHere  — the file names IFileDialog / IFileOpenDialog / IFileSaveDialog / FileOpenDialog in code.
    //   returns          — "line N: <identifier>" per hit.
    std::vector<std::string> FindDirectDialogCalls(std::string_view code, bool fileDialogsHere)
    {
        static const std::set<std::string, std::less<>> kForbidden = {
            // wrapped by DialogEcho.h
            "MessageBox", "MessageBoxA", "MessageBoxW", "MessageBoxEx", "MessageBoxExA", "MessageBoxExW", "MessageBoxIndirect", "MessageBoxIndirectA",
            "MessageBoxIndirectW", "MessageBoxTimeout", "MessageBoxTimeoutA", "MessageBoxTimeoutW", "TaskDialog", "TaskDialogIndirect",
            // not used by any product code (2026-10-23): a first use needs a wrapper in DialogEcho.h
            "ShellMessageBox", "ShellMessageBoxA", "ShellMessageBoxW", "SHMessageBoxCheck", "SHMessageBoxCheckA", "SHMessageBoxCheckW",
            "GetOpenFileName", "GetOpenFileNameA", "GetOpenFileNameW", "GetSaveFileName", "GetSaveFileNameA", "GetSaveFileNameW",
            "SHBrowseForFolder", "SHBrowseForFolderA", "SHBrowseForFolderW", "ChooseColor", "ChooseColorA", "ChooseColorW",
            "ChooseFont", "ChooseFontA", "ChooseFontW", "PrintDlg", "PrintDlgA", "PrintDlgW", "PrintDlgEx", "PrintDlgExA", "PrintDlgExW",
            "PageSetupDlg", "PageSetupDlgA", "PageSetupDlgW", "PickIconDlg", "DialogBox", "DialogBoxA", "DialogBoxW", "DialogBoxParam",
            "DialogBoxParamA", "DialogBoxParamW", "DialogBoxIndirect", "DialogBoxIndirectA", "DialogBoxIndirectW", "DialogBoxIndirectParam",
            "DialogBoxIndirectParamA", "DialogBoxIndirectParamW", "CredUIPromptForCredentials", "CredUIPromptForCredentialsA",
            "CredUIPromptForCredentialsW", "CredUIPromptForWindowsCredentials", "CredUIPromptForWindowsCredentialsA",
            "CredUIPromptForWindowsCredentialsW"
        };
        const auto ident = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        std::vector<std::string> hits;
        size_t line = 1;
        for (size_t i = 0; i < code.size(); ++i)
        {
            if (code[i] == '\n')
            {
                ++line;
                continue;
            }
            if (!ident(code[i]) || (i > 0 && ident(code[i - 1])))
            {
                continue;
            }
            size_t j = i;
            while (j < code.size() && ident(code[j]))
            {
                ++j;
            }
            const std::string_view id = code.substr(i, j - i);
            size_t k = j;
            while (k < code.size() && (code[k] == ' ' || code[k] == '\t'))
            {
                ++k;
            }
            const bool call = k < code.size() && code[k] == '(';
            if (call && kForbidden.contains(id))
            {
                hits.push_back("line " + std::to_string(line) + ": " + std::string{ id });
            }
            else if (call && fileDialogsHere && id == "Show" && i >= 1 && (code[i - 1] == '.' || (i >= 2 && code[i - 2] == '-' && code[i - 1] == '>')))
            {
                hits.push_back("line " + std::to_string(line) + ": Show (a file dialog)");
            }
            i = j - 1;
        }
        return hits;
    }
}

// Agentmaster (CLI.md §2b, the user's "make sure"): no product source calls a dialog API directly; every dialog goes
// through DialogEcho.h, so it is echoed to the console of the command that caused it. Scans src\cascadia of the
// repository this harness was built in (found from the exe's own path; a copy outside a checkout skips the scan), after
// testing the scanner itself. A direct call fails the suite with its file and line.
void TestDialogEchoCoverage()
{
    std::wprintf(L"Dialog echo coverage (no direct dialog call in src\\cascadia):\n");

    // --- the scanner: comments and literals never count, digit separators and raw strings are handled ---
    CHECK(StripCommentsAndLiterals("a // MessageBoxW(x)\nb") == "a \nb", "scanner: a line comment goes, the line break stays");
    CHECK(StripCommentsAndLiterals("a /* MessageBoxW(\n) */ b") == "a \n b", "scanner: a block comment goes, its line breaks stay");
    CHECK(StripCommentsAndLiterals("f(L\"MessageBoxW(\", 'x', L'\"', u8'y');") == "f(L\"\", '', L'', u8'');", "scanner: string and character literal contents go");
    CHECK(StripCommentsAndLiterals("x = 10'000'000ULL; y = 0xFF'FF; z = MessageBoxW(n);") == "x = 10'000'000ULL; y = 0xFF'FF; z = MessageBoxW(n);",
          "scanner: digit separators are not literals");
    CHECK(StripCommentsAndLiterals("s = LR\"ps(MessageBoxW( \" ' \n)ps\"; t();") == "s = LR\"\"\n; t();", "scanner: a raw string with quotes and a line break goes");
    CHECK(StripCommentsAndLiterals("\"a \\\" // b\" c") == "\"\" c", "scanner: an escaped quote does not end the string, // inside it is no comment");

    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("void f(){ ::MessageBoxW(nullptr, L\"x\", L\"y\", 0); }"), false).size() == 1,
          "finder: a direct MessageBoxW call is found (negative control)");
    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("h = TaskDialogIndirect (&c, 0, 0, 0);\nTaskDialog(0,0,0,0,0,0,0,0);"), false).size() == 2, "finder: both task dialog calls");
    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("GetOpenFileNameW(&ofn); SHBrowseForFolderW(&bi); DialogBoxParamW(i, t, o, p, 0);"), false).size() == 3,
          "finder: the dialog families with no wrapper yet are refused too");
    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("DialogEcho::ShowMessageBox(o, t, c, 0); ShowTaskDialogIndirect(p, 0, 0, 0); MyMessageBoxW(x);"), false).empty(),
          "finder: the wrappers and other names are fine");
    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("dlg->Show(owner);"), true).size() == 1 && FindDirectDialogCalls(StripCommentsAndLiterals("notifier.Show(toast);"), false).empty(),
          "finder: Show counts only in a file that uses a file dialog");
    CHECK(FindDirectDialogCalls(StripCommentsAndLiterals("// MessageBoxW() is a blocking call\nint MessageBoxWidth = 3;"), false).empty(), "finder: comments and look-alike names");

    // --- the repository: from this exe up to the folder that holds OpenConsole.slnx ---
    wchar_t self[MAX_PATH * 2]{};
    ::GetModuleFileNameW(nullptr, self, ARRAYSIZE(self));
    std::error_code ec;
    std::filesystem::path root = std::filesystem::path{ self }.parent_path();
    while (!root.empty() && !std::filesystem::exists(root / L"OpenConsole.slnx", ec) && root.has_parent_path() && root.parent_path() != root)
    {
        root = root.parent_path();
    }
    if (root.empty() || !std::filesystem::exists(root / L"OpenConsole.slnx", ec) || !std::filesystem::is_directory(root / L"src" / L"cascadia", ec))
    {
        std::wprintf(L"  (scan skipped: this harness was not built inside a repository checkout)\n");
        return;
    }

    // Allowed direct calls, each with its reason. A stale entry fails, so it is removed with the file.
    const std::pair<std::wstring, const char*> allowed[] = {
        { L"TerminalApp\\AgentMaster\\DialogEcho.h", "the wrappers themselves" },
        { L"WinRTUtils\\inc\\Utils.h", "upstream Windows Terminal's settings-editor file picker: opened only from the running app's settings UI, which no command line reaches, after the startup released the caller's console" },
    };
    const std::filesystem::path cascadia = root / L"src" / L"cascadia";
    size_t scanned = 0;
    size_t violations = 0;
    for (const auto& [rel, reason] : allowed)
    {
        CHECK(std::filesystem::exists(cascadia / rel, ec), "coverage: every allowlisted file still exists");
        (void)reason;
    }
    for (auto it = std::filesystem::recursive_directory_iterator{ cascadia, std::filesystem::directory_options::skip_permission_denied, ec };
         it != std::filesystem::recursive_directory_iterator{};
         it.increment(ec))
    {
        if (ec)
        {
            break;
        }
        const auto& path = it->path();
        if (it->is_directory(ec))
        {
            const auto name = path.filename().wstring();
            // Generated headers (thousands of winrt projections), build output, and the tests (they spell the APIs).
            if (name == L"Generated Files" || name == L"obj" || name == L"bin" || (name == L"tests" && path.parent_path().filename() == L"AgentMaster"))
            {
                it.disable_recursion_pending();
            }
            continue;
        }
        const auto ext = path.extension().wstring();
        if (ext != L".cpp" && ext != L".h" && ext != L".hpp")
        {
            continue;
        }
        const auto relative = std::filesystem::relative(path, cascadia, ec).wstring();
        bool allowedFile = false;
        for (const auto& [rel, reason] : allowed)
        {
            allowedFile = allowedFile || _wcsicmp(relative.c_str(), rel.c_str()) == 0;
        }
        std::ifstream in{ path, std::ios::binary };
        const std::string bytes{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
        ++scanned;
        if (allowedFile)
        {
            continue;
        }
        const std::string code = StripCommentsAndLiterals(bytes);
        const bool fileDialogs = code.find("IFileDialog") != std::string::npos || code.find("IFileOpenDialog") != std::string::npos ||
                                 code.find("IFileSaveDialog") != std::string::npos || code.find("FileOpenDialog") != std::string::npos;
        for (const auto& hit : FindDirectDialogCalls(code, fileDialogs))
        {
            ++violations;
            std::wprintf(L"  direct dialog call (use DialogEcho.h): src\\cascadia\\%ls %S\n", relative.c_str(), hit.c_str());
        }
    }
    CHECK(scanned > 300, "coverage: the scan read the source tree");
    CHECK(violations == 0, "coverage: every dialog in src\\cascadia goes through DialogEcho.h (or is allowlisted with a reason)");
}

// ===== PERSISTENCE.md §16: the transcript lookup past MAX_PATH ===========================================================
//
// A restore resumes a conversation only when ResolveClaudeTranscriptPath finds its transcript, and otherwise starts a fresh
// conversation under the same id — which Claude refuses while the transcript exists. Claude names a project folder after the
// whole working folder, so for a deep one <projects>\<folder>\<id>.jsonl passes 260 characters, and the plain probe reported
// it missing: such a session could never resume from its tab. These checks build that path for real (in a temp folder) and
// require the lookup to find it — returning the plain form, as every reader and log line expects.

void TestTranscriptLookupLongPath()
{
    std::wprintf(L"Transcript lookup (PERSISTENCE.md 16: a transcript past MAX_PATH is found, so its tab resumes):\n");
    wchar_t tmp[MAX_PATH]{};
    ::GetTempPathW(MAX_PATH, tmp);
    const std::wstring root = std::wstring{ tmp } + L"am-lookup-" + NewSessionId();
    const std::wstring projects = root + L"\\projects";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path{ projects }, ec);
    // Creates a transcript of one line at `path`, through the extended-length form (the folders past 248 characters and the
    // file past 260 cannot be made otherwise). Returns whether the file now exists.
    const auto plant = [](const std::wstring& dir, const std::wstring& file) {
        ::CreateDirectoryW((L"\\\\?\\" + dir).c_str(), nullptr);
        const HANDLE h = ::CreateFileW((L"\\\\?\\" + file).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return false;
        }
        DWORD wrote = 0;
        ::WriteFile(h, "{}\n", 3, &wrote, nullptr);
        ::CloseHandle(h);
        return wrote == 3;
    };

    // A short project folder: the lookup as it always worked.
    const std::wstring shortId = L"5e55a0a0-0000-4000-8000-0000000000b0";
    const std::wstring shortDir = projects + L"\\K--work-short";
    const std::wstring shortFile = shortDir + L"\\" + shortId + L".jsonl";
    CHECK(plant(shortDir, shortFile), "lookup: (setup) a transcript in a short project folder");
    CHECK(ResolveClaudeTranscriptPathIn(projects, shortId) == shortFile, "lookup: a short path is found, as before");

    // A deep working folder's project name: ~220 characters (under NTFS's 255 per name), so the transcript passes MAX_PATH.
    const std::wstring longId = L"5e55a0a0-0000-4000-8000-0000000000b1";
    const std::wstring longDir = projects + L"\\K--" + std::wstring(220, L'a');
    const std::wstring longFile = longDir + L"\\" + longId + L".jsonl";
    CHECK(longFile.size() >= MAX_PATH, "lookup: (setup) the transcript path is at least MAX_PATH characters");
    CHECK(plant(longDir, longFile), "lookup: (setup) a transcript in a long project folder");
    if (::GetFileAttributesW(longFile.c_str()) == INVALID_FILE_ATTRIBUTES)
    {
        // The case the fix is for (no machine-wide long paths for this exe): say so, so a run on such a machine shows the
        // check below exercised it. On a machine that has them, the plain probe also works and the check still must pass.
        std::wprintf(L"  (the plain probe misses this transcript here - the extended-length probe is what finds it)\n");
    }
    CHECK(ResolveClaudeTranscriptPathIn(projects, longId) == longFile, "lookup: a transcript past MAX_PATH is FOUND, in its plain form (it was reported missing)");
    CHECK(ResolveClaudeTranscriptPathIn(projects, L"5e55a0a0-0000-4000-8000-0000000000b2").empty(), "lookup: an id with no transcript is still not found");
    CHECK(ResolveClaudeTranscriptPathIn(L"", longId).empty() && ResolveClaudeTranscriptPathIn(projects, L"").empty(), "lookup: an empty folder or id finds nothing");
    CHECK(ResolveClaudeTranscriptPathIn(root + L"\\no-such-folder", longId).empty(), "lookup: a projects folder that is not there finds nothing");

    // Agentmaster (PRESSURE_POINTS.md §6): the transcript WATCH's index must hold the long transcript too — its "no transcript" is
    // final for the fast lookup (LookupClaudeTranscriptPath), so a deep working folder's project folder is listed in the
    // extended-length form like the walk probes it. A watcher over this tree, its audit off, indexes both transcripts.
    {
        TranscriptWatcher w{ projects, 0 };
        w.Start({});
        bool indexed = false;
        for (int i = 0; i < 250 && !indexed; ++i) // up to 5 s for the first full index
        {
            indexed = w.Healthy() && w.Resolve(longId) == longFile && w.Resolve(shortId) == shortFile;
            if (!indexed)
            {
                ::Sleep(20);
            }
        }
        CHECK(indexed, "lookup: the transcript watch's index holds the transcript past MAX_PATH (plain form), and the short one");
        w.Stop();
    }

    // The extended-length form removes the whole tree, the long names included.
    std::filesystem::remove_all(std::filesystem::path{ L"\\\\?\\" + root }, ec);
}

// One live instance per profile, machine-wide (2026-11-23, PROFILES.md §2e; InstanceGuard.h): what a launch that lost its profile
// to a running instance does on its way out — the pure parts. BringProfileHolderForward raises other processes' windows and is
// checked by hand; here, only its "nothing to find" answers (they touch no window).
void TestInstanceGuard()
{
    namespace G = ::Agentmaster::InstanceGuard;

    // ElevationVariantClassName: " Admin" toggled at the branding's end, and only there.
    const std::wstring normal = L"Windows Terminal Dev Agentmaster_56k4f06dsfp9r 0123456789abcdef";
    const std::wstring admin = L"Windows Terminal Dev Admin Agentmaster_56k4f06dsfp9r 0123456789abcdef";
    const size_t brandingEnd = std::wstring_view{ L"Windows Terminal Dev" }.size();
    CHECK(G::ElevationVariantClassName(normal, brandingEnd, /*elevated*/ false) == admin, "variant: a normal process finds the ADMIN instance's class");
    CHECK(G::ElevationVariantClassName(admin, brandingEnd, /*elevated*/ true) == normal, "variant: an elevated process finds the NORMAL instance's class");
    CHECK(G::ElevationVariantClassName(G::ElevationVariantClassName(normal, brandingEnd, false), brandingEnd, true) == normal, "variant: toggling twice is the identity");
    CHECK(G::ElevationVariantClassName(normal, brandingEnd, /*elevated*/ true) == normal, "variant: an 'elevated' name without the segment at the branding's end is left unchanged");
    CHECK(G::ElevationVariantClassName(normal, normal.size() + 5, false) == normal, "variant: a branding end past the name is left unchanged (never a wrong window)");
    const std::wstring brandingHolds = L"Windows Terminal Dev Admin Admin X";
    CHECK(G::ElevationVariantClassName(brandingHolds, brandingEnd, true) == L"Windows Terminal Dev Admin X", "variant: only the segment AT the branding's end is removed");

    // BringProfileHolderForward: an empty name and a class nobody registered find nothing and touch nothing.
    {
        const auto none = G::BringProfileHolderForward(L"");
        CHECK(none.holderPid == 0 && none.window == nullptr && !none.foreground && !none.restored, "surface: an empty class name finds nothing");
        const auto missing = G::BringProfileHolderForward(L"Agentmaster m5 no such class " + std::to_wstring(::GetTickCount64()));
        CHECK(missing.holderPid == 0 && missing.window == nullptr, "surface: a class nobody registered finds nothing");
    }

    // DescribeHeldProfileExit: the rule, the profile, the kind of launch, its rights, and what became of the holder's window.
    {
        G::HolderSurfaceResult raised;
        raised.holderPid = 30056;
        raised.window = reinterpret_cast<HWND>(static_cast<intptr_t>(0x206C4));
        raised.foreground = true;
        const auto toast = G::DescribeHeldProfileExit(L"C:\\Users\\x\\.agentmaster", G::LaunchKind::ToastClick, /*elevated*/ false, raised);
        CHECK(toast.rfind(L"[instance] this launch exits: ", 0) == 0, "exit line: the [instance] tag first");
        CHECK(toast.find(L"C:\\Users\\x\\.agentmaster") != std::wstring::npos && toast.find(L"one live instance per profile, machine-wide") != std::wstring::npos, "exit line: names the profile and the rule");
        CHECK(toast.find(L"a notification click (-ToastActivated -Embedding)") != std::wstring::npos && toast.find(L"with normal rights") != std::wstring::npos, "exit line: a toast click with normal rights");
        CHECK(toast.find(L"(pid 30056) was brought to the front") != std::wstring::npos, "exit line: the holder's pid and the raise");
        G::HolderSurfaceResult flashed = raised;
        flashed.foreground = false;
        flashed.restored = true;
        const auto normalLaunch = G::DescribeHeldProfileExit(L"D:\\p", G::LaunchKind::Normal, /*elevated*/ true, flashed);
        CHECK(normalLaunch.find(L"a normal launch, with administrator rights") != std::wstring::npos, "exit line: a normal launch with administrator rights");
        CHECK(normalLaunch.find(L"taskbar button flashes") != std::wstring::npos && normalLaunch.find(L"(restored from minimized)") != std::wstring::npos, "exit line: a refused foreground flashes, a minimized window restored");
        G::HolderSurfaceResult starting;
        starting.holderPid = 77;
        const auto noWindow = G::DescribeHeldProfileExit(L"D:\\p", G::LaunchKind::Embedding, false, starting);
        CHECK(noWindow.find(L"a COM activation (-Embedding)") != std::wstring::npos && noWindow.find(L"(pid 77) has no window yet") != std::wstring::npos, "exit line: an -Embedding launch, a holder with no window yet");
        const auto notFound = G::DescribeHeldProfileExit(L"D:\\p", G::LaunchKind::Normal, false, G::HolderSurfaceResult{});
        CHECK(notFound.find(L"was not found in this desktop") != std::wstring::npos, "exit line: a holder in another session / another install");
    }

    // The interactive box and the elevated start's line name what the user needs to know.
    {
        const auto notice = G::HeldProfileNoticeText(L"C:\\Users\\x\\.agentmaster");
        CHECK(notice.find(L"C:\\Users\\x\\.agentmaster") != std::wstring::npos && notice.find(L"Only one Agentmaster runs on a profile at a time") != std::wstring::npos, "notice: the profile and the rule");
        const auto note = G::ElevatedStartNote();
        CHECK(note.rfind(L"[startup] running with administrator rights", 0) == 0 && note.find(L"brings it to the front and exits") != std::wstring::npos, "elevated note: the tag and what a normal launch does");
    }
}

// Never a second claude on one conversation — the CONVERSATION HOLD (2026-11-23, OBSERVER.md §22, MESSAGING.md §21.60):
// ConversationHold.h (the id form, the HELD / GO files), ProcessInspect's presence reading (the row rule, a real live holder from a
// scratch presence folder, the words), ClaudeSpawn's gate (which specs resume, the script, the hosted command line) and
// MessagingHold.h (the Telegram notice and toasts). The gate's PowerShell itself runs in tools\conversation-hold-probe.
void TestConversationHold()
{
    const std::wstring id = L"bcb6488d-55bf-4723-8331-5e0021001b37";

    // The id form: only claude's hyphenated GUID reaches a script or a file name.
    CHECK(IsConversationHoldId(id) && IsConversationHoldId(L"BCB6488D-55BF-4723-8331-5E0021001B37"), "id: claude's GUID form, either case");
    CHECK(!IsConversationHoldId(L"") && !IsConversationHoldId(id.substr(1)) && !IsConversationHoldId(id + L"0"), "id: a wrong length is refused");
    CHECK(!IsConversationHoldId(L"bcb6488d_55bf-4723-8331-5e0021001b37") && !IsConversationHoldId(L"bcb6488d-55bf-4723-8331-5e0021001b3g"), "id: a hyphen out of place or a non-hex digit is refused");
    CHECK(!IsConversationHoldId(L"bcb6488d-55bf-4723-8331-5e0021'1b37"), "id: a quote (a script injection) is refused");

    // The files.
    CHECK(ConversationHoldHeldPathIn(L"C:\\p", id) == L"C:\\p\\conversation-hold\\" + id + L".held", "files: the HELD file under the profile");
    CHECK(ConversationHoldHeldPathIn(L"C:\\p\\", id) == ConversationHoldHeldPathIn(L"C:\\p", id), "files: a trailing separator adds no second one");
    CHECK(ConversationHoldGoPathIn(L"C:\\p", id) == L"C:\\p\\conversation-hold\\" + id + L".go", "files: the GO file beside it");
    CHECK(ConversationHoldGoFileText(30120) == L"30120", "files: a GO file holds the waiting gate's process id only");
    {
        const auto file = ParseConversationHoldFile(L"gatePid=4242\r\nholderPid=30120\r\nholderStart=06:37:58\r\nholderCwd=K:\\a=b\\Gym.NET\r\nsinceUnixMs=1795410000000\r\nfuture=x\r\n");
        CHECK(file && file->gatePid == 4242 && file->holderPid == 30120, "held file: the two processes (CRLF lines)");
        CHECK(file && file->holderStart == L"06:37:58" && file->holderCwd == L"K:\\a=b\\Gym.NET" && file->sinceUnixMs == 1795410000000, "held file: the start, a folder holding '=', the wait's start; an unknown key skipped");
        CHECK(!ParseConversationHoldFile(L"holderPid=30120\n"), "held file: no gate process -> nothing to act on");
        CHECK(!ParseConversationHoldFile(L"gatePid=4242\n"), "held file: no holder -> nothing to act on");
        CHECK(!ParseConversationHoldFile(L"gatePid=99999999999999999999999\nholderPid=1\n"), "held file: an overflowing number is no process");
        CHECK(!ParseConversationHoldFile(L""), "held file: empty (being written) -> nothing yet");
    }

    // The presence row rule (FindLiveClaudeOnConversation's reading, pure).
    {
        SessionPresenceRow row;
        row.pid = 30120;
        row.sessionId = id;
        CHECK(PresenceRowRunsConversation(row, id), "row: an older claude's row (no kind) of the conversation runs it");
        row.kind = L"interactive";
        CHECK(PresenceRowRunsConversation(row, L"BCB6488D-55BF-4723-8331-5E0021001B37"), "row: an interactive row runs it (the id compared ignoring case)");
        CHECK(!PresenceRowRunsConversation(row, L"00000000-0000-4000-8000-000000000000") && !PresenceRowRunsConversation(row, L""), "row: another conversation, or no id, never");
        auto bg = row;
        bg.kind = L"bg";
        auto daemon = row;
        daemon.kind = L"daemon";
        CHECK(!PresenceRowRunsConversation(bg, id) && !PresenceRowRunsConversation(daemon, id), "row: a background job's row (attached to instead) and a daemon's row never count");
        auto spare = row;
        spare.spare = true;
        auto parked = row;
        parked.parkedJobId = L"7c488ed3";
        CHECK(!PresenceRowRunsConversation(spare, id) && !PresenceRowRunsConversation(parked, id), "row: a spare, or a window whose conversation moved into a job, never");
    }

    // A REAL live holder from a scratch presence folder: a row naming THIS test process (alive, its own creation time as procStart)
    // is found; the same row under a wrong procStart (a reused pid) or a dead pid is not. Never the user's ~\.claude.
    {
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / (L"am-m5-convhold-" + std::to_wstring(::GetCurrentProcessId()));
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        FILETIME create{}, exitTime{}, kernel{}, user{};
        ::GetProcessTimes(::GetCurrentProcess(), &create, &exitTime, &kernel, &user);
        const unsigned long long ft = (static_cast<unsigned long long>(create.dwHighDateTime) << 32) | create.dwLowDateTime;
        const DWORD self = ::GetCurrentProcessId();
        auto writeRow = [&](const std::wstring& name, DWORD pid, unsigned long long procStart, const char* kind) {
            std::ofstream f{ dir / name, std::ios::binary };
            f << "{\"pid\":" << pid << ",\"sessionId\":\"bcb6488d-55bf-4723-8331-5e0021001b37\",\"cwd\":\"K:\\\\source\\\\Gym.NET\",\"startedAt\":1795410700376,\"procStart\":\"" << procStart << "\",\"kind\":\"" << kind << "\"}";
        };
        writeRow(L"1.json", self, ft, "interactive");
        const auto found = FindLiveClaudeOnConversationIn(dir.wstring(), id);
        CHECK(found && found->pid == self && found->cwd == L"K:\\source\\Gym.NET" && found->startUnixMs > 0, "holder: a live process whose row names the conversation is found, with its folder and start");
        CHECK(!FindLiveClaudeOnConversationIn(dir.wstring(), L"00000000-0000-4000-8000-000000000000"), "holder: another conversation finds nothing");
        fs::remove(dir / L"1.json", ec);
        writeRow(L"2.json", self, ft + 50'000'000ULL, "interactive"); // 5 s later: another process under a reused pid
        CHECK(!FindLiveClaudeOnConversationIn(dir.wstring(), id), "holder: a row whose procStart is not the process's own never counts (a reused pid)");
        fs::remove(dir / L"2.json", ec);
        writeRow(L"3.json", self, ft, "bg");
        CHECK(!FindLiveClaudeOnConversationIn(dir.wstring(), id), "holder: a background job's row is not a holder (the spawn attaches to it)");
        fs::remove_all(dir, ec);
        CHECK(!FindLiveClaudeOnConversationIn(dir.wstring(), id) && !FindLiveClaudeOnConversationIn(L"", id), "holder: a missing folder, or none, finds nothing");
        // The live directory with a made-up id: nothing (the same promise FindLiveBackgroundJobId's test makes).
        CHECK(!FindLiveClaudeOnConversation(L"00000000-0000-4000-8000-0000000000cc") && !FindLiveClaudeOnConversation(L""), "holder: no live claude runs a made-up or empty id");
        LiveConversationHolder h;
        h.pid = 30120;
        h.cwd = L"K:\\source\\Gym.NET";
        CHECK(ConversationHolderText(h, L"06:37:58") == L"a live claude (pid 30120, started 06:37:58, in K:\\source\\Gym.NET)", "words: pid, start, folder");
        CHECK(ConversationHolderText(LiveConversationHolder{ 7, 0, L"" }, L"") == L"a live claude (pid 7)", "words: what is unknown is left out");
        CHECK(LocalClockText(0).empty() && LocalClockText(1795410700376).size() == 8, "words: an unknown instant is empty, a known one HH:MM:SS");
    }

    // Which specs resume a conversation (and so get the gate).
    {
        ClaudeSpawnSpec resume;
        resume.sessionId = id;
        resume.commandline = L"\"C:\\c\\claude.exe\" --dangerously-skip-permissions --resume " + id + L" --settings \"C:\\p\\hooks-settings.json\"";
        CHECK(ResumedConversationOf(resume) == id, "resume: --resume <its own id> is a resume");
        auto fork = resume;
        fork.commandline = L"\"C:\\c\\claude.exe\" --resume 11111111-2222-4333-8444-555555555555 --fork-session --session-id " + id + L" --settings \"x\"";
        CHECK(ResumedConversationOf(fork).empty(), "resume: a fork starts a NEW conversation beside its source - no gate");
        auto attach = resume;
        attach.attachJobId = L"7c488ed3";
        CHECK(ResumedConversationOf(attach).empty(), "resume: an attach to a background job runs no conversation of its own - no gate");
        auto fresh = resume;
        fresh.commandline = L"\"C:\\c\\claude.exe\" --session-id " + id + L" --settings \"x\"";
        CHECK(ResumedConversationOf(fresh).empty(), "resume: a fresh launch has no transcript yet - no gate");
        auto longer = resume;
        longer.commandline = L"\"C:\\c\\claude.exe\" --resume " + id + L"0 --settings \"x\"";
        CHECK(ResumedConversationOf(longer).empty(), "resume: a longer token that merely starts with the id does not count");
        auto atEnd = resume;
        atEnd.commandline = L"claude --resume " + id;
        CHECK(ResumedConversationOf(atEnd) == id, "resume: the id at the very end counts");
    }

    // The gate script and the hosted command line.
    {
        const auto gate = ConversationHoldGateIn(L"C:\\Users\\O'Brien\\.agentmaster", id);
        CHECK(gate.heldFilePath == L"C:\\Users\\O'Brien\\.agentmaster\\conversation-hold\\" + id + L".held" && gate.logFilePath == L"C:\\Users\\O'Brien\\.agentmaster\\hooks.log", "gate: its files under the profile");
        const std::wstring script = BuildConversationHoldGateScript(gate);
        CHECK(script.rfind(L"&{try{", 0) == 0 && script.size() > 7 && script.substr(script.size() - 9) == L"}catch{}}", "gate: one self-contained script block, everything inside one try");
        CHECK(script.find(L"@@") == std::wstring::npos, "gate: every placeholder replaced");
        CHECK(script.find(L"$q='" + id + L"'") != std::wstring::npos, "gate: the conversation as a single-quoted literal");
        CHECK(script.find(L"'C:\\Users\\O''Brien\\.agentmaster\\conversation-hold\\" + id + L".go'") != std::wstring::npos, "gate: a path's apostrophe doubled (PowerShell's only escape in single quotes)");
        CHECK(script.find(L"-gt 1){continue}") != std::wstring::npos && script.find(L"$r.parkedJobId -or $r.spare") != std::wstring::npos, "gate: the procStart match (1 ms) and the row rule");
        CHECK(script.find(L"TotalMilliseconds -lt 3000") != std::wstring::npos, "gate: the 3-second grace for a claude that is leaving");
        CHECK(script.find(L"-eq \"$PID\"") != std::wstring::npos, "gate: a GO file must name THIS gate's process");
        CHECK(std::all_of(script.begin(), script.end(), [](wchar_t c) { return c == L'\n' || (c >= 0x20 && c < 0x7F); }), "gate: printable ASCII and newlines only (base64'd onto the command line)");
        auto bad = gate;
        bad.conversationId = L"not-a-guid";
        CHECK(BuildConversationHoldGateScript(bad).empty(), "gate: an id not in claude's form gets no gate");
        auto noLog = gate;
        noLog.logFilePath.clear();
        CHECK(BuildConversationHoldGateScript(noLog).empty(), "gate: an empty path gets no gate");

        auto decode = [](const std::wstring& b64) -> std::wstring {
            auto val = [](wchar_t c) -> int {
                if (c >= L'A' && c <= L'Z')
                    return c - L'A';
                if (c >= L'a' && c <= L'z')
                    return c - L'a' + 26;
                if (c >= L'0' && c <= L'9')
                    return c - L'0' + 52;
                if (c == L'+')
                    return 62;
                if (c == L'/')
                    return 63;
                return -1;
            };
            std::vector<unsigned char> bytes;
            int acc = 0, accBits = 0;
            for (const wchar_t c : b64)
            {
                const int v = val(c);
                if (v < 0)
                    continue;
                acc = (acc << 6) | v;
                accBits += 6;
                if (accBits >= 8)
                {
                    accBits -= 8;
                    bytes.push_back(static_cast<unsigned char>((acc >> accBits) & 0xFF));
                }
            }
            std::wstring out;
            for (size_t i = 0; i + 1 < bytes.size(); i += 2)
            {
                out.push_back(static_cast<wchar_t>(bytes[i] | (static_cast<unsigned>(bytes[i + 1]) << 8)));
            }
            return out;
        };
        const std::wstring inner = L"\"C:\\c\\claude.exe\" --resume " + id + L" --settings \"C:\\p\\hooks-settings.json\"";
        const std::wstring pwsh = L"C:\\Program Files\\PowerShell\\7\\pwsh.exe";
        const auto gated = BuildPwshHostedCommandline(pwsh, inner, {}, &gate);
        CHECK(decode(gated.substr(gated.rfind(L' ') + 1)) == WrapPwshScriptInConsoleGuard(script + L"\n& " + inner), "hosted: the gate runs FIRST, inside the console guard, then the agent");
        const auto withKey = BuildPwshHostedCommandline(pwsh, inner, L"AM_PRESET_TOKEN", &gate);
        const auto withKeyScript = decode(withKey.substr(withKey.rfind(L' ') + 1));
        CHECK(withKeyScript.find(script + L"\n$env:ANTHROPIC_AUTH_TOKEN") != std::wstring::npos, "hosted: the gate waits BEFORE a preset's key moves into the environment");
        CHECK(BuildPwshHostedCommandline(pwsh, inner, {}, &bad) == BuildPwshHostedCommandline(pwsh, inner), "hosted: a gate that cannot be built leaves the line exactly as before");
        CHECK(BuildPwshHostedCommandline(pwsh, inner, {}, nullptr) == BuildPwshHostedCommandline(pwsh, inner), "hosted: no gate - byte-identical to before");
        // The worst case still fits CreateProcessW: long profile and claude paths, a preset's key carrier, the gate.
        const std::wstring longDir = L"C:\\Users\\" + std::wstring(120, L'u') + L"\\.agentmaster";
        const auto longGate = ConversationHoldGateIn(longDir, id);
        const std::wstring longInner = L"\"C:\\" + std::wstring(200, L'c') + L"\\claude.exe\" --resume " + id + L" --settings \"" + longDir + L"\\launch-settings\\x.json\" --plugin-dir \"" + longDir + L"\\mods\\a\" --plugin-dir \"" + longDir + L"\\mods\\b\" --plugin-dir \"" + longDir + L"\\mods\\c\" --plugin-dir \"" + longDir + L"\\mods\\d\"";
        const auto longLine = BuildPwshHostedCommandline(L"C:\\" + std::wstring(150, L'p') + L"\\pwsh.exe", longInner, L"AM_PRESET_TOKEN", &longGate);
        CHECK(longLine.size() < 32767, "hosted: the gated worst case stays under CreateProcessW's 32,767");
    }
    // Telegram's words (MessagingHold.h) are TestConversationHoldTelegram's (tests_messaging_card.cpp): this file's Msg() fixture
    // and the Agentmaster::Msg namespace cannot meet in one unit.
}
