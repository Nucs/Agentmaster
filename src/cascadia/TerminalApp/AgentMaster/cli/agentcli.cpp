// SPDX-FileCopyrightText: 2026 Eli Belash <elibelash@gmail.com>
// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Agentmaster — the commandline introspection tool (doc/agentmaster/CLI.md).
//
// P1: read-only introspection. A console-subsystem binary that links ONLY the pure-C++ engine
// units (no WinRT, no TerminalAppLib) and reconstructs "what's going on" from state that ALWAYS
// exists — the persisted profile (sessions.json / windows/<id>.json), the live process table
// (ProcessInspect PEB reads), the Claude transcripts (TranscriptStore / ProcessInspect), and
// claude's own presence heartbeat (~/.claude/sessions/<pid>.json). It depends on no live
// responder, so it works whether or not the app is running — the Fleet Observer's pull model
// (OBSERVER.md), run one-shot from a separate process.
//
// Verbs: show <ref> | list | sessions | tabs | windows | external   (+ --self / --json), and the session database's
// search | sql | sessdb (SESSIONS_DB.md §8.3). `show` also prints a session's newest turns or one turn by its number
// (--last [N] / --turn K, rendered by the app's own TranscriptTurns — the text of Copy ▸ Transcript) and can wait for a
// status event first (--wait [SECONDS]: the turn ended, the session needs the user, or no claude runs it; CliShowTurns.h).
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
#include <vector>

