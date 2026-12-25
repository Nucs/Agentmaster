// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later

// Agentmaster — which command lines are a CLI call, and how the app exe answers one (doc/agentmaster/CLI.md §2, §2a).
// Header-only, plain Win32 + std (no WinRT, no wil, no engine), so the console launcher shim (wt/shim.cpp), the app
// exe's wWinMain (WindowsTerminal/main.cpp) and the m5 harness all compile the SAME rule and can never drift apart.
//
// WHY THE APP EXE ASKS TOO: `agentmaster <verb>` reaches agentmaster-cli.exe through the PACKAGE's execution alias,
// which targets the console launcher shim (shipped as wtd.exe). An UNPACKAGED install has no alias: the per-user one
// (~\.agentmaster\bin), the one for all users (Program Files) and a portable folder on PATH put their folder on PATH,
// and in that folder the name `agentmaster` finds Agentmaster.exe, the app itself. The machine PATH also comes before
// the user PATH that holds the package's alias, so an all-users copy hides the package's `agentmaster` from every user.
// Until 2026-10-23 the app read `agentmaster show <id>` as a Windows Terminal command line. An unpackaged copy has a
// single-instance identity of its own, so it did not hand the line to a running package: it started a SECOND app,
// which stopped at "profile in use" (two such dialogs reached the user's screen that day; a Yes runs two instances on
// one profile, a data risk) and would then have opened a tab running a program named "show". Now wWinMain's first step
// is TryRunCliCall: a CLI call runs the agentmaster-cli.exe beside the exe and exits with its exit code, and the app
// never starts for it.
//
// THE LIMIT: the app exe is GUI-subsystem, and some callers do not wait for a GUI program (measured 2026-10-23 with a
// GUI stand-in built on this header): an interactive cmd.exe, and PowerShell unless the output is piped on (`& x |
// Out-String` waits; a plain call and `$o = & x` return at once, with no output and no $LASTEXITCODE). There the CLI
// still runs, and its output reaches the console after the prompt. bash (Git Bash, Claude Code's Bash tool), Python,
// Node and `cmd /c` wait, and get the output and the exit code. `agentmaster-cli <verb>`, a console program in the same
// folder, has no such limit, and since 2026-12-25 neither has `agentmaster <verb>` in the zips: they ship the console
// launcher a second time as `agentmaster.com`, which cmd.exe and PowerShell find before Agentmaster.exe (CLI.md §2a).
//
// HELP AND THE VERSION (2026-10-31, the user's "we can't have UI or message boxes appearing with the CLI"): `--help`,
// `-h`, `-?`, `/?`, `--version` and `-v` are Windows Terminal's own first tokens, and the app answers each with a MESSAGE
// BOX: in the running app when the line is handed over to it (the package's alias), and after a "profile in use" dialog
// when the name finds an unpackaged copy beside a running package (that copy is a second app). A caller that can read
// text (a terminal, a script, a pipe or a file) now gets the CLI's usage or version instead (IsCliCallFor). Only a caller
// with nowhere to read text (the Run box, a shortcut) still gets the app's box: a console the CLI opened for it would
// close before anyone could read it.
//
// QUOTES, CAPITALS, SHARED FLAGS, TYPOS (2026-12-25, the user's "am cli with 'show' doesn't work and other too"): the rule
// compared the first token as it stands in the command line, quotes included, so `agentmaster "show" "--self" "--json"` —
// how a program that quotes every argument starts it — was no CLI call: each one opened a WINDOW with a tab that tried to run
// a program named "show" (54 on the user's PC in six days, by one plugin), and the caller read an empty output with exit
// code 0. `Show`, `help`, `shwo`, `--last kvnode` and `--profile <dir> show` ended the same way, in a window or in a message
// box. Now the argument is read as the C runtime reads it (ReadArgument), a verb counts in any case, a leading --profile or
// --window is looked past (ClassifyTail), and what NEITHER program knows is the CLI's for a caller that reads text: it says
// so on stderr with exit code 2. What the app can do something with stays the app's: its own subcommands and flags, and a
// program Windows finds (`agentmaster wsl` opens a tab with it, as ever). A caller with nowhere to read text sees a
// difference only where a CLI verb or flag really stands first: in quotes, in capitals, or after --profile / --window.

#pragma once

#include <windows.h>

#include "CallerSink.h" // IsInheritedWritable — which of the caller's standard handles this process really holds

#include <optional>
#include <string>
#include <string_view>

namespace Agentmaster::CliDispatch
{
    // agentmaster-cli's verbs (CLI.md §5), in lower case; IsCliVerb takes them in any case. Add a verb HERE when the CLI
    // gains one: without it the app gets the word for every caller that reads no text, and a program of that name on the
    // PC wins for the others.
    inline constexpr std::wstring_view kCliVerbs[] = {
        L"show", L"list", L"sessions", L"tabs", L"windows", L"external", L"restore", L"archive",
        L"search", L"sql", L"sessdb" // SESSIONS_DB.md §8.3: the session database's verbs
    };

