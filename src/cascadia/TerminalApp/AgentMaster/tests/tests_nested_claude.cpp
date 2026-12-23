// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: NESTED CLAUDES (HOOKS.md "Nested claudes"). A `claude -p` that an agent runs from
// its Bash tool inherits the tab's WT_SESSION and Agentmaster's hooks, and its SessionStart used to take the tab away from the
// session that started it. Three parts: the pure reading of a process chain (JudgeHookSender), the registry's rules with
// injected processes, and REAL processes over the real pipe (copies of cmd.exe named claude.exe stand in for claude).
#include "m5_tests.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <system_error>
#include <utility>

namespace
{
    /// <summary>A hook as the bridge hands it over: the event, the tab and the claude that sent it.</summary>
    /// <param name="id">The session id the hook names.</param>
    /// <param name="event">The event.</param>
    /// <param name="token">The tab's WT_SESSION.</param>
    /// <param name="pid">The sending claude (0 = unknown).</param>
    /// <param name="startMs">Its start.</param>
    /// <param name="inside">Whether another claude stands above it.</param>
    /// <param name="source">SessionStart's source ("startup", "clear", …).</param>
    /// <returns>The message.</returns>
    HookMessage Sent(const std::wstring& id, HookEvent event, const std::wstring& token, uint32_t pid, int64_t startMs, bool inside = false, const std::wstring& source = {})
    {
        HookMessage m = Msg(id, event);
        m.cwd = L"K:/x";
        m.tabToken = token;
        m.claudePid = pid;
        m.claudeStartUnixMs = startMs;
        m.insideAnotherClaude = inside;
        m.source = source;
        return m;
    }

    /// <summary>One process of a chain.</summary>
    /// <param name="pid">Its id.</param>
    /// <param name="image">Its image's leaf name.</param>
    /// <returns>The entry; its start is its id, so an expected start can be written down.</returns>
    HookAncestor Proc(uint32_t pid, const wchar_t* image)
    {
        return HookAncestor{ pid, static_cast<int64_t>(pid), image };
    }

    /// <summary>The pure reading: which claude sent the hook, and whether another one stands above it.</summary>
    void NestedClaudeChain()
    {
        CHECK(JudgeHookSender({}).claudePid == 0, "chain: nothing read -> unknown sender");
        CHECK(JudgeHookSender({ Proc(9, L"powershell.exe"), Proc(8, L"pwsh.exe") }).claudePid == 0, "chain: no claude above the forwarder -> unknown sender");

        const auto exec = JudgeHookSender({ Proc(9, L"powershell.exe"), Proc(8, L"claude.exe"), Proc(7, L"pwsh.exe") });
        CHECK(exec.claudePid == 8 && exec.claudeStartUnixMs == 8 && !exec.insideAnotherClaude, "chain: exec-form hook -> the forwarder's parent, not nested");

        const auto shell = JudgeHookSender({ Proc(9, L"powershell.exe"), Proc(8, L"bash.exe"), Proc(7, L"bash.exe"), Proc(6, L"Claude.EXE"), Proc(5, L"pwsh.exe") });
        CHECK(shell.claudePid == 6 && !shell.insideAnotherClaude, "chain: shell-form hook -> the claude above the shells, any case");

        const auto nested = JudgeHookSender({ Proc(9, L"powershell.exe"), Proc(8, L"claude.exe"), Proc(7, L"bash.exe"), Proc(6, L"claude.exe"), Proc(5, L"pwsh.exe") });
        CHECK(nested.claudePid == 8 && nested.insideAnotherClaude, "chain: a claude under a claude -> the INNER one sent it, nested");
        CHECK(!JudgeHookSender({ Proc(9, L"powershell.exe"), Proc(8, L"claude.exe"), Proc(7, L"notclaude.exe"), Proc(6, L"claude.exe.bak") }).insideAnotherClaude,
              "chain: only the exact image name counts");
    }

