// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the commandline introspection tool (doc/agentmaster/CLI.md).
//
// P1: read-only introspection. A console-subsystem binary that links ONLY the pure-C++ engine
// units (no WinRT, no TerminalAppLib) and reconstructs "what's going on" from state that ALWAYS
// exists — the persisted profile (the fleet store sessions.db / windows/<id>.json), the live process table
// (ProcessInspect PEB reads), the Claude transcripts (TranscriptStore / ProcessInspect), and
// claude's own presence heartbeat (~/.claude/sessions/<pid>.json). It depends on no live
// responder, so it works whether or not the app is running — the Fleet Observer's pull model
// (OBSERVER.md), run one-shot from a separate process.
//
// The answers' rules that need no process — flag values, which session a reference means, which state a session is SHOWN in, the
// ASCII form of --json — are pure and in CliRules.h, tested there. An answer never pretends: a filter value nobody knows, a
// profile folder that is not there and a word nobody reads are refused (exit 2, the reason on stderr) instead of answered with
// an empty list, which a script takes for the truth.
//
// Verbs: show <ref> | list | sessions | tabs | windows | external   (+ --self / --json), and the session database's
// search | sql | sessdb (SESSIONS_DB.md §8.3). `show` also prints a session's newest turns or one turn by its number
// (--last [N] / --turn K, rendered by the app's own TranscriptTurns — the text of Copy ▸ Transcript) and can wait for a
// status event first (--wait [SECONDS]: the turn ended, it failed, the session needs the user, or no claude runs it; CliShowTurns.h).
// Control (restore/archive) is P2 — it rides the WM_COPYDATA handoff, not this reader.
//
// Build: standalone via cli/_compile.bat (the tests/ harness pattern). Packaged: a console
// vcxproj added to CascadiaPackage, invoked by the alias shim's verb dispatch (CLI.md §2/§8).

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <appmodel.h>
#include <fcntl.h>
#include <io.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../Activity.h"
#include "../ClaudeSpawn.h"
#include "../CliDispatch.h" // kCliVerbs: the verbs the launcher sends here, so the two lists are one
#include "../CliRules.h" // flag values, session references, the shown state, the ASCII form of --json (pure)
#include "../CliShowTurns.h" // `show --last [N] | --turn K | --wait`: the counts, the wait's verdicts and exit codes (pure)
#include "../FleetDb.h" // why the profile's saved sessions could not be read (SavedSessionsProblem)
#include "../Json.h"
#include "../PendingPaste.h" // UnwrapPastedContent: what the user typed, without Claude Code's paste tags
#include "../Persistence.h"
#include "../InstallHandoff.h" // the all-users copy's CLI hands every call to the user's own install (wmain's first step)
#include "../ProfileBootstrap.h" // Profiles::detail::WideToUtf8 / Utf8ToWide (the session database's pipe speaks UTF-8)
#include "../SessionDbClient.h" // SESSIONS_DB.md §8.3 — search / sql / sessdb talk to the session database service
#include "../SessionDbProtocol.h"
#include "../ProcessInspect.h"
#include "../SessionModels.h"
#include "../SessionScanner.h"
#include "../TranscriptStore.h"
#include "../TranscriptTurns.h" // `show --last / --turn`: the app's transcript renderer, with its turn selection (TurnsSelection)

using namespace Agentmaster;
namespace json = Agentmaster::json;

namespace
{
    constexpr int kSchemaVersion = 2; // v2: keys renamed in the Auto Testing rename (autopilot->autorunner, autopilotDetail->autorunnerDetail, flightPlan->autoTesting). A new key does not raise it: a reader ignores what it does not know
    constexpr size_t kTailBytes = 131072; // the transcript tail the state is read from (~128 KiB); DeriveState reads more only when it holds no turn
    constexpr size_t kTailGrowth = 16; // DeriveState's next tail when one held no turn: 2 MiB, then 32 MiB
    constexpr size_t kLargestTailBytes = kTailBytes * kTailGrowth * kTailGrowth; // no transcript line comes near it, so a tail that long holds a turn
    constexpr int kDefaultMessages = 8; // `show`'s conversation without --tail

    // ===== output (UTF-8 to stdout) =========================================================

    std::string ToUtf8(std::wstring_view w)
    {
        if (w.empty())
        {
            return {};
        }
        const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<size_t>(n), '\0');
        ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    std::wstring FromUtf8(const char* p, size_t n)
    {
        if (!n)
        {
            return {};
        }
        const int m = ::MultiByteToWideChar(CP_UTF8, 0, p, static_cast<int>(n), nullptr, 0);
        std::wstring w(static_cast<size_t>(m), L'\0');
        ::MultiByteToWideChar(CP_UTF8, 0, p, static_cast<int>(n), w.data(), m);
        return w;
    }

    void Out(std::wstring_view w)
    {
        const auto s = ToUtf8(w);
        ::fwrite(s.data(), 1, s.size(), stdout);
    }
    void OutLn(std::wstring_view w)
    {
        Out(w);
        ::fputc('\n', stdout);
    }
    void Err(std::wstring_view w)
    {
        const auto s = ToUtf8(w);
        ::fwrite(s.data(), 1, s.size(), stderr);
        ::fputc('\n', stderr);
    }

    // Makes a console draw this program's UTF-8 for as long as it lives, then gives the console its own code page back. The page
    // belongs to the CONSOLE, not to this process: left at UTF-8, as before 2026-12-25, one `agentmaster sessions` changed what
    // every later program in that window printed. Piped or redirected output does not go through it.
    // ⚠ A Ctrl+C ends the process without this destructor (a long `show --wait`), and the page then stays UTF-8.
    struct ConsoleUtf8Output
    {
        UINT before{ ::GetConsoleOutputCP() }; // the console's own page; 0 when there is no console

        ConsoleUtf8Output() noexcept
        {
            ::SetConsoleOutputCP(CP_UTF8);
        }
        ConsoleUtf8Output(const ConsoleUtf8Output&) = delete;
        ConsoleUtf8Output& operator=(const ConsoleUtf8Output&) = delete;

        // Writes out what stdio still holds first: the console reads bytes by the page it has when they arrive.
        ~ConsoleUtf8Output()
        {
            ::fflush(stdout);
            ::fflush(stderr);
            if (before != 0 && before != CP_UTF8)
            {
                ::SetConsoleOutputCP(before);
            }
        }
    };

    // ===== time =============================================================================

    // A Windows file time as Unix milliseconds.
    //   ft — the time (100 ns ticks since 1601).
    // Returns the milliseconds since 1970. Throws nothing.
    int64_t UnixMsOf(const FILETIME& ft) noexcept
    {
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        return static_cast<int64_t>(u.QuadPart / 10000ULL) - 11644473600000LL;
    }

    int64_t NowUnixMs()
    {
        FILETIME ft{};
        ::GetSystemTimeAsFileTime(&ft);
        return UnixMsOf(ft);
    }

    std::wstring FormatAgo(int64_t thenMs, int64_t nowMs)
    {
        if (thenMs <= 0)
        {
            return L"-";
        }
        int64_t d = nowMs - thenMs;
        if (d < 0)
        {
            d = 0;
        }
        const int64_t s = d / 1000;
        if (s < 5)
        {
            return L"just now";
        }
        if (s < 60)
        {
            return std::to_wstring(s) + L"s";
        }
        const int64_t m = s / 60;
        if (m < 60)
        {
            return std::to_wstring(m) + L"m";
        }
        const int64_t h = m / 60;
        if (h < 24)
        {
            return std::to_wstring(h) + L"h" + (m % 60 ? std::to_wstring(m % 60) + L"m" : L"");
        }
        const int64_t days = h / 24;
        if (days < 30)
        {
            return std::to_wstring(days) + L"d" + (h % 24 ? std::to_wstring(h % 24) + L"h" : L"");
        }
        const int64_t mo = days / 30;
        if (mo < 12)
        {
            return std::to_wstring(mo) + L"mo";
        }
        return std::to_wstring(days / 365) + L"y";
    }

    // FormatAgo inside a sentence: "2h5m ago", "just now", "unknown" for a time nobody recorded. (FormatAgo's bare "-" is for
    // tables and --json; in a sentence it read "created - ago".)
    //   thenMs — the instant (Unix ms); 0 or less = unknown.
    //   nowMs  — now (Unix ms).
    // Returns the words. Throws std::bad_alloc only.
    std::wstring AgoText(int64_t thenMs, int64_t nowMs)
    {
        if (thenMs <= 0)
        {
            return L"unknown";
        }
        const std::wstring ago = FormatAgo(thenMs, nowMs);
        return ago == L"just now" ? ago : ago + L" ago";
    }

    // ===== misc string helpers ==============================================================

    std::wstring Trunc(std::wstring_view s, size_t n)
    {
        // collapse newlines to a glyph for one-line table cells
        std::wstring out;
        out.reserve(std::min(s.size(), n));
        for (size_t i = 0; i < s.size() && out.size() < n; ++i)
        {
            const wchar_t c = s[i];
            out += (c == L'\n' || c == L'\r' || c == L'\t') ? L' ' : c;
        }
        if (s.size() > n)
        {
            out += L"…";
        }
        return out;
    }

    bool IEquals(std::wstring_view a, std::wstring_view b)
    {
        return a.size() == b.size() &&
               (a.empty() || // two empty texts are equal; CompareStringOrdinal refuses the null pointer an empty view may hold
                ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL);
    }

    // Whether `text` starts with `prefix`, in any case (a session id typed in capitals is the same id).
    //   text, prefix — the two texts; an empty prefix starts everything.
    // Returns the answer. Throws nothing.
    bool IStartsWith(std::wstring_view text, std::wstring_view prefix)
    {
        return text.size() >= prefix.size() && IEquals(text.substr(0, prefix.size()), prefix);
    }

    bool IContains(std::wstring_view hay, std::wstring_view needle)
    {
        if (needle.empty())
        {
            return true;
        }
        if (needle.size() > hay.size())
        {
            return false;
        }
        for (size_t i = 0; i + needle.size() <= hay.size(); ++i)
        {
            if (::CompareStringOrdinal(hay.data() + i, static_cast<int>(needle.size()), needle.data(), static_cast<int>(needle.size()), TRUE) == CSTR_EQUAL)
            {
                return true;
            }
        }
        return false;
    }

    // Slash-INSENSITIVE substring, for matching a DIRECTORY (the `sessions --dir` filter): '/' and
    // '\' are treated as the same separator so `--dir src/foo` finds a Windows `...\src\foo`
    // working dir and vice versa. A needle with no separator can't be affected by the folding, so
    // it defers to the plain IContains (which keeps the ordinal case-insensitive comparison).
    bool IContainsPath(std::wstring_view hay, std::wstring_view needle)
    {
        if (needle.find_first_of(L"/\\") == std::wstring_view::npos)
        {
            return IContains(hay, needle);
        }
        const auto toForward = [](std::wstring_view s) {
            std::wstring out{ s };
            for (wchar_t& c : out)
            {
                if (c == L'\\')
                {
                    c = L'/';
                }
            }
            return out;
        };
        const std::wstring h = toForward(hay);
        const std::wstring n = toForward(needle);
        return IContains(h, n);
    }

    std::wstring EnvVar(const wchar_t* name)
    {
        const DWORD need = ::GetEnvironmentVariableW(name, nullptr, 0);
        if (need <= 1)
        {
            return {};
        }
        std::wstring v(need, L'\0');
        const DWORD got = ::GetEnvironmentVariableW(name, v.data(), need);
        v.resize(got);
        return v;
    }

    // Is this process running with MSIX package identity? When packaged, the profile resolves
    // automatically from GetCurrentPackageFamilyName (the dev exe -> dev profile, release ->
    // release), so the build-time brand default must NOT override it.
    bool IsPackaged()
    {
        UINT32 len = 0;
        return ::GetCurrentPackageFamilyName(&len, nullptr) != APPMODEL_ERROR_NO_PACKAGE;
    }