    // The leading flags that only the CLI knows, so `agentmaster --instance dev show …` is a CLI call too. None is a
    // Windows Terminal command-line token, so a GUI launch (`-w`, `-s`, `nt`, `-Embedding`, bare) is never routed to
    // the CLI. `--profile` and `--window` are the CLI's AND Windows Terminal's: kSharedFlags; help and the version are
    // kHelpOrVersionTokens, routed by the caller.
    inline constexpr std::wstring_view kCliOnlyFlags[] = {
        L"--json", L"--self", L"--offline", L"--tail", L"--instance", L"--state", L"--dir",
        L"--archived", // `sessions --archived`; first, the app's parser refused it with a command-line error box
        // `show`'s own (CLI.md §5a). First, each opened that same error box: `agentmaster --last 3 kvnode`.
        L"--last", L"--last-turn", L"--turn", L"--wait", L"--minimal", L"--compact", L"--full", L"--max", L"--no-agents", L"--utc"
    };

    // The flags both programs take, each with a value: the CLI's profile folder and `tabs --window`, Windows Terminal's
    // profile for a new tab and its target window. Leading, they decide nothing: ClassifyTail looks past them to the first
    // word that does, so `--profile <dir> show x` is the CLI's and `--profile Ubuntu` and `--window 0 nt` stay the app's.
    inline constexpr std::wstring_view kSharedFlags[] = { L"--profile", L"--window" };

    // The leading tokens that ask for help or for the version: Windows Terminal's own (`-h` / `--help`, `-?` and `/?`,
    // `-v` / `--version`), which the app can only answer with a message box (the header comment, HELP AND THE VERSION).
    // They are a CLI call when the caller can read the CLI's text (IsCliCallFor), never otherwise. Exact matches, case
    // included: `-H` and `-V` are Windows Terminal's split-pane flags.
    inline constexpr std::wstring_view kHelpOrVersionTokens[] = {
        L"--help", L"-h", L"-?", L"/?", L"--version", L"-v"
    };

    // The words people type for the same two, in lower case (matched in any case). Not the app's: it opened a tab for
    // each, `help` running Windows' own help.exe and `version` nothing at all.
    inline constexpr std::wstring_view kHelpOrVersionWords[] = { L"help", L"version" };

    // Windows Terminal's subcommands (TerminalApp/AppCommandlineArgs.cpp's add_subcommand calls; case-sensitive there, so
    // here). A leading one is the app's whoever asks. ⚠ A subcommand missing here is answered "unknown verb" in a
    // terminal: TestCliDispatch reads that file and fails when this list and kAppLongFlags do not hold what it declares.
    inline constexpr std::wstring_view kAppSubcommands[] = {
        L"new-tab", L"nt", L"split-pane", L"sp", L"move-pane", L"mp", L"focus-tab", L"ft", L"move-focus", L"mf",
        L"swap-pane", L"focus-pane", L"fp", L"x-save"
    };

    // The long flags the app takes: Windows Terminal's (the root's and every subcommand's: a leading flag of `new-tab`
    // needs no subcommand before it), then Agentmaster's own launch flags. A leading long flag in neither this list nor the
    // CLI's is a mistake the app could only answer with an error box.
    inline constexpr std::wstring_view kAppLongFlags[] = {
        L"--help", L"--version", L"--maximized", L"--fullscreen", L"--focus", L"--pos", L"--size", L"--window", L"--saved",
        L"--profile", L"--sessionId", L"--startingDirectory", L"--title", L"--tabColor", L"--suppressApplicationTitle",
        L"--useApplicationTitle", L"--colorScheme", L"--appendCommandLine", L"--inheritEnvironment", L"--reloadEnvironment",
        L"--horizontal", L"--vertical", L"--duplicate", L"--tab", L"--target", L"--next", L"--previous", L"--name", L"--keychord",
        L"--from-toast", L"--debug", L"--register-user", L"--uninstall-portable"
    };

    // The letters of the app's one-dash flags, all subcommands' together. Only the letter after the dash is looked at:
    // Windows Terminal's parser takes `-w0`, `-d.` and `-fM` too.
    inline constexpr std::wstring_view kAppShortFlags = L"vMFfwshHVDtnpdk?";

    // What Windows itself starts the app with: a default-terminal handoff, a click on a notification.
    inline constexpr std::wstring_view kAppLaunchTokens[] = { L"-Embedding", L"-ToastActivated" };

    // The CLI's file name. It ships beside the app exe and the launcher shim in every layout, package and zip.
    inline constexpr std::wstring_view kCliExeLeaf = L"agentmaster-cli.exe";

    // The exit code when the CLI could not be started: the launcher shim's value since the CLI shipped. It equals the
    // CLI's own "not found", so the stderr line written with it is what tells the two apart.
    inline constexpr int kCliStartFailedExitCode = 1;

