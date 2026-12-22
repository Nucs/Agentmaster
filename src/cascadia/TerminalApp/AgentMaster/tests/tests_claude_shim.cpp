// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: THE CLAUDE SHIM (HOOKS.md "The claude shim"), the `claude` that a shell in a tab finds
// first. The scripts are RUN, in the real cmd, both PowerShells and Git Bash, with prompts and folders that broke the first one: it
// ran a prompt's | and & as commands and dropped the text between two exclamation marks, and reading it showed neither. The
// stand-in claude is this exe (RunEchoArgsChild), which reports the arguments it really got.
#include "m5_tests.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    /// <summary>The variable that plays USERPROFILE in these tests: a home folder with foreign letters in its name.</summary>
    constexpr const wchar_t* kHomeVariable = L"AM_M5_SHIM_HOME";

    /// <summary>One shim on disk, with everything it names.</summary>
    struct ShimSetUp
    {
        /// <summary>What sets it apart, for the failure lines.</summary>
        std::string name;
        /// <summary>The files it names.</summary>
        ClaudeShimPaths paths;
        /// <summary>The claude.cmd.</summary>
        fs::path cmd;
        /// <summary>The POSIX claude.</summary>
        fs::path sh;
        /// <summary>The claude.cmd's text.</summary>
        std::wstring text;
    };

    /// <summary>Prompts that a shell script gets wrong when it is careless with quotes.</summary>
    /// <returns>The prompts. The last one leaves a file behind if any of it runs as a command.</returns>
    const std::vector<std::wstring>& AwkwardPrompts()
    {
        static const std::vector<std::wstring> prompts{
            L"Fix the parser", L"fix A & B", L"a | b > c", L"a < b", L"Hello world! and more! end", L"a ^ b", L"100% sure", L"fix (this) and that)", L"caf\x00E9 \x05E9\x05DC\x05D5\x05DD", L"x & echo ran>ran.txt"
        };
        return prompts;
    }

    /// <summary>Writes a script as UTF-8 without a byte-order mark.</summary>
    /// <param name="file">The file.</param>
    /// <param name="text">Its text.</param>
    void PutText(const fs::path& file, const std::wstring& text)
    {
        std::ofstream{ file, std::ios::binary | std::ios::trunc } << Profiles::detail::WideToUtf8(text);
    }

    /// <summary>Makes one set-up: the stand-in claude, the shims, and the permission switch turned on.</summary>
    /// <param name="root">Its folder (created).</param>
    /// <param name="name">Its name in the failure lines.</param>
    /// <param name="npm">True = the real claude is npm's claude.cmd, as npm writes it, in front of the exe.</param>
    /// <param name="folders">The variables BuildClaudeShimCmd may use.</param>
    /// <returns>The set-up.</returns>
    ShimSetUp MakeSetUp(const fs::path& root, const char* name, bool npm, const std::vector<std::pair<std::wstring, std::wstring>>& folders)
    {
        std::error_code ec;
        fs::create_directories(root / L"bin", ec);
        fs::create_directories(root / L"shim", ec);
        const fs::path exe = root / L"bin" / L"claude.exe";
        wchar_t self[MAX_PATH * 2];
        const DWORD selfLength = ::GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
        if (selfLength > 0 && selfLength < std::size(self) && !::CreateHardLinkW(exe.c_str(), self, nullptr))
        {
            fs::copy_file(self, exe, fs::copy_options::overwrite_existing, ec); // the temp folder is on another drive
        }
        if (selfLength > 0 && selfLength < std::size(self))
        {
            // This exe's manifest lies beside it (run-m5-tests.bat links with it outside): without one the copy does not start.
            fs::copy_file(std::wstring{ self } + L".manifest", exe.wstring() + L".manifest", fs::copy_options::overwrite_existing, ec);
        }
        ShimSetUp made;
        made.name = name;
        made.paths = { exe.wstring(), (root / L"hooks-settings.json").wstring(), (root / L"shim" / L"skip-permissions.on").wstring() };
        if (npm)
        {
            made.paths.realClaude = (root / L"claude.cmd").wstring();
            PutText(made.paths.realClaude, L"@ECHO off\r\nGOTO start\r\n:find_dp0\r\nSET dp0=%~dp0\r\nEXIT /b\r\n:start\r\nSETLOCAL\r\nCALL :find_dp0\r\n\"%dp0%\\bin\\claude.exe\"   %*\r\n");
        }
        made.cmd = root / L"shim" / L"claude.cmd";
        made.sh = root / L"shim" / L"claude";
        made.text = BuildClaudeShimCmd(made.paths, folders);
        PutText(made.cmd, made.text);
        PutText(made.sh, BuildClaudeShimSh(made.paths));
        PutText(made.paths.skipPermissionsFile, L"on");
        return made;
    }

    /// <summary>A Windows program in the system folder.</summary>
    /// <param name="leaf">Its file name.</param>
    /// <returns>The full path.</returns>
    std::wstring SystemProgram(const wchar_t* leaf)
    {
        wchar_t system[MAX_PATH]{};
        ::GetSystemDirectoryW(system, MAX_PATH);
        return std::wstring{ system } + L"\\" + leaf;
    }

    /// <summary>Runs a claude.cmd from cmd.</summary>
    /// <param name="set">The set-up; its folder is the working folder.</param>
    /// <param name="tail">What follows `claude` on the line.</param>
    /// <param name="exitCode">When given, receives cmd's exit code.</param>
    /// <returns>What each stand-in got.</returns>
    std::vector<std::vector<std::wstring>> FromCmd(const ShimSetUp& set, const std::wstring& tail, uint32_t* exitCode = nullptr)
    {
        return StandInClaudeRuns(SystemProgram(L"cmd.exe"), L"/d /s /c \"\"" + set.cmd.wstring() + L"\"" + (tail.empty() ? L"" : L" ") + tail + L"\"", set.cmd.parent_path().wstring(), exitCode);
    }

    /// <summary>A list of arguments to compare with. A function and not a braced vector, because CHECK is a macro: it splits at a
    /// comma that no parenthesis protects.</summary>
    /// <param name="list">The arguments.</param>
    /// <returns>The same, as a vector.</returns>
    std::vector<std::wstring> Args(std::initializer_list<std::wstring> list)
    {
        return list;
    }

    /// <summary>The arguments a claude started through the shim must get.</summary>
    /// <param name="settings">The hooks file, as the shim spells it.</param>
    /// <param name="prompts">What followed -p.</param>
    /// <returns>The arguments.</returns>
    std::vector<std::wstring> Expected(const std::wstring& settings, const std::vector<std::wstring>& prompts)
    {
        std::vector<std::wstring> args{ L"--dangerously-skip-permissions", L"--settings", settings, L"-p" };
        args.insert(args.end(), prompts.begin(), prompts.end());
        return args;
    }

    /// <summary>
    /// Runs every awkward prompt through one shell. All of them go in ONE call, as arguments of their own: a start of the stand-in
    /// costs a third of a second, and a call that passes proves each one. Only when it fails do they run one by one, to name the
    /// prompt that broke.
    /// </summary>
    /// <param name="set">The set-up.</param>
    /// <param name="shell">The shell's name.</param>
    /// <param name="settings">The hooks file, as the shim spells it.</param>
    /// <param name="call">Starts claude through that shell with -p and these prompts, and returns what each stand-in got.</param>
    void CheckPrompts(const ShimSetUp& set, const char* shell, const std::wstring& settings, const std::function<std::vector<std::vector<std::wstring>>(const std::vector<std::wstring>&)>& call)
    {
        const auto& prompts = AwkwardPrompts();
        const auto runs = call(prompts);
        const bool whole = runs.size() == 1 && runs[0] == Expected(settings, prompts);
        CHECK(whole, (std::string{ "shim: every prompt arrives whole, " } + set.name + ", " + shell).c_str());
        CHECK(!fs::exists(set.cmd.parent_path() / L"ran.txt"), (std::string{ "shim: nothing of a prompt runs as a command, " } + set.name + ", " + shell).c_str());
        for (size_t i = 0; !whole && i < prompts.size(); ++i)
        {
            const auto one = call({ prompts[i] });
            if (one.size() != 1 || one[0] != Expected(settings, { prompts[i] }))
            {
                std::wprintf(L"    prompt %zu broke: %zu stand-ins ran, the first got %zu arguments\n", i, one.size(), one.empty() ? size_t{ 0 } : one[0].size());
            }
        }
    }

    /// <summary>One set-up from cmd.</summary>
    /// <param name="set">The set-up.</param>
    void PromptsFromCmd(const ShimSetUp& set)
    {
        CheckPrompts(set, "cmd", set.paths.settings, [&set](const std::vector<std::wstring>& prompts) {
            std::wstring tail = L"-p";
            for (const auto& prompt : prompts)
            {
                tail += L" \"" + prompt + L"\"";
            }
            return FromCmd(set, tail);
        });
    }

    /// <summary>One set-up from a PowerShell.</summary>
    /// <param name="set">The set-up.</param>
    /// <param name="host">The PowerShell ("" = not on this PC, skipped).</param>
    /// <param name="name">Its name.</param>
    void PromptsFromPowerShell(const ShimSetUp& set, const std::wstring& host, const char* name)
    {
        if (host.empty())
        {
            return;
        }
        CheckPrompts(set, name, set.paths.settings, [&set, &host](const std::vector<std::wstring>& prompts) {
            std::wstring script = L"& " + PsSingleQuote(set.cmd.wstring()) + L" -p";
            for (const auto& prompt : prompts)
            {
                script += L" " + PsSingleQuote(prompt);
            }
            return StandInClaudeRuns(host, PowerShellScriptArgs(script), set.cmd.parent_path().wstring());
        });
    }

    /// <summary>One set-up from Git Bash, through the extensionless script. Skipped where Git for Windows is not installed.</summary>
    /// <param name="set">The set-up.</param>
    void PromptsFromGitBash(const ShimSetUp& set)
    {
        const std::wstring bash = L"C:\\Program Files\\Git\\bin\\bash.exe";
        if (::GetFileAttributesW(bash.c_str()) == INVALID_FILE_ATTRIBUTES)
        {
            std::wprintf(L"  [skip] no Git Bash here: the POSIX shim was not run\n");
            return;
        }
        const auto word = [](std::wstring text) {
            for (size_t at = 0; (at = text.find(L'\'', at)) != std::wstring::npos; at += 4)
            {
                text.replace(at, 1, L"'\\''");
            }
            return L"'" + text + L"'";
        };
        std::wstring settings = set.paths.settings;
        std::replace(settings.begin(), settings.end(), L'\\', L'/');
        CheckPrompts(set, "Git Bash", settings, [&](const std::vector<std::wstring>& prompts) {
            std::wstring script = word(set.sh.generic_wstring()) + L" -p";
            for (const auto& prompt : prompts)
            {
                script += L" " + word(prompt);
            }
            const fs::path file = set.sh.parent_path() / L"prompts.sh";
            PutText(file, script + L"\n");
            return StandInClaudeRuns(bash, L"--noprofile --norc \"" + file.wstring() + L"\"", set.sh.parent_path().wstring());
        });
    }

    /// <summary>What the text itself promises: no code page touched for ordinary folders, variables for foreign ones.</summary>
    void ShimText()
    {
        const std::vector<std::pair<std::wstring, std::wstring>> home{ { L"EMPTY", L"" }, { L"USERPROFILE", L"C:\\Users\\Jos\x00E9\\" } };
        const auto text = [&home](const std::wstring& claude) {
            return BuildClaudeShimCmd({ claude, L"C:\\p\\hooks.json", L"C:\\p\\shim\\on" }, home);
        };
        CHECK(text(L"C:\\bin\\claude.exe").find(L"chcp") == std::wstring::npos, "shim text: plain folders never touch the console's code page");
        CHECK(text(L"C:\\a%b\\claude.exe").find(L"\"C:\\a%%b\\claude.exe\"") != std::wstring::npos, "shim text: a percent sign in a folder's name is doubled");
        const auto foreign = text(L"c:\\users\\JOS\x00C9\\.local\\bin\\claude.exe");
        CHECK(foreign.find(L"\"%USERPROFILE%\\.local\\bin\\claude.exe\"") != std::wstring::npos && foreign.find(L"chcp") == std::wstring::npos, "shim text: a foreign user folder goes through its variable, any case");
        CHECK(text(L"C:\\Users\\Jos\x00E9""2\\claude.exe").find(L"%USERPROFILE%") == std::wstring::npos, "shim text: ...and only the whole folder, never the start of a longer name");
        CHECK(text(L"C:\\Users\\Jos\x00E9\\\x05D0\\claude.exe").find(L"chcp.com\" 65001") != std::wstring::npos, "shim text: a foreign name no variable covers is read as UTF-8");
        CHECK(text(L"C:\\bin\\claude.exe").find(L"\n") != std::wstring::npos && text(L"C:\\bin\\claude.exe").find(L"rem Agentmaster managed-claude shim") != std::wstring::npos, "shim text: it carries the words a shim is known by");
        CHECK(BuildClaudeShimSh({ L"C:\\O'Brien\\a$b\\claude.exe", L"C:\\h.json", L"C:\\on" }).find(L"exec 'C:/O'\\''Brien/a$b/claude.exe'") != std::wstring::npos, "shim text: the POSIX one quotes a path so that nothing in it is expanded");
    }

    /// <summary>
    /// PATH lookup and the engine's own call: a shim on PATH is never taken for the real claude, the scripts are written, and the
    /// permission switch changes the next start without touching them.
    /// </summary>
    /// <param name="root">A folder of its own.</param>
    /// <param name="other">Another install's shim, on PATH too.</param>
    void ShimOnPath(const fs::path& root, const ShimSetUp& other)
    {
        std::error_code ec;
        const std::wstring state = (root / L"state").wstring();
        const fs::path shim = root / L"state" / L"shim";
        fs::create_directories(state, ec);
        CHECK(SetClaudeShimSkipsPermissions(state, true) && !fs::exists(shim), "shim: the switch alone makes no shim folder");

        std::wstring path(32767, L'\0');
        path.resize(::GetEnvironmentVariableW(L"PATH", path.data(), static_cast<DWORD>(path.size())));
        const std::wstring real = other.paths.realClaude;
        const std::wstring shims = shim.wstring() + L";" + other.cmd.parent_path().wstring();
        fs::create_directories(shim, ec);
        PutText(shim / L"claude.cmd", L"@echo off\r\nsetlocal EnableDelayedExpansion\r\nrem Agentmaster managed-claude shim: inject hooks --settings, then run real claude.\r\n"); // the first build's
        ::SetEnvironmentVariableW(L"PATH", shims.c_str());
        CHECK(ResolveRealClaude().empty(), "shim: only shims on PATH = no claude (it would call itself without end)");
        ::SetEnvironmentVariableW(L"PATH", (shims + L";" + fs::path{ real }.parent_path().wstring()).c_str());
        CHECK(ResolveRealClaude() == real, "shim: the real claude is found behind this install's shim and another one's");
        const std::wstring settings = (root / L"state" / L"hooks-settings.json").wstring();
        const std::wstring made = MaterializeClaudeShim(state, settings, true);
        ::SetEnvironmentVariableW(L"PATH", path.c_str());
        CHECK(made == shim.wstring() && fs::exists(shim / L"claude") && fs::exists(shim / L"skip-permissions.on"), "shim: both scripts and the switch are written");

        ShimSetUp mine;
        mine.cmd = shim / L"claude.cmd";
        const auto stamp = fs::last_write_time(mine.cmd, ec);
        const auto on = FromCmd(mine, L"-p \"x\"");
        CHECK(on.size() == 1 && on[0] == Expected(settings, { L"x" }), "shim: the switch on = --dangerously-skip-permissions, as always");
        CHECK(SetClaudeShimSkipsPermissions(state, false) && !fs::exists(shim / L"skip-permissions.on"), "shim: the switch turned off");
        const auto off = FromCmd(mine, L"-p \"x\"");
        CHECK(off.size() == 1 && off[0] == Args({ L"--settings", settings, L"-p", L"x" }), "shim: ...and the next claude asks again, hooks still wired");
        CHECK(SetClaudeShimSkipsPermissions(state, true) && FromCmd(mine, L"-p \"x\"") == on, "shim: ...and back on");
        CHECK(fs::last_write_time(mine.cmd, ec) == stamp, "shim: the switch never rewrites a script a shell may be reading");
        CHECK(MaterializeClaudeShim(state, settings, false).empty() || !fs::exists(shim / L"skip-permissions.on"), "shim: a start with the setting off removes the switch");
    }
}

