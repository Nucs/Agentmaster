// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster - M5 standalone test harness: the PowerShell a session runs in. The QUOTING (PowerShellQuote.h, PsDoubleQuote,
// PsSingleQuote, PortableInstall.h's PsQuote): what PowerShell reads as a quote, checked against REAL PowerShell, because
// comparing strings is exactly how the curly quotes slipped through; and a whole launch line, whose stand-in claude (this exe,
// see RunEchoArgsChild) reports the arguments it really got.
#include "m5_tests.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#include "../ClaudeStatus.h" // RunClaudeCapture: a hidden child with its output (here: PowerShell, never claude)
#include "../LaunchPresets.h" // CompiledClaudeLaunch: a preset with a note
#include "../PortableInstall.h" // PsQuote, Base64Utf16
#include "../PowerShellQuote.h"

namespace
{
    /// <summary>The variable that turns this exe into the stand-in claude: the file its arguments are written to.</summary>
    constexpr const wchar_t* kEchoArgsVariable = L"AM_M5_ECHO_ARGS";

    /// <summary>Runs a script in a PowerShell the way a tab does (-EncodedCommand) and returns what it wrote.</summary>
    /// <param name="host">The PowerShell.</param>
    /// <param name="script">The script; its output is read as UTF-8.</param>
    /// <returns>The standard output ("" when the script did not parse, which is the failure these tests look for).</returns>
    std::wstring RunScript(const std::wstring& host, const std::wstring& script)
    {
        return RunClaudeCapture(host, PowerShellScriptArgs(script), L"", 60000).out;
    }

    /// <summary>The texts that broke, and the plain ones that must stay as they were.</summary>
    /// <returns>Each text with the words that name it in a failure.</returns>
    std::vector<std::pair<const char*, std::wstring>> QuoteTexts()
    {
        return {
            { "plain", L"Fix the parser, then run the tests." },
            { "plain quotes, $ and backtick", L"He said \"go\", $x and $(Get-Date) and `tick`, it's done" },
            { "curly double quotes", L"Read \x201CGate order\x201D first, then fix it." },
            { "one curly quote alone", L"a 24\x201D wide panel\nand a second line" },
            { "the low German quote", L"\x201EHallo\x201C sagt er" },
            { "text that would run as a command", L"Notes \x201C ; Write-Output PWNED ; \x201C end" },
            { "curly apostrophes", L"it\x2019s Eli\x2018s \x201Aplan\x201B" },
            { "a quote at the end", L"ends with a quote \x201D" },
            { "backslashes in front of quotes", L"Open \"C:\\my dir\\\" and \\\\\"srv\"\\x, then go on" },
            { "a backslash at the end", L"Look in C:\\my work\\" },
        };
    }

    /// <summary>Both quoting functions give the text back exactly, in both PowerShells.</summary>
    /// <param name="host">The PowerShell.</param>
    /// <param name="name">Its name for the failure lines.</param>
    void QuotesRoundTrip(const std::wstring& host, const char* name)
    {
        // One process for all texts (a PowerShell start costs 0.3 to 1 s): U+0001 separates them, which no text here holds.
        std::wstring script = L"$a=@(";
        std::wstring expected;
        const auto texts = QuoteTexts();
        for (const auto& [what, text] : texts)
        {
            script += (expected.empty() ? L"" : L",") + PsDoubleQuote(text) + L"," + PsSingleQuote(text) + L"," + PortableInstall::detail::PsQuote(text);
            expected += text + L"\x01" + text + L"\x01" + text + L"\x01";
        }
        script += L");foreach($t in $a){[Console]::Write($t);[Console]::Write([char]1)}";
        const std::wstring got = RunScript(host, script);
        CHECK(got == expected, (std::string{ "quotes: every text comes back whole from " } + name).c_str());
        if (got != expected)
        {
            // Name the texts one by one, so a failure says which character it was.
            for (const auto& [what, text] : texts)
            {
                const std::wstring one = L"[Console]::Write(";
                CHECK(RunScript(host, one + PsDoubleQuote(text) + L")") == text, (std::string{ "quotes: PsDoubleQuote, " } + what + ", " + name).c_str());
                CHECK(RunScript(host, one + PsSingleQuote(text) + L")") == text, (std::string{ "quotes: PsSingleQuote, " } + what + ", " + name).c_str());
                CHECK(RunScript(host, one + PortableInstall::detail::PsQuote(text) + L")") == text, (std::string{ "quotes: PsQuote, " } + what + ", " + name).c_str());
            }
        }
    }