    // PURE: ASCII equality in any case. The words compared here are ASCII, so no locale is asked.
    //   a, b    — the two words.
    //   returns — true when they are the same but for A-Z / a-z.
    //   throws  — nothing.
    inline bool EqualsAnyCase(std::wstring_view a, std::wstring_view b) noexcept
    {
        if (a.size() != b.size())
        {
            return false;
        }
        const auto lower = [](wchar_t c) noexcept { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c; };
        for (size_t i = 0; i < a.size(); ++i)
        {
            if (lower(a[i]) != lower(b[i]))
            {
                return false;
            }
        }
        return true;
    }

    // PURE: whether a word is one of agentmaster-cli's verbs (kCliVerbs), in any case: the CLI lower-cases its verb.
    //   token   — the word, its quotes already gone (ReadArgument).
    //   returns — true for a verb; false for anything else, a longer or shorter word included.
    //   throws  — nothing.
    inline bool IsCliVerb(std::wstring_view token) noexcept
    {
        for (const auto verb : kCliVerbs)
        {
            if (EqualsAnyCase(token, verb))
            {
                return true;
            }
        }
        return false;
    }

    // PURE: whether a word is one of the leading flags that only the CLI knows (kCliOnlyFlags, exact match).
    //   token   — the word, its quotes already gone (ReadArgument).
    //   returns — true for a CLI-only flag; false for every other flag, the app's included.
    //   throws  — nothing.
    inline bool IsCliOnlyFlag(std::wstring_view token) noexcept
    {
        for (const auto flag : kCliOnlyFlags)
        {
            if (token == flag)
            {
                return true;
            }
        }
        return false;
    }

    // PURE: whether a word is a flag with a value that both programs take (kSharedFlags, exact match).
    //   token   — the word, its quotes already gone (ReadArgument).
    //   returns — true for --profile and --window.
    //   throws  — nothing.
    inline bool IsSharedFlag(std::wstring_view token) noexcept
    {
        for (const auto flag : kSharedFlags)
        {
            if (token == flag)
            {
                return true;
            }
        }
        return false;
    }

    // PURE: whether a word asks for help or for the version: one of kHelpOrVersionTokens (exact match) or of
    // kHelpOrVersionWords (any case).
    //   token   — the word, its quotes already gone (ReadArgument).
    //   returns — true for such a word; false for anything else (`-H` and `-V` included).
    //   throws  — nothing.
    inline bool IsHelpOrVersionToken(std::wstring_view token) noexcept
    {
        for (const auto helpOrVersion : kHelpOrVersionTokens)
        {
            if (token == helpOrVersion)
            {
                return true;
            }
        }
        for (const auto word : kHelpOrVersionWords)
        {
            if (EqualsAnyCase(token, word))
            {
                return true;
            }
        }
        return false;
    }

    // PURE: whether a word is one of Windows Terminal's subcommands (kAppSubcommands, exact match as its parser's).
    //   token   — the word, its quotes already gone (ReadArgument).
    //   returns — true for a subcommand.
    //   throws  — nothing.
    inline bool IsAppSubcommand(std::wstring_view token) noexcept
    {
        for (const auto subcommand : kAppSubcommands)
        {
            if (token == subcommand)
            {
                return true;
            }
        }
        return false;
    }

    // PURE: whether the app can do something with a leading word that starts with a dash. Generous on purpose: a flag it
    // does not know and we call known only keeps the app's error box, as before, while the reverse would break a launch.
    //   token   — a word that starts with `-`, its quotes already gone.
    //   returns — true for a long flag of kAppLongFlags (`--flag=value` too; --debug in any case, as the app reads it), for
    //             a one-dash flag whose letter is in kAppShortFlags, for kAppLaunchTokens, and for a bare `-` or `--` (a
    //             program's own command line follows).
    //   throws  — nothing.
    inline bool AppKnowsFlag(std::wstring_view token) noexcept
    {
        if (token.size() < 2 || token == L"--")
        {
            return true;
        }
        if (token[1] == L'-')
        {
            const auto name = token.substr(0, token.find(L'=')); // no `=`: npos, so the whole word
            for (const auto flag : kAppLongFlags)
            {
                if (name == flag)
                {
                    return true;
                }
            }
            return EqualsAnyCase(token, L"--debug");
        }
        for (const auto launch : kAppLaunchTokens)
        {
            if (token == launch)
            {
                return true;
            }
        }
        return kAppShortFlags.find(token[1]) != std::wstring_view::npos;
    }