#include "../Activity.h"
#include "../ClaudeSpawn.h"
#include "../CliShowTurns.h" // `show --last [N] | --turn K | --wait`: the counts, the wait's verdicts and exit codes (pure)
#include "../Json.h"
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
    constexpr int kSchemaVersion = 2; // v2: keys renamed in the Auto Testing rename (autopilot->autorunner, autopilotDetail->autorunnerDetail, flightPlan->autoTesting)
    constexpr size_t kTailBytes = 131072; // transcript tail read for state + last reply (~128 KiB)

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

    // ===== time =============================================================================

    int64_t NowUnixMs()
    {
        FILETIME ft{};
        ::GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER u{};
        u.LowPart = ft.dwLowDateTime;
        u.HighPart = ft.dwHighDateTime;
        return static_cast<int64_t>(u.QuadPart / 10000ULL) - 11644473600000LL;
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
               ::CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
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

    struct TabPlacement
    {
        int windowIdx{ -1 };
        int tabIdx{ -1 };
        bool selected{ false };
        std::wstring color;
    };

    struct Fleet
    {
        int64_t nowMs{};
        std::vector<SessionInfo> sessions; // managed (sessions.json)
        std::vector<WindowRecord> windows; // windows/*.json
        std::vector<SessionPresenceRow> presence;
        std::vector<LiveClaude> live; // process survey
        std::unordered_map<std::wstring, size_t> sessionById; // id -> index into sessions
        std::unordered_map<std::wstring, size_t> liveById; // id -> index into live
        std::unordered_map<std::wstring, TabPlacement> placeById; // id -> window/tab placement
    };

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
            }
            live.push_back(std::move(lc));
        }
        return live;
    }

    Fleet GatherFleet()
    {
        Fleet f;
        f.nowMs = NowUnixMs();
        f.sessions = LoadSessions();
        f.windows = LoadWindowRecords();
        f.presence = ReadSessionPresence();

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
                if (t.kind == TabKind::Claude && !t.sessionId.empty())
                {
                    TabPlacement p;
                    p.windowIdx = wi;
                    p.tabIdx = ti;
                    p.color = t.tabColor;
                    p.selected = IEquals(w.selectedSessionId, t.sessionId);
                    f.placeById[t.sessionId] = p;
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

    struct DerivedState
    {
        std::wstring state; // Running / WaitingForInput / NeedsApproval / Idle / Archived
        std::wstring presence; // raw heartbeat
        bool turnInFlight{ false };
        std::wstring lastAssistant; // where the conversation left off
        std::wstring recap; // Claude Code's idle "away_summary" recap (the >5-min "what we did / next")
        std::wstring lastStopReason;
        std::wstring pendingTool; // an unanswered interactive tool (AskUserQuestion, or a listed question tool — ApplyProfileQuestionTools) => NeedsApproval
        std::vector<std::wstring> lastTurnTools;
    };

    struct Turn
    {
        std::wstring role; // "user" | "assistant"
        std::wstring text;
        std::wstring stop; // assistant only
        std::wstring tool; // assistant only (interactive tool name)
    };

    // Parse the transcript tail once: derive state (presence-primary, transcript-refined) and the
    // ordered recent turns. `transcriptPath` empty / unreadable => only presence/alive drive state.
    DerivedState DeriveState(const std::wstring& transcriptPath, std::wstring_view presence, bool alive, std::vector<Turn>* outTurns, size_t tailBytes = kTailBytes)
    {
        DerivedState d;
        d.presence = presence;

        std::wstring lastStop;
        std::wstring pendingTool;
        bool interrupted = false;

        if (!transcriptPath.empty())
        {
            const auto chunk = ReadFileTail(transcriptPath, tailBytes);
            if (!chunk.empty())
            {
                const auto parsed = ParseTranscriptDelta(chunk);
                d.recap = parsed.recap; // Claude Code's idle recap (away_summary), normalized; "" if none in the tail
                for (const auto& ev : parsed.events)
                {
                    if (ev.kind == TranscriptEvent::Kind::Assistant)
                    {
                        if (!ev.text.empty())
                        {
                            d.lastAssistant = ev.text;
                        }
                        lastStop = ev.stopReason;
                        if (!ev.toolName.empty())
                        {
                            pendingTool = ev.toolName;
                            d.lastTurnTools.push_back(ev.toolName);
                        }
                        // Only record assistant turns that carry human-readable TEXT — a pure
                        // tool_use / thinking line has empty text and would just be blank noise in
                        // the conversation view.
                        if (outTurns && !ev.text.empty())
                        {
                            outTurns->push_back({ L"assistant", ev.text, ev.stopReason, ev.toolName });
                        }
                    }
                    else if (ev.kind == TranscriptEvent::Kind::UserPrompt)
                    {
                        if (IsUserInterruptMarker(ev.text))
                        {
                            interrupted = true;
                        }
                        else
                        {
                            // a fresh human turn starts: clear the prior turn's tail facts
                            interrupted = false;
                            lastStop.clear();
                            pendingTool.clear();
                            d.lastTurnTools.clear();
                            if (outTurns)
                            {
                                outTurns->push_back({ L"user", ev.text, L"", L"" });
                            }
                        }
                    }
                    else if (ev.kind == TranscriptEvent::Kind::ToolResult)
                    {
                        // a (non-interactive) tool completed
                        pendingTool.clear();
                    }
                }
            }
        }

        d.lastStopReason = lastStop;
        d.pendingTool = pendingTool;
        d.turnInFlight = !IsTerminalStopReason(lastStop) && !interrupted;

        if (!alive)
        {
            d.state = L"Archived";
            return d;
        }
        const bool blockedOnUser = !pendingTool.empty() && IsInteractiveTool(pendingTool);
        if (presence == L"busy")
        {
            // HOOKS.md "Question tools": a listed question tool (an MCP tool such as AskUserHtmlQuestion) keeps claude's
            // heartbeat on "busy" for the whole question, so "busy" over a pending call of one is that call waiting for
            // the user — NeedsApproval, as the app's recon-block reads it. Not for AskUserQuestion: its live heartbeat
            // reads "waiting" (below), and its call line is written only once answered, so a pending one under "busy"
            // is a stale line and the session is Running, as before. (A one-shot read cannot tell a listed call left by
            // a claude that died from an open one; the app's scanner can: ScanState::pendingCallUnderWork.)
            const bool listedQuestionPending = blockedOnUser && pendingTool != kBuiltInQuestionTool;
            d.state = listedQuestionPending ? L"NeedsApproval" : L"Running";
        }
        else if (presence == L"waiting")
        {
            d.state = blockedOnUser ? L"NeedsApproval" : L"WaitingForInput";
        }
        else if (presence == L"idle" || presence == L"shell")
        {
            d.state = blockedOnUser ? L"NeedsApproval" : L"Idle";
        }
        else
        {
            // no presence file — derive purely from the transcript tail
            if (interrupted)
            {
                d.state = L"WaitingForInput";
            }
            else if (d.turnInFlight)
            {
                d.state = L"Running";
            }
            else if (blockedOnUser)
            {
                d.state = L"NeedsApproval";
            }
            else
            {
                d.state = L"WaitingForInput";
            }
        }
        return d;
    }

    // Resolve a managed session's transcript path. Prefer the global id glob (robust to a moved
    // cwd); fall back to the live claude's cwd encoding.
    std::wstring TranscriptPathFor(const std::wstring& id, std::wstring_view cwdHint)
    {
        auto p = ResolveClaudeTranscriptPath(id);
        if (!p.empty())
        {
            return p;
        }
        if (!cwdHint.empty())
        {
            // ResolveClaudeTranscriptPath globs all project dirs; if it missed, nothing else will.
        }
        return p;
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
        o.Set(L"tabIndex", json::Value::MkNum(p.tabIdx));
        o.Set(L"selected", json::Value::MkBool(p.selected));
        if (!p.color.empty())
        {
            o.Set(L"color", json::Value::MkStr(p.color));
        }
        return o;
    }

    // The compact per-session object (for list / sessions). `full` adds conversation + queue body.
    json::Value JSession(const Fleet& f, const SessionInfo& s, bool full, int tailTurns)
    {
        const auto liveIt = f.liveById.find(s.id);
        const LiveClaude* lc = liveIt != f.liveById.end() ? &f.live[liveIt->second] : nullptr;
        const bool alive = lc != nullptr;

        const std::wstring cwd = lc && !lc->facts.cwd.empty() ? lc->facts.cwd : s.workingDir;
        const std::wstring tpath = TranscriptPathFor(s.id, cwd);

        std::vector<Turn> turns;
        // `show` reads a deeper tail (more turns of history); the list/sessions views only need
        // enough to derive state.
        const size_t tailBytes = full ? (kTailBytes * 4) : kTailBytes;
        const auto ds = DeriveState(tpath, lc ? lc->presence : L"", alive, full ? &turns : nullptr, tailBytes);

        int64_t createdMs = s.convCreatedUnixMs;
        int64_t lastMs = s.convLastActivityUnixMs;
        if (lc)
        {
            createdMs = lc->createdMs ? lc->createdMs : createdMs;
            lastMs = lc->lastActivityMs ? lc->lastActivityMs : lastMs;
        }
        if ((!createdMs || !lastMs) && !tpath.empty())
        {
            int64_t c = 0, l = 0;
            if (TranscriptTimes(cwd, s.id, c, l))
            {
                if (!createdMs)
                {
                    createdMs = c;
                }
                if (!lastMs)
                {
                    // LINE-DERIVED last-activity (not the file mtime — see ReadTranscriptLastActivityTail);
                    // mtime `l` is only the degenerate fallback when no timestamped conversation line exists.
                    const int64_t line = ReadTranscriptLastActivityTail(cwd, s.id);
                    lastMs = line ? line : l;
                }
            }
        }

        auto o = json::Value::MkObj();
        o.Set(L"id", json::Value::MkStr(s.id));
        o.Set(L"title", json::Value::MkStr(s.title));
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
        o.Set(L"managed", json::Value::MkBool(true));
        o.Set(L"external", json::Value::MkBool(s.external));
        o.Set(L"live", json::Value::MkBool(alive));
        o.Set(L"linkState", json::Value::MkStr(alive ? (s.external ? L"external" : L"linked") : L"archived"));
        o.Set(L"derivedState", json::Value::MkStr(ds.state));
        if (!ds.recap.empty())
        {
            o.Set(L"recap", json::Value::MkStr(ds.recap)); // Claude Code's idle "away_summary" recap (the >5-min "what we did / what's next")
        }
        if (!ds.presence.empty())
        {
            o.Set(L"presence", json::Value::MkStr(ds.presence));
        }
        o.Set(L"turnInFlight", json::Value::MkBool(ds.turnInFlight));
        if (lc)
        {
            o.Set(L"pid", json::Value::MkNum(lc->pid));
            if (!lc->facts.model.empty())
            {
                o.Set(L"model", json::Value::MkStr(lc->facts.model));
            }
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
        // queue counts
        {
            int pending = 0, sent = 0, held = 0;
            for (const auto& p : s.queue)
            {
                if (p.status == PromptStatus::Pending)
                {
                    ++pending;
                }
                else if (p.status == PromptStatus::Sent)
                {
                    ++sent;
                }
                else if (p.status == PromptStatus::Held)
                {
                    ++held;
                }
            }
            auto qc = json::Value::MkObj();
            qc.Set(L"total", json::Value::MkNum(static_cast<double>(s.queue.size())));
            qc.Set(L"pending", json::Value::MkNum(pending));
            qc.Set(L"sent", json::Value::MkNum(sent));
            qc.Set(L"held", json::Value::MkNum(held));
            o.Set(L"queueCounts", std::move(qc));
        }
        o.Set(L"timing", JTiming(createdMs, lastMs, f.nowMs));
        if (auto pl = JPlacement(f, s.id); pl.type == json::Value::Type::Obj)
        {
            o.Set(L"placement", std::move(pl));
        }

        if (full)
        {
            o.Set(L"autorunnerDetail", JAutorunner(s.autorunner));
            o.Set(L"autoTesting", JQueue(s.queue));
            if (!ds.lastAssistant.empty())
            {
                o.Set(L"lastAssistantReply", json::Value::MkStr(ds.lastAssistant));
            }
            if (!ds.lastStopReason.empty())
            {
                o.Set(L"lastStopReason", json::Value::MkStr(ds.lastStopReason));
            }
            if (!ds.pendingTool.empty())
            {
                o.Set(L"pendingInteractiveTool", json::Value::MkStr(ds.pendingTool));
            }
            // conversation tail (last `tailTurns` turns)
            auto conv = json::Value::MkArr();
            const int start = tailTurns > 0 && static_cast<int>(turns.size()) > tailTurns ? static_cast<int>(turns.size()) - tailTurns : 0;
            for (int i = start; i < static_cast<int>(turns.size()); ++i)
            {
                auto t = json::Value::MkObj();
                t.Set(L"role", json::Value::MkStr(turns[i].role));
                t.Set(L"text", json::Value::MkStr(turns[i].text));
                if (!turns[i].stop.empty())
                {
                    t.Set(L"stopReason", json::Value::MkStr(turns[i].stop));
                }
                if (!turns[i].tool.empty())
                {
                    t.Set(L"tool", json::Value::MkStr(turns[i].tool));
                }
                conv.Push(std::move(t));
            }
            o.Set(L"conversation", std::move(conv));
            o.Set(L"transcriptPath", json::Value::MkStr(tpath));

            // The human's last real ask (what the session is working on / waiting to act on).
            for (auto it = turns.rbegin(); it != turns.rend(); ++it)
            {
                if (it->role == L"user" && !it->text.empty())
                {
                    o.Set(L"lastUserPrompt", json::Value::MkStr(it->text));
                    break;
                }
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
                    if (!st.pathsAccessed.empty())
                    {
                        auto files = json::Value::MkArr();
                        for (size_t i = 0; i < st.pathsAccessed.size() && i < 40; ++i)
                        {
                            files.Push(json::Value::MkStr(st.pathsAccessed[i]));
                        }
                        o.Set(L"filesTouched", std::move(files));
                    }
                }
            }
        }
        return o;
    }

    // External (unmanaged) live claude row.
    json::Value JExternal(const Fleet& f, const LiveClaude& lc)
    {
        auto o = json::Value::MkObj();
        o.Set(L"pid", json::Value::MkNum(lc.pid));
        o.Set(L"sessionId", json::Value::MkStr(lc.sessionId));
        o.Set(L"cwd", json::Value::MkStr(lc.facts.cwd));
        if (!lc.facts.model.empty())
        {
            o.Set(L"model", json::Value::MkStr(lc.facts.model));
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
        const std::wstring tpath = lc.sessionId.empty() ? L"" : ResolveClaudeTranscriptPath(lc.sessionId);
        const auto ds = DeriveState(tpath, lc.presence, true, nullptr);
        o.Set(L"derivedState", json::Value::MkStr(ds.state));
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

    json::Value JTab(const Fleet& f, const WindowRecord& w, const TabEntry& t, int tabIdx)
    {
        auto o = json::Value::MkObj();
        o.Set(L"index", json::Value::MkNum(tabIdx));
        const bool isClaude = t.kind == TabKind::Claude;
        o.Set(L"kind", json::Value::MkStr(isClaude ? L"claude" : L"shell"));
        const bool selected = isClaude ? IEquals(w.selectedSessionId, t.sessionId) : (w.selectedTabIndex == tabIdx);
        o.Set(L"selected", json::Value::MkBool(selected));
        if (isClaude)
        {
            o.Set(L"sessionId", json::Value::MkStr(t.sessionId));
            const auto sit = f.sessionById.find(t.sessionId);
            if (sit != f.sessionById.end())
            {
                const auto& s = f.sessions[sit->second];
                o.Set(L"title", json::Value::MkStr(s.title));
                const bool alive = f.liveById.count(t.sessionId) > 0;
                o.Set(L"live", json::Value::MkBool(alive));
                o.Set(L"linkState", json::Value::MkStr(alive ? L"linked" : L"archived"));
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

    json::Value JWindow(const Fleet& f, const WindowRecord& w, bool withTabs, bool withLens)
    {
        auto o = json::Value::MkObj();
        o.Set(L"windowId", json::Value::MkStr(w.windowId));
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

    // A LIVE claude matching a ref by exact id or id-prefix (for sessions not in THIS profile's
    // sessions.json — managed by the other instance, or not yet persisted).
    const LiveClaude* FindLiveByRef(const Fleet& f, std::wstring_view ref)
    {
        for (const auto& lc : f.live)
        {
            if (!lc.sessionId.empty() && (IEquals(lc.sessionId, ref) || lc.sessionId.rfind(ref, 0) == 0))
            {
                return &lc;
            }
        }
        return nullptr;
    }

    // Resolve a user-supplied ref to a managed session index, or -1 with candidates printed.
    int ResolveSessionRef(const Fleet& f, std::wstring_view ref, std::vector<std::wstring>& candidates)
    {
        // 1. exact id
        if (const auto it = f.sessionById.find(std::wstring{ ref }); it != f.sessionById.end())
        {
            return static_cast<int>(it->second);
        }
        // 2. id prefix / title substring
        std::vector<int> hits;
        for (size_t i = 0; i < f.sessions.size(); ++i)
        {
            const auto& s = f.sessions[i];
            if (s.id.rfind(ref, 0) == 0 || IContains(s.title, ref))
            {
                hits.push_back(static_cast<int>(i));
            }
        }
        if (hits.size() == 1)
        {
            return hits[0];
        }
        for (const int h : hits)
        {
            candidates.push_back(f.sessions[h].id + L"  " + f.sessions[h].title);
        }
        return -1;
    }

    // ===== commands =========================================================================

    struct Args
    {
        std::wstring verb;
        std::wstring ref;
        bool json{ false };
        bool self{ false };
        bool archived{ false };
        int tail{ 8 };
        std::wstring stateFilter;
        std::wstring dirFilter;
        std::wstring windowFilter;
        // ---- `show`'s turns (CLI.md §5; CliShowTurns.h) — every one refused on another verb (wmain) ----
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

    int EmitJson(const json::Value& v)
    {
        OutLn(json::Dump(v));
        return 0;
    }

    json::Value EnvelopeBase()
    {
        auto root = json::Value::MkObj();
        root.Set(L"schemaVersion", json::Value::MkNum(kSchemaVersion));
        root.Set(L"profile", json::Value::MkStr(AgentmasterStateDir()));
        return root;
    }

    int CmdSessions(const Fleet& f, const Args& a)
    {
        std::vector<const SessionInfo*> rows;
        for (const auto& s : f.sessions)
        {
            const bool alive = f.liveById.count(s.id) > 0;
            if (!a.archived && !alive)
            {
                continue; // default: only OPEN (live) sessions, like the Board
            }
            // --dir matches the launch cwd OR the inferred working dir (a session detected working in
            // X is findable by `--dir X` even when it launched elsewhere) — additive, never fewer rows.
            if (!a.dirFilter.empty() && !IContainsPath(s.workingDir, a.dirFilter) && !(!s.inferredWorkingDir.empty() && IContainsPath(s.inferredWorkingDir, a.dirFilter)))
            {
                continue;
            }
            rows.push_back(&s);
        }

        if (a.json)
        {
            auto root = EnvelopeBase();
            auto arr = json::Value::MkArr();
            for (const auto* s : rows)
            {
                auto js = JSession(f, *s, false, a.tail);
                if (!a.stateFilter.empty() && !IEquals(js.StrAt(L"derivedState"), a.stateFilter))
                {
                    continue;
                }
                arr.Push(std::move(js));
            }
            root.Set(L"sessions", std::move(arr));
            return EmitJson(root);
        }

        OutLn(L"STATE         LIVE  TITLE                          DIR                              QUEUE");
        for (const auto* s : rows)
        {
            const auto js = JSession(f, *s, false, a.tail);
            const auto st = js.StrAt(L"derivedState");
            if (!a.stateFilter.empty() && !IEquals(st, a.stateFilter))
            {
                continue;
            }
            const bool alive = js.BoolAt(L"live");
            const auto qc = js.Find(L"queueCounts");
            const int pend = qc ? static_cast<int>(qc->U32At(L"pending")) : 0;
            const int tot = qc ? static_cast<int>(qc->U32At(L"total")) : 0;
            std::wstring line;
            line += st;
            line.resize(std::max<size_t>(line.size(), 14), L' ');
            line += alive ? L" ●    " : L" ○    ";
            line += Trunc(s->title, 30);
            line.resize(std::max<size_t>(line.size(), 14 + 6 + 31), L' ');
            line += Trunc(s->workingDir, 32);
            line.resize(std::max<size_t>(line.size(), 14 + 6 + 31 + 33), L' ');
            line += std::to_wstring(pend) + L"/" + std::to_wstring(tot);
            OutLn(line);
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
            line += j.StrAt(L"derivedState");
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

    int CmdWindows(const Fleet& f, const Args& a)
    {
        if (a.json)
        {
            auto root = EnvelopeBase();
            auto arr = json::Value::MkArr();
            for (const auto& w : f.windows)
            {
                arr.Push(JWindow(f, w, true, true));
            }
            root.Set(L"windows", std::move(arr));
            return EmitJson(root);
        }
        for (const auto& w : f.windows)
        {
            std::wstring head = L"WINDOW " + Trunc(w.windowId, 38) + L"  tabs=" + std::to_wstring(w.tabs.size());
            if (w.geometry.hasSize)
            {
                head += L"  " + std::to_wstring(static_cast<int>(w.geometry.width)) + L"x" + std::to_wstring(static_cast<int>(w.geometry.height));
            }
            OutLn(head);
            for (int ti = 0; ti < static_cast<int>(w.tabs.size()); ++ti)
            {
                const auto j = JTab(f, w, w.tabs[ti], ti);
                std::wstring line = L"  [" + std::to_wstring(ti) + L"] " + j.StrAt(L"kind") + L"  " + Trunc(j.StrAt(L"title"), 50);
                if (j.BoolAt(L"selected"))
                {
                    line += L"  *";
                }
                OutLn(line);
            }
        }
        if (f.windows.empty())
        {
            OutLn(L"(no saved windows)");
        }
        return 0;
    }

    int CmdTabs(const Fleet& f, const Args& a)
    {
        auto root = EnvelopeBase();
        auto arr = json::Value::MkArr();
        for (const auto& w : f.windows)
        {
            if (!a.windowFilter.empty() && !IContains(w.windowId, a.windowFilter))
            {
                continue;
            }
            arr.Push(JWindow(f, w, true, false));
        }
        if (a.json)
        {
            root.Set(L"windows", std::move(arr));
            return EmitJson(root);
        }
        return CmdWindows(f, a); // human view is the same tree
    }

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
            for (const auto& s : f.sessions)
            {
                sess.Push(JSession(f, s, false, a.tail));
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
        int liveCount = 0, archCount = 0;
        for (const auto& s : f.sessions)
        {
            (f.liveById.count(s.id) ? liveCount : archCount)++;
        }
        OutLn(L"Agentmaster fleet — profile: " + AgentmasterStateDir());
        OutLn(L"  windows: " + std::to_wstring(f.windows.size()) +
              L"   sessions: " + std::to_wstring(liveCount) + L" open / " + std::to_wstring(archCount) + L" archived" +
              L"   live claudes: " + std::to_wstring(f.live.size()));
        OutLn(L"");
        CmdWindows(f, a);
        OutLn(L"");
        OutLn(L"OPEN SESSIONS");
        Args sa = a;
        sa.archived = false;
        CmdSessions(f, sa);
        return 0;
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
        std::wstring lastState; // the derived state at the verdict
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
            const DerivedState ds = DeriveState(w.transcriptPath, w.presence, alive, nullptr);
            bool turnExists = false;
            bool laterTurnExists = false;
            if (a.turnNumber > 0)
            {
                RefreshTurnsProbe(probe, w.transcriptPath, a.turnNumber, ds.state == L"Running");
                turnExists = probe.facts.turnCount >= a.turnNumber;
                laterTurnExists = probe.facts.turnCount > a.turnNumber;
            }
            const CliShowTurns::WaitVerdict verdict = CliShowTurns::DecideWait(ds.state, a.turnNumber > 0, turnExists, laterTurnExists);
            const ULONGLONG waited = ::GetTickCount64() - started;
            if (verdict.done)
            {
                return { verdict.outcome, waited, ds.state };
            }
            if (limitMs != 0 && waited >= limitMs)
            {
                return { CliShowTurns::WaitOutcome::TimedOut, waited, ds.state };
            }
            if (!announced)
            {
                const std::wstring limit = limitMs == 0 ? std::wstring{ L"with no time limit" } : L"up to " + std::to_wstring(a.waitSeconds) + L" s";
                const std::wstring what = a.turnNumber > 0 ? L"turn " + std::to_wstring(a.turnNumber) + L" of '" + s.title + L"' to end" :
                                                             L"'" + s.title + L"' to stop running";
                Err(L"show: waiting " + limit + L" for " + what + L" (now " + ds.state + L")");
                announced = true;
            }
            const ULONGLONG left = limitMs == 0 ? kPollMs : std::min<ULONGLONG>(kPollMs, limitMs - waited);
            ::Sleep(static_cast<DWORD>(left));
        }
    }

    int CmdShow(const Fleet& f, const Args& a)
    {
        std::wstring ref = a.ref;
        if (a.self)
        {
            const auto wt = EnvVar(L"WT_SESSION");
            if (wt.empty())
            {
                Err(L"--self: no WT_SESSION in environment (not inside a terminal tab?)");
                return 2;
            }
            // find the live claude sharing our WT_SESSION
            for (const auto& lc : f.live)
            {
                if (IEquals(lc.facts.wtSession, wt) && !lc.sessionId.empty())
                {
                    ref = lc.sessionId;
                    break;
                }
            }
            if (ref.empty())
            {
                Err(L"--self: no claude session found in this tab (WT_SESSION=" + wt + L")");
                return 1;
            }
        }
        if (ref.empty())
        {
            Err(L"show: a <ref> (session id / prefix / title) or --self is required");
            return 2;
        }

        std::vector<std::wstring> candidates;
        const int idx = ResolveSessionRef(f, ref, candidates);

        // The session to show, kept BY VALUE: `--wait` shows it again from a fresh fleet once the wait ends.
        SessionInfo session;
        bool have = false;
        if (idx >= 0)
        {
            session = f.sessions[idx];
            have = true;
        }
        else if (candidates.empty())
        {
            // Not managed in THIS profile — but it may be a LIVE claude (managed by the other
            // instance, or not yet persisted). A live claude always has a transcript, so synthesize
            // a record and reuse the rich JSession (the queue is simply empty).
            if (const LiveClaude* lc = FindLiveByRef(f, ref))
            {
                session.id = lc->sessionId;
                session.workingDir = lc->facts.cwd;
                session.external = true;
                const auto info = ReadTranscriptInfo(lc->facts.cwd, lc->sessionId, 65536, 1);
                session.title = TranscriptDisplayTitle(info);
                session.branch = info.gitBranch;
                have = true;
            }
        }
        if (!have)
        {
            if (candidates.empty())
            {
                Err(L"show: no session matches '" + ref + L"'");
            }
            else
            {
                Err(L"show: '" + ref + L"' is ambiguous — candidates:");
                for (const auto& c : candidates)
                {
                    Err(L"  " + c);
                }
            }
            return 1;
        }

        // --wait: poll until a status event (the turn ended, the session waits on the user, no claude runs it) or the time
        // runs out, then show the session as it is THEN — from a fresh fleet, so its state, heartbeat, placement and queue are
        // current, and from the profile's record as the app saved it meanwhile (a synthesized session keeps its own).
        std::optional<WaitResult> waited;
        Fleet after;
        const Fleet* shownFleet = &f;
        if (a.wait)
        {
            waited = WaitForStatusEvent(f, session, ResolveClaudeTranscriptPath(session.id), a);
            after = GatherFleet();
            shownFleet = &after;
            if (const auto it = after.sessionById.find(session.id); it != after.sessionById.end())
            {
                session = after.sessions[it->second];
            }
        }
        const json::Value js = JSession(*shownFleet, session, true, a.tail);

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
        if (turnsMissing && !waited)
        {
            const std::wstring tpath = js.StrAt(L"transcriptPath");
            if (!turns.rendered)
            {
                Err(tpath.empty() ? L"show: '" + title + L"' has no transcript yet (it was never prompted)" :
                                    L"show: the transcript of '" + title + L"' could not be read: " + tpath);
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
        if (waited && waited->outcome != CliShowTurns::WaitOutcome::TurnEnded)
        {
            const double seconds = static_cast<double>(waited->waitedMs) / 1000.0;
            wchar_t took[32];
            swprintf_s(took, L"%.0f s", seconds);
            switch (waited->outcome)
            {
            case CliShowTurns::WaitOutcome::NeedsYou:
                Err(L"show: '" + title + L"' waits on you (a question or a permission) after " + took);
                break;
            case CliShowTurns::WaitOutcome::NoClaude:
                Err(L"show: no claude runs '" + title + L"' (closed, a dormant tab, or its claude exited) after " + took);
                break;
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
                Err(L"show: timed out after " + std::wstring{ took } + what + L" (now " + waited->lastState + L")");
                break;
            }
            }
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

        // human detail (rendered from `js`, so it works for managed AND live-synthesized sessions)
        OutLn(L"╾─ " + Trunc(js.StrAt(L"title"), 80) + L" ──");
        OutLn(L"  id:        " + js.StrAt(L"id"));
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
        OutLn(L"  state:     " + js.StrAt(L"derivedState") +
              (js.Find(L"presence") ? L"   presence=" + js.StrAt(L"presence") : L"") +
              (js.BoolAt(L"turnInFlight") ? L"   (turn in flight)" : L""));
        OutLn(L"  link:      " + js.StrAt(L"linkState") +
              (js.Find(L"pid") ? L"   pid=" + std::to_wstring(js.U32At(L"pid")) : L"") +
              (js.Find(L"model") ? L"   " + js.StrAt(L"model") : L"") +
              (js.Find(L"effort") ? L" · " + js.StrAt(L"effort") : L""));
        OutLn(L"  autorunner: " + js.StrAt(L"autorunner"));
        if (const auto* t = js.Find(L"timing"))
        {
            OutLn(L"  timing:    created " + t->StrAt(L"createdAgo") + L" ago · last activity " + t->StrAt(L"lastActivityAgo") + L" ago");
        }
        if (const auto* pl = js.Find(L"placement"))
        {
            OutLn(L"  placement: window " + pl->StrAt(L"windowId") + L" · tab " + std::to_wstring(pl->U32At(L"tabIndex")) + (pl->BoolAt(L"selected") ? L" (focused)" : L""));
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

        // recap — Claude Code's idle "away_summary" (the >5-min "what we did / what's next" synthesis)
        if (js.Find(L"recap"))
        {
            OutLn(L"");
            OutLn(L"  RECAP:");
            OutLn(L"    " + js.StrAt(L"recap")); // FULL recap — never truncated
        }

        // auto testing
        if (const auto* fp = js.Find(L"autoTesting"); fp && !fp->arr.empty())
        {
            OutLn(L"");
            OutLn(L"  FLIGHT PLAN");
            for (const auto& p : fp->arr)
            {
                OutLn(L"    [" + p.StrAt(L"status") + L"/" + p.StrAt(L"origin") + L"] " + Trunc(p.StrAt(L"text"), 90));
            }
        }

        // conversation
        if (a.TurnsAsked())
        {
            // --last / --turn: the rendered turns REPLACE the text-block tail below (they hold the same messages, whole, per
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
                // Reached only after a wait (without one, a missing turn returned above): say what is not there yet.
                OutLn(L"  " + CliShowTurns::SectionTitle(a.lastTurns, a.turnNumber) + L": not there (" + (turns.rendered ? inAll : std::wstring{ L"no readable transcript" }) + L")");
            }
        }
        else if (const auto* conv = js.Find(L"conversation"); conv && !conv->arr.empty())
        {
            OutLn(L"");
            OutLn(L"  CONVERSATION (last " + std::to_wstring(conv->arr.size()) + L" turns)");
            for (const auto& t : conv->arr)
            {
                const auto role = t.StrAt(L"role");
                OutLn(L"  " + std::wstring(role == L"user" ? L"▷ you" : L"◆ claude") + L":");
                OutLn(L"    " + Trunc(t.StrAt(L"text"), 600));
            }
        }
        else if (js.Find(L"lastAssistantReply"))
        {
            OutLn(L"");
            OutLn(L"  LAST REPLY:");
            OutLn(L"    " + Trunc(js.StrAt(L"lastAssistantReply"), 600));
        }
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

    int Usage()
    {
        OutLn(L"agentmaster — query the Claude session fleet (CLI.md)");
        OutLn(L"");
        OutLn(L"usage: agentmaster <verb> [args] [--json]");
        OutLn(L"  show <ref> [--tail N]   full introspection of one session (id/prefix/title, or --self)");
        OutLn(L"       --last [N]         + its N newest turns (default 1), rendered like Copy > Transcript (also --last-turn)");
        OutLn(L"       --turn K           + only Turn K; exit 1 when the conversation has no Turn K");
        OutLn(L"       --minimal | --compact | --full | --max   the turns' level (default: every call on one line)");
        OutLn(L"       --no-agents --utc  the turns without agents' entries / with times in UTC");
        OutLn(L"       --wait [SECONDS]   first wait for a status event: the turn ended (0), the session needs you (4),");
        OutLn(L"                          no claude runs it (5), or the time ran out (3); default 600 s, 0 = no limit");
        OutLn(L"  list                    fleet overview: windows, tabs, sessions");
        OutLn(L"  sessions [--archived]   managed sessions (default: open only) [--state S] [--dir D]");
        OutLn(L"  tabs [--window W]       every tab across windows");
        OutLn(L"  windows                 saved windows: geometry, ordered tabs, lens");
        OutLn(L"  external                unmanaged live claudes (real-WT / bare console)");
        OutLn(L"  search <words> [--dir D] every Claude session on this computer, from the session database");
        OutLn(L"  sql \"<SELECT ...>\"      one read-only query over the database's views (v_sessions, v_messages, ...)");
        OutLn(L"  sessdb [status|stop|resync|rebuild]  the session database service");
        OutLn(L"");
        OutLn(L"global: --json  --self  --profile <dir>  --instance dev|release  --help (-h -? /?)  --version (-v)");
        OutLn(L"exit:   0 ok · 1 no match, ambiguous, or no such turn · 2 usage · show --wait: 3 timed out, 4 needs you, 5 no claude");
        OutLn(L"");
        // The rule the launcher and the app apply (CliDispatch.h): this text is what `agentmaster --help` prints now, so
        // it says where every other command line goes, as Windows Terminal's help box did.
        OutLn(L"Put the verb first: any other first word goes to the app as Windows Terminal's command line");
        OutLn(L"(`agentmaster` opens a window, `agentmaster nt -d <dir>` a tab).");
        return 0;
    }
}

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
    ::SetConsoleOutputCP(CP_UTF8);

    Args a;
    std::wstring profileOverride;
    std::wstring instance;
    std::vector<std::wstring> positionals;

    for (int i = 1; i < argc; ++i)
    {
        const std::wstring arg = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : std::wstring{}; };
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
        }
        else if (arg == L"--tail")
        {
            a.tail = ::_wtoi(next().c_str());
        }
        else if (arg == L"--state")
        {
            a.stateFilter = next();
        }
        else if (arg == L"--dir")
        {
            a.dirFilter = next();
        }
        else if (arg == L"--window")
        {
            a.windowFilter = next();
        }
        else if (arg == L"--profile")
        {
            profileOverride = next();
        }
        else if (arg == L"--instance")
        {
            instance = next();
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
            const std::wstring value = next();
            const auto number = CliShowTurns::ParsePositiveCount(value, CliShowTurns::kMaxTurnNumber);
            if (!number)
            {
                Err(L"--turn needs a turn number, 1 or more (got '" + value + L"')");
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
            // Line 1 stays exactly what scripts have read since schema 1; the app's version follows when it is known.
            OutLn(L"agentmaster-cli schema " + std::to_wstring(kSchemaVersion));
            if (const auto app = AppVersionLine(); !app.empty())
            {
                OutLn(app);
            }
            return 0;
        }
        else if (!arg.empty() && arg[0] == L'-')
        {
            Err(L"unknown flag: " + arg);
            return 2;
        }
        else
        {
            positionals.push_back(arg);
        }
    }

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
    if (!profileOverride.empty())
    {
        ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", profileOverride.c_str());
    }
    else if (!instance.empty())
    {
        const auto home = EnvVar(L"USERPROFILE");
        if (!home.empty())
        {
            const std::wstring dir = home + (IEquals(instance, L"dev") ? L"\\.agentmaster-dev" : L"\\.agentmaster");
            ::SetEnvironmentVariableW(L"AGENTMASTER_PROFILE", dir.c_str());
        }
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

    if (positionals.empty())
    {
        return Usage();
    }
    a.verb = positionals[0];
    if (positionals.size() > 1)
    {
        a.ref = positionals[1];
    }

    // `show`'s turn and wait flags belong to `show` alone, and some combinations ask two things at once: refused as usage
    // errors (exit 2) BEFORE the fleet is gathered, so a mistyped command costs nothing and never waits.
    {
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
    }

    // The session database's verbs read the database, not the live fleet (SESSIONS_DB.md §8.3).
    if (a.verb == L"search" || a.verb == L"sql" || a.verb == L"sessdb")
    {
        return CmdSessionDb(a.verb, std::vector<std::wstring>(positionals.begin() + 1, positionals.end()), a);
    }

    // The profile is decided by now: judge question tools by ITS list before any transcript is read (DeriveState).
    ApplyProfileQuestionTools();
    const Fleet fleet = GatherFleet();

    if (a.verb == L"show")
    {
        return CmdShow(fleet, a);
    }
    if (a.verb == L"list")
    {
        return CmdList(fleet, a);
    }
    if (a.verb == L"sessions")
    {
        return CmdSessions(fleet, a);
    }
    if (a.verb == L"tabs")
    {
        return CmdTabs(fleet, a);
    }
    if (a.verb == L"windows")
    {
        return CmdWindows(fleet, a);
    }
    if (a.verb == L"external")
    {
        return CmdExternal(fleet, a);
    }

    Err(L"unknown verb: " + a.verb);
    Usage();
    return 2;
}