    /// <summary>
    /// A /handover briefing through the app's own launch line (BuildClaudeCommandline inside BuildPwshHostedCommandline, console
    /// guard included): the first message must reach claude whole, as one argument.
    /// </summary>
    /// <param name="host">The PowerShell 7 the app would use, or Windows PowerShell 5.1, which passes arguments on the way 7.0 to 7.2
    /// do: with it the old rule is checked on every PC.</param>
    /// <param name="name">Its name for the failure lines.</param>
    void BriefingArrivesWhole(const std::wstring& host, const std::string& name)
    {
        wchar_t self[MAX_PATH * 2];
        const DWORD selfLength = ::GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
        CHECK(selfLength > 0 && selfLength < std::size(self), "briefing: the stand-in claude is this exe");
        const auto arrives = [&](const std::wstring& text) {
            const std::wstring inner = BuildClaudeCommandline(L"C:/p/hooks settings.json", L"sid-1", false, true, {}, std::wstring_view{ self, selfLength }, {}, text);
            const std::wstring hosted = BuildPwshHostedCommandline(host, inner);
            // The runner puts the exe in front itself, so the line's own quoted host comes off. -NoExit then reads its input,
            // which is empty here, and the PowerShell ends.
            const auto runs = StandInClaudeRuns(host, hosted.substr(hosted.find(L'"', 1) + 2));
            return runs.size() == 1 && runs[0].size() == 6 && runs[0].back() == text; // one start of claude, the text its last argument
        };

        // Each start loads the user's profile, as a tab does, and costs a second or two: so the texts go together in one briefing,
        // and alone only the one that has no space (PowerShell then writes no quotes of its own around it).
        std::vector<std::pair<const char*, std::wstring>> texts;
        std::wstring all;
        for (auto& [what, text] : QuoteTexts())
        {
            if (text.back() == L'\\' && host == WindowsPowerShellPath())
            {
                continue; // 5.1 alone does not double a last backslash; no session runs in it
            }
            all += (all.empty() ? L"" : L"\n") + text;
            texts.emplace_back(what, std::move(text));
        }
        const bool whole = arrives(all);
        CHECK(whole, (std::string{ "briefing: claude got all texts whole, as one argument, " } + name).c_str());
        CHECK(arrives(L"\"now\""), (std::string{ "briefing: ...and a quoted word without a space, " } + name).c_str());
        if (!whole)
        {
            for (const auto& [what, text] : texts)
            {
                CHECK(arrives(text), (std::string{ "briefing: " } + what + ", " + name).c_str()); // names the one that broke
            }
        }
    }

    /// <summary>A PowerShell of a version, as the search reports it.</summary>
    /// <param name="major">Its version.</param>
    /// <param name="minor">Its version.</param>
    /// <returns>The found one; its exe is never run.</returns>
    PowerShell7Found OfVersion(uint32_t major, uint32_t minor)
    {
        PowerShell7Found found;
        found.exe = L"C:\\pwsh.exe";
        ClaudeFileVersion version;
        version.major = major;
        version.minor = minor;
        found.version = version;
        return found;
    }