void TestClaudeShim()
{
    std::wprintf(L"The claude shim (`claude` typed in a tab, run in the real shells):\n");
    ShimText();

    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec) / (L"am-shim-" + std::to_wstring(::GetCurrentProcessId()));
    const fs::path home = base / L"Jos\x00E9 \x05D7\x05DF O'Brien";
    ::SetEnvironmentVariableW(kHomeVariable, home.c_str());
    const auto plain = MakeSetUp(base / L"plain", "plain folders", false, {});
    const auto user = MakeSetUp(home, "a foreign user folder", false, { { kHomeVariable, home.wstring() } });
    const auto foreign = MakeSetUp(base / L"\x7A0B\x5E8F \x05DB", "a foreign folder without a variable", false, {});
    const auto odd = MakeSetUp(base / L"a&b 100% c!", "an odd folder", false, {});
    // npm's script itself breaks in a folder with an & in its name (an unquoted SET), so it gets one without.
    const auto npm = MakeSetUp(base / L"npm 100% c!", "npm's claude.cmd", true, {});
    CHECK(plain.text.find(L"chcp") == std::wstring::npos && user.text.find(L"chcp") == std::wstring::npos && foreign.text.find(L"chcp") != std::wstring::npos, "shim: only the foreign folder without a variable needs the code page");

    const auto pwsh = FindPowerShell7({}).exe;
    for (const auto* set : { &plain, &user, &foreign, &odd, &npm })
    {
        PromptsFromCmd(*set);
        PromptsFromPowerShell(*set, pwsh, "PowerShell 7");
    }
    PromptsFromPowerShell(user, WindowsPowerShellPath(), "Windows PowerShell 5.1");
    PromptsFromPowerShell(npm, WindowsPowerShellPath(), "Windows PowerShell 5.1");
    PromptsFromGitBash(user);

    // Around the prompt: nothing to pass on, the caller's own settings, and the exit code of either way through the script.
    for (const auto* set : { &plain, &foreign, &npm })
    {
        const auto none = FromCmd(*set, L"");
        CHECK(none.size() == 1 && none[0] == Args({ L"--dangerously-skip-permissions", L"--settings", set->paths.settings }), (std::string{ "shim: no arguments, " } + set->name).c_str());
        uint32_t exitCode = 0;
        const auto own = FromCmd(*set, L"--settings mine.json --exit-7", &exitCode);
        CHECK(own.size() == 1 && own[0] == Args({ L"--settings", L"mine.json", L"--exit-7" }) && exitCode == 7, (std::string{ "shim: the caller's own --settings is left alone, the exit code kept, " } + set->name).c_str());
        FromCmd(*set, L"--exit-7", &exitCode);
        CHECK(exitCode == 7, (std::string{ "shim: claude's exit code comes back, " } + set->name).c_str());
    }

    ShimOnPath(base / L"path", plain);
    ::SetEnvironmentVariableW(kHomeVariable, nullptr);
    fs::remove_all(base, ec);
}