    // PURE: whether a word is a plain name: a letter first, then letters, digits, `-` and `_` only. A path, a file name, a
    // `;`-joined command line or a sentence is none, so whatever could be more than a mistyped verb stays the app's.
    //   token   — the word, its quotes already gone.
    //   returns — true for a plain name.
    //   throws  — nothing.
    inline bool IsPlainName(std::wstring_view token) noexcept
    {
        const auto letter = [](wchar_t c) noexcept { return (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z'); };
        if (token.empty() || !letter(token.front()))
        {
            return false;
        }
        for (const wchar_t c : token)
        {
            if (!letter(c) && !(c >= L'0' && c <= L'9') && c != L'-' && c != L'_')
            {
                return false;
            }
        }
        return true;
    }

    // PURE: the command line after argv[0], with the blanks that separate them removed and every later character kept
    // as typed (quotes, spacing). It is exactly what the C runtime hands wWinMain as lpCmdLine
    // (_get_wide_winmain_command_line: argv[0] ends at the first character <= L' ' outside double quotes, then every
    // character <= L' ' is skipped). Both binaries pass this tail on unchanged, so a quoted argument such as a session
    // title reaches the CLI, or the app, as the user typed it.
    //   commandLine — the whole command line (GetCommandLineW()).
    //   returns     — a view into commandLine; empty when there are no arguments.
    //   throws      — nothing.
    inline std::wstring_view CommandlineTail(std::wstring_view commandLine) noexcept
    {
        size_t i = 0;
        bool inQuotes = false;
        while (i < commandLine.size() && (commandLine[i] > L' ' || (commandLine[i] != L'\0' && inQuotes)))
        {
            if (commandLine[i] == L'"')
            {
                inQuotes = !inQuotes;
            }
            ++i;
        }
        while (i < commandLine.size() && commandLine[i] != L'\0' && commandLine[i] <= L' ')
        {
            ++i;
        }
        return commandLine.substr(i);
    }

    // One argument of a command line, as the program that gets it will see it (ReadArgument). The text is a copy in a fixed
    // array, null-terminated, because the quotes are gone from it and the routing rule must not allocate: it runs in every
    // launch of the app, above the try of TryRunCliCall. No word that rule knows comes near the array's length.
    struct Argument
    {
        // The array's length. A longer argument (a path, a prompt) is cut there and marked: it is no word of either program.
        static constexpr size_t kCapacity = 64;

        wchar_t text[kCapacity]{}; // the argument's characters, null-terminated
        size_t length{ 0 }; // how many of them `text` holds
        bool whole{ true }; // false: longer than `text`, which then holds only its start
        bool present{ false }; // false: the command line had no argument left (an empty pair of quotes IS one)
        size_t next{ 0 }; // where the following argument starts in the scanned text (its size when there is none)

        // The argument as a view into this object, so it must not outlive it.
        //   returns — the characters `text` holds.
        //   throws  — nothing.
        std::wstring_view View() const noexcept
        {
            return { text, length };
        }
    };

    // PURE: reads the argument that starts at `from`, by the C runtime's rules for argv (UCRT parse_command_line), which is how
    // agentmaster-cli's own wmain gets it: blanks (space, tab) outside double quotes end it; a quote toggles and is dropped;
    // `""` inside quotes is one quote; 2n backslashes before a quote are n backslashes, 2n+1 are n and a literal quote; other
    // backslashes are themselves. So `"show"` and `s"how"` are both show, which the comparison of the raw text missed.
    //   tail    — a command-line tail (CommandlineTail).
    //   from    — where to start; blanks there are skipped.
    //   returns — the argument, and where the next one starts.
    //   throws  — nothing.
    inline Argument ReadArgument(std::wstring_view tail, size_t from) noexcept
    {
        const auto blank = [](wchar_t c) noexcept { return c == L' ' || c == L'\t'; };
        const auto ended = [&tail](size_t at) noexcept { return at >= tail.size() || tail[at] == L'\0'; };

        Argument out;
        const auto put = [&out](wchar_t c) noexcept {
            if (out.length + 1 < Argument::kCapacity)
            {
                out.text[out.length++] = c; // the array starts zeroed, so the terminator is always there
            }
            else
            {
                out.whole = false;
            }
        };

        size_t i = from;
        while (!ended(i) && blank(tail[i]))
        {
            ++i;
        }
        out.present = !ended(i);
        bool inQuotes = false;
        while (!ended(i))
        {
            size_t backslashes = 0;
            while (!ended(i) && tail[i] == L'\\')
            {
                ++backslashes;
                ++i;
            }
            if (!ended(i) && tail[i] == L'"')
            {
                for (size_t n = 0; n < backslashes / 2; ++n)
                {
                    put(L'\\');
                }
                if (backslashes % 2 != 0)
                {
                    put(L'"'); // an escaped quote: a character of the argument
                    ++i;
                }
                else if (inQuotes && !ended(i + 1) && tail[i + 1] == L'"')
                {
                    put(L'"'); // a doubled quote inside quotes: one character, and the quotes go on
                    i += 2;
                }
                else
                {
                    inQuotes = !inQuotes;
                    ++i;
                }
                continue;
            }
            for (size_t n = 0; n < backslashes; ++n)
            {
                put(L'\\');
            }
            if (ended(i) || (!inQuotes && blank(tail[i])))
            {
                break;
            }
            put(tail[i]);
            ++i;
        }
        while (!ended(i) && blank(tail[i]))
        {
            ++i;
        }
        out.next = i;
        return out;
    }

    // Which program answers a command line, as far as its words alone tell (ClassifyTail).
    enum class Route
    {
        // The app's, whoever asks: a bare launch, its own subcommands and flags, a path, anything not understood here.
        App,
        // The CLI's, whoever asks: a verb, or a flag only the CLI knows, first.
        Cli,
        // The CLI's for a caller that reads text, the app's (a message box) for one that cannot: help, the version, and a
        // line that is a mistake for both programs — a flag neither knows, a verb and its arguments in one pair of quotes.
        CliForReader,
        // As CliForReader, but only when Windows finds no program of that name, which the app would open a tab with
        // (`agentmaster wsl`): a plain word that is no verb and no subcommand, mostly a mistyped verb.
        NameForReader,
    };

    // PURE: the words' half of THE rule (IsCliCallFor is the whole of it). Every leading --profile / --window and its value
    // are looked past first; then the first word decides (Route's comments). A line of nothing but shared flags is the app's
    // (`--profile Ubuntu` opens a tab), and so is a word after them that is not the CLI's (`--window 0 nt`): Windows
    // Terminal's parser knows what to do with those, and only a CLI verb or flag proves the CLI was meant.
    //   tail    — the command line after argv[0] (CommandlineTail).
    //   returns — the route.
    //   throws  — nothing.
    inline Route ClassifyTail(std::wstring_view tail) noexcept
    {
        size_t from = 0;
        bool sharedFlagsBefore = false;
        for (;;) // ends: every turn that goes on has consumed two arguments
        {
            const Argument argument = ReadArgument(tail, from);
            if (!argument.present || !argument.whole)
            {
                return Route::App;
            }
            const auto word = argument.View();
            if (IsCliVerb(word) || IsCliOnlyFlag(word))
            {
                return Route::Cli;
            }
            if (IsSharedFlag(word))
            {
                const Argument value = ReadArgument(tail, argument.next);
                if (!value.present)
                {
                    return Route::App; // a flag without its value: the app's error, as before
                }
                from = value.next;
                sharedFlagsBefore = true;
                continue;
            }
            if (sharedFlagsBefore || word.empty() || word.find(L';') != std::wstring_view::npos)
            {
                return Route::App; // `;` separates Windows Terminal's commands: `nt;sp` is two of them in one word
            }
            if (IsHelpOrVersionToken(word))
            {
                return Route::CliForReader;
            }
            if (word.front() == L'-')
            {
                return AppKnowsFlag(word) ? Route::App : Route::CliForReader;
            }
            if (const auto space = word.find(L' '); space != std::wstring_view::npos)
            {
                // `agentmaster "sessions --json"`: one argument, so no program of that name exists either.
                return IsCliVerb(word.substr(0, space)) ? Route::CliForReader : Route::App;
            }
            return IsPlainName(word) && !IsAppSubcommand(word) ? Route::NameForReader : Route::App;
        }
    }

    // PURE: whether a command line is the CLI's whoever asks (Route::Cli): its first word is a verb (the standard form,
    // `agentmaster show …`) or a CLI-only flag (`agentmaster --instance dev show …`), shared flags before it or not.
    //   tail    — the command line after argv[0] (CommandlineTail).
    //   returns — true when agentmaster-cli.exe must answer the command line for every caller.
    //   throws  — nothing.
    inline bool IsCliInvocation(std::wstring_view tail) noexcept
    {
        return ClassifyTail(tail) == Route::Cli;
    }

    namespace detail
    {
        // Whether Windows finds `<name>.exe` where it looks for a program without a path: the exe's own folder, the current
        // one, Windows' folders, PATH. That is what the app's CreateProcessW does with a tab's command line, but on the
        // CALLER's PATH; the app may give a tab a longer one. A program only that one holds is then answered "unknown verb",
        // and the CLI's message names the way that never asks (`agentmaster nt <program>`).
        //   name    — a plain name (IsPlainName), null-terminated.
        //   returns — true when a program of that name is found.
        //   throws  — nothing.
        inline bool WindowsFindsProgram(const wchar_t* name) noexcept
        {
            return ::SearchPathW(nullptr, name, L".exe", 0, nullptr, nullptr) != 0; // no buffer: the length it would need
        }
    }

    // THE rule once the caller is known, used by the launcher shim and by TryRunCliCall: a CLI call (Route::Cli) whoever
    // asks; help, the version and a line neither program can use (Route::CliForReader, Route::NameForReader) when the caller
    // can read the CLI's text, since the app could only answer with a message box, or with a tab that fails, on the user's
    // screen. A caller with nowhere to read text keeps the app's answer: the console the CLI would get closes as soon as
    // the CLI ends. Not pure: a plain word asks Windows whether a program has that name.
    //   tail            — the command line after argv[0] (CommandlineTail).
    //   callerReadsText — the caller shares its console with the asking exe or passed it standard handles (a pipe, a
    //                     file): a terminal, a script, `$(...)`, a redirect. False for the Run box and a shortcut.
    //   returns         — true when agentmaster-cli.exe must answer the command line.
    //   throws          — nothing.
    inline bool IsCliCallFor(std::wstring_view tail, bool callerReadsText) noexcept
    {
        switch (ClassifyTail(tail))
        {
        case Route::Cli:
            return true;
        case Route::CliForReader:
            return callerReadsText;
        case Route::NameForReader:
            return callerReadsText && !detail::WindowsFindsProgram(ReadArgument(tail, 0).text);
        case Route::App:
        default:
            return false;
        }
    }

    // PURE: the path of the agentmaster-cli.exe that ships beside an exe: the same folder, kCliExeLeaf as the file name.
    // Never a bare file name for a full path: CreateProcessW would resolve a bare name against the CURRENT folder, where
    // anything called agentmaster-cli.exe would then run (TryRunCliCall refuses an empty exe path for that reason).
    //   exePath — the full path of the running exe (app or shim); either separator.
    //   returns — the CLI's full path; just kCliExeLeaf when exePath holds no folder.
    //   throws  — std::bad_alloc only.
    inline std::wstring CliExePathBeside(std::wstring_view exePath)
    {
        const auto slash = exePath.find_last_of(L"\\/");
        std::wstring path{ slash == std::wstring_view::npos ? std::wstring_view{} : exePath.substr(0, slash + 1) };
        path.append(kCliExeLeaf);
        return path;
    }

    // PURE: the CLI's command line: the argv[0] it has always received from the launcher shim (`agentmaster-cli`), then
    // the caller's tail unchanged, so every argument reaches the CLI as typed.
    //   tail    — the command line after argv[0] (CommandlineTail); never empty for a CLI call.
    //   returns — `agentmaster-cli <tail>`.
    //   throws  — std::bad_alloc only.
    inline std::wstring BuildCliCommandLine(std::wstring_view tail)
    {
        std::wstring cmdline{ L"agentmaster-cli " };
        cmdline.append(tail);
        return cmdline;
    }

    // Where the CLI's output goes when the APP exe starts it. The app exe is GUI-subsystem and owns no console, so the
    // output must go to the handles the caller passed, or to the caller's console, or, with neither, to a console
    // window of the CLI's own.
    enum class CliOutput
    {
        // The caller passed standard handles (STARTF_USESTDHANDLES): a pipe (bash, Python, Node, a PowerShell capture),
        // a redirected file, or its console handles. The CLI writes exactly there, so `> out.json` and `| jq` work.
        CallerHandles,
        // No handles, but the caller has a console (cmd.exe, PowerShell's own console): the CLI writes to that console
        // through handles opened on it. An interactive cmd.exe or PowerShell does not wait, so the output then follows
        // its next prompt; `cmd /c` waits.
        CallerConsole,
        // Neither (the Run box, a shortcut, Explorer): the CLI gets a console window of its own, which closes when it
        // ends, as the package's console launcher does when it is started the same way.
        OwnConsole,
    };

    // How the app exe starts the CLI: where the output goes and the CreateProcessW creation flags that go with it.
    struct CliLaunchPlan
    {
        CliOutput output{ CliOutput::OwnConsole };
        // 0 shares the console the app exe attached to; CREATE_NO_WINDOW gives a caller without a console no window
        // flash (the CLI writes to the caller's pipe, never to the hidden console); CREATE_NEW_CONSOLE opens the
        // CLI's own window when there is nothing else to write to.
        DWORD creationFlags{ CREATE_NEW_CONSOLE };
    };

    // PURE: the launch plan from the two facts about the caller (the table above; tested in TestCliDispatch).
    //   callerPassedStdHandles   — the caller started the app exe with STARTF_USESTDHANDLES.
    //   attachedToCallerConsole  — AttachConsole(ATTACH_PARENT_PROCESS) succeeded: the caller has a console.
    //   returns                  — the output target and its creation flags.
    //   throws                   — nothing.
    inline CliLaunchPlan PlanCliLaunch(bool callerPassedStdHandles, bool attachedToCallerConsole) noexcept
    {
        if (callerPassedStdHandles)
        {
            return { CliOutput::CallerHandles, attachedToCallerConsole ? 0u : static_cast<DWORD>(CREATE_NO_WINDOW) };
        }
        if (attachedToCallerConsole)
        {
            return { CliOutput::CallerConsole, 0u };
        }
        return { CliOutput::OwnConsole, static_cast<DWORD>(CREATE_NEW_CONSOLE) };
    }

    namespace detail
    {
        // Closes a handle when it leaves scope. Hand-written because this header must also compile in the launcher shim
        // and the m5 harness, which do not all use wil.
        struct ScopedHandle
        {
            HANDLE value{ nullptr };

            ScopedHandle() = default;
            ScopedHandle(const ScopedHandle&) = delete;
            ScopedHandle& operator=(const ScopedHandle&) = delete;

            // Closes the handle unless it is empty or INVALID_HANDLE_VALUE (CreateFileW's failure value).
            ~ScopedHandle()
            {
                if (value && value != INVALID_HANDLE_VALUE)
                {
                    ::CloseHandle(value);
                }
            }

            // Whether the handle can be used (CreateFileW returns INVALID_HANDLE_VALUE, not null, on failure).
            //   returns — true for an open handle.
            //   throws  — nothing.
            bool Valid() const noexcept
            {
                return value && value != INVALID_HANDLE_VALUE;
            }
        };

        // Opens the console this process is attached to as an INHERITABLE handle, so the CLI receives it through
        // STARTF_USESTDHANDLES. The handles AttachConsole may give the process are not guaranteed to be inheritable.
        //   name    — L"CONIN$" (input) or L"CONOUT$" (output).
        //   returns — the handle, or INVALID_HANDLE_VALUE when it cannot be opened.
        //   throws  — nothing.
        inline HANDLE OpenInheritableConsole(const wchar_t* name) noexcept
        {
            SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
            return ::CreateFileW(name, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
        }

        // Writes one line for the user to `h`: WriteConsoleW on a console (right in any code page), UTF-8 bytes through
        // WriteFile on a pipe or a file (what the CLI itself writes there). Nothing happens for an empty handle.
        //   h       — the destination, possibly null or INVALID_HANDLE_VALUE.
        //   text    — the line, without its line break.
        //   throws  — std::bad_alloc only (the UTF-8 copy).
        inline void WriteLine(HANDLE h, std::wstring_view text)
        {
            if (!h || h == INVALID_HANDLE_VALUE)
            {
                return;
            }
            DWORD mode = 0;
            DWORD wrote = 0;
            if (::GetConsoleMode(h, &mode))
            {
                ::WriteConsoleW(h, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr);
                ::WriteConsoleW(h, L"\r\n", 2, &wrote, nullptr);
                return;
            }
            const int bytes = ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
            std::string utf8(bytes > 0 ? static_cast<size_t>(bytes) : 0u, '\0');
            if (bytes > 0)
            {
                ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), utf8.data(), bytes, nullptr, nullptr);
            }
            utf8.push_back('\n');
            ::WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &wrote, nullptr);
        }

        // The running exe's full path. GetModuleFileNameW truncates silently into a short buffer, so the buffer grows
        // until the path fits (a long-path install can pass MAX_PATH).
        //   returns — the path, or "" when Windows cannot give it (the caller must then not start anything).
        //   throws  — std::bad_alloc only.
        inline std::wstring ModulePath()
        {
            std::wstring buffer(MAX_PATH, L'\0');
            while (buffer.size() <= 32768)
            {
                const DWORD length = ::GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
                if (length == 0)
                {
                    return {};
                }
                if (length < buffer.size())
                {
                    buffer.resize(length);
                    return buffer;
                }
                buffer.resize(buffer.size() * 2); // truncated: the path filled the whole buffer
            }
            return {};
        }
    }