    /// <summary>What goes to a program is written by the PowerShell's own rule: 7.0 to 7.2 leave the escaping of a quote to us.</summary>
    void OldPowerShellRule()
    {
        // Back to the rule of today, whatever happens in between: the tests after this one build launch lines too.
        struct Restore
        {
            ~Restore() { UsePowerShell7({}); }
        } const restore;
        const std::wstring text = L"say \"hi\"";
        UsePowerShell7(OfVersion(7, 2));
        CHECK(PsProgramArgument(text) == L"\"say \\`\"hi\\`\"\"", "old rule: a quote gets its backslash");
        CHECK(PsProgramArgument(L"a\\\"b") == L"\"a\\\\\\`\"b\"", "old rule: ...and a backslash in front of it is doubled");
        CHECK(PsProgramArgument(L"C:\\a\\b \x201Cx\x201D") == PsDoubleQuote(L"C:\\a\\b \x201Cx\x201D"), "old rule: a path and typographic quotes stay as they are");
        for (const auto& [what, each] : QuoteTexts())
        {
            CHECK(PsEscapedCost(each) == PsProgramArgument(each).size() - 2, (std::string{ "old rule: the size check counts what is written, " } + what).c_str());
        }
        CHECK(BuildClaudeCommandline(L"C:/p/s.json", L"sid-1", false, true, {}, {}, {}, text).find(PsProgramArgument(text)) != std::wstring::npos, "old rule: the launch line follows it");
        CompiledClaudeLaunch preset;
        preset.appendSystemPrompt = text;
        CHECK(RenderLaunchExtraArgs(preset).find(PsProgramArgument(text)) != std::wstring::npos, "old rule: a preset's note follows it");
        if (const auto old = WindowsPowerShellPath(); !old.empty())
        {
            BriefingArrivesWhole(old, "5.1, as 7.2 passes it");
        }
        UsePowerShell7(OfVersion(7, 3));
        CHECK(PsProgramArgument(text) == PsDoubleQuote(text), "new rule: from 7.3 on PowerShell escapes it");
        UsePowerShell7(OfVersion(8, 0));
        CHECK(PsProgramArgument(text) == PsDoubleQuote(text), "new rule: ...and a later one");
        UsePowerShell7({});
        CHECK(PsProgramArgument(text) == PsDoubleQuote(text), "new rule: a file without a version is the Store's, a current one");
    }
}

std::wstring WindowsPowerShellPath()
{
    wchar_t system[MAX_PATH];
    const UINT length = ::GetSystemDirectoryW(system, MAX_PATH);
    if (length == 0 || length >= MAX_PATH)
    {
        return {};
    }
    const std::wstring path = std::wstring{ system, length } + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    return ::GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES ? std::wstring{} : path;
}

std::wstring PowerShellScriptArgs(const std::wstring& script)
{
    return L"-NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand " + PortableInstall::detail::Base64Utf16(L"[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false);" + script);
}

int RunEchoArgsChild(int argc, wchar_t** argv)
{
    wchar_t file[MAX_PATH * 2];
    const DWORD length = ::GetEnvironmentVariableW(kEchoArgsVariable, file, static_cast<DWORD>(std::size(file)));
    if (length == 0 || length >= std::size(file))
    {
        return -1; // not a stand-in run
    }
    std::vector<std::wstring> args{ argv + 1, argv + argc };
    for (const auto* name : { L"AMARGS", L"AMHAS", L"AMCP", L"AMREAL", L"AMSET", L"AMSKIP" })
    {
        wchar_t value[2];
        if (::GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value))) != 0)
        {
            args.push_back(std::wstring{ L"LEAK:" } + name);
        }
    }
    // One record in UTF-16: how many arguments follow (plus one, so it is never NUL), then each ended by a NUL. A briefing holds
    // line breaks, so lines could not separate them; a shell may start several stand-ins, so a run adds to the file.
    std::wstring record(1, static_cast<wchar_t>(args.size() + 1));
    for (const auto& arg : args)
    {
        record += arg;
        record.push_back(L'\0');
    }
    std::ofstream out{ std::filesystem::path{ file }, std::ios::binary | std::ios::app };
    out.write(reinterpret_cast<const char*>(record.data()), static_cast<std::streamsize>(record.size() * sizeof(wchar_t)));
    out.close();
    if (!out)
    {
        return 1;
    }
    return argc > 1 && std::wstring_view{ argv[argc - 1] } == L"--exit-7" ? 7 : 0;
}