    // Which Agentmaster this CLI ships with, for `--version`: "<name> <a.b.c.d>". Help and the version reach this CLI
    // instead of the app's message box (CliDispatch.h IsCliCallFor, CLI.md §2), and that box named the app's version, so
    // `agentmaster --version` must still say which build is installed. Packaged: the package's own name and version
    // ("AgentmasterDev 0.0.1.40"). Unpackaged: "Agentmaster" and the first line of the `.am-version` beside this exe, which
    // every portable zip and every per-user or all-users install ships. A build's bin folder has neither: no line.
    // ⚠ Win32 file reads only, never std::ifstream: `--version` returns before any state is read, and the first iostream
    // creates the codecvt facet whose teardown ends a Debug build of this CLI with 0xC0000409 (CLI.md §11).
    //   returns — the line, or "" when this CLI cannot tell its app's version.
    //   throws  — std::bad_alloc only.
    std::wstring AppVersionLine()
    {
        UINT32 bytes = 0;
        if (::GetCurrentPackageId(&bytes, nullptr) == ERROR_INSUFFICIENT_BUFFER && bytes >= sizeof(PACKAGE_ID))
        {
            std::vector<BYTE> buffer(bytes);
            if (::GetCurrentPackageId(&bytes, buffer.data()) == ERROR_SUCCESS)
            {
                // The PACKAGE_ID sits at the buffer's start; its name points into the same buffer, alive until return.
                const auto* id = reinterpret_cast<const PACKAGE_ID*>(buffer.data());
                const PACKAGE_VERSION& v = id->version;
                return std::wstring{ id->name ? id->name : L"Agentmaster" } + L" " + std::to_wstring(v.Major) + L"." +
                       std::to_wstring(v.Minor) + L"." + std::to_wstring(v.Build) + L"." + std::to_wstring(v.Revision);
            }
        }

        // Unpackaged: <this exe's folder>\.am-version. GetModuleFileNameW truncates silently, so grow until it fits.
        std::wstring path(MAX_PATH, L'\0');
        for (;;)
        {
            const DWORD length = ::GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
            if (length == 0)
            {
                return {};
            }
            if (length < path.size())
            {
                path.resize(length);
                break;
            }
            if (path.size() >= 32768)
            {
                return {};
            }
            path.resize(path.size() * 2);
        }
        path.resize(path.find_last_of(L"\\/") + 1); // npos + 1 == 0: no folder leaves just the leaf below
        path += L".am-version";

        const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            return {};
        }
        char text[64]{};
        DWORD got = 0;
        const BOOL read = ::ReadFile(file, text, sizeof(text) - 1, &got, nullptr);
        ::CloseHandle(file);
        if (!read)
        {
            return {};
        }
        // The version is the leading run of digits and dots ("0.8.1.0", then a line break or nothing); anything else
        // in the file (a BOM, a stray word) means it is not one this CLI can vouch for.
        std::wstring version;
        for (DWORD i = 0; i < got && ((text[i] >= '0' && text[i] <= '9') || text[i] == '.'); ++i)
        {
            version.push_back(static_cast<wchar_t>(text[i]));
        }
        return version.empty() ? std::wstring{} : L"Agentmaster " + version;
    }

    // The owning-instance GUID prefix of an AM_SESSION stamp ("<guid>" or "<guid>:<windowId>").
    std::wstring AmGuidPrefix(std::wstring_view am)
    {
        const auto colon = am.find(L':');
        return std::wstring{ colon == std::wstring_view::npos ? am : am.substr(0, colon) };
    }

    // Read up to maxBytes from the END of a file, decode UTF-8, and (if we started mid-file)
    // drop the partial leading line so ParseTranscriptDelta sees whole JSONL lines. Shares
    // read/write/delete so a live claude is never blocked.
    std::wstring ReadFileTail(const std::wstring& path, size_t maxBytes)
    {
        const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE)
        {
            return {};
        }
        LARGE_INTEGER sz{};
        if (!::GetFileSizeEx(h, &sz))
        {
            ::CloseHandle(h);
            return {};
        }
        const int64_t start = sz.QuadPart > static_cast<int64_t>(maxBytes) ? sz.QuadPart - static_cast<int64_t>(maxBytes) : 0;
        LARGE_INTEGER mv{};
        mv.QuadPart = start;
        ::SetFilePointerEx(h, mv, nullptr, FILE_BEGIN);
        std::string buf;
        buf.resize(static_cast<size_t>(sz.QuadPart - start));
        DWORD got = 0;
        const BOOL ok = ::ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr);
        ::CloseHandle(h);
        if (!ok)
        {
            return {};
        }
        buf.resize(got);
        size_t off = 0;
        if (start > 0)
        {
            const auto nl = buf.find('\n');
            if (nl != std::string::npos)
            {
                off = nl + 1;
            }
        }
        return FromUtf8(buf.data() + off, buf.size() - off);
    }

    // What one stat tells about a file.
    struct FileFacts
    {
        bool exists{ false }; // a file, not a folder, that this process may see
        int64_t size{ 0 }; // bytes
        int64_t birthMs{ 0 }; // when it was created (Unix ms)
        int64_t writtenMs{ 0 }; // when it was last written (Unix ms)
    };

    // Stats a file.
    //   path — the file; "" is no file.
    // Returns its facts, all zero when it is not there. Throws nothing.
    FileFacts StatFile(const std::wstring& path)
    {
        FileFacts out;
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (path.empty() || !::GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) || (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        {
            return out;
        }
        out.exists = true;
        out.size = (static_cast<int64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        out.birthMs = UnixMsOf(data.ftCreationTime);
        out.writtenMs = UnixMsOf(data.ftLastWriteTime);
        return out;
    }

    // Hands a file's lines to `take`, the LAST one first, until it wants no more. The file is read in blocks from its end, so
    // finding something near the end of a 700 MB transcript costs that part of it alone.
    //   path — the file, shared for reading, writing and deleting: a live claude appends to it meanwhile.
    //   take — gets one line without its line break, valid only during the call; returns whether to go on.
    // A file that cannot be read, or not further, ends the walk: what was handed over stays valid. Throws std::bad_alloc, and
    // whatever `take` throws (the handle is then left to the end of the process, which is where an exception ends here).
    template<typename Take>
    void WalkLinesFromEnd(const std::wstring& path, Take&& take)
    {
        constexpr int64_t kBlockBytes = 4 * 1024 * 1024;
        const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
        {
            return;
        }
        LARGE_INTEGER size{};
        int64_t position = ::GetFileSizeEx(file, &size) ? size.QuadPart : 0; // everything from here on was read
        std::string rest; // the end of the line that starts before `position`: it was cut by the block's start
        bool more = true;
        while (more && position > 0)
        {
            const int64_t count = std::min<int64_t>(kBlockBytes, position);
            position -= count;
            LARGE_INTEGER from{};
            from.QuadPart = position;
            std::string block(static_cast<size_t>(count), '\0');
            DWORD got = 0;
            if (!::SetFilePointerEx(file, from, nullptr, FILE_BEGIN) ||
                !::ReadFile(file, block.data(), static_cast<DWORD>(count), &got, nullptr) || got != static_cast<DWORD>(count))
            {
                break;
            }
            block += rest;
            size_t end = block.size(); // one past the current line's last byte
            while (more && end > 0)
            {
                const size_t lineBreak = block.rfind('\n', end - 1);
                if (lineBreak == std::string::npos || lineBreak >= end)
                {
                    break; // the line starts before this block
                }
                more = take(std::string_view{ block }.substr(lineBreak + 1, end - lineBreak - 1));
                end = lineBreak;
            }
            if (more && position == 0)
            {
                more = take(std::string_view{ block }.substr(0, end)); // the file's first line has no break before it
            }
            block.resize(end);
            rest = std::move(block);
        }
        ::CloseHandle(file);
    }

    // When a conversation began and when something last happened in it (Unix ms; 0 = unknown).
    struct ConversationTimes
    {
        int64_t createdMs{ 0 };
        int64_t lastActivityMs{ 0 };
    };

    // Reads them from ITS transcript, wherever that lies. The readers that take a working folder (TranscriptTimes,
    // ReadTranscriptLastActivityTail) look in that folder's project alone and answer 0 for a conversation that was resumed from,
    // or moved to, another one. The last activity is a line's own time, not the file's: a resume writes the file without
    // anything happening in it. A subagent's own files count, since the conversation's stays quiet while one works.
    //   transcriptPath — the .jsonl; "" = none.
    // Returns the times. Throws std::bad_alloc only.
    ConversationTimes ReadConversationTimes(const std::wstring& transcriptPath)
    {
        const FileFacts file = StatFile(transcriptPath);
        if (!file.exists)
        {
            return {};
        }
        const TranscriptQuickFacts facts = ReadTranscriptQuickFacts(transcriptPath, file.birthMs);
        ConversationTimes times;
        times.createdMs = facts.createdMs ? facts.createdMs : file.birthMs;
        times.lastActivityMs = std::max<int64_t>(facts.lastActivityMs ? facts.lastActivityMs : file.writtenMs, SubagentActivityUnixMs(transcriptPath));
        return times;
    }

    // ===== the fleet snapshot ===============================================================

    struct LiveClaude
    {
        uint32_t pid{};
        uint32_t ppid{};
        ClaudeProcessFacts facts;
        std::wstring sessionId; // resolved (EMPTY => never-prompted / starting)
        int64_t createdMs{};
        int64_t lastActivityMs{};
        std::wstring presence; // claude's own heartbeat status (busy/idle/waiting/shell)
    };

    // Where a session's tab is, from the windows' records (≤ 750 ms behind the app; the last run's while no app runs).
    struct TabPlacement
    {
        int windowIdx{ -1 };
        int tabIdx{ -1 };
        bool selected{ false };
        bool windowOpen{ false }; // the window is open (WindowIsOpen): only then is this a tab the user can go to
        std::wstring color;
    };

    // Everything the verbs answer from, read once (GatherFleet): the parts belong to one moment, so an answer agrees with itself.
    struct Fleet
    {
        int64_t nowMs{}; // that moment (Unix ms)
        std::vector<SessionInfo> sessions; // managed (the fleet store: sessions.db)
        std::vector<WindowRecord> windows; // windows/*.json: every SAVED window, the closed ones too (WindowIsOpen)
        std::unordered_set<std::wstring> openWindows; // the ids of the windows open now; while no app runs, those open at its last exit
        bool appRuns{ false }; // an Agentmaster runs this profile now (AppRunsProfile), so its saved states are current
        std::vector<SessionPresenceRow> presence;
        std::vector<LiveClaude> live; // process survey
        std::unordered_map<std::wstring, size_t> sessionById; // id -> index into sessions
        std::unordered_map<std::wstring, size_t> liveById; // id -> index into live
        std::unordered_map<std::wstring, TabPlacement> placeById; // id -> window/tab placement
        bool transcriptsListed{ false }; // `transcripts` was filled: a verb about the whole fleet asked for it
        std::unordered_map<std::wstring, TranscriptRef> transcripts; // id -> its transcript (every one on this computer)
    };

    // Whether a saved window is open, by open-windows.json, which the app rewrites at every open and close.
    //   f, w — the fleet and one of its windows.
    // Returns the answer. Throws nothing.
    bool WindowIsOpen(const Fleet& f, const WindowRecord& w)
    {
        return f.openWindows.count(w.windowId) > 0;
    }

    // Whether a session has a tab in an open window. With no claude running it, such a session is DORMANT, not closed: its claude
    // starts when the tab is shown.
    //   f, id — the fleet and the session.
    // Returns the answer. Throws nothing.
    bool HasOpenTab(const Fleet& f, const std::wstring& id)
    {
        const auto it = f.placeById.find(id);
        return it != f.placeById.end() && it->second.windowOpen;
    }

    // Whether an Agentmaster runs this profile right now: it holds the profile's instance mutex for as long as it lives
    // (ProfileBootstrap.h). Opened, never created: a CLI that created it would keep the app from starting.
    //   profileDir — the profile folder.
    // Returns true also for an instance with administrator rights, whose mutex this process may not open. Throws
    // std::bad_alloc only.
    bool AppRunsProfile(const std::wstring& profileDir)
    {
        const auto names = Profiles::detail::ProfileMutexNamesFor(profileDir);
        for (const auto& name : { names.global, names.local })
        {
            if (const HANDLE mutex = ::OpenMutexW(SYNCHRONIZE, FALSE, name.c_str()))
            {
                ::CloseHandle(mutex);
                return true;
            }
            if (::GetLastError() == ERROR_ACCESS_DENIED)
            {
                return true;
            }
        }
        return false;
    }

    // Why a profile shows no saved session (SavedSessionsProblem).
    struct StoreProblem
    {
        std::wstring text; // one sentence for stderr; "" = none: the store is there, readable and really empty
        bool unread{ false }; // sessions may well be saved there: whatever is printed without them is not the truth
    };

    // Finds out why. An empty answer looked the same for a profile the app never ran with, a mistyped folder and a store that
    // could not be read.
    //   profileDir — the profile folder, whose store loaded as empty (LoadSessions).
    // Returns the problem. Throws std::bad_alloc only.
    StoreProblem SavedSessionsProblem(const std::wstring& profileDir)
    {
        const std::wstring store = profileDir + L"\\" + kFleetDbFile;
        const std::wstring jsonFile = profileDir + L"\\" + kFleetJsonFile;
        if (StatFile(store).exists)
        {
            std::wstring problem;
            std::vector<SessionInfo> sessions;
            const auto db = FleetDb::Open(store, FleetDbAccess::ReadOnly, /*create*/ false, problem);
            if (db && db->LoadAll(sessions, problem))
            {
                return {};
            }
            return { L"the saved sessions could not be read from " + store + L": " + problem, true };
        }
        if (StatFile(jsonFile).exists)
        {
            if (ReadStateFileUtf8(jsonFile).status == StateFileStatus::Read)
            {
                return {};
            }
            return { L"the saved sessions could not be read from " + jsonFile, true };
        }
        return { L"no saved sessions in " + profileDir + L": Agentmaster has not run with this profile (another install: --instance dev|release; another folder: --profile <dir>)", false };
    }

    // Bind a live claude to its CURRENT conversation id, MOST authoritative first:
    //   1. claude's OWN presence self-report (sessions/<pid>.json), matched by PID — immune to the
    //      cwd-density ambiguity that mis-binds when several claudes share one working dir (Rule #14);
    //   2. an explicit --session-id on the command line (known before the transcript exists);
    //   3. --resume <guid>;
    //   4. the cwd→transcript resolution by creation-time identity (the fragile fallback).
    // Empty => never-prompted / not yet resolvable.
    std::wstring ResolveLiveId(const ClaudeProcessFacts& fx, std::wstring_view presenceId)
    {
        if (!presenceId.empty() && IsSessionIdStem(presenceId))
        {
            return std::wstring{ presenceId };
        }
        if (!fx.sessionIdArg.empty() && IsSessionIdStem(fx.sessionIdArg))
        {
            return fx.sessionIdArg;
        }
        if (!fx.resumeTarget.empty() && IsSessionIdStem(fx.resumeTarget))
        {
            return fx.resumeTarget;
        }
        return ResolveSessionId(fx.cwd, fx.startUnixMs);
    }

    // The live-claude census: every claude.exe that is a user's session (not a subagent, not the Claude desktop app, not a
    // harness child), bound to its CURRENT conversation (ResolveLiveId) with its heartbeat status and its conversation's
    // timing. GatherFleet's survey, and `show --wait`'s fallback when a session's claude has no heartbeat row of its own
    // (WatchSession). COST: one Toolhelp snapshot plus a PEB read of every claude (tens of ms with ~80 claudes) — never in a
    // tight loop.
    //   presence — the heartbeat rows (ReadSessionPresence), read by the caller so GatherFleet keeps them in the Fleet.
    // Returns the claudes in snapshot order. Throws std::bad_alloc only (every OS read degrades to "unknown").
    std::vector<LiveClaude> SurveyLiveClaudes(const std::vector<SessionPresenceRow>& presence)
    {
        std::vector<LiveClaude> live;
        std::unordered_map<uint32_t, const SessionPresenceRow*> presByPid;
        for (const auto& p : presence)
        {
            presByPid[p.pid] = &p; // `presence` is the caller's, stable for this call (not reallocated here)
        }

        const auto snap = SnapshotProcesses();
        // Set of claude pids, so we can drop Task-tool SUBAGENTS (a claude.exe whose PARENT is also
        // claude.exe): those are ephemeral helpers, not user sessions — a real session's parent is a
        // shell/ConPTY, never claude. Without this they'd inflate the census and a subagent could
        // resolve onto its parent's transcript and falsely mark a session live.
        std::unordered_set<uint32_t> claudePids;
        for (const auto& e : snap)
        {
            if (ImageNameEq(e.image, L"claude.exe"))
            {
                claudePids.insert(e.pid);
            }
        }
        for (const auto& e : snap)
        {
            if (!ImageNameEq(e.image, L"claude.exe"))
            {
                continue;
            }
            if (claudePids.count(e.ppid) > 0)
            {
                continue; // subagent (parent is claude)
            }
            LiveClaude lc;
            lc.pid = e.pid;
            lc.ppid = e.ppid;
            lc.facts = ReadClaudeFacts(e.pid);
            lc.facts.pid = e.pid;
            lc.facts.parentPid = e.ppid;
            if (IsClaudeDesktopGuiApp(lc.facts))
            {
                continue; // the Claude DESKTOP app (Electron GUI, cwd C:\WINDOWS\system32), not a CLI session
            }
            if (!lc.facts.harnessName.empty())
            {
                continue; // a harness child (the Sessions AI search's hidden claude): not a session, like the app's own census
            }
            const SessionPresenceRow* pres = nullptr;
            // Agentmaster: the row must be THIS process's heartbeat, not a leftover `<pid>.json` of a
            // dead claude whose pid this one reused (PresenceRowMatchesProcess — the exact procStart
            // identity, else the startedAt window) — the same guard the Fleet Observer applies before
            // publishing, so the CLI can never bind a live claude to a dead conversation's id/status.
            if (const auto it = presByPid.find(e.pid); it != presByPid.end() && PresenceRowMatchesProcess(*it->second, lc.facts.startUnixMs))
            {
                pres = it->second;
                lc.presence = pres->status;
            }
            lc.sessionId = ResolveLiveId(lc.facts, pres ? pres->sessionId : std::wstring_view{});
            if (!lc.sessionId.empty())
            {
                int64_t mtimeLast = 0;
                TranscriptTimes(lc.facts.cwd, lc.sessionId, lc.createdMs, mtimeLast); // ctime=created
                // last-activity is LINE-DERIVED, not the file mtime: `claude --resume` + /model /
                // permission-mode / shell-cwd changes append untimestamped state lines that bump the
                // mtime without being activity (see ReadTranscriptLastActivityTail). mtime is only the
                // degenerate fallback when no timestamped conversation line is found.
                lc.lastActivityMs = ReadTranscriptLastActivityTail(lc.facts.cwd, lc.sessionId);
                if (!lc.lastActivityMs)
                {
                    lc.lastActivityMs = mtimeLast;
                }
                if (!lc.createdMs || !lc.lastActivityMs)
                {
                    // Not in the project of the folder claude runs in: resumed from another folder, or never prompted (no file).
                    const ConversationTimes times = ReadConversationTimes(ResolveClaudeTranscriptPath(lc.sessionId));
                    lc.createdMs = lc.createdMs ? lc.createdMs : times.createdMs;
                    lc.lastActivityMs = lc.lastActivityMs ? lc.lastActivityMs : times.lastActivityMs;
                }
            }
            live.push_back(std::move(lc));
        }
        return live;
    }

    // Reads everything the verbs answer from: the profile's saved sessions and windows, which of those are open, claude's
    // heartbeats and the process survey.
    //   everyTranscript — also list every transcript on this computer (~0.2 s for 3,000). For the verbs about the whole fleet: looked
    //                     up one by one, each session costs a probe of every project folder, and `sessions --archived` took 23 s.
    // Returns the snapshot; what cannot be read is empty in it. Throws std::bad_alloc only.
    Fleet GatherFleet(bool everyTranscript = false)
    {
        Fleet f;
        f.nowMs = NowUnixMs();
        f.sessions = LoadSessions();
        f.windows = LoadWindowRecords();
        for (auto& id : LoadOpenWindows())
        {
            f.openWindows.insert(std::move(id));
        }
        f.appRuns = AppRunsProfile(AgentmasterStateDir());
        f.presence = ReadSessionPresence();
        if (everyTranscript)
        {
            f.transcriptsListed = true;
            for (auto& transcript : EnumerateTranscripts(0))
            {
                std::wstring id = transcript.sessionId;
                f.transcripts.try_emplace(std::move(id), std::move(transcript)); // newest first: of two files of one id, the newer one stays
            }
        }

        for (size_t i = 0; i < f.sessions.size(); ++i)
        {
            f.sessionById[f.sessions[i].id] = i;
        }

        f.live = SurveyLiveClaudes(f.presence);
        for (size_t i = 0; i < f.live.size(); ++i)
        {
            if (!f.live[i].sessionId.empty())
            {
                f.liveById[f.live[i].sessionId] = i;
            }
        }

        for (int wi = 0; wi < static_cast<int>(f.windows.size()); ++wi)
        {
            const auto& w = f.windows[wi];
            for (int ti = 0; ti < static_cast<int>(w.tabs.size()); ++ti)
            {
                const auto& t = w.tabs[ti];
                if (t.kind != TabKind::Other && !t.sessionId.empty()) // a Claude or a Codex tab
                {
                    TabPlacement p;
                    p.windowIdx = wi;
                    p.tabIdx = ti;
                    p.color = t.tabColor;
                    p.selected = IEquals(w.selectedSessionId, t.sessionId);
                    p.windowOpen = WindowIsOpen(f, w);
                    // A session can stand in a closed window's record too (it was resumed elsewhere since): the open window is
                    // where it is.
                    const auto [placed, added] = f.placeById.try_emplace(t.sessionId, p);
                    if (!added && (p.windowOpen || !placed->second.windowOpen))
                    {
                        placed->second = p;
                    }
                }
            }
        }
        return f;
    }

    // ===== derived state (offline) ==========================================================

    // HOOKS.md "Question tools": install the profile's question tools (the cog's QUESTION TOOLS box, AppSettings::
    // questionTools) as this process's list, so a session waiting in a listed tool (an MCP question such as
    // AskUserHtmlQuestion) derives NeedsApproval exactly as the app's scanner reads it, never Running. Must run AFTER the
    // profile targeting (LoadAppSettings reads the resolved profile's settings.json, and ResolveProfileDir caches once)
    // and BEFORE any transcript is parsed (ParseTranscriptDelta judges tool names under the installed list).
    // Read-only: the settings file is read, never written. A missing or unreadable file loads the defaults, so the
    // shipped default list applies. Throws std::bad_alloc only.
    void ApplyProfileQuestionTools()
    {
        SetQuestionToolPatterns(ParseQuestionToolPatterns(LoadAppSettings().questionTools));
    }

    // What a session does, as this program reads it from claude's heartbeat and the end of the transcript (DeriveState).
    struct DerivedState
    {
        std::wstring state; // Running / WaitingForInput / NeedsApproval / Idle / Error / Archived (no claude runs it)
        std::wstring presence; // raw heartbeat
        bool turnInFlight{ false }; // a turn is open NOW: claude works, or waits inside it for the user's answer
        bool turnCutOff{ false }; // the last turn never ended and nothing works on it: its claude was closed, or died, in the middle
        bool backgroundWork{ false }; // Running only because of a shell command left in the background: the turn itself has ended
        bool questionIsDead{ false }; // the transcript ends on a question nobody waits with any more (see DeriveState)
        std::wstring recap; // Claude Code's idle "away_summary" recap (the >5-min "what we did / next")
        std::wstring model; // the model of the newest reply; "" when the tail holds none
        std::wstring errorText; // the API error the last turn died on, in Claude Code's words; "" when it did not
        int errorStatus{ 0 }; // that error's HTTP status; 0 when it has none (a lost connection)
        std::wstring lastStopReason;
        std::wstring pendingTool; // an unanswered interactive tool (AskUserQuestion, or a listed question tool — ApplyProfileQuestionTools) => NeedsApproval
        std::vector<std::wstring> lastTurnTools;
    };

    // Derives a session's state: claude's own heartbeat first (it knows whether claude works, rests or waits), then the end of
    // the transcript for what the heartbeat does not say (an API error, which question, whether the last turn ended).
    //   transcriptPath — the .jsonl; "" = none yet (never prompted).
    //   presence       — the heartbeat's status ("" = claude writes none, or no claude runs).
    //   alive          — a claude runs the conversation.
    //   claudeStartMs  — when that claude started (Unix ms; 0 = unknown): a question asked before it belongs to a claude that is
    //                    gone. After a restart the transcript still ends on it, and nothing is written when it is dropped.
    // Returns the state and what it was read from. Throws std::bad_alloc only.
    DerivedState DeriveState(const std::wstring& transcriptPath, std::wstring_view presence, bool alive, int64_t claudeStartMs)
    {
        DerivedState d;
        d.presence = presence;

        // The newest turn events. One last line longer than the tail (a tool's answer, a pasted picture) hides them all; without
        // the growth such a session read "a turn is running" from nothing.
        const int64_t size = StatFile(transcriptPath).size;
        TranscriptParse parsed;
        for (size_t window = kTailBytes; size > 0; window *= kTailGrowth)
        {
            parsed = ParseTranscriptDelta(ReadFileTail(transcriptPath, window));
            const bool holdsTurn = std::any_of(parsed.events.begin(), parsed.events.end(), [](const TranscriptEvent& ev) {
                return ev.kind == TranscriptEvent::Kind::Assistant || ev.kind == TranscriptEvent::Kind::UserPrompt || ev.kind == TranscriptEvent::Kind::ToolResult;
            });
            if (holdsTurn || static_cast<int64_t>(window) >= size || window >= kLargestTailBytes)
            {
                break;
            }
        }
        d.recap = parsed.recap; // Claude Code's idle recap (away_summary), normalized; "" if none in the tail

        std::wstring lastStop;
        std::wstring question; // the interactive tool whose call has no answer after it
        int64_t questionMs = 0;
        bool turnSeen = false;
        bool interrupted = false;
        bool failed = false; // the last turn event is an API error
        for (const auto& ev : parsed.events)
        {
            if (ev.kind == TranscriptEvent::Kind::Assistant)
            {
                if (ev.resumePlaceholder)
                {
                    continue; // Claude Code's own "No response requested." at a resume: no reply, and it ends no turn (HOOKS.md)
                }
                turnSeen = true;
                lastStop = ev.stopReason;
                failed = ev.apiError;
                d.errorText = failed ? ev.text : std::wstring{};
                d.errorStatus = failed ? ev.apiErrorStatus : 0;
                if (!failed && !ev.model.empty() && ev.model != L"<synthetic>")
                {
                    d.model = ev.model;
                }
                if (!ev.toolName.empty())
                {
                    question = ev.toolName;
                    questionMs = ev.lineTsMs;
                    d.lastTurnTools.push_back(ev.toolName);
                }
            }
            else if (ev.kind == TranscriptEvent::Kind::UserPrompt)
            {
                turnSeen = true;
                question.clear(); // answered, dismissed or left behind: a new prompt and an Esc both end it
                failed = false;
                d.errorText.clear();
                d.errorStatus = 0;
                interrupted = IsUserInterruptMarker(ev.text);
                if (!interrupted)
                {
                    // a fresh human turn starts: clear the prior turn's tail facts
                    lastStop.clear();
                    d.lastTurnTools.clear();
                }
            }
            else if (ev.kind == TranscriptEvent::Kind::ToolResult)
            {
                // a tool completed, the question among them: its answer is one too
                turnSeen = true;
                question.clear();
            }
        }

        d.lastStopReason = lastStop;
        const bool unfinished = turnSeen && !failed && !interrupted && !IsTerminalStopReason(lastStop);
        if (!alive)
        {
            d.state = L"Archived";
            d.turnCutOff = unfinished; // nothing is "in flight", and nobody is "blocked on the user", without a claude
            return d;
        }

        // Does somebody wait for the answer? Not when claude says it rests (an open question keeps the heartbeat on "waiting", a
        // listed question tool on "busy"), and not when another claude asked it.
        const bool awaitsUser = PresenceIsAwaitingUser(presence);
        const bool rests = PresenceIsAtRest(presence) || presence == L"shell";
        d.questionIsDead = !question.empty() && !awaitsUser &&
                           (rests || (questionMs > 0 && claudeStartMs > 0 && questionMs < claudeStartMs));
        const bool asking = !question.empty() && !d.questionIsDead;
        if (asking)
        {
            d.pendingTool = question;
        }

        if (PresenceIsBusy(presence))
        {
            // HOOKS.md "Question tools": a listed question tool (an MCP tool such as AskUserHtmlQuestion) keeps claude's
            // heartbeat on "busy" for the whole question, so "busy" over a pending call of one is that call waiting for
            // the user — NeedsApproval, as the app's recon-block reads it. Not for AskUserQuestion: its live heartbeat
            // reads "waiting" (below), and its call line is written only once answered, so a pending one under "busy"
            // is a stale line and the session is Running, as before.
            d.state = asking && question != kBuiltInQuestionTool ? L"NeedsApproval" : L"Running";
            d.turnInFlight = true;
        }
        else if (awaitsUser)
        {
            // Claude's own "I am blocked on the user": a question, whose line may not be in the transcript for minutes, or a
            // permission, which never is. The app reads it so too (recon-block's third belt).
            d.state = L"NeedsApproval";
            d.turnInFlight = true;
        }
        else if (failed)
        {
            d.state = L"Error"; // the heartbeat says "idle", as after any turn
        }
        else if (rests)
        {
            // "shell": the turn ended, and a shell command it started in the background still runs. The app keeps such a
            // session in Running, since claude goes on by itself when the command ends.
            d.backgroundWork = !PresenceIsAtRest(presence);
            d.state = d.backgroundWork ? L"Running" : L"Idle";
        }
        else
        {
            // no heartbeat of its own (still starting, or a claude that writes none) — derive purely from the transcript tail.
            // A tail that ends on another claude's question is that claude's turn, not this one's.
            const bool working = unfinished && !d.questionIsDead;
            d.state = asking ? L"NeedsApproval" : working ? L"Running" : L"WaitingForInput";
            d.turnInFlight = working; // an open question is part of an unfinished turn
        }
        d.turnCutOff = unfinished && !d.turnInFlight;
        return d;
    }

    // One message of a conversation, as `show` lists it: what the user typed, or a text Claude wrote.
    struct ShownMessage
    {
        bool fromUser{ false };
        std::wstring text;
        std::wstring stop; // Claude's only: the stop reason of its line
        std::wstring question; // Claude's only: the question tool it called on the same line
    };

    // The end of a conversation (ReadLastMessages).
    struct LastMessages
    {
        std::vector<ShownMessage> messages; // the newest ones, as many as were asked for, oldest first
        std::wstring userPrompt; // the last thing the user typed, however long ago
        std::wstring reply; // the last text Claude wrote, an API error's excepted
    };

    // Reads the newest messages from the transcript's end, as far back as it takes. A fixed tail was no answer: a turn of tool
    // calls fills megabytes, so in 37 of 46 open sessions (2026-12-25) the user's last message lay before `show`'s 512 KB, in one
    // of them 89 MB before the end, and "you asked" was missing.
    //   transcriptPath — the .jsonl ("" = none).
    //   wanted         — how many messages to list; the last prompt and the last reply are found either way.
    // Returns what was found. Throws std::bad_alloc only.
    // A message counts by the rule of the app's own summary (SummaryPromptOfLine): one typed while claude worked counts, though
    // Claude Code writes it as an attachment, and a tool's answer, a notice and an injected reminder do not.
    LastMessages ReadLastMessages(const std::wstring& transcriptPath, size_t wanted)
    {
        LastMessages out;
        const auto holds = [](std::string_view text, std::string_view what) { return text.find(what) != std::string_view::npos; };
        WalkLinesFromEnd(transcriptPath, [&](std::string_view line) {
            // Cheap byte tests before a line is parsed (none missed a message in 24,000 lines of 60 real transcripts). A tool's
            // answer, half of a transcript's bytes, is told by the first of its bytes and never searched. The quotes make them
            // safe: the same text INSIDE a message is written with escaped ones.
            constexpr size_t kHeadBytes = 1024;
            if (holds(line.substr(0, kHeadBytes), "\"type\":\"tool_result\""))
            {
                return true;
            }
            const bool reply = holds(line, "\"type\":\"assistant\"") && holds(line, "\"type\":\"text\"");
            const bool typed = !reply && (holds(line, "\"type\":\"user\"") || holds(line, "\"queued_command\""));
            if (reply)
            {
                const auto parsed = ParseTranscriptDelta(FromUtf8(line.data(), line.size()) + L"\n"); // it reads whole lines only
                for (const auto& ev : parsed.events)
                {
                    if (ev.kind != TranscriptEvent::Kind::Assistant || ev.text.empty() || ev.resumePlaceholder)
                    {
                        continue;
                    }
                    if (out.reply.empty() && !ev.apiError)
                    {
                        out.reply = ev.text;
                    }
                    if (out.messages.size() < wanted)
                    {
                        out.messages.push_back({ false, ev.text, ev.stopReason, ev.toolName });
                    }
                }
            }
            else if (typed)
            {
                const auto entry = json::Parse(FromUtf8(line.data(), line.size()));
                if (entry && !entry->BoolAt(L"isSidechain"))
                {
                    const std::wstring text = UnwrapPastedContent(SummaryPromptOfLine(*entry));
                    if (!text.empty())
                    {
                        if (out.userPrompt.empty())
                        {
                            out.userPrompt = text;
                        }
                        if (out.messages.size() < wanted)
                        {
                            out.messages.push_back({ true, text, {}, {} });
                        }
                    }
                }
            }
            return out.messages.size() < wanted || out.userPrompt.empty() || out.reply.empty();
        });
        std::reverse(out.messages.begin(), out.messages.end());
        return out;
    }

    // The files the session's tools touched, the newest first: what it works on NOW. TranscriptStats::pathsAccessed is in the
    // order of the FIRST touch and stops at 512, so its head, which `show` printed before 2026-12-25, was what a long session
    // had read on its first day.
    //   transcriptPath — the .jsonl.
    //   stats          — the whole transcript's fold, for a session whose tail names fewer files than wanted.
    //   wanted         — how many paths to return at most.
    // Returns the paths, each once. Throws std::bad_alloc only.
    std::vector<std::wstring> RecentlyTouchedFiles(const std::wstring& transcriptPath, const TranscriptStats& stats, size_t wanted)
    {
        constexpr int64_t kWindowBytes = 8 * 1024 * 1024;
        std::vector<std::wstring> touched = stats.pathsAccessed; // oldest first, the tail's after them
        const int64_t start = std::max<int64_t>(0, StatFile(transcriptPath).size - kWindowBytes);
        ScanTranscript(transcriptPath, start, 0, 0, [&touched](const TranscriptLineFacts& line) {
            touched.insert(touched.end(), line.toolPaths.begin(), line.toolPaths.end());
        });
        std::vector<std::wstring> out;
        std::unordered_set<std::wstring> taken;
        for (auto it = touched.rbegin(); it != touched.rend() && out.size() < wanted; ++it)
        {
            if (taken.insert(NormDirKey(*it)).second)
            {
                out.push_back(*it);
            }
        }
        return out;
    }

    // The idle recap at the very end of a transcript, for the listings that read nothing else of a closed session. Searched as
    // text first: parsing the tail of thousands of transcripts was most of the 23 s `sessions --archived` took.
    //   transcriptPath — the .jsonl ("" = none).
    // Returns the recap, or "" when the last 64 KB hold none. Throws std::bad_alloc only.
    std::wstring RecapAtEnd(const std::wstring& transcriptPath)
    {
        constexpr size_t kRecapTailBytes = 65536;
        const std::wstring tail = transcriptPath.empty() ? std::wstring{} : ReadFileTail(transcriptPath, kRecapTailBytes);
        return tail.find(L"\"away_summary\"") == std::wstring::npos ? std::wstring{} : RecapFromTranscriptChunk(tail);
    }

    // The transcript of a session: from the snapshot's list when the verb had it made (GatherFleet), else looked for in every
    // project folder, whichever folder the session runs in now.
    //   f, id — the fleet and the session.
    // Returns the .jsonl's path, or "" when the conversation has none (never prompted). Throws std::bad_alloc only.
    std::wstring TranscriptPathFor(const Fleet& f, const std::wstring& id)
    {
        if (!f.transcriptsListed)
        {
            return ResolveClaudeTranscriptPath(id);
        }
        const auto it = f.transcripts.find(id);
        return it == f.transcripts.end() ? std::wstring{} : it->second.path;
    }

    // ===== JSON builders ====================================================================

    json::Value JTiming(int64_t createdMs, int64_t lastMs, int64_t nowMs)
    {
        auto v = json::Value::MkObj();
        v.Set(L"createdUnixMs", json::Value::MkNum(static_cast<double>(createdMs)));
        v.Set(L"lastActivityUnixMs", json::Value::MkNum(static_cast<double>(lastMs)));
        v.Set(L"createdAgo", json::Value::MkStr(FormatAgo(createdMs, nowMs)));
        v.Set(L"lastActivityAgo", json::Value::MkStr(FormatAgo(lastMs, nowMs)));
        return v;
    }

    json::Value JQueue(const std::vector<QueuedPrompt>& q)
    {
        auto arr = json::Value::MkArr();
        for (const auto& p : q)
        {
            auto o = json::Value::MkObj();
            o.Set(L"id", json::Value::MkStr(p.id));
            o.Set(L"label", json::Value::MkStr(p.label));
            o.Set(L"text", json::Value::MkStr(p.text));
            o.Set(L"status", json::Value::MkStr(ToString(p.status)));
            o.Set(L"origin", json::Value::MkStr(ToString(p.origin)));
            o.Set(L"gate", json::Value::MkStr(ToString(p.gate)));
            if (p.sentAtUnixMs)
            {
                o.Set(L"sentAtUnixMs", json::Value::MkNum(static_cast<double>(p.sentAtUnixMs)));
            }
            arr.Push(std::move(o));
        }
        return arr;
    }

    json::Value JAutorunner(const AutorunnerState& a)
    {
        auto o = json::Value::MkObj();
        o.Set(L"mode", json::Value::MkStr(ToString(a.mode)));
        o.Set(L"maxAutoSends", json::Value::MkNum(a.maxAutoSends));
        o.Set(L"autoSendsThisRun", json::Value::MkNum(a.autoSendsThisRun));
        o.Set(L"stopOnError", json::Value::MkBool(a.stopOnError));
        o.Set(L"pauseOnHumanInput", json::Value::MkBool(a.pauseOnHumanInput));
        return o;
    }

    // Where a session's tab is, or was: `windowOpen` tells the two apart.
    //   f, id — the fleet and the session.
    // Returns the object; a JSON null for a session no window's record names. Throws std::bad_alloc only.
    json::Value JPlacement(const Fleet& f, const std::wstring& id)
    {
        const auto it = f.placeById.find(id);
        if (it == f.placeById.end())
        {
            return json::Value{};
        }
        const auto& p = it->second;
        auto o = json::Value::MkObj();
        if (p.windowIdx >= 0 && p.windowIdx < static_cast<int>(f.windows.size()))
        {
            o.Set(L"windowId", json::Value::MkStr(f.windows[p.windowIdx].windowId));
        }
        o.Set(L"windowIndex", json::Value::MkNum(p.windowIdx));
        o.Set(L"windowOpen", json::Value::MkBool(p.windowOpen)); // false: the place it had in a window that is closed now
        o.Set(L"tabIndex", json::Value::MkNum(p.tabIdx));
        o.Set(L"selected", json::Value::MkBool(p.selected));
        if (!p.color.empty())
        {
            o.Set(L"color", json::Value::MkStr(p.color));
        }
        return o;
    }

    // How a session, a claude and a tab hang together, in one word.
    //   f     — the fleet.
    //   s     — the session.
    //   alive — a claude runs it.
    // Returns "linked" (the claude of its tab runs it), "external" (another claude does: one the user typed by hand, or one in
    // none of this app's tabs, as when two installs both know the conversation), "dormant" (it has a tab in an open window, and
    // its claude starts when the tab is shown) or "archived" (closed). A Codex tab reads "linked" while the app runs: this
    // program does not look at codex processes. Throws std::bad_alloc only.
    std::wstring LinkState(const Fleet& f, const SessionInfo& s, bool alive)
    {
        if (alive)
        {
            // While no app runs, nobody can say whose tab a claude is in: the windows' records are the last run's.
            return s.external || (f.appRuns && !HasOpenTab(f, s.id)) ? L"external" : L"linked";
        }
        if (!HasOpenTab(f, s.id))
        {
            return L"archived";
        }
        return s.kind == AgentKind::Codex && f.appRuns ? L"linked" : L"dormant";
    }

    // When something last happened in a session, as Agentmaster saved it: the newer of its last turn's start and end, else its
    // last hook. For a session whose transcript is not read (a listing) or not there.
    //   s — the saved session.
    // Returns the instant (Unix ms), 0 when nothing was saved. Throws nothing.
    int64_t SavedActivityMs(const SessionInfo& s)
    {
        const int64_t turn = std::max(s.turnStartUnixMs, s.turnEndUnixMs);
        return turn ? turn : s.lastActivityUnixMs;
    }

    // A queue's prompts by status: `total` is all of them, so no prompt goes missing in the counts (a failed one did).
    //   queue — the session's prompts.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JQueueCounts(const std::vector<QueuedPrompt>& queue)
    {
        int pending = 0, sent = 0, held = 0, failed = 0, skipped = 0;
        for (const auto& prompt : queue)
        {
            switch (prompt.status)
            {
            case PromptStatus::Pending:
                ++pending;
                break;
            case PromptStatus::Sent:
                ++sent;
                break;
            case PromptStatus::Held:
                ++held;
                break;
            case PromptStatus::Failed:
                ++failed;
                break;
            case PromptStatus::Skipped:
                ++skipped;
                break;
            }
        }
        auto o = json::Value::MkObj();
        o.Set(L"total", json::Value::MkNum(static_cast<double>(queue.size())));
        o.Set(L"pending", json::Value::MkNum(pending));
        o.Set(L"sent", json::Value::MkNum(sent));
        o.Set(L"held", json::Value::MkNum(held));
        o.Set(L"failed", json::Value::MkNum(failed));
        o.Set(L"skipped", json::Value::MkNum(skipped));
        return o;
    }

    // One session. Compact for `sessions` and `list`; `full` adds what `show` prints: the conversation's end, the queue's prompts,
    // what the session did. `state` is the one to read (CliRules::ShownState: the app's own while the app has its tab open);
    // `derivedState` stays what this program reads by itself, which cannot tell "Waiting for you" from "Idle".
    //   f        — the fleet the session is judged in.
    //   s        — the session: the profile's record, or one made up from a transcript (FindUnrecordedSession).
    //   full     — add `show`'s part; it reads the whole transcript, so never for more than one session.
    //   messages — how many messages `conversation` holds (full only).
    //   managed  — false for a session this profile has no record of: it has no state of the app's, no queue and no runner.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JSession(const Fleet& f, const SessionInfo& s, bool full, int messages, bool managed = true)
    {
        const auto liveIt = f.liveById.find(s.id);
        const LiveClaude* lc = liveIt != f.liveById.end() ? &f.live[liveIt->second] : nullptr;
        const bool alive = lc != nullptr;
        const bool codex = s.kind == AgentKind::Codex;
        // A Codex conversation is a rollout file, which nothing here reads: such a session is what the app saved about it.
        const std::wstring tpath = codex ? std::wstring{} : TranscriptPathFor(f, s.id);

        DerivedState ds;
        if (full || alive)
        {
            ds = DeriveState(tpath, lc ? std::wstring_view{ lc->presence } : std::wstring_view{}, alive, lc ? lc->facts.startUnixMs : 0);
        }
        else
        {
            // A closed session in a listing of thousands: with no claude there is no state to derive, and its recap is at the end.
            ds.state = L"Archived";
            ds.recap = RecapAtEnd(tpath);
        }

        int64_t createdMs = lc ? lc->createdMs : 0;
        int64_t lastMs = lc ? lc->lastActivityMs : 0;
        if (full && (!createdMs || !lastMs))
        {
            const ConversationTimes times = ReadConversationTimes(tpath);
            createdMs = createdMs ? createdMs : times.createdMs;
            lastMs = lastMs ? lastMs : times.lastActivityMs;
        }
        // Then what the app saved, which costs a listing nothing and is all there is for a session that was never prompted; then
        // the listed transcript's file times.
        createdMs = createdMs ? createdMs : s.createdUnixMs;
        lastMs = lastMs ? lastMs : SavedActivityMs(s);
        if (const auto listed = f.transcripts.find(s.id); listed != f.transcripts.end())
        {
            createdMs = createdMs ? createdMs : listed->second.birthMs;
            lastMs = lastMs ? lastMs : listed->second.mtimeMs;
        }

        const std::wstring appState = managed ? ToString(s.state) : std::wstring{};
        CliRules::StateFacts stateFacts;
        stateFacts.inRunningApp = managed && f.appRuns && HasOpenTab(f, s.id);
        stateFacts.claudeRuns = alive;
        stateFacts.questionIsDead = ds.questionIsDead;
        stateFacts.appState = appState;
        stateFacts.derivedState = ds.state;

        auto o = json::Value::MkObj();
        o.Set(L"id", json::Value::MkStr(s.id));
        o.Set(L"title", json::Value::MkStr(s.title));
        o.Set(L"kind", json::Value::MkStr(codex ? L"codex" : L"claude"));
        o.Set(L"workingDir", json::Value::MkStr(s.workingDir));
        if (!s.inferredWorkingDir.empty())
        {
            // Inferred working dir (tab color modes): the dir the session's tool calls say it ACTUALLY
            // works in — persisted on the record, stored empty when it agrees with the launch cwd, so
            // "present" already means "working somewhere else". A raw introspection FACT (unconditional
            // on the app's tabColorMode — the CLI reports what's known, not a mode-resolved view).
            o.Set(L"inferredWorkingDir", json::Value::MkStr(s.inferredWorkingDir));
        }
        if (lc && !lc->facts.cwd.empty() && !IEquals(lc->facts.cwd, s.workingDir))
        {
            o.Set(L"liveCwd", json::Value::MkStr(lc->facts.cwd));
        }
        o.Set(L"branch", json::Value::MkStr(s.branch));
        o.Set(L"managed", json::Value::MkBool(managed));
        o.Set(L"external", json::Value::MkBool(s.external));
        o.Set(L"live", json::Value::MkBool(alive));
        o.Set(L"linkState", json::Value::MkStr(LinkState(f, s, alive)));
        o.Set(L"state", json::Value::MkStr(std::wstring{ CliRules::ShownState(stateFacts) }));
        if (managed)
        {
            // What Agentmaster saved, current or not: `state` says which of the two holds now.
            o.Set(L"appState", json::Value::MkStr(appState));
        }
        o.Set(L"derivedState", json::Value::MkStr(ds.state));
        if (!ds.errorText.empty())
        {
            o.Set(L"errorMessage", json::Value::MkStr(ds.errorText)); // the API error the last turn died on
            if (ds.errorStatus != 0)
            {
                o.Set(L"errorStatus", json::Value::MkNum(ds.errorStatus));
            }
        }
        if (!ds.recap.empty())
        {
            o.Set(L"recap", json::Value::MkStr(ds.recap)); // Claude Code's idle "away_summary" recap (the >5-min "what we did / what's next")
        }
        if (!ds.presence.empty())
        {
            o.Set(L"presence", json::Value::MkStr(ds.presence));
        }
        o.Set(L"turnInFlight", json::Value::MkBool(ds.turnInFlight));
        if (ds.turnCutOff)
        {
            o.Set(L"turnCutOff", json::Value::MkBool(true)); // its last turn stopped in the middle, and nothing works on it
        }
        if (lc)
        {
            o.Set(L"pid", json::Value::MkNum(lc->pid));
        }
        // The model of the newest reply; the command line's only for a session without one: `/model` never changes that, and most
        // claudes are started without the flag, so this was blank for every open session.
        if (const std::wstring model = !ds.model.empty() || !lc ? ds.model : lc->facts.model; !model.empty())
        {
            o.Set(L"model", json::Value::MkStr(model));
        }
        if (lc)
        {
            if (!lc->facts.effort.empty())
            {
                o.Set(L"effort", json::Value::MkStr(lc->facts.effort));
            }
            if (!lc->facts.permissionMode.empty())
            {
                o.Set(L"permissionMode", json::Value::MkStr(lc->facts.permissionMode));
            }
        }
        o.Set(L"autorunner", json::Value::MkStr(ToString(s.autorunner.mode)));
        o.Set(L"queueCounts", JQueueCounts(s.queue));
        o.Set(L"timing", JTiming(createdMs, lastMs, f.nowMs));
        if (auto pl = JPlacement(f, s.id); pl.type == json::Value::Type::Obj)
        {
            o.Set(L"placement", std::move(pl));
        }

        if (full)
        {
            o.Set(L"autorunnerDetail", JAutorunner(s.autorunner));
            o.Set(L"autoTesting", JQueue(s.queue));
            const LastMessages last = ReadLastMessages(tpath, static_cast<size_t>(std::max(messages, 0)));
            if (!last.reply.empty())
            {
                o.Set(L"lastAssistantReply", json::Value::MkStr(last.reply));
            }
            if (!ds.lastStopReason.empty())
            {
                o.Set(L"lastStopReason", json::Value::MkStr(ds.lastStopReason));
            }
            if (!ds.pendingTool.empty())
            {
                o.Set(L"pendingInteractiveTool", json::Value::MkStr(ds.pendingTool));
            }
            // the conversation's last messages, oldest first
            auto conv = json::Value::MkArr();
            for (const auto& message : last.messages)
            {
                auto t = json::Value::MkObj();
                t.Set(L"role", json::Value::MkStr(message.fromUser ? L"user" : L"assistant"));
                t.Set(L"text", json::Value::MkStr(message.text));
                if (!message.stop.empty())
                {
                    t.Set(L"stopReason", json::Value::MkStr(message.stop));
                }
                if (!message.question.empty())
                {
                    t.Set(L"tool", json::Value::MkStr(message.question));
                }
                conv.Push(std::move(t));
            }
            o.Set(L"conversation", std::move(conv));
            o.Set(L"transcriptPath", json::Value::MkStr(tpath));

            // The human's last real ask (what the session is working on / waiting to act on).
            if (!last.userPrompt.empty())
            {
                o.Set(L"lastUserPrompt", json::Value::MkStr(last.userPrompt));
            }

            // Activity + what files it's touching — a full transcript fold (one session, so the
            // whole-file scan is fine). This is the "what is it actually doing" signal.
            if (!tpath.empty())
            {
                TranscriptStats st;
                if (AccumulateTranscriptStats(tpath, st))
                {
                    auto act = json::Value::MkObj();
                    act.Set(L"messages", json::Value::MkNum(st.userPrompts + st.assistantLines));
                    act.Set(L"userPrompts", json::Value::MkNum(st.userPrompts));
                    act.Set(L"assistantLines", json::Value::MkNum(st.assistantLines));
                    act.Set(L"toolUses", json::Value::MkNum(st.toolUses));
                    o.Set(L"activity", std::move(act));
                    constexpr size_t kFilesShown = 40;
                    if (const auto touched = RecentlyTouchedFiles(tpath, st, kFilesShown); !touched.empty())
                    {
                        auto files = json::Value::MkArr();
                        for (const auto& file : touched)
                        {
                            files.Push(json::Value::MkStr(file)); // the newest first
                        }
                        o.Set(L"filesTouched", std::move(files));
                    }
                }
            }
        }
        return o;
    }

    // One running claude that this profile has no record of (`external`): its process, its host and what its transcript says.
    //   f, lc — the fleet and the claude.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JExternal(const Fleet& f, const LiveClaude& lc)
    {
        auto o = json::Value::MkObj();
        o.Set(L"pid", json::Value::MkNum(lc.pid));
        o.Set(L"sessionId", json::Value::MkStr(lc.sessionId));
        o.Set(L"cwd", json::Value::MkStr(lc.facts.cwd));
        const std::wstring tpath = lc.sessionId.empty() ? std::wstring{} : TranscriptPathFor(f, lc.sessionId);
        const auto ds = DeriveState(tpath, lc.presence, true, lc.facts.startUnixMs);
        if (const std::wstring model = ds.model.empty() ? lc.facts.model : ds.model; !model.empty())
        {
            o.Set(L"model", json::Value::MkStr(model));
        }
        if (!lc.facts.effort.empty())
        {
            o.Set(L"effort", json::Value::MkStr(lc.facts.effort));
        }
        if (!lc.facts.wtSession.empty())
        {
            o.Set(L"wtSession", json::Value::MkStr(lc.facts.wtSession));
        }
        o.Set(L"managed", json::Value::MkBool(false));
        // Classify the host so a consumer can tell a TRULY-external claude (real Windows Terminal
        // / bare console) from one managed by the OTHER Agentmaster instance (release vs dev — both
        // install side by side). AM_SESSION is stamped by whichever Agentmaster launched it; its
        // GUID prefix identifies the instance.
        {
            const std::wstring ourAm = EnvVar(L"AM_SESSION");
            std::wstring host;
            if (!lc.facts.amSession.empty())
            {
                const bool self = !ourAm.empty() && IEquals(AmGuidPrefix(lc.facts.amSession), AmGuidPrefix(ourAm));
                host = self ? L"agentmaster-self" : L"agentmaster-other";
                o.Set(L"amSession", json::Value::MkStr(lc.facts.amSession));
            }
            else if (!lc.facts.wtSession.empty())
            {
                host = L"windows-terminal";
            }
            else
            {
                host = L"console";
            }
            o.Set(L"host", json::Value::MkStr(host));
        }
        // enrich from transcript (title/branch/prompts)
        std::wstring title;
        if (!lc.sessionId.empty() && !lc.facts.cwd.empty())
        {
            const auto info = ReadTranscriptInfo(lc.facts.cwd, lc.sessionId, 65536, 1);
            title = TranscriptDisplayTitle(info);
            if (!info.gitBranch.empty())
            {
                o.Set(L"branch", json::Value::MkStr(info.gitBranch));
            }
        }
        o.Set(L"title", json::Value::MkStr(title.empty() ? (lc.sessionId.empty() ? L"(starting — no prompt yet)" : L"claude") : title));
        o.Set(L"state", json::Value::MkStr(ds.state)); // no app has this session, so what was derived is all there is
        o.Set(L"derivedState", json::Value::MkStr(ds.state));
        if (!ds.errorText.empty())
        {
            o.Set(L"errorMessage", json::Value::MkStr(ds.errorText)); // the API error the last turn died on
        }
        if (!ds.recap.empty())
        {
            o.Set(L"recap", json::Value::MkStr(ds.recap)); // Claude Code's idle "away_summary" recap, if any
        }
        if (!ds.presence.empty())
        {
            o.Set(L"presence", json::Value::MkStr(ds.presence));
        }
        o.Set(L"timing", JTiming(lc.createdMs, lc.lastActivityMs, f.nowMs));
        return o;
    }

    // Find first matching string member at any depth (for cheap Other-tab labels).
    const std::wstring* FindMemberDeep(const json::Value& v, std::wstring_view key)
    {
        if (v.type == json::Value::Type::Obj)
        {
            for (const auto& [k, c] : v.members)
            {
                if (k == key && c.type == json::Value::Type::Str)
                {
                    return &c.str;
                }
            }
            for (const auto& [k, c] : v.members)
            {
                if (const auto* r = FindMemberDeep(c, key))
                {
                    return r;
                }
            }
        }
        else if (v.type == json::Value::Type::Arr)
        {
            for (const auto& c : v.arr)
            {
                if (const auto* r = FindMemberDeep(c, key))
                {
                    return r;
                }
            }
        }
        return nullptr;
    }

    std::wstring OtherTabLabel(const std::wstring& actionsJson)
    {
        if (actionsJson.empty())
        {
            return L"(shell)";
        }
        const auto parsed = json::Parse(actionsJson);
        if (!parsed)
        {
            return L"(shell)";
        }
        for (const auto* key : { L"tabTitle", L"commandline", L"startingDirectory" })
        {
            if (const auto* s = FindMemberDeep(*parsed, key); s && !s->empty())
            {
                return Trunc(*s, 60);
            }
        }
        return L"(shell)";
    }

    // One saved tab. `live` says that a claude runs its session, wherever that claude is; `linkState` whether it is this tab's.
    //   f, w, t — the fleet, the window and its tab.
    //   tabIdx  — the tab's place in the strip, from 0.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JTab(const Fleet& f, const WindowRecord& w, const TabEntry& t, int tabIdx)
    {
        auto o = json::Value::MkObj();
        o.Set(L"index", json::Value::MkNum(tabIdx));
        const bool isSession = t.kind != TabKind::Other; // a Claude or a Codex tab names a saved session
        o.Set(L"kind", json::Value::MkStr(t.kind == TabKind::Claude ? L"claude" : t.kind == TabKind::Codex ? L"codex" : L"shell"));
        const bool selected = isSession && !w.selectedSessionId.empty() ? IEquals(w.selectedSessionId, t.sessionId) : (w.selectedTabIndex == tabIdx);
        o.Set(L"selected", json::Value::MkBool(selected));
        if (isSession)
        {
            o.Set(L"sessionId", json::Value::MkStr(t.sessionId));
            const auto sit = f.sessionById.find(t.sessionId);
            if (sit != f.sessionById.end())
            {
                const auto& s = f.sessions[sit->second];
                o.Set(L"title", json::Value::MkStr(s.title));
                const bool alive = f.liveById.count(t.sessionId) > 0;
                o.Set(L"live", json::Value::MkBool(alive));
                // A tab of a closed window is a memory of one: whatever its session does now, it does elsewhere.
                o.Set(L"linkState", json::Value::MkStr(WindowIsOpen(f, w) ? LinkState(f, s, alive) : std::wstring{ alive ? L"external" : L"archived" }));
            }
            else
            {
                o.Set(L"title", json::Value::MkStr(L"(unknown session)"));
            }
            if (!t.tabColor.empty())
            {
                o.Set(L"color", json::Value::MkStr(t.tabColor));
            }
        }
        else
        {
            o.Set(L"title", json::Value::MkStr(OtherTabLabel(t.actionsJson)));
        }
        return o;
    }

    json::Value JGeometry(const WindowGeometry& g)
    {
        auto o = json::Value::MkObj();
        if (g.hasPosition)
        {
            o.Set(L"x", json::Value::MkNum(g.x));
            o.Set(L"y", json::Value::MkNum(g.y));
        }
        if (g.hasSize)
        {
            o.Set(L"width", json::Value::MkNum(g.width));
            o.Set(L"height", json::Value::MkNum(g.height));
        }
        if (!g.launchMode.empty())
        {
            o.Set(L"launchMode", json::Value::MkStr(g.launchMode));
        }
        return o;
    }

    // One saved window, open or closed (`open`).
    //   f, w     — the fleet and the window.
    //   withTabs — add its tabs.
    //   withLens — add its Agent Manager page's selection and scope.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JWindow(const Fleet& f, const WindowRecord& w, bool withTabs, bool withLens)
    {
        auto o = json::Value::MkObj();
        o.Set(L"windowId", json::Value::MkStr(w.windowId));
        if (!w.name.empty())
        {
            o.Set(L"name", json::Value::MkStr(w.name)); // the name the user gave the window
        }
        o.Set(L"open", json::Value::MkBool(WindowIsOpen(f, w))); // false: a saved window that is closed (Reopen Windows offers it)
        o.Set(L"geometry", JGeometry(w.geometry));
        o.Set(L"tabCount", json::Value::MkNum(static_cast<double>(w.tabs.size())));
        if (withLens)
        {
            auto m = json::Value::MkObj();
            m.Set(L"selectedId", json::Value::MkStr(w.manager.selectedId));
            m.Set(L"scopeDir", json::Value::MkStr(w.manager.scopeDir));
            m.Set(L"treeScope", json::Value::MkNum(w.manager.treeScope));
            o.Set(L"managerLens", std::move(m));
        }
        if (withTabs)
        {
            auto arr = json::Value::MkArr();
            for (int ti = 0; ti < static_cast<int>(w.tabs.size()); ++ti)
            {
                arr.Push(JTab(f, w, w.tabs[ti], ti));
            }
            o.Set(L"tabs", std::move(arr));
        }
        return o;
    }

    // ===== reference resolution (for show / future control) =================================

    // A LIVE claude matching a ref by exact id or id-prefix, in any case (for sessions not in THIS profile's
    // store — managed by the other instance, or not yet persisted).
    const LiveClaude* FindLiveByRef(const Fleet& f, std::wstring_view ref)
    {
        for (const auto& lc : f.live)
        {
            if (!lc.sessionId.empty() && IStartsWith(lc.sessionId, ref))
            {
                return &lc;
            }
        }
        return nullptr;
    }

    // What a reference named among the profile's sessions (ResolveSessionRef).
    struct RefMatch
    {
        std::optional<size_t> index; // the session, an index into Fleet::sessions
        std::wstring note; // for stderr: several matched, and this is the one that is open; "" for a plain match
        std::vector<std::wstring> candidates; // no index, but several sessions fit equally well: one line each, the likeliest first
    };

    // One line about a session a reference may have meant: its id, whether it is open, when something last happened, its title.
    //   f, s — the fleet and the session.
    // Returns the line. Throws std::bad_alloc only.
    std::wstring CandidateLine(const Fleet& f, const SessionInfo& s)
    {
        const bool running = f.liveById.count(s.id) > 0;
        std::wstring line = s.id + (running ? L"  open     " : HasOpenTab(f, s.id) ? L"  dormant  " : L"  closed   ");
        const size_t titleAt = line.size() + 10;
        line += FormatAgo(SavedActivityMs(s), f.nowMs);
        line.resize(std::max(line.size() + 1, titleAt), L' ');
        return line + Trunc(s.title, 70);
    }

    // Which of the profile's sessions a reference names: its id; else a title that IS the reference; else an id that starts with
    // it or a title that holds it. Of several at one step, the only open one (CliRules::ChooseHit).
    // ⚠ That last rule is for reading alone: a verb that changes a session must not act on RefMatch::note's guess.
    //   f   — the fleet.
    //   ref — a cleaned reference (CliRules::CleanReference), not empty.
    // Returns the match; neither an index nor candidates when nothing fits. Throws std::bad_alloc only.
    RefMatch ResolveSessionRef(const Fleet& f, const std::wstring& ref)
    {
        RefMatch match;
        for (size_t i = 0; i < f.sessions.size(); ++i)
        {
            if (IEquals(f.sessions[i].id, ref))
            {
                match.index = i;
                return match;
            }
        }
        const std::wstring wanted = CliRules::NormalizeTitle(ref);
        for (const bool wholeTitle : { true, false })
        {
            std::vector<CliRules::RefHit> hits;
            for (size_t i = 0; i < f.sessions.size(); ++i)
            {
                const auto& s = f.sessions[i];
                const std::wstring title = CliRules::NormalizeTitle(s.title);
                if (wholeTitle ? IEquals(title, wanted) : (IStartsWith(s.id, ref) || IContains(title, wanted)))
                {
                    const auto openness = f.liveById.count(s.id) > 0 ? CliRules::Openness::Running :
                                          HasOpenTab(f, s.id)        ? CliRules::Openness::Dormant :
                                                                       CliRules::Openness::Closed;
                    hits.push_back({ i, openness, SavedActivityMs(s) });
                }
            }
            if (hits.empty())
            {
                continue; // no such title: the looser step
            }
            const CliRules::RefChoice choice = CliRules::ChooseHit(hits);
            if (choice.index)
            {
                match.index = choice.index;
                if (choice.byOpenness)
                {
                    match.note = std::to_wstring(hits.size()) + L" sessions match '" + ref + L"'; this is the open one, " + f.sessions[*choice.index].id;
                }
                return match;
            }
            CliRules::SortHits(hits);
            for (const auto& hit : hits)
            {
                match.candidates.push_back(CandidateLine(f, f.sessions[hit.index]));
            }
            return match;
        }
        return match;
    }

    // A session this profile has no record of, by its id or the start of it: one a claude runs now (another install's, or one
    // the user typed by hand), else any conversation on this computer. Made up from its transcript, so it can be shown like any
    // other; it has no queue and no state of the app's (JSession's `managed`).
    //   f          — the fleet.
    //   ref        — a cleaned reference. Only one that looks like an id is looked for among the transcripts on disk (a mistyped
    //                title must not pay for that, nor find something).
    //   candidates — receives a line per conversation when several start with the reference.
    // Returns the session; nullopt when none fits, or several do. Throws std::bad_alloc only.
    std::optional<SessionInfo> FindUnrecordedSession(const Fleet& f, const std::wstring& ref, std::vector<std::wstring>& candidates)
    {
        SessionInfo s;
        if (const LiveClaude* lc = FindLiveByRef(f, ref))
        {
            s.id = lc->sessionId;
            s.workingDir = lc->facts.cwd;
        }
        else if (!CliRules::LooksLikeSessionId(ref))
        {
            return std::nullopt;
        }
        else
        {
            std::unordered_set<std::wstring> ids; // one conversation can lie in two project folders
            for (const auto& transcript : EnumerateTranscripts(0))
            {
                if (IStartsWith(transcript.sessionId, ref) && ids.insert(transcript.sessionId).second)
                {
                    s.id = transcript.sessionId;
                    candidates.push_back(transcript.sessionId + L"  not in this profile  " + transcript.projectDirLeaf);
                }
            }
            if (ids.size() != 1)
            {
                return std::nullopt; // none, or the caller prints the candidates
            }
            candidates.clear();
        }
        s.external = true;
        TranscriptStats stats;
        if (const std::wstring path = ResolveClaudeTranscriptPath(s.id); !path.empty() && AccumulateTranscriptStats(path, stats))
        {
            s.title = PickDisplayTitle(stats.customTitle, stats.aiTitle, stats.summary, stats.firstUserPrompt);
            s.branch = stats.gitBranch;
            if (s.workingDir.empty())
            {
                s.workingDir = stats.cwd;
            }
        }
        return s;
    }

    // The conversation this command runs in (`--self`).
    // By the claude above this process first, else by the claude Claude Code names to its tool shells (CLAUDE_PID: a script run
    // by its own bash breaks the chain of parents on Windows), else by the terminal tab. The tab alone, the rule until
    // 2026-12-25, was wrong for a `claude -p` that an agent runs from its own shell: it inherits the tab, so the answer was
    // the session around it. A claude counts only when it runs in the same tab as this command: an Agentmaster that an agent
    // started has that agent's claude above it, and every plain shell in its tabs would else be "in" that conversation.
    //   f           — the fleet.
    //   terminalTab — this process's WT_SESSION ("" outside a terminal tab, as in a background session of Claude Code).
    // Returns the conversation's id, or "" when no claude is found. Throws std::bad_alloc only.
    std::wstring FindOwnSession(const Fleet& f, const std::wstring& terminalTab)
    {
        const auto claudeInThisTab = [&](uint32_t pid) -> const LiveClaude* {
            for (const auto& lc : f.live)
            {
                if (pid != 0 && lc.pid == pid && IEquals(lc.facts.wtSession, terminalTab))
                {
                    return &lc;
                }
            }
            return nullptr;
        };
        uint32_t parent = 0;
        for (const auto& process : SnapshotProcesses())
        {
            if (process.pid == ::GetCurrentProcessId())
            {
                parent = process.ppid;
                break;
            }
        }
        const LiveClaude* own = claudeInThisTab(ResolveHookSender(parent).claudePid);
        if (!own)
        {
            own = claudeInThisTab(static_cast<uint32_t>(::wcstoul(EnvVar(L"CLAUDE_PID").c_str(), nullptr, 10)));
        }
        if (own)
        {
            // Claude Code gives its tool shells the conversation's id. Better than ours for a claude without a heartbeat (a
            // `claude -p`), whose id is a guess by the transcript's age; no better for one with a heartbeat, which follows a /clear.
            const std::wstring told = EnvVar(L"CLAUDE_CODE_SESSION_ID");
            return own->presence.empty() && IsSessionIdStem(told) ? told : own->sessionId;
        }
        std::wstring found;
        for (const auto& lc : f.live)
        {
            if (!terminalTab.empty() && IEquals(lc.facts.wtSession, terminalTab) && !lc.sessionId.empty())
            {
                if (f.sessionById.count(lc.sessionId) > 0)
                {
                    return lc.sessionId; // the tab's own session, not one an agent runs inside it
                }
                found = found.empty() ? lc.sessionId : found;
            }
        }
        return found;
    }

    // ===== commands =========================================================================

    // What was asked (ReadCommandLine): every value in it was checked, so the verbs trust it.
    struct Args
    {
        std::wstring verb; // in lower case
        std::wstring ref; // `show`'s reference: every word after the verb, joined by blanks (a title typed without quotes)
        bool json{ false };
        bool self{ false };
        bool archived{ false };
        int tail{ kDefaultMessages }; // --tail N: the messages `show` prints; 0 = none
        std::wstring stateFilter; // a state's printed name (CliRules::ParseState); "" = every state
        std::wstring dirFilter; // --dir: a part of a session's folder; "" = every folder
        std::wstring windowFilter; // --window: a part of a window's id or name; "" = every window
        // ---- `show`'s turns (CLI.md §5; CliShowTurns.h) — every one refused on another verb (ReadCommandLine) ----
        int lastTurns{ 0 }; // --last [N] / --last-turn: the newest N entries (TurnsSelection::lastTurns); 0 = not asked
        int turnNumber{ 0 }; // --turn K: only "Turn K" (TurnsSelection::turnNumber); 0 = not asked
        TurnsLevel level{ TurnsLevel::Default }; // --minimal / --compact / --full / --max; Default = the steps view, the renderer's own default
        bool levelGiven{ false }; // a level flag was typed (two are a usage error, like transcript_turns.py's)
        bool noAgents{ false }; // --no-agents: the turns without each spawned agent's entry (TurnsOptions::agents off)
        bool utc{ false }; // --utc: the turns' times in UTC instead of this machine's local time
        bool wait{ false }; // --wait [SECONDS]: poll until a status event first (CliShowTurns::DecideWait)
        int waitSeconds{ CliShowTurns::kDefaultWaitSeconds }; // the wait's limit; 0 = none

        // Whether `show` prints rendered turns (--last or --turn was given).
        bool TurnsAsked() const noexcept
        {
            return lastTurns > 0 || turnNumber > 0;
        }
    };

    // Prints a `--json` answer, in ASCII characters alone (CliRules::JsonAscii: it then reads the same in every shell).
    //   v — the answer.
    // Returns 0, the exit code of a verb that has nothing else to say. Throws std::bad_alloc only.
    int EmitJson(const json::Value& v)
    {
        OutLn(CliRules::JsonAscii(json::Dump(v)));
        return 0;
    }

    json::Value EnvelopeBase()
    {
        auto root = json::Value::MkObj();
        root.Set(L"schemaVersion", json::Value::MkNum(kSchemaVersion));
        root.Set(L"profile", json::Value::MkStr(AgentmasterStateDir()));
        return root;
    }

    // The sessions a listing prints (`sessions`, `list`).
    struct ListedSessions
    {
        std::vector<json::Value> rows; // each as JSession writes it, so a row is judged by the state it shows
        bool any{ false }; // there were some before --state took its own
        size_t dormant{ 0 }; // left out: sessions with an open tab whose claude is not running (HasOpenTab)
    };

    // Picks them by the filters.
    //   f, a      — the fleet and the flags (--state, --dir).
    //   closedToo — also the sessions no claude runs (`--archived`, and all of `list --json`).
    // Returns them in the order they were saved in. Throws std::bad_alloc only.
    ListedSessions ListSessions(const Fleet& f, const Args& a, bool closedToo)
    {
        ListedSessions listed;
        for (const auto& s : f.sessions)
        {
            // --dir matches the launch cwd OR the inferred working dir (a session detected working in
            // X is findable by `--dir X` even when it launched elsewhere) — additive, never fewer rows.
            if (!a.dirFilter.empty() && !IContainsPath(s.workingDir, a.dirFilter) && !(!s.inferredWorkingDir.empty() && IContainsPath(s.inferredWorkingDir, a.dirFilter)))
            {
                continue;
            }
            const bool alive = f.liveById.count(s.id) > 0;
            const bool openCodex = s.kind == AgentKind::Codex && f.appRuns && HasOpenTab(f, s.id); // its process is not looked at (LinkState)
            if (!closedToo && !alive && !openCodex)
            {
                listed.dormant += HasOpenTab(f, s.id) ? 1 : 0;
                continue; // default: only OPEN (live) sessions, like the Board
            }
            listed.any = true;
            auto row = JSession(f, s, false, a.tail);
            if (a.stateFilter.empty() || IEquals(row.StrAt(L"state"), a.stateFilter))
            {
                listed.rows.push_back(std::move(row));
            }
        }
        return listed;
    }

    // `sessions`: the ones a claude runs, or with --archived every saved one.
    //   f, a — the fleet and the flags (--state, --dir, --archived, --json).
    // Returns 0, also for an empty list: that is an answer. Throws std::bad_alloc only.
    int CmdSessions(const Fleet& f, const Args& a)
    {
        ListedSessions listed = ListSessions(f, a, a.archived);
        if (a.json)
        {
            auto root = EnvelopeBase();
            auto arr = json::Value::MkArr();
            for (auto& row : listed.rows)
            {
                arr.Push(std::move(row));
            }
            root.Set(L"sessions", std::move(arr));
            return EmitJson(root);
        }

        // The id's first 8 characters are enough for `show`; the state column fits "WaitingForInput".
        OutLn(L"STATE            LIVE  ID        TITLE                          DIR                              QUEUE    ACTIVE");
        for (const auto& js : listed.rows)
        {
            const auto* qc = js.Find(L"queueCounts");
            const auto* timing = js.Find(L"timing");
            std::wstring line = js.StrAt(L"state");
            line.resize(std::max<size_t>(line.size(), 17), L' ');
            line += js.BoolAt(L"live") ? L" ●    " : L" ○    ";
            line += js.StrAt(L"id").substr(0, 8);
            line.resize(std::max<size_t>(line.size(), 17 + 6 + 10), L' ');
            line += Trunc(js.StrAt(L"title"), 29);
            line.resize(std::max<size_t>(line.size(), 17 + 6 + 10 + 31), L' ');
            line += Trunc(js.StrAt(L"workingDir"), 31);
            line.resize(std::max<size_t>(line.size(), 17 + 6 + 10 + 31 + 33), L' ');
            line += (qc ? std::to_wstring(qc->U32At(L"pending")) + L"/" + std::to_wstring(qc->U32At(L"total")) : std::wstring{});
            line.resize(std::max<size_t>(line.size(), 17 + 6 + 10 + 31 + 33 + 9), L' ');
            line += timing ? timing->StrAt(L"lastActivityAgo") : std::wstring{};
            OutLn(line);
        }
        if (listed.rows.empty())
        {
            OutLn(listed.any ? L"(no session is " + a.stateFilter + L" now)" : std::wstring{ L"(no session)" });
        }
        if (listed.dormant > 0)
        {
            OutLn(L"(+" + std::to_wstring(listed.dormant) + L" open tab(s) whose claude is not running: --archived lists them too)");
        }
        return 0;
    }

    int CmdExternal(const Fleet& f, const Args& a)
    {
        std::vector<const LiveClaude*> ext;
        for (const auto& lc : f.live)
        {
            const bool managed = !lc.sessionId.empty() && f.sessionById.count(lc.sessionId) > 0;
            if (!managed)
            {
                ext.push_back(&lc);
            }
        }
        if (a.json)
        {
            auto root = EnvelopeBase();
            auto arr = json::Value::MkArr();
            for (const auto* lc : ext)
            {
                arr.Push(JExternal(f, *lc));
            }
            root.Set(L"external", std::move(arr));
            return EmitJson(root);
        }
        OutLn(L"PID     HOST              STATE            CWD                                  TITLE");
        for (const auto* lc : ext)
        {
            const auto j = JExternal(f, *lc);
            std::wstring line = std::to_wstring(lc->pid);
            line.resize(std::max<size_t>(line.size(), 8), L' ');
            line += j.StrAt(L"host");
            line.resize(std::max<size_t>(line.size(), 8 + 18), L' ');
            line += j.StrAt(L"state");
            line.resize(std::max<size_t>(line.size(), 8 + 18 + 17), L' ');
            line += Trunc(lc->facts.cwd, 36);
            line.resize(std::max<size_t>(line.size(), 8 + 18 + 17 + 37), L' ');
            line += Trunc(j.StrAt(L"title"), 40);
            OutLn(line);
        }
        if (ext.empty())
        {
            OutLn(L"(no external claudes)");
        }
        return 0;
    }

    // Whether a window is the one `--window` names: by any part of its id, or of the name the user gave it.
    //   w      — the window.
    //   filter — the flag's value; "" = every window.
    // Returns the answer. Throws std::bad_alloc only.
    bool WindowMatches(const WindowRecord& w, const std::wstring& filter)
    {
        return filter.empty() || IContains(w.windowId, filter) || (!w.name.empty() && IContains(w.name, filter));
    }

    // Prints one window: a heading, then a line per tab with its place, kind, session id (its first 8 characters) and title.
    //   f, w — the fleet and the window.
    // Throws std::bad_alloc only.
    void PrintWindowRecord(const Fleet& f, const WindowRecord& w)
    {
        std::wstring head = L"WINDOW " + Trunc(w.windowId, 38);
        if (!w.name.empty())
        {
            head += L"  '" + Trunc(w.name, 40) + L"'";
        }
        head += L"  tabs=" + std::to_wstring(w.tabs.size());
        if (w.geometry.hasSize)
        {
            head += L"  " + std::to_wstring(static_cast<int>(w.geometry.width)) + L"x" + std::to_wstring(static_cast<int>(w.geometry.height));
        }
        if (!WindowIsOpen(f, w))
        {
            head += L"  (closed)";
        }
        OutLn(head);
        for (int ti = 0; ti < static_cast<int>(w.tabs.size()); ++ti)
        {
            const auto j = JTab(f, w, w.tabs[ti], ti);
            std::wstring line = L"  [" + std::to_wstring(ti) + L"] " + j.StrAt(L"kind") + L"  ";
            if (j.Find(L"sessionId"))
            {
                line += j.StrAt(L"sessionId").substr(0, 8) + L"  ";
            }
            line += Trunc(j.StrAt(L"title"), 50);
            if (j.StrAt(L"linkState") == L"dormant")
            {
                line += L"  (dormant)"; // its claude has not started since the last restart
            }
            if (j.BoolAt(L"selected"))
            {
                line += L"  *";
            }
            OutLn(line);
        }
    }

    // Prints the saved windows `--window` names, the open ones first: a profile keeps every window ever closed, and before
    // 2026-12-25 they stood among the open ones with nothing to tell them apart.
    //   f        — the fleet.
    //   filter   — `--window`'s value; "" = every window.
    //   openOnly — leave the closed ones out (the overview counts them instead).
    // Returns how many were printed. Throws std::bad_alloc only.
    int PrintWindowRecords(const Fleet& f, const std::wstring& filter, bool openOnly)
    {
        int printed = 0;
        for (const bool wantOpen : { true, false })
        {
            if (!wantOpen && openOnly)
            {
                break;
            }
            for (const auto& w : f.windows)
            {
                if (WindowIsOpen(f, w) == wantOpen && WindowMatches(w, filter))
                {
                    PrintWindowRecord(f, w);
                    ++printed;
                }
            }
        }
        return printed;
    }

    // `windows` and `tabs`: the same windows and tabs; in --json `windows` adds each one's Agent Manager selection.
    //   f        — the fleet.
    //   a        — the flags (--json, --window).
    //   withLens — `windows`: add managerLens.
    // Returns the exit code: 0, or 1 when `--window` names no window (nothing is printed then, as for a session nobody knows).
    // Throws std::bad_alloc only.
    int PrintWindowsAndTabs(const Fleet& f, const Args& a, bool withLens)
    {
        const bool any = std::any_of(f.windows.begin(), f.windows.end(), [&a](const WindowRecord& w) { return WindowMatches(w, a.windowFilter); });
        if (!any && !a.windowFilter.empty())
        {
            Err(a.verb + L": no saved window's id or name holds '" + a.windowFilter + L"' (agentmaster windows lists them)");
            return CliShowTurns::kExitNotFound;
        }
        if (a.json)
        {
            auto root = EnvelopeBase();
            auto arr = json::Value::MkArr();
            for (const auto& w : f.windows)
            {
                if (WindowMatches(w, a.windowFilter))
                {
                    arr.Push(JWindow(f, w, true, withLens));
                }
            }
            root.Set(L"windows", std::move(arr));
            return EmitJson(root);
        }
        if (PrintWindowRecords(f, a.windowFilter, /*openOnly*/ false) == 0)
        {
            OutLn(L"(no saved windows)");
        }
        return 0;
    }

    // `windows` (PrintWindowsAndTabs, with the Manager lens in --json).
    //   f, a — the fleet and the flags.
    // Returns the exit code. Throws std::bad_alloc only.
    int CmdWindows(const Fleet& f, const Args& a)
    {
        return PrintWindowsAndTabs(f, a, /*withLens*/ true);
    }

    // `tabs` (PrintWindowsAndTabs).
    //   f, a — the fleet and the flags.
    // Returns the exit code. Throws std::bad_alloc only.
    int CmdTabs(const Fleet& f, const Args& a)
    {
        return PrintWindowsAndTabs(f, a, /*withLens*/ false);
    }

    // `list`: windows, sessions and external claudes in one answer. ⚠ Its --json holds EVERY saved session, the closed ones too
    // (thousands on the user's PC), as it always did; the human view the open ones, unless --archived.
    //   f, a — the fleet and the flags (--state and --dir pick among the sessions).
    // Returns 0. Throws std::bad_alloc only.
    int CmdList(const Fleet& f, const Args& a)
    {
        if (a.json)
        {
            auto root = EnvelopeBase();
            auto wins = json::Value::MkArr();
            for (const auto& w : f.windows)
            {
                wins.Push(JWindow(f, w, true, true));
            }
            root.Set(L"windows", std::move(wins));
            auto sess = json::Value::MkArr();
            ListedSessions listed = ListSessions(f, a, /*closedToo*/ true);
            for (auto& row : listed.rows)
            {
                sess.Push(std::move(row));
            }
            root.Set(L"sessions", std::move(sess));
            auto ext = json::Value::MkArr();
            for (const auto& lc : f.live)
            {
                if (lc.sessionId.empty() || f.sessionById.count(lc.sessionId) == 0)
                {
                    ext.Push(JExternal(f, lc));
                }
            }
            root.Set(L"external", std::move(ext));
            return EmitJson(root);
        }

        // human overview
        int liveCount = 0, dormantCount = 0, archCount = 0;
        for (const auto& s : f.sessions)
        {
            (f.liveById.count(s.id) ? liveCount : HasOpenTab(f, s.id) ? dormantCount : archCount)++;
        }
        const auto openWindows = std::count_if(f.windows.begin(), f.windows.end(), [&f](const WindowRecord& w) { return WindowIsOpen(f, w); });
        const size_t closedWindows = f.windows.size() - static_cast<size_t>(openWindows);
        OutLn(L"Agentmaster fleet — profile: " + AgentmasterStateDir() + (f.appRuns ? L"" : L"   (Agentmaster is not running with it)"));
        OutLn(L"  windows: " + std::to_wstring(openWindows) + L" open / " + std::to_wstring(closedWindows) + L" closed" +
              L"   sessions: " + std::to_wstring(liveCount) + L" open / " + std::to_wstring(dormantCount) + L" dormant / " + std::to_wstring(archCount) + L" archived" +
              L"   live claudes: " + std::to_wstring(f.live.size()));
        OutLn(L"");
        PrintWindowRecords(f, {}, /*openOnly*/ true);
        if (closedWindows > 0)
        {
            OutLn(L"(+" + std::to_wstring(closedWindows) + L" closed window(s): agentmaster windows)");
        }
        OutLn(L"");
        OutLn(a.archived ? L"SESSIONS" : L"OPEN SESSIONS");
        return CmdSessions(f, a);
    }

    // ===== show --last [N] | --turn K | --wait [SECONDS] (CLI.md §5; CliShowTurns.h) ========
    // The turns are the app's own render (TranscriptTurns: the text of Copy ▸ Transcript at the asked level, each turn with its
    // number in the WHOLE conversation), cut to the asked turns by TurnsSelection. The wait polls the one session it shows,
    // never the fleet: its claude's liveness and heartbeat file, its transcript's tail, and — for --turn — a cheap re-count
    // of its turns only when the transcript changed.

    // What `show` prints for --last / --turn.
    struct ShownTurns
    {
        bool rendered{ false }; // the transcript was read and rendered (false: none yet, or unreadable)
        bool found{ false }; // the asked turns exist: --turn K within the conversation, --last with any entry at all
        std::wstring markdown; // the printed turns, as the renderer wrote them ("" when nothing was rendered)
        TurnsRenderFacts facts; // the conversation's turn count and the entries printed
    };

    // Renders the turns `a` asks for (--last N or --turn K, at its level, with or without agents, local time or UTC).
    //   transcriptPath — the session's .jsonl; "" (no transcript yet: a session that was never prompted) renders nothing.
    //   a              — the parsed flags; TurnsAsked() must be true.
    // Returns what was rendered and found; nothing rendered when the transcript is missing or unreadable (the renderer logs a
    // fault other than an unreadable file to the profile's hooks.log, Rule #18). Throws std::bad_alloc only.
    ShownTurns RenderAskedTurns(const std::wstring& transcriptPath, const Args& a)
    {
        ShownTurns out;
        if (transcriptPath.empty())
        {
            return out;
        }
        TurnsOptions opts = TurnsOptionsForLevel(a.level);
        if (a.noAgents)
        {
            opts.agents = false; // the lead's own work only: an agent's entry can outweigh the turn that spawned it
        }
        TurnsSelection select;
        select.turnNumber = a.turnNumber;
        select.lastTurns = a.turnNumber > 0 ? 0 : a.lastTurns; // wmain refuses both at once; turnNumber would win anyway
        if (auto text = RenderTranscriptTurnsFileSelected(std::filesystem::path{ transcriptPath }, opts, select, a.utc, &out.facts))
        {
            out.rendered = true;
            out.markdown = std::move(*text);
        }
        // --turn K exists when the conversation reaches it; --last finds something whenever the conversation has any entry
        // ("Work before the first prompt" included: a transcript that opens mid-turn has no Turn 1 yet, but has work to show).
        out.found = out.rendered && (a.turnNumber > 0 ? out.facts.turnCount >= a.turnNumber : !out.facts.shownTurns.empty());
        return out;
    }

    // The `turns` member of `show --json`: what was asked, what the conversation holds, and the Markdown.
    //   t — RenderAskedTurns' answer; a — the flags that asked.
    // Returns the object. Throws std::bad_alloc only.
    json::Value JTurns(const ShownTurns& t, const Args& a)
    {
        auto o = json::Value::MkObj();
        o.Set(L"selection", json::Value::MkStr(a.turnNumber > 0 ? L"turn" : L"last"));
        if (a.turnNumber > 0)
        {
            o.Set(L"turn", json::Value::MkNum(a.turnNumber));
        }
        else
        {
            o.Set(L"last", json::Value::MkNum(a.lastTurns));
        }
        o.Set(L"level", json::Value::MkStr(TurnsLevelName(a.level)));
        o.Set(L"agents", json::Value::MkBool(!a.noAgents));
        o.Set(L"utc", json::Value::MkBool(a.utc));
        o.Set(L"rendered", json::Value::MkBool(t.rendered));
        o.Set(L"found", json::Value::MkBool(t.found));
        o.Set(L"turnCount", json::Value::MkNum(t.facts.turnCount));
        o.Set(L"prePromptWork", json::Value::MkBool(t.facts.prePromptWork));
        auto shown = json::Value::MkArr();
        for (const int number : t.facts.shownTurns)
        {
            shown.Push(json::Value::MkNum(number)); // 0 = the work before the first prompt
        }
        o.Set(L"shown", std::move(shown));
        // Only what was asked: a --turn K that is not there prints no turn, so no notes or legend a caller could mistake for it.
        o.Set(L"markdown", json::Value::MkStr(t.found ? t.markdown : std::wstring{}));
        return o;
    }

    // The one session `show --wait` watches between polls.
    struct SessionWatch
    {
        std::wstring id; // the conversation
        uint32_t pid{}; // the claude that runs it; 0 = none known
        int64_t pidStartMs{}; // that claude's creation time, the pid-reuse guard; 0 = unknown
        std::wstring presence; // its heartbeat status (busy / idle / waiting / shell); "" = no heartbeat row of its own
        std::wstring transcriptPath; // "" until the conversation has a transcript (a session never prompted)
        ULONGLONG lastSurveyTick{}; // when the census (SurveyLiveClaudes) last ran; 0 = never
        ULONGLONG lastPathTick{}; // when a missing transcript was last looked for; 0 = never
    };

    // One poll of a watched session: is a claude running it, and what does that claude's heartbeat say? Cheapest first:
    //   1. the claude already known — alive, the SAME process (a reused pid has another creation time), still on this
    //      conversation (a /clear or an in-session /resume moves a claude to another id);
    //   2. claude's own heartbeat rows (FindLiveClaudeOnConversation: one small file per live claude) — a claude that started
    //      since: a Restart, the automatic restart, a resume, a dormant tab that was shown;
    //   3. the whole census (SurveyLiveClaudes), at most every 10 s — a claude with no heartbeat row (still starting, or one
    //      bound only by its command line), which steps 1-2 cannot see.
    // A missing transcript path is looked up again at most every 5 s (a session's first prompt creates it).
    //   w — the watch; updated in place.
    // Returns true while a claude runs the conversation (DeriveState's `alive`). Throws std::bad_alloc only (every OS read
    // degrades to "no claude").
    bool RefreshSessionWatch(SessionWatch& w)
    {
        constexpr ULONGLONG kSurveyEveryMs = 10000;
        constexpr ULONGLONG kPathEveryMs = 5000;
        const ULONGLONG now = ::GetTickCount64();
        if (w.transcriptPath.empty() && (w.lastPathTick == 0 || now - w.lastPathTick >= kPathEveryMs))
        {
            w.lastPathTick = now;
            w.transcriptPath = ResolveClaudeTranscriptPath(w.id); // a glob over every project folder: never every poll
        }

        if (w.pid != 0)
        {
            // -1 = gone; 0 = alive but its creation time is unreadable (then the pid is trusted, as the census trusts it).
            const int64_t start = ProcessAlive(w.pid) ? ProcessStartUnixMs(w.pid) : -1;
            const bool sameProcess = start == 0 || (start > 0 && (w.pidStartMs == 0 || start == w.pidStartMs));
            if (sameProcess)
            {
                SessionPresenceRow row;
                if (ReadSessionPresenceForPid(w.pid, row) && PresenceRowMatchesProcess(row, w.pidStartMs))
                {
                    if (IEquals(row.sessionId, w.id))
                    {
                        w.presence = row.status;
                        return true;
                    }
                    // The claude now runs ANOTHER conversation (/clear, /resume): it no longer runs this one. Fall through.
                }
                else
                {
                    // It lives but has no heartbeat row of its own (still starting, or too old to write one): the transcript
                    // tail alone says what it does (DeriveState with no presence).
                    w.presence.clear();
                    return true;
                }
            }
            w.pid = 0;
            w.pidStartMs = 0;
            w.presence.clear();
        }

        if (const auto holder = FindLiveClaudeOnConversation(w.id))
        {
            w.pid = holder->pid;
            w.pidStartMs = holder->startUnixMs;
            SessionPresenceRow row;
            w.presence = (ReadSessionPresenceForPid(w.pid, row) && PresenceRowMatchesProcess(row, w.pidStartMs)) ? row.status : std::wstring{};
            return true;
        }

        if (w.lastSurveyTick == 0 || now - w.lastSurveyTick >= kSurveyEveryMs)
        {
            w.lastSurveyTick = now;
            for (const LiveClaude& lc : SurveyLiveClaudes(ReadSessionPresence()))
            {
                if (IEquals(lc.sessionId, w.id))
                {
                    w.pid = lc.pid;
                    w.pidStartMs = lc.facts.startUnixMs;
                    w.presence = lc.presence;
                    return true;
                }
            }
        }
        return false;
    }

    // `show --turn K --wait`'s count of the conversation's turns between polls. A render walks the chain and parses every
    // turn (about a second for a long chain), so it runs only when the transcript CHANGED — and while the session runs, at
    // most every 10 s (a busy claude writes every second; the count matters there only for "a later turn exists").
    struct TurnsProbe
    {
        bool ran{ false }; // a count was taken at least once
        int64_t size{ -1 }; // the transcript's size at the last count
        int64_t writeTime{ 0 }; // its last-write time then (FILETIME ticks)
        ULONGLONG tick{ 0 }; // when the last count ran
        TurnsRenderFacts facts; // the last count (turnCount 0 until one succeeds)
    };

    // Counts the conversation's turns again when the transcript changed (see TurnsProbe).
    //   p              — the probe; updated in place.
    //   transcriptPath — the session's .jsonl ("" = none yet: nothing to count).
    //   turnNumber     — the K asked for: the render prints only that turn, the count covers them all.
    //   running        — the session runs now (DeriveState): counts are then spaced 10 s apart.
    // A count that fails (the file locked mid-write, a render fault) keeps the previous facts and is tried again at the next
    // poll — its file stamp is not recorded, so a turn's FINAL write is never skipped. Throws std::bad_alloc only.
    void RefreshTurnsProbe(TurnsProbe& p, const std::wstring& transcriptPath, int turnNumber, bool running)
    {
        constexpr ULONGLONG kRunningProbeEveryMs = 10000;
        if (transcriptPath.empty())
        {
            return;
        }
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!::GetFileAttributesExW(transcriptPath.c_str(), GetFileExInfoStandard, &data))
        {
            return; // gone or unreadable this instant: keep the last count, look again next poll
        }
        const int64_t size = (static_cast<int64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        const int64_t written = (static_cast<int64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
        if (p.ran && size == p.size && written == p.writeTime)
        {
            return; // unchanged since the last count
        }
        const ULONGLONG now = ::GetTickCount64();
        if (p.ran && running && now - p.tick < kRunningProbeEveryMs)
        {
            return;
        }
        TurnsOptions counting = TurnsOptionsForLevel(TurnsLevel::Minimal);
        counting.agents = false; // an agent adds an entry to its turn, never a turn: counting needs none of their transcripts
        TurnsSelection select;
        select.turnNumber = turnNumber; // print one turn at most; the facts count every turn anyway
        TurnsRenderFacts facts;
        p.tick = now;
        if (RenderTranscriptTurnsFileSelected(std::filesystem::path{ transcriptPath }, counting, select, /*utc*/ false, &facts))
        {
            p.facts = std::move(facts);
            p.ran = true;
            p.size = size;
            p.writeTime = written;
        }
    }

    // How a `show --wait` ended.
    struct WaitResult
    {
        CliShowTurns::WaitOutcome outcome{ CliShowTurns::WaitOutcome::TimedOut }; // why it ended; its exit code is ExitCodeFor(outcome)
        ULONGLONG waitedMs{}; // from the first poll to the verdict
        std::wstring lastState; // the derived state at the verdict; "Idle" also when only a background command still ran
        std::wstring errorText; // TurnFailed: what the turn died on. Kept from the verdict: the app may restart the turn at once
    };

    // Polls the session `show` resolved, once a second, until CliShowTurns::DecideWait ends the wait or `a.waitSeconds` pass.
    // One stderr line says what it waits for, the first time it has to wait (a wait the first poll already ends prints none).
    //   f              — the fleet `show` resolved against: the claude it saw is the watch's start.
    //   s              — the session (managed, or synthesized from a live claude).
    //   transcriptPath — its transcript ("" = none yet; looked for again while waiting).
    //   a              — the flags (turnNumber, waitSeconds).
    // Returns the outcome; the caller prints the session as it is THEN (a fresh GatherFleet). Throws std::bad_alloc only.
    // ⚠ Never with --self (wmain refuses it): this session's own turn runs until the command returns, so the wait could only
    // time out.
    WaitResult WaitForStatusEvent(const Fleet& f, const SessionInfo& s, const std::wstring& transcriptPath, const Args& a)
    {
        constexpr ULONGLONG kPollMs = 1000;
        SessionWatch w;
        w.id = s.id;
        w.transcriptPath = transcriptPath;
        if (const auto it = f.liveById.find(s.id); it != f.liveById.end())
        {
            const LiveClaude& lc = f.live[it->second];
            w.pid = lc.pid;
            w.pidStartMs = lc.facts.startUnixMs;
            w.presence = lc.presence;
        }
        TurnsProbe probe;
        const ULONGLONG started = ::GetTickCount64();
        const ULONGLONG limitMs = a.waitSeconds > 0 ? static_cast<ULONGLONG>(a.waitSeconds) * 1000ULL : 0; // 0 = no limit
        bool announced = false;
        for (;;)
        {
            const bool alive = RefreshSessionWatch(w);
            const DerivedState ds = DeriveState(w.transcriptPath, w.presence, alive, w.pidStartMs);
            // A command left in the background keeps a session Running, but its turn has ended, and that is what is waited for: a
            // dev server may run for days.
            const std::wstring state = ds.backgroundWork ? std::wstring{ L"Idle" } : ds.state;
            bool turnExists = false;
            bool laterTurnExists = false;
            if (a.turnNumber > 0)
            {
                RefreshTurnsProbe(probe, w.transcriptPath, a.turnNumber, state == L"Running");
                turnExists = probe.facts.turnCount >= a.turnNumber;
                laterTurnExists = probe.facts.turnCount > a.turnNumber;
            }
            const CliShowTurns::WaitVerdict verdict = CliShowTurns::DecideWait(state, a.turnNumber > 0, turnExists, laterTurnExists);
            const ULONGLONG waited = ::GetTickCount64() - started;
            if (verdict.done)
            {
                return { verdict.outcome, waited, state, ds.errorText };
            }
            if (limitMs != 0 && waited >= limitMs)
            {
                return { CliShowTurns::WaitOutcome::TimedOut, waited, state, {} };
            }
            if (!announced)
            {
                const std::wstring limit = limitMs == 0 ? std::wstring{ L"with no time limit" } : L"up to " + std::to_wstring(a.waitSeconds) + L" s";
                const std::wstring what = a.turnNumber > 0 ? L"turn " + std::to_wstring(a.turnNumber) + L" of '" + s.title + L"' to end" :
                                                             L"'" + s.title + L"' to stop running";
                Err(L"show: waiting " + limit + L" for " + what + L" (now " + state + L")");
                announced = true;
            }
            const ULONGLONG left = limitMs == 0 ? kPollMs : std::min<ULONGLONG>(kPollMs, limitMs - waited);
            ::Sleep(static_cast<DWORD>(left));
        }
    }

    // ===== show =============================================================================

    // The session `show` was asked for.
    struct ShowTarget
    {
        SessionInfo session; // BY VALUE: `--wait` shows it again from a fresh fleet once the wait ends
        bool managed{ true }; // the profile has a record of it (JSession)
    };

    // Finds it: by its reference, or for `--self` the conversation this command runs in. Why there is none is said on stderr.
    //   f, a     — the fleet and the flags; ReadCommandLine saw to it that there is a reference or --self.
    //   exitCode — receives the exit code for "none": kExitNotFound, or kExitUsage for --self where no claude can be.
    // Returns the session, or nullopt. Throws std::bad_alloc only.
    std::optional<ShowTarget> FindShowTarget(const Fleet& f, const Args& a, int& exitCode)
    {
        exitCode = CliShowTurns::kExitNotFound;
        std::wstring ref = CliRules::CleanReference(a.ref);
        if (a.self)
        {
            const std::wstring terminalTab = EnvVar(L"WT_SESSION");
            ref = FindOwnSession(f, terminalTab);
            if (ref.empty() && terminalTab.empty())
            {
                exitCode = CliShowTurns::kExitUsage;
                Err(L"show --self: no WT_SESSION in the environment (not inside a terminal tab?), and no claude runs this command");
                return std::nullopt;
            }
            if (ref.empty())
            {
                Err(L"show --self: no claude session runs in this tab (WT_SESSION=" + terminalTab + L")");
                return std::nullopt;
            }
        }

        RefMatch match = ResolveSessionRef(f, ref);
        if (match.index)
        {
            if (!match.note.empty())
            {
                Err(L"show: " + match.note);
            }
            return ShowTarget{ f.sessions[*match.index], true };
        }
        if (match.candidates.empty())
        {
            if (auto unrecorded = FindUnrecordedSession(f, ref, match.candidates))
            {
                return ShowTarget{ std::move(*unrecorded), false };
            }
        }
        if (match.candidates.empty())
        {
            Err(L"show: no session matches '" + ref + L"' (its id, the start of it, or a part of its title; agentmaster sessions lists the open ones)");
            return std::nullopt;
        }
        constexpr size_t kCandidatesShown = 20;
        Err(L"show: '" + ref + L"' is ambiguous, " + std::to_wstring(match.candidates.size()) + L" sessions match:");
        for (size_t i = 0; i < match.candidates.size() && i < kCandidatesShown; ++i)
        {
            Err(L"  " + match.candidates[i]);
        }
        if (match.candidates.size() > kCandidatesShown)
        {
            Err(L"  (+" + std::to_wstring(match.candidates.size() - kCandidatesShown) + L" more)");
        }
        return std::nullopt;
    }

    // Says on stderr why the asked turns are not there. Without a wait only: after one, the wait's own line says it.
    //   title          — the session's title.
    //   transcriptPath — its transcript ("" = none).
    //   turns, a       — what RenderAskedTurns found, and the flags that asked.
    // Throws std::bad_alloc only.
    void SayTurnsMissing(const std::wstring& title, const std::wstring& transcriptPath, const ShownTurns& turns, const Args& a)
    {
        if (!turns.rendered)
        {
            Err(transcriptPath.empty() ? L"show: '" + title + L"' has no transcript yet (it was never prompted)" :
                                         L"show: the transcript of '" + title + L"' could not be read: " + transcriptPath);
        }
        else if (a.turnNumber > 0)
        {
            Err(L"show: turn " + std::to_wstring(a.turnNumber) + L" does not exist: '" + title + L"' has " +
                (turns.facts.turnCount == 0 ? std::wstring{ L"no turn yet" } :
                                              std::to_wstring(turns.facts.turnCount) + (turns.facts.turnCount == 1 ? L" turn" : L" turns")));
        }
        else
        {
            Err(L"show: '" + title + L"' has no turn yet");
        }
    }

    // Says on stderr how a wait ended when the turn did not end by itself (its exit code says the same to a script).
    //   title        — the session's title.
    //   waited       — the wait's result.
    //   turnsMissing — the asked turns are not in the conversation; turns, a — as SayTurnsMissing's.
    // Throws std::bad_alloc only.
    void SayWaitEnded(const std::wstring& title, const WaitResult& waited, bool turnsMissing, const ShownTurns& turns, const Args& a)
    {
        const std::wstring took = std::to_wstring((waited.waitedMs + 500) / 1000) + L" s";
        switch (waited.outcome)
        {
        case CliShowTurns::WaitOutcome::TurnEnded:
            break;
        case CliShowTurns::WaitOutcome::NeedsYou:
            Err(L"show: '" + title + L"' waits on you (a question or a permission) after " + took);
            break;
        case CliShowTurns::WaitOutcome::NoClaude:
            Err(L"show: no claude runs '" + title + L"' (closed, a dormant tab, or its claude exited) after " + took);
            break;
        case CliShowTurns::WaitOutcome::TurnFailed:
            Err(L"show: the turn of '" + title + L"' failed after " + took + L": " + Trunc(waited.errorText, 300));
            break;
        case CliShowTurns::WaitOutcome::TimedOut:
        default:
        {
            // What the time ran out on: the asked turn not started yet, the asked turn still running, or (no turn asked)
            // the session still running.
            std::wstring what;
            if (a.turnNumber > 0)
            {
                const int count = turns.facts.turnCount;
                what = turnsMissing ? L": turn " + std::to_wstring(a.turnNumber) + L" has not started (" + std::to_wstring(count) + (count == 1 ? L" turn" : L" turns") + L" so far)" :
                                      L": turn " + std::to_wstring(a.turnNumber) + L" has not ended";
            }
            Err(L"show: timed out after " + took + what + L" (now " + waited.lastState + L")");
            break;
        }
        }
    }

    // `show`'s view for a person.
    //   f     — the fleet it is shown from (its time is "now").
    //   s     — the session.
    //   js    — JSession's full object of it, which every line below is made from: the two forms of the answer cannot differ.
    //   turns — RenderAskedTurns' answer, read only when `a` asked for turns.
    //   a     — the flags (which turns, at which level).
    // Throws std::bad_alloc only.
    void PrintSession(const Fleet& f, const SessionInfo& s, const json::Value& js, const ShownTurns& turns, const Args& a)
    {
        const bool codex = s.kind == AgentKind::Codex;
        const std::wstring title = js.StrAt(L"title");
        const std::wstring link = js.StrAt(L"linkState");

        OutLn(L"╾─ " + (title.empty() ? std::wstring{ L"(no title)" } : Trunc(title, 80)) + L" ──");
        OutLn(L"  id:        " + js.StrAt(L"id") + (codex ? L"   (Codex)" : L""));
        OutLn(L"  dir:       " + js.StrAt(L"workingDir") + (js.Find(L"liveCwd") ? L"   (live: " + js.StrAt(L"liveCwd") + L")" : L""));
        if (js.Find(L"inferredWorkingDir"))
        {
            // Present only when the inferred-workdir scan detected the session working somewhere
            // OTHER than its launch cwd (the record stores empty when they agree).
            OutLn(L"  works in:  " + js.StrAt(L"inferredWorkingDir"));
        }
        if (!js.StrAt(L"branch").empty())
        {
            OutLn(L"  branch:    " + js.StrAt(L"branch"));
        }
        OutLn(L"  state:     " + js.StrAt(L"state") +
              (js.Find(L"presence") ? L"   presence=" + js.StrAt(L"presence") : L"") +
              (js.BoolAt(L"turnInFlight") ? L"   (turn in flight)" : js.BoolAt(L"turnCutOff") ? L"   (its last turn was cut off)" : L""));
        if (js.Find(L"errorMessage"))
        {
            OutLn(L"  error:     " + Trunc(js.StrAt(L"errorMessage"), 300));
        }
        OutLn(L"  link:      " + link +
              (link == L"dormant" ? L" (its claude starts when the tab is shown)" : L"") +
              (js.Find(L"pid") ? L"   pid=" + std::to_wstring(js.U32At(L"pid")) : L"") +
              (js.Find(L"model") ? L"   " + js.StrAt(L"model") : L"") +
              (js.Find(L"effort") ? L" · " + js.StrAt(L"effort") : L""));
        if (js.BoolAt(L"managed"))
        {
            // The runner by the names the app shows; --json keeps the stored ones ("Off", "Full").
            const auto* counts = js.Find(L"queueCounts");
            const uint32_t pending = counts ? counts->U32At(L"pending") : 0u;
            OutLn(L"  runner:    " + std::wstring{ AutorunnerModeDisplayName(s.autorunner.mode) } +
                  (pending > 0 ? L"   (" + std::to_wstring(pending) + (pending == 1 ? L" prompt" : L" prompts") + L" queued)" : L""));
        }
        else
        {
            OutLn(L"  runner:    none (this profile has no record of the session)");
        }
        if (const auto* t = js.Find(L"timing"))
        {
            OutLn(L"  timing:    created " + AgoText(t->I64At(L"createdUnixMs"), f.nowMs) + L" · last activity " + AgoText(t->I64At(L"lastActivityUnixMs"), f.nowMs));
        }
        if (const auto* pl = js.Find(L"placement"))
        {
            OutLn(L"  placement: window " + pl->StrAt(L"windowId") + L" · tab " + std::to_wstring(pl->U32At(L"tabIndex")) +
                  (!pl->BoolAt(L"windowOpen") ? L" (that window is closed)" : pl->BoolAt(L"selected") ? L" (focused)" : L""));
        }
        if (const auto* act = js.Find(L"activity"))
        {
            OutLn(L"  activity:  " + std::to_wstring(act->U32At(L"messages")) + L" msgs · " + std::to_wstring(act->U32At(L"toolUses")) + L" tool calls");
        }
        if (js.Find(L"pendingInteractiveTool"))
        {
            OutLn(L"  ⚠ blocked on user — pending tool: " + js.StrAt(L"pendingInteractiveTool"));
        }
        if (js.Find(L"lastUserPrompt"))
        {
            OutLn(L"  you asked:  " + Trunc(js.StrAt(L"lastUserPrompt"), 120));
        }
        if (const auto* files = js.Find(L"filesTouched"); files && !files->arr.empty())
        {
            std::wstring fl;
            for (size_t i = 0; i < files->arr.size() && i < 6; ++i)
            {
                fl += (i ? L", " : L"") + Trunc(files->arr[i].AsStr(), 40);
            }
            OutLn(L"  files:     " + fl + (files->arr.size() > 6 ? L" (+" + std::to_wstring(files->arr.size() - 6) + L" more)" : L""));
        }
        if (codex)
        {
            OutLn(L"  (a Codex conversation is not read by this program: above is what the app saved about it)");
        }
        else if (js.StrAt(L"transcriptPath").empty())
        {
            OutLn(s.turnStartUnixMs || s.turnEndUnixMs ? L"  (its transcript is not on this computer any more)" : L"  (no conversation yet: it was never prompted)");
        }

        // recap — Claude Code's idle "away_summary" (the >5-min "what we did / what's next" synthesis)
        if (js.Find(L"recap"))
        {
            OutLn(L"");
            OutLn(L"  RECAP:");
            OutLn(L"    " + js.StrAt(L"recap")); // FULL recap — never truncated
        }

        if (const auto* queue = js.Find(L"autoTesting"); queue && !queue->arr.empty())
        {
            OutLn(L"");
            OutLn(L"  PROMPT QUEUE");
            for (const auto& prompt : queue->arr)
            {
                OutLn(L"    [" + prompt.StrAt(L"status") + L"/" + prompt.StrAt(L"origin") + L"] " + Trunc(prompt.StrAt(L"text"), 90));
            }
        }

        // conversation
        if (a.TurnsAsked())
        {
            // --last / --turn: the rendered turns REPLACE the last messages below (they hold the same ones, whole, per
            // turn). The heading says what was asked and how many turns the conversation has; the Markdown follows unindented,
            // exactly as Copy ▸ Transcript writes it, so it can be pasted or cited as it is ("### Turn 31").
            OutLn(L"");
            const int count = turns.facts.turnCount;
            const std::wstring inAll = std::to_wstring(count) + (count == 1 ? L" turn" : L" turns") + L" in the conversation";
            if (turns.found)
            {
                OutLn(L"  " + CliShowTurns::SectionTitle(a.lastTurns, a.turnNumber) + L" · " + inAll + L" · " + TurnsLevelName(a.level) + L" level");
                OutLn(L"");
                Out(turns.markdown);
            }
            else
            {
                // Reached only after a wait (without one, CmdShow prints no session for a missing turn): say what is not there yet.
                OutLn(L"  " + CliShowTurns::SectionTitle(a.lastTurns, a.turnNumber) + L": not there (" + (turns.rendered ? inAll : std::wstring{ L"no readable transcript" }) + L")");
            }
        }
        else if (const auto* conv = js.Find(L"conversation"); conv && !conv->arr.empty())
        {
            OutLn(L"");
            OutLn(L"  CONVERSATION (last " + std::to_wstring(conv->arr.size()) + (conv->arr.size() == 1 ? L" message)" : L" messages)"));
            for (const auto& message : conv->arr)
            {
                OutLn(message.StrAt(L"role") == L"user" ? L"  ▷ you:" : L"  ◆ claude:");
                OutLn(L"    " + Trunc(message.StrAt(L"text"), 600));
            }
        }
    }

    // `show`: one session in full, after a wait when --wait asks for one.
    //   f, a — the fleet and the flags.
    // Returns the exit code (CliShowTurns.h): a script reads from it whether, and why not, the answer is there. Throws
    // std::bad_alloc only.
    int CmdShow(const Fleet& f, const Args& a)
    {
        int noneExit = CliShowTurns::kExitNotFound;
        std::optional<ShowTarget> target = FindShowTarget(f, a, noneExit);
        if (!target)
        {
            return noneExit;
        }
        if (target->session.kind == AgentKind::Codex && (a.wait || a.TurnsAsked()))
        {
            Err(L"show: '" + target->session.title + L"' is a Codex session: --last, --turn and --wait read a claude's conversation");
            return CliShowTurns::kExitUsage;
        }

        // --wait: poll until a status event (the turn ended or failed, the session waits on the user, no claude runs it) or the
        // time runs out, then show the session as it is THEN — from a fresh fleet, so its state, heartbeat, placement and queue
        // are current, and from the profile's record as the app saved it meanwhile (an unrecorded session keeps its own, unless
        // the app took it over while this waited).
        std::optional<WaitResult> waited;
        Fleet after;
        const Fleet* shownFleet = &f;
        if (a.wait)
        {
            waited = WaitForStatusEvent(f, target->session, ResolveClaudeTranscriptPath(target->session.id), a);
            after = GatherFleet();
            shownFleet = &after;
            if (const auto it = after.sessionById.find(target->session.id); it != after.sessionById.end())
            {
                target->session = after.sessions[it->second];
                target->managed = true;
            }
        }
        const json::Value js = JSession(*shownFleet, target->session, true, a.tail, target->managed);

        // --last / --turn: the asked turns, from the transcript the session view resolved.
        ShownTurns turns;
        if (a.TurnsAsked())
        {
            turns = RenderAskedTurns(js.StrAt(L"transcriptPath"), a);
        }

        // The exit code (CliShowTurns.h): a wait's outcome when it waited; else 1 when the asked turns are not there (--turn K
        // beyond the conversation, --last before any entry, no readable transcript); else 0. A script reads WHY from it; the
        // reason in words goes to stderr, so stdout stays the output alone.
        const bool turnsMissing = a.TurnsAsked() && !turns.found;
        const int exitCode = waited ? CliShowTurns::ExitCodeFor(waited->outcome) : (turnsMissing ? CliShowTurns::kExitNotFound : CliShowTurns::kExitOk);
        const std::wstring title = js.StrAt(L"title");
        // One stderr line says why, never two: after a wait the wait's own line says it (with the turn's part in it), and the
        // turns section on stdout says "not there"; without a wait a missing turn gets its own line.
        if (waited)
        {
            SayWaitEnded(title, *waited, turnsMissing, turns, a);
        }
        else if (turnsMissing)
        {
            SayTurnsMissing(title, js.StrAt(L"transcriptPath"), turns, a);
        }

        if (a.json)
        {
            auto root = EnvelopeBase();
            root.Set(L"session", js);
            if (a.TurnsAsked())
            {
                root.Set(L"turns", JTurns(turns, a));
            }
            if (waited)
            {
                auto w = json::Value::MkObj();
                w.Set(L"seconds", json::Value::MkNum(a.waitSeconds)); // the limit asked; 0 = none
                w.Set(L"waitedMs", json::Value::MkNum(static_cast<double>(waited->waitedMs)));
                w.Set(L"outcome", json::Value::MkStr(CliShowTurns::OutcomeName(waited->outcome)));
                w.Set(L"state", json::Value::MkStr(waited->lastState)); // the derived state at the verdict
                w.Set(L"exitCode", json::Value::MkNum(exitCode));
                root.Set(L"wait", std::move(w));
            }
            EmitJson(root);
            return exitCode;
        }
        if (turnsMissing && !waited)
        {
            // The human view of a turn that is not there: nothing on stdout (a script captures only what exists), the reason on
            // stderr above, exit 1. After a wait the session view still prints: it says what the wait ended on.
            return exitCode;
        }
        PrintSession(*shownFleet, target->session, js, turns, a);
        return exitCode;
    }

    // ===== the session database (SESSIONS_DB.md §8.3) =====
    // `search`, `sql` and `sessdb` are clients of the profile's session-database service
    // (agentmaster-sessiondb.exe; the service is started when none runs). They read the database, not the live
    // fleet, so they skip GatherFleet. --json prints the service's answer as it came; otherwise a readable form.

    // A JSON scalar as one line of text (strings as they are, numbers, true/false, empty for null).
    std::wstring ScalarText(const json::Value& v)
    {
        switch (v.type)
        {
        case json::Value::Type::Str:
            return v.str;
        case json::Value::Type::Num:
        {
            wchar_t buf[40];
            if (v.num == static_cast<double>(static_cast<int64_t>(v.num)))
            {
                swprintf_s(buf, L"%lld", static_cast<long long>(v.num));
            }
            else
            {
                swprintf_s(buf, L"%.4g", v.num);
            }
            return buf;
        }
        case json::Value::Type::Bool:
            return v.boolean ? L"true" : L"false";
        case json::Value::Type::Null:
            return L"";
        default:
            return json::Dump(v);
        }
    }

    // search / sql / sessdb <status|stop|resync|rebuild>.
    //   verb  — the CLI verb.
    //   words — the positionals after it (the query words, or the sessdb sub-command).
    //   a     — the parsed flags (--json, --dir).
    // Returns the exit code: 0, 1 (the service failed or answered an error), 2 (usage).
    int CmdSessionDb(const std::wstring& verb, const std::vector<std::wstring>& words, const Args& a)
    {
        namespace Proto = SessionDbProtocol;
        std::wstring joined;
        for (const auto& w : words)
        {
            joined += (joined.empty() ? L"" : L" ") + w;
        }
        std::string method;
        json::Value params = json::Value::MkObj();
        uint32_t timeoutMs = 30000;
        if (verb == L"search")
        {
            method = std::string{ Proto::kSearch };
            if (!joined.empty())
            {
                params.Set(L"query", json::Value::MkStr(joined));
            }
            params.Set(L"limit", json::Value::MkNum(20));
            if (!a.dirFilter.empty())
            {
                params.Set(L"dir", json::Value::MkStr(a.dirFilter));
            }
        }
        else if (verb == L"sql")
        {
            if (joined.empty())
            {
                Err(L"usage: agentmaster sql \"SELECT ... FROM v_sessions ...\"");
                return 2;
            }
            method = std::string{ Proto::kSql };
            params.Set(L"query", json::Value::MkStr(joined));
            params.Set(L"limit", json::Value::MkNum(200));
        }
        else
        {
            const std::wstring sub = words.empty() ? std::wstring{ L"status" } : words[0];
            if (sub == L"status")
            {
                method = std::string{ Proto::kStatus };
                timeoutMs = 10000;
            }
            else if (sub == L"stop")
            {
                method = std::string{ Proto::kShutdown };
                timeoutMs = 10000;
            }
            else if (sub == L"resync")
            {
                method = std::string{ Proto::kResync };
                timeoutMs = 60u * 60u * 1000u; // a cold build takes minutes
            }
            else if (sub == L"rebuild")
            {
                method = std::string{ Proto::kRebuild };
                params.Set(L"index", json::Value::MkBool(true));
                timeoutMs = 60u * 60u * 1000u;
            }
            else
            {
                Err(L"usage: agentmaster sessdb [status | stop | resync | rebuild]");
                return 2;
            }
        }
        SessionDb::ServiceClient client{ AgentmasterStateDir() };
        std::wstring err;
        // `stop` must not start a service only to stop it.
        if (!client.Connect(method != Proto::kShutdown, 20000, err))
        {
            Err(L"agentmaster: " + err);
            return 1;
        }
        std::string answer;
        if (!client.Call(method, Profiles::detail::WideToUtf8(json::Dump(params)), answer, timeoutMs, err))
        {
            Err(L"agentmaster: " + err);
            return 1;
        }
        const auto env = json::Parse(Profiles::detail::Utf8ToWide(answer));
        if (!env)
        {
            Err(L"agentmaster: the session database sent an unreadable answer");
            return 1;
        }
        if (const json::Value* e = env->Find(L"error"))
        {
            Err(L"agentmaster: " + e->StrAt(L"message", L"failed"));
            return 1;
        }
        const json::Value* r = env->Find(L"result");
        if (!r)
        {
            return 0;
        }
        if (a.json)
        {
            return EmitJson(*r);
        }
        if (verb == L"search")
        {
            OutLn(ScalarText(r->Find(L"matched") ? *r->Find(L"matched") : json::Value{}) + L" of " +
                  ScalarText(r->Find(L"searched") ? *r->Find(L"searched") : json::Value{}) + L" session(s) match (" + r->StrAt(L"window") + L")");
            if (const json::Value* rows = r->Find(L"rows"); rows && rows->type == json::Value::Type::Arr)
            {
                for (const auto& row : rows->arr)
                {
                    std::wstring head = row.StrAt(L"id") + L"  " + row.StrAt(L"active") + L"  " + row.StrAt(L"match");
                    if (row.Find(L"hits"))
                    {
                        head += L" " + ScalarText(*row.Find(L"hits"));
                    }
                    OutLn(head + L"  " + row.StrAt(L"title"));
                    OutLn(L"    " + row.StrAt(L"dir") + (row.StrAt(L"branch").empty() ? L"" : L"  [" + row.StrAt(L"branch") + L"]"));
                    if (const json::Value* sn = row.Find(L"snippets"); sn && sn->type == json::Value::Type::Arr)
                    {
                        for (const auto& s : sn->arr)
                        {
                            OutLn(L"    \x00B7 " + s.StrAt(L"ref") + L" " + s.StrAt(L"role") + L": " + s.StrAt(L"text"));
                        }
                    }
                }
            }
            if (r->Find(L"next"))
            {
                OutLn(L"(more rows: --json shows the cursor)");
            }
            if (!r->StrAt(L"note").empty())
            {
                OutLn(L"note: " + r->StrAt(L"note"));
            }
            return 0;
        }
        if (verb == L"sql")
        {
            std::wstring line;
            if (const json::Value* cols = r->Find(L"columns"); cols && cols->type == json::Value::Type::Arr)
            {
                for (const auto& c : cols->arr)
                {
                    line += (line.empty() ? L"" : L"\t") + c.StrAt(L"name");
                }
            }
            OutLn(line);
            if (const json::Value* rows = r->Find(L"rows"); rows && rows->type == json::Value::Type::Arr)
            {
                for (const auto& row : rows->arr)
                {
                    line.clear();
                    for (size_t i = 0; i < row.arr.size(); ++i)
                    {
                        line += (i ? L"\t" : L"") + ScalarText(row.arr[i]);
                    }
                    OutLn(line);
                }
            }
            if (r->BoolAt(L"truncated"))
            {
                OutLn(L"(truncated)");
            }
            return 0;
        }
        // sessdb: one "key: value" line per member.
        for (const auto& [k, v] : r->members)
        {
            OutLn(k + L": " + (v.type == json::Value::Type::Obj || v.type == json::Value::Type::Arr ? json::Dump(v) : ScalarText(v)));
        }
        return 0;
    }

    // Prints what the program can do: the answer to `--help`, `help`, and the program started by itself with nothing after it.
    // Returns 0. Throws std::bad_alloc only.
    int Usage()
    {
        OutLn(L"agentmaster — query the Claude session fleet (CLI.md)");
        OutLn(L"");
        OutLn(L"usage: agentmaster <verb> [args] [--json]");
        OutLn(L"  show <ref>              one session in full; <ref> = its id, the start of it, or a part of its title");
        OutLn(L"  show --self             the session this command runs in");
        OutLn(L"       --tail N           its last N messages (default 8, 0 = none)");
        OutLn(L"       --last [N]         its N newest turns instead (default 1), rendered like Copy > Transcript (also --last-turn)");
        OutLn(L"       --turn K           only Turn K instead; exit 1 when the conversation has no Turn K");
        OutLn(L"       --minimal | --compact | --full | --max   the turns' level (default: every call on one line)");
        OutLn(L"       --no-agents --utc  the turns without agents' entries / with times in UTC");
        OutLn(L"       --wait [SECONDS]   first wait for a status event: the turn ended (0) or failed (6), the session needs you (4),");
        OutLn(L"                          no claude runs it (5), or the time ran out (3); default 600 s, 0 = no limit");
        OutLn(L"  sessions [--archived]   the sessions a claude runs; --archived: every saved one [--state S] [--dir D]");
        OutLn(L"                          S = running, waiting, approval, idle, error, done or archived; D = a part of the folder");
        OutLn(L"  tabs [--window W]       every tab of every saved window, the open windows first; W = a part of its id or name");
        OutLn(L"  windows [--window W]    the same; with --json also each window's Agent Manager selection");
        OutLn(L"  external                running claudes that this profile has no record of (another program's, another install's)");
        OutLn(L"  list                    all of it: windows, sessions [--state S] [--dir D] [--archived], external");
        OutLn(L"  search <words> [--dir D] every Claude session on this computer, from the session database");
        OutLn(L"  sql \"<SELECT ...>\"      one read-only query over the database's views (v_sessions, v_messages, ...)");
        OutLn(L"  sessdb [status|stop|resync|rebuild]  the session database service");
        OutLn(L"");
        OutLn(L"global: --json  --profile <dir>  --instance dev|release  --help (-h -? /?)  --version (-v)");
        OutLn(L"exit:   0 ok · 1 no match, ambiguous, or no such turn · 2 usage");
        OutLn(L"        show --wait: 3 timed out, 4 needs you, 5 no claude, 6 the turn failed");
        OutLn(L"");
        // The rule the launcher and the app apply (CliDispatch.h): this text is what `agentmaster --help` prints now, so
        // it says where every other command line goes, as Windows Terminal's help box did.
        OutLn(L"Windows Terminal's own commands and flags go to the app: `agentmaster` opens a window,");
        OutLn(L"`agentmaster nt -d <dir>` a tab, `agentmaster nt <program>` a tab that runs a program.");
        return 0;
    }

    // Prints the versions. Line 1 stays exactly what scripts have read since schema 1; the app's follows when it is known.
    // Returns 0. Throws std::bad_alloc only.
    int Version()
    {
        OutLn(L"agentmaster-cli schema " + std::to_wstring(kSchemaVersion));
        if (const auto app = AppVersionLine(); !app.empty())
        {
            OutLn(app);
        }
        return 0;
    }

    // ===== the command line =================================================================

    // A path as this program's current folder reads it: absolute, `.` and `..` resolved, no separator at its end.
    //   path — the path as typed.
    // Returns the absolute path, or `path` itself when Windows cannot read it. Throws std::bad_alloc only.
    std::wstring AbsolutePath(const std::wstring& path)
    {
        const DWORD need = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
        std::wstring full(need, L'\0');
        const DWORD got = need == 0 ? 0 : ::GetFullPathNameW(path.c_str(), need, full.data(), nullptr);
        if (got == 0 || got >= need)
        {
            return path;
        }
        full.resize(got);
        while (full.size() > 3 && full.back() == L'\\') // not the root's: "C:\" without it is another folder
        {
            full.pop_back();
        }
        return full;
    }

    // Whether a folder is there. A profile folder is asked for before it is used: the engine CREATES the one it is told to read
    // (AgentmasterStateDir), so a mistyped `--profile` left an empty profile behind and answered for it.
    //   path — the folder.
    // Returns the answer. Throws nothing.
    bool FolderExists(const std::wstring& path) noexcept
    {
        const DWORD attributes = ::GetFileAttributesW(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }

    // Whether a `--dir` value is a folder seen from here (`.`, `..`, `.\x`, `../x`) and not a part of a path (`.claude`, `src`).
    //   dir — the value as typed.
    // Returns the answer. Throws nothing.
    bool StartsAtCurrentFolder(std::wstring_view dir) noexcept
    {
        const size_t dots = std::min(dir.find_first_not_of(L'.'), dir.size()); // npos: nothing but dots
        return (dots == 1 || dots == 2) && (dots == dir.size() || dir[dots] == L'/' || dir[dots] == L'\\');
    }

    // The profile folder an install uses, as that install finds it: the one its user picked (the home map names it by the
    // install's package), else its default one, which is all that `--instance` knew before 2026-12-25.
    //   dev — true: the dev install's; false: the release one's.
    // Returns the folder, which need not be there. Throws std::bad_alloc only.
    std::wstring ProfileDirOfInstance(bool dev)
    {
        const std::wstring_view family = dev ? std::wstring_view{ L"AgentmasterDev_" } : std::wstring_view{ L"Agentmaster_" };
        for (const auto& [package, folder] : Profiles::ReadChoiceFile(Profiles::ChoiceFilePath()))
        {
            if (!folder.empty() && IStartsWith(package, family))
            {
                return folder;
            }
        }
        return dev ? Profiles::DefaultDevProfileDir() : Profiles::DefaultReleaseProfileDir();
    }

    // What was typed (ReadCommandLine).
    struct CommandLine
    {
        Args args;
        std::vector<std::wstring> words; // the verb and the words after it (`show`'s stand joined in Args::ref too)
        std::wstring profileDir; // the profile folder that --profile or --instance names; "" = this install's own
    };

    // One flag that only some verbs read.
    struct FlagUse
    {
        const wchar_t* flag;
        bool given;
        std::wstring_view verbs; // the verbs that read it, a blank before and after each
    };

    // Reads the command line. Everything wrong with it is said on stderr here, before the fleet is looked at: a flag or a value
    // nobody knows, a flag this verb does not read, two that ask different things. Let through, each of them answered some other
    // question, with exit code 0 (`tabs --state waiting` listed every tab), and a script has no way to see that.
    //   argc, argv — wmain's.
    //   line       — receives what was typed.
    // Returns the exit code when that was all (help, the version, a mistake), or nullopt to go on. Throws std::bad_alloc only.
    std::optional<int> ReadCommandLine(int argc, wchar_t** argv, CommandLine& line)
    {
        Args& a = line.args;
        bool tailGiven = false;
        bool archivedGiven = false;
        for (int i = 1; i < argc; ++i)
        {
            const std::wstring arg = argv[i];
            // The value of a flag that needs one. A missing one, an empty one (a script's unset variable) and the next flag are
            // refused: read as "no filter", each answered for the whole fleet.
            const auto value = [&](std::wstring& into) {
                const std::wstring_view given = i + 1 < argc ? std::wstring_view{ argv[i + 1] } : std::wstring_view{};
                if (CliRules::TrimSpace(given).empty() || given.substr(0, 2) == L"--")
                {
                    Err(arg + L" needs a value");
                    return false;
                }
                into = given;
                ++i;
                return true;
            };
            std::wstring text; // the value, for the flags that take one
            if (arg == L"--json")
            {
                a.json = true;
            }
            else if (arg == L"--self")
            {
                a.self = true;
            }
            else if (arg == L"--archived")
            {
                a.archived = true;
                archivedGiven = true;
            }
            else if (arg == L"--offline")
            {
                // Reserved for the day this program asks the running app (CLI.md §9). Everything it says is read offline today.
            }
            else if (arg == L"--tail")
            {
                if (!value(text))
                {
                    return CliShowTurns::kExitUsage;
                }
                const auto count = text == L"0" ? std::optional<int>{ 0 } : CliShowTurns::ParsePositiveCount(text, CliShowTurns::kMaxTurnNumber);
                if (!count)
                {
                    Err(L"--tail needs a number of messages, 0 for none (got '" + text + L"')");
                    return CliShowTurns::kExitUsage;
                }
                a.tail = *count;
                tailGiven = true;
            }
            else if (arg == L"--state")
            {
                if (!value(text))
                {
                    return CliShowTurns::kExitUsage;
                }
                const auto state = CliRules::ParseState(text);
                if (!state)
                {
                    Err(L"--state '" + text + L"': no such state. It is running, waiting, approval, idle, error, done or archived");
                    return CliShowTurns::kExitUsage;
                }
                a.stateFilter = *state;
                a.archived = a.archived || *state == L"Archived"; // without the closed sessions, asking for them finds none
            }
            else if (arg == L"--dir")
            {
                if (!value(a.dirFilter))
                {
                    return CliShowTurns::kExitUsage;
                }
                if (StartsAtCurrentFolder(a.dirFilter))
                {
                    a.dirFilter = AbsolutePath(a.dirFilter); // a part of a path is what is looked for, and "." is in most of them
                }
            }
            else if (arg == L"--window")
            {
                if (!value(a.windowFilter))
                {
                    return CliShowTurns::kExitUsage;
                }
            }
            else if (arg == L"--profile" || arg == L"--instance")
            {
                if (!value(text))
                {
                    return CliShowTurns::kExitUsage;
                }
                if (!line.profileDir.empty())
                {
                    Err(L"--profile and --instance each name the profile: give one of them, once");
                    return CliShowTurns::kExitUsage;
                }
                if (arg == L"--profile")
                {
                    line.profileDir = AbsolutePath(text);
                }
                else
                {
                    const auto dev = CliRules::ParseInstanceIsDev(text);
                    if (!dev)
                    {
                        Err(L"--instance '" + text + L"': no such install. It is dev or release");
                        return CliShowTurns::kExitUsage;
                    }
                    line.profileDir = ProfileDirOfInstance(*dev);
                }
                if (!FolderExists(line.profileDir))
                {
                    Err(arg + L" " + text + L": there is no profile folder " + line.profileDir);
                    return CliShowTurns::kExitUsage;
                }
            }
            else if (arg == L"--last" || arg == L"--last-turn")
            {
                // `show`'s newest turns. The count is OPTIONAL, so only an all-digit token right after `--last` is taken as it
                // (CliShowTurns::ParsePositiveCount): `--last kvnode` leaves "kvnode" to be the ref. `--last-turn` takes none.
                a.lastTurns = 1;
                if (arg == L"--last" && i + 1 < argc)
                {
                    if (const auto count = CliShowTurns::ParsePositiveCount(argv[i + 1], CliShowTurns::kMaxTurnNumber))
                    {
                        a.lastTurns = *count;
                        ++i;
                    }
                }
            }
            else if (arg == L"--turn")
            {
                // `show`'s one turn by its number; the number is required (a missing or bad one is a usage error, never a ref).
                text = i + 1 < argc ? argv[++i] : L"";
                const auto number = CliShowTurns::ParsePositiveCount(text, CliShowTurns::kMaxTurnNumber);
                if (!number)
                {
                    Err(L"--turn needs a turn number, 1 or more (got '" + text + L"')");
                    return CliShowTurns::kExitUsage;
                }
                a.turnNumber = *number;
            }
            else if (arg == L"--minimal" || arg == L"--compact" || arg == L"--full" || arg == L"--max")
            {
                // The level of `show`'s turns: one at a time, as transcript_turns.py's mutually exclusive level flags.
                if (a.levelGiven)
                {
                    Err(L"one level at a time: --minimal, --compact, --full or --max");
                    return CliShowTurns::kExitUsage;
                }
                a.levelGiven = true;
                a.level = arg == L"--minimal" ? TurnsLevel::Minimal :
                          arg == L"--compact" ? TurnsLevel::Compact :
                          arg == L"--full"    ? TurnsLevel::Full :
                                                TurnsLevel::Max;
            }
            else if (arg == L"--no-agents")
            {
                a.noAgents = true;
            }
            else if (arg == L"--utc")
            {
                a.utc = true;
            }
            else if (arg == L"--wait")
            {
                // `show --wait [SECONDS]`: the limit is OPTIONAL, read like --last's count (0 = no limit).
                a.wait = true;
                a.waitSeconds = CliShowTurns::kDefaultWaitSeconds;
                if (i + 1 < argc)
                {
                    if (const auto seconds = CliShowTurns::ParseWaitSeconds(argv[i + 1]))
                    {
                        a.waitSeconds = *seconds;
                        ++i;
                    }
                }
            }
            else if (arg == L"--help" || arg == L"-h" || arg == L"-?" || arg == L"/?")
            {
                // Every help token the launcher and the app send here (CliDispatch.h kHelpOrVersionTokens). `/?` has no
                // leading '-', so without this test it would pass the unknown-flag check below and be read as a verb.
                return Usage();
            }
            else if (arg == L"--version" || arg == L"-v")
            {
                return Version();
            }
            else if (!arg.empty() && arg[0] == L'-')
            {
                Err(L"unknown flag: " + arg + L" (agentmaster --help lists them)");
                return CliShowTurns::kExitUsage;
            }
            else
            {
                line.words.push_back(arg);
            }
        }

        constexpr std::wstring_view kVerbs = L"show, list, sessions, tabs, windows, external, search, sql, sessdb";
        if (argc <= 1)
        {
            return Usage();
        }
        if (line.words.empty() && !a.self)
        {
            Err(L"agentmaster: flags alone say nothing: which verb? " + std::wstring{ kVerbs } + L" (agentmaster --help)");
            return CliShowTurns::kExitUsage;
        }
        a.verb = line.words.empty() ? std::wstring{ L"show" } : line.words.front(); // `agentmaster --self`: what else could it ask
        for (wchar_t& c : a.verb)
        {
            c = c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c - L'A' + L'a') : c; // the launcher takes a verb in any case too
        }
        if (a.verb == L"help")
        {
            return Usage();
        }
        if (a.verb == L"version")
        {
            return Version();
        }
        if (a.verb == L"restore" || a.verb == L"archive")
        {
            Err(L"agentmaster " + a.verb + L" does not exist yet: this program only reads. Resume and close sessions in the app");
            return CliShowTurns::kExitUsage;
        }
        if (!CliDispatch::IsCliVerb(a.verb))
        {
            const auto blank = a.verb.find(L' ');
            if (blank != std::wstring::npos && CliDispatch::IsCliVerb(a.verb.substr(0, blank)))
            {
                Err(L"agentmaster: '" + line.words.front() + L"' came as one word: leave out the quotes around it");
                return CliShowTurns::kExitUsage;
            }
            Err(L"agentmaster: unknown verb '" + line.words.front() + L"'. Verbs: " + std::wstring{ kVerbs } + L" (agentmaster --help)");
            Err(L"To open a tab that runs a program: agentmaster nt " + line.words.front());
            return CliShowTurns::kExitUsage;
        }

        if (a.verb == L"show")
        {
            for (size_t i = 1; i < line.words.size(); ++i)
            {
                a.ref += (i > 1 ? L" " : L"") + line.words[i]; // a title typed without quotes comes as several words
            }
        }
        else if (line.words.size() > 1 && a.verb != L"search" && a.verb != L"sql" && a.verb != L"sessdb")
        {
            Err(L"agentmaster " + a.verb + L" takes flags only (got '" + line.words[1] + L"'). One session: agentmaster show " + line.words[1]);
            return CliShowTurns::kExitUsage;
        }

        const FlagUse uses[] = {
            { L"--self", a.self, L" show " },
            { L"--tail", tailGiven, L" show " },
            { L"--state", !a.stateFilter.empty(), L" sessions list " },
            { L"--archived", archivedGiven, L" sessions list " },
            { L"--dir", !a.dirFilter.empty(), L" sessions list search " },
            { L"--window", !a.windowFilter.empty(), L" tabs windows " },
        };
        for (const auto& use : uses)
        {
            if (use.given && use.verbs.find(L" " + a.verb + L" ") == std::wstring_view::npos)
            {
                Err(std::wstring{ use.flag } + L" says nothing to " + a.verb + L", only to:" + std::wstring{ use.verbs });
                return CliShowTurns::kExitUsage;
            }
        }

        // `show`'s turn and wait flags belong to `show` alone, and some combinations ask two things at once.
        const bool turnShaping = a.levelGiven || a.noAgents || a.utc;
        if (a.verb != L"show" && (a.TurnsAsked() || turnShaping || a.wait))
        {
            Err(L"--last, --turn, --minimal/--compact/--full/--max, --no-agents, --utc and --wait are show's: agentmaster show <ref> --last");
            return CliShowTurns::kExitUsage;
        }
        if (a.lastTurns > 0 && a.turnNumber > 0)
        {
            Err(L"--last and --turn pick turns two ways: give one");
            return CliShowTurns::kExitUsage;
        }
        if (turnShaping && !a.TurnsAsked())
        {
            Err(L"a level, --no-agents and --utc shape the printed turns: add --last [N] or --turn K");
            return CliShowTurns::kExitUsage;
        }
        if (a.wait && a.self)
        {
            // This session's own turn runs until this command returns: a wait on it could only time out.
            Err(L"--wait with --self would wait for the turn that runs this command: name another session");
            return CliShowTurns::kExitUsage;
        }
        if (a.verb == L"show")
        {
            const bool named = !CliRules::CleanReference(a.ref).empty();
            if (named && a.self)
            {
                Err(L"show: '" + a.ref + L"' and --self name two sessions: give one");
                return CliShowTurns::kExitUsage;
            }
            if (!named && !a.self)
            {
                Err(L"show: which session? Its id, the start of it, or a part of its title; --self is the one this command runs in");
                return CliShowTurns::kExitUsage;
            }
        }
        return std::nullopt;
    }
}

// The program: reads the command line, picks the profile, gathers the fleet once and lets one verb answer from it.
//   argc, argv — the arguments as the C runtime split them; the launcher passes on what the user typed, unchanged.
// Returns the exit code (CLI.md §5): 0 answered, 1 nothing to show or an incomplete answer, 2 a usage error, 3-6 `show --wait`'s.
int wmain(int argc, wchar_t** argv)
{
    // FIRST, before anything is printed: this CLI may be the all-users install's (Windows puts the machine PATH before
    // the user's own, so `agentmaster-cli` in any terminal finds the shared copy first). A user who has an install of
    // their own gets THAT copy's CLI, on this console, with its exit code (InstallHandoff.h).
    if (int forwardedExit = 0; ::Agentmaster::InstallHandoff::ForwardCliToUserInstall(forwardedExit))
    {
        return forwardedExit;
    }

    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
    // Emit UTF-8; make a real console interpret our bytes correctly (no effect when piped).
    const ConsoleUtf8Output consoleOutput;

    CommandLine line;
    if (const auto done = ReadCommandLine(argc, argv, line))
    {
        return *done;
    }
    const Args& a = line.args;

    // Profile targeting MUST happen before any state read (ResolveProfileDir caches once).
    // Precedence (highest first; CLI.md §7):
    //   1. --profile <dir> / --instance dev|release        (explicit override)
    //   2. MSIX package identity                            (a packaged dev exe -> dev profile,
    //                                                        release -> release; any inherited
    //                                                        AGENTMASTER_PROFILE is CLEARED, then
    //                                                        ResolveProfileDir decides by identity)
    //   3. inherited AGENTMASTER_PROFILE env (unpackaged)   (an agent INSIDE an app tab targets
    //                                                        its own instance automatically)
    //   4. compile-time brand (AGENTMASTER_DEV)             (an UNPACKAGED DEV-identity build run
    //                                                        OUTSIDE any app defaults to
    //                                                        ~/.agentmaster-dev; a release-identity
    //                                                        build has no brand since 2026-10-23)
    //   5. ResolveProfileDir as the app resolves it         (the exe folder's profile.path, a
    //                                                        portable's own profile, the home map,
    //                                                        else ~/.agentmaster: the profile of the
    //                                                        app installed beside this CLI)
    if (!line.profileDir.empty())
    {
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", line.profileDir.c_str());
    }
    else if (IsPackaged())
    {
        // Packaged: OUR package identity is the authoritative "which install am I" signal — the user
        // chose it by typing `agentmasterdev` vs `agentmaster`. CLEAR any AGENTMASTER_PROFILE
        // inherited from a shell hosted in the OTHER instance, so ResolveProfileDir resolves via
        // GetCurrentPackageFamilyName + the saved choice (dev exe -> dev profile, release ->
        // release), never the ambient env. The saved custom-folder choice (the picker) still wins —
        // it lives in .agentmaster.profiles keyed by identity, which that resolution consults.
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", nullptr);
    }
#ifdef AGENTMASTER_DEV
    else if (EnvVar(L"AGENTMASTER_PROFILE").empty())
    {
        // Unpackaged dev build with no inherited profile — default to the dev profile so "the binary
        // targets its build type". (A packaged build never reaches here; identity handled it above.)
        const auto home = EnvVar(L"USERPROFILE");
        if (!home.empty())
        {
            ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", (home + L"\\.agentmaster-dev").c_str());
        }
    }
#endif

    // The session database's verbs read the database, not the live fleet (SESSIONS_DB.md §8.3).
    if (a.verb == L"search" || a.verb == L"sql" || a.verb == L"sessdb")
    {
        return CmdSessionDb(a.verb, std::vector<std::wstring>(line.words.begin() + 1, line.words.end()), a);
    }

    // The profile is decided by now: judge question tools by ITS list before any transcript is read (DeriveState).
    ApplyProfileQuestionTools();
    const Fleet fleet = GatherFleet(/*everyTranscript*/ a.verb == L"sessions" || a.verb == L"list" || a.verb == L"external");
    // For every verb: a wrong profile and a store nobody could read both look like an empty fleet.
    const StoreProblem problem = fleet.sessions.empty() ? SavedSessionsProblem(AgentmasterStateDir()) : StoreProblem{};
    if (!problem.text.empty())
    {
        Err(L"agentmaster: " + problem.text);
    }

    int exitCode = CliShowTurns::kExitOk;
    if (a.verb == L"show")
    {
        exitCode = CmdShow(fleet, a);
    }
    else if (a.verb == L"list")
    {
        exitCode = CmdList(fleet, a);
    }
    else if (a.verb == L"sessions")
    {
        exitCode = CmdSessions(fleet, a);
    }
    else if (a.verb == L"tabs")
    {
        exitCode = CmdTabs(fleet, a);
    }
    else if (a.verb == L"windows")
    {
        exitCode = CmdWindows(fleet, a);
    }
    else if (a.verb == L"external")
    {
        exitCode = CmdExternal(fleet, a);
    }
    else
    {
        // A verb the launcher sends here (CliDispatch::kCliVerbs) without a command above: the two must change together.
        Err(L"agentmaster: '" + a.verb + L"' is not built into this version");
        exitCode = CliShowTurns::kExitUsage;
    }
    // An answer without the sessions that could not be read is printed, but it is no success: a script must not take it for the
    // whole truth.
    return exitCode == CliShowTurns::kExitOk && problem.unread ? CliShowTurns::kExitNotFound : exitCode;
}