    // The APP exe's first step (WindowsTerminal/main.cpp, before the architecture check, COM, the single-instance
    // hand-off, the install question and the profile): when the command line is a CLI call for this caller
    // (IsCliCallFor: a verb or a CLI-only flag always; help, the version and what neither program knows when the caller
    // reads text), run the agentmaster-cli.exe beside the exe on the caller's handles or console (PlanCliLaunch), wait for
    // it, and give back
    // its exit code. The app is NEVER started for a CLI call, also when the CLI cannot be started: then one line on the
    // caller's error handle says why, and the exit code is kCliStartFailedExitCode.
    //   returns — std::nullopt when the command line is not a CLI call for this caller (the caller goes on as the app:
    //             help, the version or a mistake typed in the Run box or a shortcut is the app's to answer, as before);
    //             otherwise the exit code for this process (the CLI's, any value a crash's NTSTATUS included, or
    //             kCliStartFailedExitCode).
    //   throws  — nothing: a std::bad_alloc after the decision ends in kCliStartFailedExitCode with a fixed note.
    inline std::optional<int> TryRunCliCall() noexcept
    {
        // Views and fixed arrays only, so nothing above the try can throw. A line that is the CLI's for NO caller returns
        // here, before anything is read or attached: every launch of the app passes this check untouched. Both answers are
        // taken here, once: asked again below, a plain word would look for a program a second time.
        const std::wstring_view tail = CommandlineTail(::GetCommandLineW());
        const bool forEveryCaller = IsCliInvocation(tail);
        if (!forEveryCaller && !IsCliCallFor(tail, /*callerReadsText*/ true))
        {
            return std::nullopt;
        }
        try
        {
            // Read what the caller passed BEFORE AttachConsole, which may fill this process's empty standard handles
            // with the console's: those must not be mistaken for handles the caller gave.
            STARTUPINFOW caller{};
            caller.cb = sizeof(caller);
            ::GetStartupInfoW(&caller);
            // Only handles this process really inherited count (CallerSink.h): measured 2026-10-23, a console handle passed
            // to a GUI process is unusable, and a caller that sets STARTF_USESTDHANDLES without inheriting leaves values
            // that may name unrelated handles of ours. With none usable, the CLI goes to the caller's console instead.
            const bool callerPassedHandles = (caller.dwFlags & STARTF_USESTDHANDLES) != 0 &&
                                             (CallerSink::detail::IsInheritedWritable(caller.hStdOutput) ||
                                              CallerSink::detail::IsInheritedWritable(caller.hStdError));

            // Attaching first lets the CLI share the caller's console, so it opens no window of its own. It fails
            // harmlessly when the caller has no console (pythonw, a scheduled task, Explorer).
            const bool attached = ::AttachConsole(ATTACH_PARENT_PROCESS) != FALSE;
            const CliLaunchPlan plan = PlanCliLaunch(callerPassedHandles, attached);

            // Help, the version or a mistake from a caller with no console and no handles (the Run box, a shortcut): the
            // app's own answer is the only one that caller can see, so the app goes on as before. Nothing was attached
            // (OwnConsole means AttachConsole failed) and nothing allocated, so the app starts from an untouched state.
            if (!forEveryCaller && plan.output == CliOutput::OwnConsole)
            {
                return std::nullopt;
            }

            STARTUPINFOW si{};
            si.cb = sizeof(si);
            detail::ScopedHandle consoleIn;
            detail::ScopedHandle consoleOut;
            HANDLE errorSink = nullptr; // where a failure to start the CLI is reported
            switch (plan.output)
            {
            case CliOutput::CallerHandles:
                // A fresh STARTUPINFO with only the three handles: the caller's lpReserved2 (a C runtime's or Cygwin's
                // file-descriptor table) is meant for THIS process and must not reach the CLI's C runtime.
                si.dwFlags = STARTF_USESTDHANDLES;
                si.hStdInput = caller.hStdInput;
                si.hStdOutput = caller.hStdOutput;
                si.hStdError = caller.hStdError;
                errorSink = caller.hStdError;
                break;
            case CliOutput::CallerConsole:
                consoleIn.value = detail::OpenInheritableConsole(L"CONIN$");
                consoleOut.value = detail::OpenInheritableConsole(L"CONOUT$");
                if (consoleIn.Valid() && consoleOut.Valid())
                {
                    si.dwFlags = STARTF_USESTDHANDLES;
                    si.hStdInput = consoleIn.value;
                    si.hStdOutput = consoleOut.value;
                    si.hStdError = consoleOut.value;
                    errorSink = consoleOut.value;
                }
                // Otherwise no handles are passed: a console child that shares the attached console then uses the
                // console's own handles, which is the best that is left.
                break;
            case CliOutput::OwnConsole:
                break; // the new console's own handles; a failure has nowhere to be shown
            }

            const std::wstring exePath = detail::ModulePath();
            if (exePath.empty())
            {
                detail::WriteLine(errorSink, L"agentmaster: this program's own path is unknown, so its agentmaster-cli.exe cannot be found; the app is not started for a CLI command.");
                return kCliStartFailedExitCode;
            }
            const std::wstring cliPath = CliExePathBeside(exePath);
            std::wstring cmdline = BuildCliCommandLine(tail);

            // TRUE: the caller's handles in `si` reach the CLI only by inheritance (the launcher shim does the same).
            PROCESS_INFORMATION pi{};
            if (!::CreateProcessW(cliPath.c_str(), cmdline.data(), nullptr, nullptr, TRUE, plan.creationFlags, nullptr, nullptr, &si, &pi))
            {
                const DWORD error = ::GetLastError();
                detail::WriteLine(errorSink, L"agentmaster: could not start " + cliPath + L" (Windows error " + std::to_wstring(error) + L"); the app is not started for a CLI command.");
                return kCliStartFailedExitCode;
            }
            ::CloseHandle(pi.hThread);
            ::WaitForSingleObject(pi.hProcess, INFINITE);
            DWORD code = static_cast<DWORD>(kCliStartFailedExitCode);
            ::GetExitCodeProcess(pi.hProcess, &code);
            ::CloseHandle(pi.hProcess);
            return static_cast<int>(code);
        }
        catch (...)
        {
            // Only std::bad_alloc can land here (the paths and the command line are std::wstring), before the CLI ran.
            // This exe has no log yet (the profile is not resolved), so the caller's error handle is the one channel; a
            // fixed ASCII note goes there through WriteFile, which allocates nothing. Starting the app instead would
            // bring back the very bug this function exists for.
            static constexpr char kNote[] = "agentmaster: out of memory while starting agentmaster-cli.exe; the app is not started for a CLI command\n";
            DWORD wrote = 0;
            ::WriteFile(::GetStdHandle(STD_ERROR_HANDLE), kNote, static_cast<DWORD>(sizeof(kNote) - 1), &wrote, nullptr);
            return kCliStartFailedExitCode;
        }
    }
}