    /// <summary>The registry's rules: a nested run never takes the tab, and everything that legitimately moves it still does.</summary>
    void NestedClaudeRules()
    {
        SessionRegistry reg;
        // The processes that run, each named by its id AND its start, like the real check: a reused id is another process.
        std::set<std::pair<uint32_t, int64_t>> running{ { 100, 1000 }, { 200, 5000 }, { 210, 6000 }, { 300, 9000 } };
        reg.SetClaudeRunsProbeForTests([&running](uint32_t pid, int64_t startMs) { return running.count({ pid, startMs }) != 0; });
        int adopted = 0;
        std::wstring last;
        reg.AddAdoptionHandler([&](const std::wstring& id, const std::wstring&, const std::wstring&) {
            ++adopted;
            last = id;
        });

        // The tab's own claude: a managed session that starts and works.
        {
            SessionInfo host = MakeSession(L"nc-host");
            host.live = true;
            host.tabToken = L"WT-NC";
            reg.Upsert(host);
        }
        reg.OnHookEvent(Sent(L"nc-host", HookEvent::SessionStart, L"wt-nc", 100, 1000, false, L"startup"));
        reg.OnHookEvent(Sent(L"nc-host", HookEvent::UserPromptSubmit, L"wt-nc", 100, 1000));
        CHECK(adopted == 1 && last == L"nc-host", "nested: the tab's own claude binds as always");
        CHECK(reg.Get(L"nc-host")->state == SessionState::Running, "nested: ...and its prompt runs");
        const auto records = reg.Count();

        // An agent's `claude -p`: the same tab, another process, while the tab's own claude still runs.
        reg.OnHookEvent(Sent(L"nc-run", HookEvent::SessionStart, L"wt-nc", 200, 5000, true, L"startup"));
        CHECK(adopted == 1, "nested: its SessionStart reaches no window (the tab is not taken)");
        CHECK(!reg.Get(L"nc-run").has_value() && reg.Count() == records, "nested: ...and makes no record (no card, no Telegram topic)");
        for (const auto event : { HookEvent::UserPromptSubmit, HookEvent::Notification, HookEvent::Stop, HookEvent::SessionEnd })
        {
            reg.OnHookEvent(Sent(L"nc-run", event, L"wt-nc", 200, 5000, true));
        }
        CHECK(reg.Get(L"nc-host")->live && reg.Get(L"nc-host")->state == SessionState::Running, "nested: the parent stays live and Running through all of it");

        // A broken process chain (the tool's shell already exited): the tab's own claude is known, so the pid alone decides.
        reg.OnHookEvent(Sent(L"nc-run2", HookEvent::SessionStart, L"wt-nc", 210, 6000, false, L"startup"));
        CHECK(adopted == 1 && !reg.Get(L"nc-run2").has_value(), "nested: dropped without the process tree's word too");

        // A run that RESUMES a session known here (source "resume", like an in-session /resume): neither the record's state nor
        // its tab token may move, or the lanes tick would bind it by the token.
        {
            SessionInfo archived = MakeSession(L"nc-old", SessionState::Idle);
            archived.live = false;
            reg.Upsert(archived);
        }
        reg.OnHookEvent(Sent(L"nc-old", HookEvent::SessionStart, L"wt-nc", 200, 5000, true, L"resume"));
        reg.OnHookEvent(Sent(L"nc-old", HookEvent::UserPromptSubmit, L"wt-nc", 200, 5000, true));
        // Its last hook, whose process was gone before it could be read: still known as nested.
        reg.OnHookEvent(Sent(L"nc-old", HookEvent::SessionEnd, L"wt-nc", 0, 0));
        const auto old = reg.Get(L"nc-old");
        CHECK(old && !old->live && old->state == SessionState::Idle && old->tabToken.empty(), "nested: a resumed known session is left exactly as it was");
        CHECK(adopted == 1, "nested: ...and is not bound to the tab");

        // The tab's own claude switching conversation: the same process, a new id. Must keep working.
        reg.OnHookEvent(Sent(L"nc-cleared", HookEvent::SessionStart, L"wt-nc", 100, 1000, false, L"clear"));
        CHECK(adopted == 2 && last == L"nc-cleared", "nested: a /clear by the tab's own claude still re-homes the tab");
        reg.OnHookEvent(Sent(L"nc-old", HookEvent::SessionStart, L"wt-nc", 100, 1000, false, L"resume"));
        CHECK(adopted == 3 && last == L"nc-old", "nested: a /resume by the tab's own claude re-homes it, even to a session a nested run had used");
        reg.OnHookEvent(Sent(L"nc-old", HookEvent::UserPromptSubmit, L"wt-nc", 0, 0));
        CHECK(reg.Get(L"nc-old")->state == SessionState::Running, "nested: ...and an unread sender of it counts again");

        // The tab's own claude exits and the user types `claude` again in the same tab: the new one takes over.
        running.erase({ 100, 1000 });
        reg.OnHookEvent(Sent(L"nc-next", HookEvent::SessionStart, L"wt-nc", 300, 9000, false, L"startup"));
        CHECK(adopted == 4 && last == L"nc-next", "nested: a new claude takes the tab once the old one ended");
        reg.OnHookEvent(Sent(L"nc-run3", HookEvent::SessionStart, L"wt-nc", 200, 9500, true, L"startup"));
        CHECK(adopted == 4, "nested: ...and is the tab's own claude from then on");
        // Windows gave the ended claude's id to a new one: pid 300 runs, but not the process that is remembered.
        running.erase({ 300, 9000 });
        running.insert({ 300, 12000 });
        reg.OnHookEvent(Sent(L"nc-reused", HookEvent::SessionStart, L"wt-nc", 300, 12000, false, L"startup"));
        CHECK(adopted == 5, "nested: the same pid with another start is a new process (a reused id), not the remembered claude");

        // Another tab is judged on its own.
        reg.OnHookEvent(Sent(L"nc-other", HookEvent::SessionStart, L"wt-other", 200, 5000, false, L"startup"));
        CHECK(adopted == 6 && last == L"nc-other", "nested: a claude in another tab is that tab's own");
    }