std::vector<std::vector<std::wstring>> StandInClaudeRuns(const std::wstring& exe, const std::wstring& args, const std::wstring& workDir, uint32_t* exitCode)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path file = fs::temp_directory_path(ec) / (L"am-echo-args-" + std::to_wstring(::GetCurrentProcessId()) + L".bin");
    fs::remove(file, ec);
    ::SetEnvironmentVariableW(kEchoArgsVariable, file.c_str());
    const auto run = RunClaudeCapture(exe, args, workDir, 60000);
    ::SetEnvironmentVariableW(kEchoArgsVariable, nullptr);
    if (exitCode != nullptr)
    {
        *exitCode = run.started && !run.timedOut ? run.exitCode : 0xFFFFFFFFu;
    }
    std::wstring text;
    {
        std::ifstream in{ file, std::ios::binary };
        const std::string bytes{ std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{} };
        text.assign(bytes.size() / sizeof(wchar_t), L'\0');
        std::memcpy(text.data(), bytes.data(), text.size() * sizeof(wchar_t));
    }
    fs::remove(file, ec);
    std::vector<std::vector<std::wstring>> runs;
    for (size_t at = 0; at < text.size();)
    {
        auto& given = runs.emplace_back();
        for (size_t left = static_cast<size_t>(text[at++]) - 1; left > 0 && at < text.size(); --left)
        {
            const size_t end = (std::min)(text.find(L'\0', at), text.size());
            given.push_back(text.substr(at, end - at));
            at = end + 1;
        }
    }
    return runs;
}

void TestPowerShellQuotes()
{
    std::wprintf(L"PowerShell quoting (typographic quotes, checked in real PowerShell):\n");
    // The two sets, exactly: PowerShell's tokenizer knows four double and five single quotes.
    std::wstring doubles;
    std::wstring singles;
    for (unsigned c = 0; c <= 0xFFFF; ++c)
    {
        if (IsPowerShellDoubleQuote(static_cast<wchar_t>(c)))
        {
            doubles.push_back(static_cast<wchar_t>(c));
        }
        if (IsPowerShellSingleQuote(static_cast<wchar_t>(c)))
        {
            singles.push_back(static_cast<wchar_t>(c));
        }
    }
    CHECK(doubles == L"\"\x201C\x201D\x201E", "quotes: the double ones are \" U+201C U+201D U+201E and no other");
    CHECK(singles == L"'\x2018\x2019\x201A\x201B", "quotes: the single ones are ' U+2018..U+201B and no other");
    CHECK(PsDoubleQuote(L"a\x201Cz") == L"\"a`\x201Cz\"", "quotes: a curly double quote gets a backtick");
    CHECK(PsDoubleQuote(L"it\x2019s") == L"\"it\x2019s\"", "quotes: a curly apostrophe needs none inside double quotes");
    CHECK(PsSingleQuote(L"C:\\O\x2019""Brien") == L"'C:\\O\x2019\x2019""Brien'", "quotes: a curly apostrophe is doubled with itself in a path");
    CHECK(PortableInstall::detail::PsQuote(L"C:\\O\x2019""Brien") == PsSingleQuote(L"C:\\O\x2019""Brien"), "quotes: the installer's twin does the same");
    for (const auto& [what, text] : QuoteTexts())
    {
        CHECK(PsEscapedCost(text) == PsDoubleQuote(text).size() - 2, (std::string{ "quotes: the size check counts what is written, " } + what).c_str());
    }
    OldPowerShellRule();

    if (const auto old = WindowsPowerShellPath(); !old.empty())
    {
        QuotesRoundTrip(old, "Windows PowerShell 5.1");
    }
    const auto host = FindPowerShell7({}).exe;
    if (host.size() > 8 && host.substr(host.size() - 8) == L"pwsh.exe")
    {
        QuotesRoundTrip(host, "PowerShell 7");
        UsePowerShell7(FindPowerShell7({}));
        BriefingArrivesWhole(host, "PowerShell 7");
        UsePowerShell7({});
    }
    else
    {
        std::wprintf(L"  [skip] no PowerShell 7 here: the launch line itself was not run\n");
    }
}