    /// <summary>What happens before any hook of the tab's own claude was seen, and when nothing about the sender is known.</summary>
    void NestedClaudeUnknowns()
    {
        SessionRegistry reg;
        reg.SetClaudeRunsProbeForTests([](uint32_t, int64_t) { return true; });
        int adopted = 0;
        reg.AddAdoptionHandler([&](const std::wstring&, const std::wstring&, const std::wstring&) { ++adopted; });
        {
            SessionInfo host = MakeSession(L"nu-host");
            host.live = true;
            host.tabToken = L"wt-nu";
            reg.Upsert(host);
        }
        reg.OnHookEvent(Sent(L"nu-run", HookEvent::SessionStart, L"wt-nu", 20, 200, true, L"startup"));
        CHECK(adopted == 0, "unknown host: the process tree alone names the run nested");
        reg.OnHookEvent(Sent(L"nu-first", HookEvent::SessionStart, L"wt-empty", 20, 200, true, L"startup"));
        CHECK(adopted == 1, "unknown host: a tab without another live session is not guarded (nothing to lose)");
        reg.OnHookEvent(Sent(L"nu-plain", HookEvent::SessionStart, L"wt-nu", 0, 0, false, L"clear"));
        CHECK(adopted == 2, "unknown sender: handled as before senders were read");

        // The nested run's hook came through first (the host's own were lost): the older process is the real host, and it must
        // never be shut out by the run it started.
        SessionRegistry late;
        late.SetClaudeRunsProbeForTests([](uint32_t, int64_t) { return true; });
        int bound = 0;
        late.AddAdoptionHandler([&](const std::wstring&, const std::wstring&, const std::wstring&) { ++bound; });
        late.OnHookEvent(Sent(L"nl-run", HookEvent::SessionStart, L"wt-nl", 20, 500, false, L"startup"));
        late.OnHookEvent(Sent(L"nl-host", HookEvent::SessionStart, L"wt-nl", 10, 100, false, L"clear"));
        CHECK(bound == 2, "older sender: the parent takes its tab back");
        late.OnHookEvent(Sent(L"nl-run", HookEvent::UserPromptSubmit, L"wt-nl", 20, 500));
        CHECK(late.Get(L"nl-run")->state != SessionState::Running, "older sender: ...and the run is nested from then on");
    }

    /// <summary>Writes one small file (a batch script of the stand-in claudes).</summary>
    /// <param name="path">The file.</param>
    /// <param name="text">Its ASCII content.</param>
    void PutFile(const std::filesystem::path& path, const std::string& text)
    {
        std::ofstream out{ path, std::ios::binary | std::ios::trunc };
        out << text;
    }

    /// <summary>
    /// The whole way, with real processes: an outer "claude.exe" sends its SessionStart, runs an inner one (which sends its own
    /// SessionStart, from the same tab) and then sends a prompt. Both are copies of cmd.exe, so the pipe client's parents are
    /// exactly what a real nested run has, and no Claude Code is needed.
    /// </summary>
    void NestedClaudeOverThePipe()
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        wchar_t system[MAX_PATH];
        const UINT systemLength = ::GetSystemDirectoryW(system, MAX_PATH);
        const fs::path dir = fs::temp_directory_path(ec) / (L"am-nested-claude-" + std::to_wstring(::GetCurrentProcessId()));
        fs::create_directories(dir, ec);
        const fs::path standIn = dir / L"claude.exe";
        if (ec || systemLength == 0 || systemLength >= MAX_PATH || !fs::copy_file(fs::path{ system } / L"cmd.exe", standIn, fs::copy_options::overwrite_existing, ec))
        {
            std::wprintf(L"  [skip] no stand-in claude.exe could be made in %s\n", dir.c_str());
            fs::remove_all(dir, ec);
            return;
        }

        SessionRegistry reg;
        std::atomic<int> adopted{ 0 };
        reg.AddAdoptionHandler([&](const std::wstring&, const std::wstring&, const std::wstring&) { adopted.fetch_add(1); });
        const std::wstring pipeName = L"\\\\.\\pipe\\agentmaster.nested-test." + std::to_wstring(::GetCurrentProcessId());
        std::atomic<uint32_t> outerPid{ 0 };
        std::atomic<uint32_t> innerPid{ 0 };
        std::atomic<bool> innerInside{ false };
        HooksBridge bridge(
            pipeName, [&](const HookMessage& m) {
                if (m.sessionId == L"os-host" && m.event == HookEvent::SessionStart)
                {
                    outerPid.store(m.claudePid);
                }
                else if (m.sessionId == L"os-run")
                {
                    innerPid.store(m.claudePid);
                    innerInside.store(m.insideAnotherClaude);
                }
                reg.OnHookEvent(m);
            },
            2);
        CHECK(bridge.Start(), "pipe: bridge started");
        ::Sleep(100); // the listener threads make their pipe instances

        // `echo` writes the wire line itself, so the pipe's client IS the stand-in (no forwarder in between): one level less than
        // a real hook, the same walk. The waits keep the three lines in order, since two pipe workers read them.
        const std::string pipe{ "\\\\.\\pipe\\agentmaster.nested-test." + std::to_string(::GetCurrentProcessId()) };
        const auto line = [&pipe](const char* event, const char* id) {
            return "@echo " + std::string{ event } + "\t" + id + "\tK:/x\t0\t0\t\twt-os\t\t0\tstartup>" + pipe + "\r\n";
        };
        const std::string wait = "@\"%SystemRoot%\\System32\\ping.exe\" -n 2 127.0.0.1 >nul\r\n";
        PutFile(dir / L"inner.cmd", line("SessionStart", "os-run"));
        PutFile(dir / L"outer.cmd", line("SessionStart", "os-host") + wait + "@\"%~dp0claude.exe\" /d /c \"%~dp0inner.cmd\"\r\n" + wait + line("UserPromptSubmit", "os-host"));

        std::wstring command = L"\"" + standIn.wstring() + L"\" /d /c \"" + (dir / L"outer.cmd").wstring() + L"\"";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        const BOOL started = ::CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi);
        CHECK(started != FALSE, "pipe: the outer stand-in started");
        if (started)
        {
            CHECK(::WaitForSingleObject(pi.hProcess, 30'000) == WAIT_OBJECT_0, "pipe: ...and finished");
            for (int i = 0; i < 200 && !(reg.Get(L"os-host") && reg.Get(L"os-host")->state == SessionState::Running); ++i)
            {
                ::Sleep(10); // the last line is read on a pipe thread
            }
            CHECK(outerPid.load() == pi.dwProcessId, "pipe: the outer hook names the outer claude's own process");
            CHECK(innerPid.load() != 0 && innerPid.load() != pi.dwProcessId && innerInside.load(), "pipe: the inner hook names another claude, inside the outer one");
            CHECK(adopted.load() == 1, "pipe: only the outer claude was offered the tab");
            CHECK(!reg.Get(L"os-run").has_value(), "pipe: the nested run left no record");
            CHECK(reg.Get(L"os-host") && reg.Get(L"os-host")->live && reg.Get(L"os-host")->state == SessionState::Running, "pipe: the tab's session is live and runs its next prompt");
            ::CloseHandle(pi.hThread);
            ::CloseHandle(pi.hProcess);
        }
        bridge.Stop();
        fs::remove_all(dir, ec);
    }
}

void TestNestedClaudes()
{
    std::wprintf(L"Nested claudes (a claude started inside a tab's claude never takes the tab):\n");
    NestedClaudeChain();
    NestedClaudeRules();
    NestedClaudeUnknowns();
    NestedClaudeOverThePipe();
}
